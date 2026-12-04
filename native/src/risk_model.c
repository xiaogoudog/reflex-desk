#include "reflex_core.h"

#include <ctype.h>
#include <math.h>
#include <string.h>

static bool n_ok(double n, double min_v, double max_v) {
    return isfinite(n) && n >= min_v && n <= max_v;
}

static bool symbol_ok(const char *s) {
    if (!s || !s[0]) return false;
    size_t len = strlen(s);
    if (len > 12) return false;
    unsigned char c0 = (unsigned char)s[0];
    if (!(isupper(c0) || isdigit(c0) || c0 == '^')) return false;
    for (size_t i = 1; i < len; ++i) {
        unsigned char c = (unsigned char)s[i];
        if (!(isupper(c) || isdigit(c) || c == '.' || c == '^' || c == '/' || c == '-')) {
            return false;
        }
    }
    return true;
}

double reflex_option_cost(const reflex_risk_t *r) {
    if (!r || r->type == REFLEX_STRAT_STOCK) return 0.0;
    double p = 0.0;
    switch (r->type) {
        case REFLEX_STRAT_CALL:   p = r->call_premium; break;
        case REFLEX_STRAT_PUT:    p = r->put_premium; break;
        case REFLEX_STRAT_COLLAR: p = r->put_premium - r->call_premium; break;
        default: return 0.0;
    }
    return p * (double)r->contracts * 100.0;
}

const char *reflex_risk_validate(const reflex_risk_t *r) {
    if (!r || !symbol_ok(r->symbol)) {
        return "请输入有效的标的代码。";
    }
    if (!n_ok(r->equity, 0.01, 1e12) || !n_ok(r->stock_budget, 0.0, 100.0)) {
        return "请输入正数账户资金，正股预算需在 0% 到 100% 之间。";
    }
    if (r->type < REFLEX_STRAT_STOCK || r->type > REFLEX_STRAT_COLLAR ||
        !n_ok(r->spot, 0.01, 1e7) || r->shares < 0 || r->shares > 1000000000LL ||
        !n_ok(r->move, -100.0, 500.0)) {
        return "请检查参考股价、整股数量和情景涨跌幅。";
    }
    if (r->type == REFLEX_STRAT_STOCK && r->shares == 0) {
        return "仅持正股时，请至少输入 1 股。";
    }
    if (r->type != REFLEX_STRAT_STOCK) {
        if (r->contracts < 1 || r->contracts > 10000000LL) {
            return "期权合约张数须为正整数。";
        }
        if ((r->type == REFLEX_STRAT_CALL || r->type == REFLEX_STRAT_COLLAR) &&
            (!n_ok(r->call_k, 0.01, 1e7) || !n_ok(r->call_premium, 0.01, 1e7))) {
            return "请填写看涨期权的行权价和每股权利金。";
        }
        if ((r->type == REFLEX_STRAT_PUT || r->type == REFLEX_STRAT_COLLAR) &&
            (!n_ok(r->put_k, 0.01, 1e7) || !n_ok(r->put_premium, 0.01, 1e7))) {
            return "请填写看跌期权的行权价和每股权利金。";
        }
        if ((r->type == REFLEX_STRAT_PUT || r->type == REFLEX_STRAT_COLLAR) &&
            r->contracts * 100LL > r->shares) {
            return "每张保护性看跌或领口组合需对应至少 100 股正股。";
        }
        if (r->type == REFLEX_STRAT_COLLAR && r->put_k >= r->call_k) {
            return "领口组合的看跌行权价应低于看涨行权价。";
        }
    }
    if ((double)r->shares * r->spot + reflex_option_cost(r) > r->equity + 0.00001) {
        return "本次净投入超过演算资金。请调整数量或资金，再按现金账户推演。";
    }
    return "";
}

reflex_payoff_t reflex_payoff(const reflex_risk_t *r, double end_price) {
    reflex_payoff_t res = {0};
    if (!r) return res;
    double stock = (double)r->shares * (end_price - r->spot);
    double call_v = (end_price > r->call_k) ? (end_price - r->call_k) : 0.0;
    double put_v = (r->put_k > end_price) ? (r->put_k - end_price) : 0.0;
    double intrinsic = 0.0;
    switch (r->type) {
        case REFLEX_STRAT_STOCK:  intrinsic = 0.0; break;
        case REFLEX_STRAT_CALL:   intrinsic = call_v; break;
        case REFLEX_STRAT_PUT:    intrinsic = put_v; break;
        case REFLEX_STRAT_COLLAR: intrinsic = put_v - call_v; break;
    }
    double options = (r->type == REFLEX_STRAT_STOCK)
        ? 0.0
        : intrinsic * (double)r->contracts * 100.0 - reflex_option_cost(r);
    double total = stock + options;
    res.end = end_price;
    res.stock = stock;
    res.options = options;
    res.total = total;
    res.share = (r->equity > 0.0) ? (total / r->equity * 100.0) : 0.0;
    return res;
}

reflex_risk_stats_t reflex_risk_stats(const reflex_risk_t *r) {
    reflex_risk_stats_t st = {0};
    if (!r) return st;
    double invested = (double)r->shares * r->spot;
    double premium = reflex_option_cost(r);
    double zero_total = reflex_payoff(r, 0.0).total;
    st.invested = invested;
    st.premium = premium;
    st.cash = r->equity - invested - premium;
    st.max_loss = (-zero_total > 0.0) ? -zero_total : 0.0;
    st.equity_over = invested > r->equity * r->stock_budget / 100.0 + 0.00001;
    st.options_over = (premium > 0.0 ? premium : 0.0) > r->equity * (100.0 - r->stock_budget) / 100.0 + 0.00001;
    return st;
}

bool reflex_brier_score(
    const reflex_thesis_score_t *theses,
    size_t count,
    double *out_brier
) {
    if (!theses || !out_brier) return false;
    double sum = 0.0;
    size_t done = 0;
    for (size_t i = 0; i < count; ++i) {
        if (theses[i].result != 0 && theses[i].result != 1) continue;
        double diff = theses[i].prob / 100.0 - (double)theses[i].result;
        sum += diff * diff;
        done++;
    }
    if (done == 0) return false;
    *out_brier = sum / (double)done;
    return true;
}

bool reflex_recall_next_day(
    const char **unique_sorted_days,
    size_t day_count,
    const char *today_iso,
    char out_next_day[11],
    bool *out_due
) {
    if (!out_next_day || !out_due) return false;
    if (!unique_sorted_days || day_count == 0) {
        out_next_day[0] = '\0';
        *out_due = false;
        return false;
    }
    static const int intervals[5] = {1, 3, 7, 14, 30};
    size_t idx = (day_count - 1 < 4) ? (day_count - 1) : 4;
    if (!reflex_add_days(unique_sorted_days[day_count - 1], intervals[idx], out_next_day)) {
        return false;
    }
    *out_due = (today_iso && strcmp(out_next_day, today_iso) <= 0);
    return true;
}

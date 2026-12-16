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

typedef struct {
    int call, put, short_direction;
    bool options_only, covered;
} strategy_spec_t;

static const strategy_spec_t specs[REFLEX_STRAT_COUNT] = {
    [REFLEX_STRAT_STOCK] = {0},
    [REFLEX_STRAT_CALL] = {.call = 1},
    [REFLEX_STRAT_PUT] = {.put = 1, .covered = true},
    [REFLEX_STRAT_COLLAR] = {.call = -1, .put = 1, .covered = true},
    [REFLEX_STRAT_COVERED_CALL] = {.call = -1, .covered = true},
    [REFLEX_STRAT_BULL_CALL] = {.call = 1, .short_direction = 1, .options_only = true},
    [REFLEX_STRAT_BEAR_PUT] = {.put = 1, .short_direction = -1, .options_only = true},
    [REFLEX_STRAT_STRADDLE] = {.call = 1, .put = 1, .options_only = true},
    [REFLEX_STRAT_STRANGLE] = {.call = 1, .put = 1, .options_only = true}
};

static bool known_strategy(const reflex_risk_t *risk) {
    return risk && (unsigned)risk->type < REFLEX_STRAT_COUNT;
}

double reflex_option_cost(const reflex_risk_t *r) {
    if (!known_strategy(r) || r->type == REFLEX_STRAT_STOCK) return 0.0;
    strategy_spec_t spec = specs[r->type];
    double premium = 0.0;
    if (spec.call) premium += spec.call * r->call_premium;
    if (spec.put) premium += spec.put * r->put_premium;
    if (spec.short_direction) premium -= r->short_premium;
    return premium * (double)r->contracts * 100.0;
}

const char *reflex_risk_validate(const reflex_risk_t *r) {
    if (!r || !symbol_ok(r->symbol)) {
        return "请输入有效的标的代码。";
    }
    if (!n_ok(r->equity, 0.01, 1e12) || !n_ok(r->stock_budget, 0.0, 100.0)) {
        return "请输入正数账户资金，正股预算需在 0% 到 100% 之间。";
    }
    if (!known_strategy(r) ||
        !n_ok(r->spot, 0.01, 1e7) || r->shares < 0 || r->shares > 1000000000LL ||
        !n_ok(r->move, -100.0, 500.0)) {
        return "请检查参考股价、整股数量和情景涨跌幅。";
    }
    if (r->type == REFLEX_STRAT_STOCK && r->shares == 0) {
        return "仅持正股时，请至少输入 1 股。";
    }
    if (r->type != REFLEX_STRAT_STOCK) {
        strategy_spec_t spec = specs[r->type];
        if (r->contracts < 1 || r->contracts > 10000000LL) {
            return "期权合约张数须为正整数。";
        }
        if (spec.call &&
            (!n_ok(r->call_k, 0.01, 1e7) || !n_ok(r->call_premium, 0.01, 1e7))) {
            return "请填写看涨期权的行权价和每股权利金。";
        }
        if (spec.put &&
            (!n_ok(r->put_k, 0.01, 1e7) || !n_ok(r->put_premium, 0.01, 1e7))) {
            return "请填写看跌期权的行权价和每股权利金。";
        }
        if (spec.options_only && r->shares != 0) return "纯期权策略的正股数量应为 0。";
        if (spec.covered && r->contracts * 100LL > r->shares) {
            return "每张期权需对应至少 100 股正股。";
        }
        if (r->type == REFLEX_STRAT_COLLAR && r->put_k >= r->call_k) {
            return "领口组合的看跌行权价应低于看涨行权价。";
        }
        if (r->type == REFLEX_STRAT_STRADDLE && r->put_k != r->call_k)
            return "跨式的两腿须使用同一行权价。";
        if (r->type == REFLEX_STRAT_STRANGLE && r->put_k >= r->call_k)
            return "宽跨式的看跌行权价应低于看涨行权价。";
        if (spec.short_direction) {
            if (!n_ok(r->short_k, 0.01, 1e7) || !n_ok(r->short_premium, 0.01, 1e7))
                return "请填写卖出腿的行权价和每股权利金。";
            double width = spec.call ? r->short_k - r->call_k : r->put_k - r->short_k;
            double debit = (spec.call ? r->call_premium : r->put_premium) - r->short_premium;
            if (width <= 0.0 || debit <= 0.0 || debit >= width - 1e-9)
                return "请核对行权价顺序，净支出应大于 0 且小于两档行权价之差。";
        }
    }
    if ((double)r->shares * r->spot + reflex_option_cost(r) > r->equity + 0.00001) {
        return "本次净投入超过演算资金。请调整数量或资金，再按现金账户推演。";
    }
    return "";
}

reflex_payoff_t reflex_payoff(const reflex_risk_t *r, double end_price) {
    reflex_payoff_t res = {0};
    if (!known_strategy(r)) return res;
    strategy_spec_t spec = specs[r->type];
    double stock = (double)r->shares * (end_price - r->spot);
    double intrinsic = 0.0;
    if (spec.call) intrinsic += spec.call * fmax(0.0, end_price - r->call_k);
    if (spec.put) intrinsic += spec.put * fmax(0.0, r->put_k - end_price);
    if (spec.short_direction) intrinsic -= fmax(0.0, spec.short_direction * (end_price - r->short_k));
    double options = (r->type == REFLEX_STRAT_STOCK)
        ? 0.0
        : intrinsic * (double)r->contracts * 100.0 - reflex_option_cost(r);
    double total = stock + options;
    if (fabs(total) < 1e-8) total = 0.0;
    res.end = end_price;
    res.stock = stock;
    res.options = options;
    res.total = total;
    res.share = (r->equity > 0.0) ? (total / r->equity * 100.0) : 0.0;
    return res;
}

static void expiry_profile(const reflex_risk_t *risk, reflex_risk_stats_t *stats) {
    strategy_spec_t spec = specs[risk->type];
    double prices[3] = {0.0};
    size_t count = 1;
    if (spec.call) prices[count++] = risk->call_k;
    if (spec.put && (!spec.call || risk->put_k != risk->call_k)) prices[count++] = risk->put_k;
    if (spec.short_direction) prices[count++] = risk->short_k;
    if (count == 3 && prices[1] > prices[2]) {
        double swap = prices[1];
        prices[1] = prices[2];
        prices[2] = swap;
    }
    double slope = risk->shares + (spec.call - (spec.short_direction > 0)) * 100.0 * risk->contracts;
    stats->max_profit = slope > 0.0 ? INFINITY : -INFINITY;
    double total = reflex_payoff(risk, 0.0).total;
    for (size_t index = 0; index < count; ++index) {
        double price = prices[index];
        bool tail = index + 1 == count;
        double next = tail ? slope : reflex_payoff(risk, prices[index + 1]).total;
        stats->max_loss = fmax(stats->max_loss, -total);
        stats->max_profit = fmax(stats->max_profit, total);
        if (total == 0.0) {
            double limit = next != 0.0 ? price : (tail ? INFINITY : prices[index + 1]);
            size_t slot = stats->break_even_count;
            if (slot && stats->break_evens[slot - 1][1] == price) {
                stats->break_evens[slot - 1][1] = limit;
            } else {
                stats->break_evens[slot][0] = price;
                stats->break_evens[slot][1] = limit;
                stats->break_even_count++;
            }
        } else if (total * next < 0.0) {
            double rate = tail ? slope : (next - total) / (prices[index + 1] - price);
            double root = price - total / rate;
            double *range = stats->break_evens[stats->break_even_count++];
            range[0] = range[1] = root;
        }
        total = next;
    }
}

reflex_risk_stats_t reflex_risk_stats(const reflex_risk_t *r) {
    reflex_risk_stats_t st = {0};
    if (!known_strategy(r)) return st;
    double invested = (double)r->shares * r->spot;
    double premium = reflex_option_cost(r);
    st.invested = invested;
    st.premium = premium;
    st.cash = r->equity - invested - premium;
    expiry_profile(r, &st);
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

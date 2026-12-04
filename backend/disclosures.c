#include "desk.h"
#include <ctype.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static pthread_mutex_t ticker_lock = PTHREAD_MUTEX_INITIALIZER;
static json_t *ticker_index;
static Millis ticker_checked;

bool lookup_cik(Desk *app, const char *symbol, char cik[11], Error *err) {
    if (!ticker_valid(symbol)) {
        fail(err, "股票代码格式有误");
        return false;
    }
    if (reflex_edgar_lookup_known(symbol, cik))
        return true;
    char normal[11];
    snprintf(normal, sizeof normal, "%s", symbol);
    for (char *c = normal; *c; c++)
        if (*c == '.')
            *c = '-';
    pthread_mutex_lock(&ticker_lock);
    if (!ticker_index || now_ms() - ticker_checked >= 86400000) {
        json_auto_t *raw = get_json(app, "https://www.sec.gov/files/company_tickers.json", err);
        if (json_is_object(raw) && json_object_size(raw)) {
            json_t *map = json_object(), *row;
            const char *key;
            json_object_foreach(raw, key, row) {
                Millis n = number(row, "cik_str");
                if (*field(row, "ticker") && n > 0 && n < 10000000000LL)
                    SET(map, field(row, "ticker"), json_integer(n));
            }
            if (json_object_size(map)) {
                json_decref(ticker_index);
                ticker_index = map;
                ticker_checked = now_ms();
            } else
                json_decref(map);
        }
    }
    Millis n = json_integer_value(FIELD(ticker_index, normal));
    pthread_mutex_unlock(&ticker_lock);
    if (n <= 0 || n > 9999999999LL) {
        if (!err->text[0])
            fail(err, "SEC 代码目录中没有 %s", symbol);
        return false;
    }
    snprintf(cik, 11, "%010lld", (long long)n);
    return true;
}

static const char *column(json_t *table, const char *key, size_t i) {
    return strval(ITEM(FIELD(table, key), i));
}
static bool acc_valid(const char *id) { return *id && strlen(id) < 30 && id[strspn(id, "0123456789-")] == 0; }
static bool public_date(const char *s, const char *today) {
    return strlen(s) >= 10 && strncmp(s, today, 10) <= 0;
}
static const char *filing_label(const char *form, const char *items) {
    if (!strncmp(form, "8-K", 3) && strstr(items, "2.02"))
        return "业绩披露";
    static const struct {
        const char *form, *name;
    } forms[] = {{"10-Q", "季度报告"},         {"10-K", "年度报告"},        {"8-K", "临时公告"},
                 {"20-F", "年度报告"},         {"6-K", "境外发行人公告"},   {"4", "内部人交易"},
                 {"3", "内部人持有申报"},      {"5", "内部人年度申报"},     {"DEF 14A", "股东代理声明"},
                 {"SCHEDULE 13G", "持股披露"}, {"SCHEDULE 13D", "持股披露"}};
    for (size_t i = 0; i < COUNT(forms); i++)
        if (!strcmp(form, forms[i].form))
            return forms[i].name;
    return "公司申报";
}
static json_t *filings(json_t *sub, const char *sym, const char *cik, json_t *prev, Error *e) {
    json_t *f = FIELD(FIELD(sub, "filings"), "recent"), *forms = FIELD(f, "form");
    if (!json_is_array(forms)) {
        fail(e, "SEC 未返回申报索引");
        return NULL;
    }
    char utc[32];
    time_t now = time(NULL) + 60;
    struct tm tm;
    gmtime_r(&now, &tm);
    strftime(utc, sizeof utc, "%Y-%m-%dT%H:%M:%S", &tm);
    json_auto_t *known = json_object();
    size_t i;
    json_t *row;
    EACH(FIELD(prev, "events"), i, row) SET(known, field(row, "url"), json_true());
    json_t *data = payload(), *events = FIELD(data, "events");
    bool crossed = !json_object_size(known);
    EACH(forms, i, row) {
        const char *form = strval(row), *date = column(f, "acceptanceDateTime", i);
        if (!*date)
            date = column(f, "filingDate", i);
        const char *acc = column(f, "accessionNumber", i);
        if (!*form || !*date || strncmp(date, utc, 19) > 0 || !acc_valid(acc))
            continue;
        char url[640];
        if (!reflex_edgar_filing_url(cik, acc, column(f, "primaryDocument", i), url, sizeof url))
            continue;
        const char *label = filing_label(form, column(f, "items", i)), *period = column(f, "reportDate", i);
        json_t *ev =
            json_pack("{s:s,s:s,s:s,s:s}", "date", date, "url", url, "provider", "SEC EDGAR", "label", label);
        SET(ev, "title",
            json_sprintf("%s · %s · %s%s%s%s", sym, form, label, *period ? "（" : "", period,
                         *period ? "）" : ""));
        ADD(events, ev);
        crossed = crossed || FIELD(known, url);
        if (crossed && json_array_size(events) >= 60)
            break;
    }
    SET(data, "company", json_string(field(sub, "name")));
    SET(data, "symbol", json_string(sym));
    return data;
}
typedef struct {
    const char *id, *name;
    const char *tags[5];
} Measure;
static const Measure flows[] = {
    {"revenue",
     "营业收入",
     {"RevenueFromContractWithCustomerExcludingAssessedTax", "Revenues", "SalesRevenueNet",
      "RevenueFromContractWithCustomerIncludingAssessedTax"}},
    {"operating", "营业利润", {"OperatingIncomeLoss"}},
    {"net", "净利润", {"NetIncomeLoss", "ProfitLoss"}},
    {"gross", "毛利润", {"GrossProfit"}},
    {"rd", "研发费用", {"ResearchAndDevelopmentExpense"}},
    {"ocf",
     "经营现金流",
     {"NetCashProvidedByUsedInOperatingActivities",
      "NetCashProvidedByUsedInOperatingActivitiesContinuingOperations"}},
    {"capex",
     "现金资本开支",
     {"PaymentsToAcquirePropertyPlantAndEquipment", "PaymentsToAcquireProductiveAssets"}}};
static bool usable_fact(json_t *r, const char *day) {
    const char *f = field(r, "form");
    return (!strcmp(f, "10-Q") || !strcmp(f, "10-K") || !strcmp(f, "10-Q/A") || !strcmp(f, "10-K/A")) &&
           reflex_iso_day_valid(field(r, "end")) && reflex_iso_day_valid(field(r, "filed")) &&
           strcmp(field(r, "filed"), day) <= 0 && strcmp(field(r, "end"), day) <= 0 &&
           json_is_number(FIELD(r, "val")) && acc_valid(field(r, "accn"));
}
static json_t *quarters(json_t *facts, const Measure *m, const char *day) {
    json_t *map = json_object();
    for (size_t t = 0; t < COUNT(m->tags) && m->tags[t]; t++) {
        json_t *array = FIELD(FIELD(FIELD(facts, m->tags[t]), "units"), "USD");
        size_t n = json_array_size(array);
        if (!n)
            continue;
        reflex_xbrl_fact_t *all = calloc(n, sizeof *all), *out = calloc(n, sizeof *out);
        if (!all || !out) {
            free(all);
            free(out);
            json_decref(map);
            return NULL;
        }
        size_t j, count = 0;
        json_t *r;
        EACH(array, j, r) {
            if (!usable_fact(r, day) || !reflex_iso_day_valid(field(r, "start")))
                continue;
            reflex_xbrl_fact_t *x = &all[count++];
            memcpy(x->start, field(r, "start"), 11);
            memcpy(x->end, field(r, "end"), 11);
            memcpy(x->filed, field(r, "filed"), 11);
            snprintf(x->form, sizeof x->form, "%s", field(r, "form"));
            snprintf(x->accn, sizeof x->accn, "%s", field(r, "accn"));
            x->val = json_number_value(FIELD(r, "val"));
        }
        size_t k = reflex_edgar_derive_quarters(all, count, day, out, n);
        for (j = 0; j < k; j++) {
            reflex_xbrl_fact_t *x = out + j;
            if (!FIELD(map, x->end))
                SET(map, x->end,
                    json_pack("{s:s,s:s,s:s,s:s,s:f,s:b}", "start", x->start, "end", x->end, "filed",
                              x->filed, "accn", x->accn, "val", x->val, "derived", x->derived));
        }
        free(all);
        free(out);
    }
    return map;
}
static json_t *balance_facts(json_t *facts, const char *tag, const char *day, bool eps) {
    json_t *map = json_object(), *rows = FIELD(FIELD(FIELD(facts, tag), "units"), eps ? "USD/shares" : "USD");
    size_t i;
    json_t *r;
    EACH(rows, i, r) {
        if (!usable_fact(r, day))
            continue;
        int64_t span = 0;
        const char *start = field(r, "start"), *end = field(r, "end");
        if (eps ? (!reflex_days_between(start, end, &span) || span < 65 || span > 109) : *start != 0)
            continue;
        if (strcmp(field(r, "filed"), field(FIELD(map, end), "filed")) >= 0)
            json_object_set(map, end, r);
    }
    return map;
}
static void fact_metric(json_t *data, const char *cik, const char *id, const char *name, const char *unit,
                        double divisor, json_t *series, const char *desc) {
    json_auto_t *ordered = order_points(series, 24), *points = json_array();
    size_t i;
    json_t *r;
    EACH(ordered, i, r) {
        char url[220];
        if (!reflex_edgar_filing_url(cik, field(r, "accn"), "", url, sizeof url))
            continue;
        json_t *p = point(field(r, "end"), json_number_value(FIELD(r, "val")) / divisor, url);
        SET(p, "published", json_string(field(r, "filed")));
        if (*field(r, "start"))
            SET(p, "start", json_string(field(r, "start")));
        ADD(points, p);
    }
    add_metric(data, id, name, unit, "SEC EDGAR", "财季末", desc, NULL, points);
}
static json_t *fundamentals(Desk *a, const char *sym, const char *cik, Error *e) {
    char url[160], day[11];
    market_day(day);
    snprintf(url, sizeof url, "https://data.sec.gov/api/xbrl/companyfacts/CIK%s.json", cik);
    json_auto_t *raw = get_json(a, url, e);
    if (!raw)
        return NULL;
    if (!json_is_object(FIELD(raw, "facts"))) {
        fail(e, "SEC 未返回财务事实表");
        return NULL;
    }
    json_t *facts = FIELD(FIELD(raw, "facts"), "us-gaap");
    json_auto_t *data = payload(), *series = json_object();
    SET(data, "company", json_string(field(raw, "entityName")));
    SET(data, "symbol", json_string(sym));
    for (size_t i = 0; i < COUNT(flows); i++) {
        const Measure *m = flows + i;
        json_t *s = quarters(facts, m, day);
        if (!s) {
            fail(e, "财报解析内存不足");
            return NULL;
        }
        SET(series, m->id, s);
        fact_metric(data, cik, m->id, m->name, "亿美元", 1e8, s,
                    "采用独立单季披露，缺失的单季按同一财年累计值相减。");
    }
    for (int ratio = 0; ratio < 2; ratio++) {
        json_t *left = FIELD(series, ratio ? "operating" : "ocf"),
               *right = FIELD(series, ratio ? "revenue" : "capex");
        json_auto_t *map = json_object();
        const char *date;
        json_t *x;
        json_object_foreach(left, date, x) {
            json_t *y = FIELD(right, date);
            if (!y || strcmp(field(x, "start"), field(y, "start")))
                continue;
            double v = json_number_value(FIELD(x, "val")), w = json_number_value(FIELD(y, "val"));
            if (ratio && w <= 0)
                continue;
            json_t *row = json_copy(strcmp(field(x, "filed"), field(y, "filed")) >= 0 ? x : y);
            SET(row, "val", json_real(ratio ? 100 * v / w : v - w));
            SET(map, date, row);
        }
        fact_metric(data, cik, ratio ? "margin" : "fcf", ratio ? "营业利润率" : "自由现金流",
                    ratio ? "%" : "亿美元", ratio ? 1 : 1e8, map,
                    ratio ? "同季营业利润除以收入。" : "同季经营现金流减去现金资本开支。");
    }
    static const char *const levels[][3] = {
        {"cash", "现金及现金等价物", "CashAndCashEquivalentsAtCarryingValue"},
        {"assets", "总资产", "Assets"},
        {"liabilities", "总负债", "Liabilities"},
        {"equity", "股东权益", "StockholdersEquity"},
        {"inventory", "存货", "InventoryNet"},
        {"eps", "稀释每股收益", "EarningsPerShareDiluted"}};
    for (size_t i = 0; i < COUNT(levels); i++) {
        bool eps = !strcmp(levels[i][0], "eps");
        json_auto_t *m = balance_facts(facts, levels[i][2], day, eps);
        fact_metric(data, cik, levels[i][0], levels[i][1], eps ? "美元/股" : "亿美元", eps ? 1 : 1e8, m,
                    eps ? "直接披露的单季稀释每股收益。" : "财报期末余额。");
    }
    SET(data, "note",
        json_string(json_array_size(FIELD(data, "metrics"))
                        ? "各项显示自己的财季截止日。"
                        : "此发行人暂无可提取的美国会计准则美元财务数据。"));
    return json_incref(data);
}
/* The index may give an absolute SEC archive path, or a relative exhibit filename. */
static bool exhibit_url(const char *index, const char *base, char url[768]) {
    const char *tr = index;
    while ((tr = strcasestr(tr, "<tr"))) {
        const char *end = strcasestr(tr, "</tr>");
        if (!end)
            return false;
        char *row = strndup(tr, (size_t)(end - tr));
        if (!row)
            return false;
        char *tag = strcasestr(row, "EX-99.1"), *href = strcasestr(row, "href=");
        bool ok = false;
        if (tag && (isspace((unsigned char)tag[7]) || tag[7] == '<') && href) {
            href += 5;
            char quote = *href;
            if (quote == '\'' || quote == '"') {
                char *last = strchr(++href, quote);
                if (last) {
                    *last = 0;
                    const char *file = href;
                    if (*file == '/') {
                        const char *prefix = base + strlen("https://www.sec.gov");
                        if (strncmp(file, prefix, strlen(prefix)) == 0)
                            file += strlen(prefix);
                    }
                    if (!strncmp(file, base, strlen(base)))
                        file += strlen(base);
                    if (*file &&
                        file[strspn(file,
                                    "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-")] ==
                            0 &&
                        !strstr(file, ".."))
                        ok = snprintf(url, 768, "%s%s", base, file) < 768;
                }
            }
        }
        free(row);
        if (ok)
            return true;
        tr = end + 5;
    }
    return false;
}
static json_t *cloud(Desk *a, json_t *sub, const char *sym, const char *cik, json_t *prev, Error *e) {
    char day[11];
    market_day(day);
    json_t *f = FIELD(FIELD(sub, "filings"), "recent");
    size_t i;
    json_t *form;
    const char *acc = NULL, *published = NULL;
    EACH(FIELD(f, "form"), i, form) {
        if ((!strcmp(strval(form), "8-K") || !strcmp(strval(form), "8-K/A")) &&
            strstr(column(f, "items", i), "2.02") && public_date(column(f, "filingDate", i), day)) {
            acc = column(f, "accessionNumber", i);
            published = column(f, "acceptanceDateTime", i);
            if (!*published)
                published = column(f, "filingDate", i);
            break;
        }
    }
    if (!acc || !acc_valid(acc)) {
        fail(e, "未找到 SEC 季度业绩披露");
        return NULL;
    }
    char base[280], url[768];
    reflex_edgar_filing_url(cik, acc, "", base, sizeof base);
    char *index = get_text(a, base, e);
    if (!index)
        return NULL;
    *strrchr(base, '/') = 0;
    strcat(base, "/");
    bool found = exhibit_url(index, base, url);
    free(index);
    if (!found) {
        fail(e, "未找到可核验的 EX-99.1 业绩附件");
        return NULL;
    }
    char *html = get_text(a, url, e);
    if (!html)
        return NULL;
    reflex_cloud_series_t parsed = {0};
    bool parsed_ok = reflex_parse_cloud_html(html, sym, &parsed);
    free(html);
    if (!parsed_ok || !parsed.sales_count) {
        reflex_cloud_series_free(&parsed);
        fail(e, "最新财报中的云收入表待核对");
        return NULL;
    }
    json_auto_t *q = json_deep_copy(FIELD(prev, "quarters"));
    if (!q)
        q = json_object();
    const char *provider = !strcmp(sym, "MSFT") ? "Microsoft · SEC" : "Alphabet · SEC",
               *name = !strcmp(sym, "MSFT") ? "Azure" : "Google Cloud";
    json_auto_t *data = payload();
    for (int k = 0; k < 2; k++) {
        const char *id = k ? "profit" : "sales";
        json_t *map = FIELD(q, id);
        if (!map) {
            map = json_object();
            SET(q, id, map);
        }
        reflex_cloud_point_t *xs = k ? parsed.profit : parsed.sales;
        size_t n = k ? parsed.profit_count : parsed.sales_count;
        for (size_t j = 0; j < n; j++)
            SET(map, xs[j].date, point(xs[j].date, xs[j].value, url));
        json_auto_t *points = order_points(map, 0);
        char label[100];
        snprintf(label, sizeof label, "%s %s", name, k ? "营业利润" : "营收");
        add_metric(data, id, label, "亿美元", provider, "财季末", "采用公司披露的产品或分部口径。", url,
                   points);
        if (!k) {
            json_auto_t *growth = json_array();
            size_t j;
            json_t *p;
            EACH(points, j, p) {
                const char *d = field(p, "date");
                if (strlen(d) != 10)
                    continue;
                char prior[32];
                snprintf(prior, sizeof prior, "%04d%.6s", atoi(d) - 1, d + 4);
                double old = json_number_value(FIELD(FIELD(map, prior), "value"));
                if (old > 0)
                    ADD(growth,
                        point(d, (json_number_value(FIELD(p, "value")) / old - 1) * 100, field(p, "url")));
            }
            snprintf(label, sizeof label, "%s 营收同比", name);
            add_metric(data, "growth", label, "%", provider, "财季末", "同上一财年可比季度比较。", url,
                       growth);
        }
    }
    reflex_cloud_series_free(&parsed);
    SET(data, "release", json_string(acc));
    json_object_set(data, "quarters", q);
    json_t *ev = json_pack("{s:s,s:s,s:s,s:s}", "provider", provider, "url", url, "date", published, "label",
                           "业绩披露");
    SET(ev, "title", json_sprintf("%s 云业务业绩公告", sym));
    ADD(FIELD(data, "events"), ev);
    return json_incref(data);
}
json_t *fetch_disclosure(Desk *a, const char *id, const char *sym, json_t *prev, Error *e) {
    if (!strcmp(id, "googleCloud"))
        sym = "GOOGL";
    else if (!strcmp(id, "azure"))
        sym = "MSFT";
    char cik[11], url[120];
    if (!lookup_cik(a, sym, cik, e))
        return NULL;
    if (!strcmp(id, "fundamentals"))
        return fundamentals(a, sym, cik, e);
    snprintf(url, sizeof url, "https://data.sec.gov/submissions/CIK%s.json", cik);
    json_auto_t *sub = get_json(a, url, e);
    if (!sub)
        return NULL;
    return !strcmp(id, "filings") ? filings(sub, sym, cik, prev, e) : cloud(a, sub, sym, cik, prev, e);
}

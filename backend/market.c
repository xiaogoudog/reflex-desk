#include "desk.h"
#include <curl/curl.h>
#include <math.h>
#include <regex.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TREASURY "https://home.treasury.gov/resource-center/data-chart-center/interest-rates/"
#define FRED10 "https://fred.stlouisfed.org/series/DGS10"
static void merge_curve(json_t *map, const reflex_curve_row_t *rows, size_t n, bool fred) {
    for (size_t i = 0; i < n; i++) {
        const reflex_curve_row_t *r = rows + i;
        char url[220];
        if (fred && FIELD(map, r->date))
            continue;
        snprintf(url, sizeof url,
                 TREASURY "TextView?type=daily_treasury_yield_curve&field_tdr_date_value_month=%.4s%.2s",
                 r->date, r->date + 5);
        SET(map, r->date,
            json_pack("{s:s,s:s,s:f,s:f,s:s,s:b}", "kind", "curve", "date", r->date, "two", r->two_yr, "ten",
                      r->ten_yr, "source", fred ? FRED10 : url, "automatic", 1));
    }
}
static void curve_alternates(Desk *a, const char *day, json_t *map, Error *e) {
    char month[11], url[250];
    reflex_curve_row_t rows[370];
    for (int lag = 1; lag >= 0; lag--) {
        if (!reflex_shift_month(day, lag, month))
            continue;
        snprintf(url, sizeof url,
                 TREASURY "pages/xml?data=daily_treasury_yield_curve&field_tdr_date_value_month=%.4s%.2s",
                 month, month + 5);
        char *s = get_text(a, url, e);
        if (s) {
            size_t n = reflex_parse_treasury_xml(s, day, rows, COUNT(rows));
            merge_curve(map, rows, n, false);
            free(s);
        }
    }
    snprintf(url, sizeof url, "https://fred.stlouisfed.org/graph/fredgraph.csv?id=DGS2,DGS10&cosd=%d-01-01",
             atoi(day) - 1);
    char *csv = get_text(a, url, e);
    if (!csv)
        return;
    reflex_point_t two[800], ten[800];
    size_t lo = 0, hi = 0;
    size_t nl = reflex_parse_fred_csv(csv, "DGS2", day, two, COUNT(two)),
           nh = reflex_parse_fred_csv(csv, "DGS10", day, ten, COUNT(ten));
    free(csv);
    while (lo < nl && hi < nh) {
        int d = strcmp(two[lo].date, ten[hi].date);
        if (d < 0) {
            lo++;
            continue;
        }
        if (d > 0) {
            hi++;
            continue;
        }
        reflex_curve_row_t r = {.two_yr = two[lo].value, .ten_yr = ten[hi].value};
        memcpy(r.date, two[lo].date, 11);
        merge_curve(map, &r, 1, true);
        lo++;
        hi++;
    }
}
static json_t *yield_curve(Desk *a, json_t *prev, Error *e) {
    char day[11], url[260];
    market_day(day);
    snprintf(url, sizeof url,
             TREASURY "daily-treasury-rates.csv/%.4s/"
                      "all?type=daily_treasury_yield_curve&field_tdr_date_value=%.4s&page&_format=csv",
             day, day);
    json_auto_t *map = json_object();
    char *csv = get_text(a, url, e);
    reflex_curve_row_t rows[370];
    size_t n = csv ? reflex_parse_treasury_csv(csv, day, rows, COUNT(rows)) : 0;
    free(csv);
    merge_curve(map, rows, n, false);
    const char *old = field(find_metric(prev, "ten"), "date");
    if (!n || strcmp(rows[n - 1].date, old) < 0)
        curve_alternates(a, day, map, e);
    json_auto_t *ordered = order_points(map, 45);
    size_t count = json_array_size(ordered);
    if (!count) {
        fail(e, "缺少同日的 2 年期和 10 年期美国国债收益率");
        return NULL;
    }
    if (strcmp(field(ITEM(ordered, count - 1), "date"), old) < 0) {
        fail(e, "本次国债来源早于已核验的 %s，保留上次读数", old);
        return NULL;
    }
    json_t *data = payload();
    const char *keys[] = {"ten", "two", "spread"},
               *names[] = {"10 年期美债收益率", "2 年期美债收益率", "10 年减 2 年利差"};
    const char *provider =
        !strcmp(field(ITEM(ordered, count - 1), "source"), FRED10) ? "FRED · 美国财政部" : "美国财政部";
    for (size_t k = 0; k < 3; k++) {
        json_auto_t *points = json_array();
        size_t i;
        json_t *r;
        EACH(ordered, i, r) {
            double ten = json_number_value(FIELD(r, "ten")), two = json_number_value(FIELD(r, "two"));
            ADD(points, point(field(r, "date"),
                              k == 0   ? ten
                              : k == 1 ? two
                                       : round((ten - two) * 100),
                              field(r, "source")));
            if (!k && i + 42 >= count)
                json_array_append(FIELD(data, "legacy"), r);
        }
        add_metric(data, keys[k], names[k], k == 2 ? "bp" : "%", provider, "交易日",
                   "美国国债固定期限收益率，同一交易日比较。", NULL, points);
    }
    return data;
}
typedef struct {
    reflex_rss_item_t item;
    time_t when;
} Entry;
static int newest(const void *a, const void *b) {
    time_t t = ((const Entry *)a)->when, u = ((const Entry *)b)->when;
    return (u > t) - (u < t);
}
static json_t *announcements(Desk *a, bool amazon, Error *e) {
    const char *host = amazon ? "ir.aboutamazon.com" : "www.federalreserve.gov";
    const char *url = amazon ? "https://ir.aboutamazon.com/rss/pressrelease.aspx?LanguageId=1"
                             : "https://www.federalreserve.gov/feeds/press_monetary.xml";
    char *xml = get_text(a, url, e);
    if (!xml)
        return NULL;
    reflex_rss_item_t *raw = calloc(256, sizeof *raw);
    Entry *sorted = calloc(256, sizeof *sorted);
    if (!raw || !sorted) {
        free(xml);
        free(raw);
        free(sorted);
        return NULL;
    }
    size_t n = reflex_parse_rss(xml, host, raw, 256), used = 0;
    free(xml);
    for (size_t i = 0; i < n; i++) {
        time_t when = curl_getdate(raw[i].pub_date, NULL);
        if (when < 0 || when > time(NULL) + 60)
            continue;
        if (amazon &&
            (!strcasestr(raw[i].title, "announces") || !strcasestr(raw[i].title, "quarter results")))
            continue;
        sorted[used++] = (Entry){raw[i], when};
    }
    free(raw);
    qsort(sorted, used, sizeof *sorted, newest);
    json_t *events = json_array();
    for (size_t i = 0; i < used; i++) {
        char iso[32];
        struct tm t;
        gmtime_r(&sorted[i].when, &t);
        strftime(iso, sizeof iso, "%Y-%m-%dT%H:%M:%S.000Z", &t);
        const char *title = sorted[i].item.title, *label = amazon ? "财报公告"
                                                           : strcasestr(title, "issues FOMC statement")
                                                               ? "利率决议"
                                                           : strcasestr(title, "minutes") ? "会议纪要"
                                                                                          : "政策公告";
        ADD(events, json_pack("{s:s,s:s,s:s,s:s,s:s}", "title", title, "url", sorted[i].item.url, "date", iso,
                              "label", label, "provider", amazon ? "Amazon IR" : "美联储"));
    }
    free(sorted);
    if (used)
        return events;
    json_decref(events);
    fail(e, "未取得可核验的公告");
    return NULL;
}
static json_t *policy_range(Desk *a, json_t *ev, Error *e) {
    char *html = get_text(a, field(ev, "url"), e);
    if (!html)
        return NULL;
    char *plain = malloc(strlen(html) * 2 + 1);
    if (!plain) {
        free(html);
        return NULL;
    }
    reflex_html_plain(html, plain, strlen(html) * 2 + 1);
    free(html);
    const char *start = strcasestr(plain, "target range for the federal funds rate");
    char text[260] = {0};
    if (start) {
        size_t j = 0;
        for (size_t i = 0; start[i] && j < sizeof(text) - 6; i++) {
            const char *repl = NULL;
            size_t skip = 0;
            if (!strncmp(start + i, "¼", 2)) {
                repl = "-1/4";
                skip = 2;
            } else if (!strncmp(start + i, "½", 2)) {
                repl = "-1/2";
                skip = 2;
            } else if (!strncmp(start + i, "¾", 2)) {
                repl = "-3/4";
                skip = 2;
            } else if (!strncmp(start + i, "–", 3) || !strncmp(start + i, "‑", 3) ||
                       !strncmp(start + i, "−", 3)) {
                repl = "-";
                skip = 3;
            }
            if (repl) {
                size_t len = strlen(repl);
                memcpy(text + j, repl, len);
                j += len;
                i += skip - 1;
            } else
                text[j++] = start[i];
        }
    }
    free(plain);
    regex_t re;
    regmatch_t m[6];
    const char *pat = "(at|to|of|between) +([0-9]+([.][0-9]+|[- ][0-9]+/[0-9]+)?) +(to|and) "
                      "+([0-9]+([.][0-9]+|[- ][0-9]+/[0-9]+)?) +percent";
    if (regcomp(&re, pat, REG_ICASE | REG_EXTENDED))
        return NULL;
    bool match = regexec(&re, text, COUNT(m), m, 0) == 0;
    regfree(&re);
    if (!match)
        return NULL;
    text[m[2].rm_eo] = 0;
    text[m[5].rm_eo] = 0;
    double lo, hi;
    if (!reflex_parse_frac(text + m[2].rm_so, &lo) || !reflex_parse_frac(text + m[5].rm_so, &hi) || lo > hi)
        return NULL;
    char day[11];
    snprintf(day, sizeof day, "%.10s", field(ev, "date"));
    return json_pack("{s:s,s:s,s:f,s:f,s:s,s:b}", "kind", "fed", "date", day, "low", lo, "high", hi, "source",
                     field(ev, "url"), "automatic", 1);
}
static json_t *news(Desk *a, json_t *prev, Error *e) {
    json_auto_t *events = announcements(a, false, e);
    if (!events)
        return NULL;
    json_t *data = payload();
    json_object_set(data, "events", events);
    size_t i;
    json_t *ev;
    EACH(events, i, ev) {
        if (strcmp(field(ev, "label"), "利率决议"))
            continue;
        json_auto_t *range = policy_range(a, ev, e);
        if (!range) {
            size_t k;
            json_t *r;
            EACH(FIELD(prev, "legacy"), k, r) if (!strcmp(field(r, "source"), field(ev, "url"))) {
                range = json_incref(r);
                break;
            }
        }
        if (range) {
            json_array_append(FIELD(data, "legacy"), range);
            double hi = json_number_value(FIELD(range, "high"));
            json_auto_t *p = point(field(range, "date"), hi, field(ev, "url"));
            SET(p, "display", json_sprintf("%.2f–%.2f", json_number_value(FIELD(range, "low")), hi));
            json_auto_t *arr = json_pack("[O]", p);
            add_metric(data, "decision", "最近决议目标区间", "%", "美联储 FOMC", "会议决议",
                       "FOMC 声明中的目标区间。", NULL, arr);
        } else
            SET(data, "note", json_string("请从当期声明原文核对目标区间。"));
        break;
    }
    return data;
}
static json_t *aws(Desk *a, json_t *prev, Error *e) {
    json_auto_t *events = announcements(a, true, e);
    if (!events)
        return NULL;
    const char *url = field(ITEM(events, 0), "url");
    char *html = get_text(a, url, e);
    if (!html)
        return NULL;
    reflex_aws_quarter_t q[40];
    size_t n = html ? reflex_parse_aws_html(html, q, COUNT(q)) : 0;
    free(html);
    if (!n) {
        fail(e, "AWS 最新公告的分部表待核验");
        return NULL;
    }
    json_auto_t *map = json_object();
    size_t j;
    json_t *r;
    EACH(FIELD(prev, "legacy"), j, r) json_object_set(map, field(r, "date"), r);
    for (size_t i = 0; i < n; i++)
        SET(map, q[i].date,
            json_pack("{s:s,s:s,s:f,s:f,s:s,s:b}", "kind", "aws", "date", q[i].date, "sales", q[i].sales,
                      "profit", q[i].profit, "source", url, "automatic", 1));
    json_auto_t *history = order_points(map, 24);
    json_t *data = payload();
    json_object_set(data, "legacy", history);
    json_object_set(data, "events", events);
    SET(data, "release", json_string(url));
    const char *ids[] = {"aws-sales", "aws-profit", "aws-margin"},
               *names[] = {"AWS 营收", "AWS 营业利润", "AWS 营业利润率"};
    for (size_t k = 0; k < 3; k++) {
        json_auto_t *points = json_array();
        EACH(history, j, r) {
            double sales = json_number_value(FIELD(r, "sales")),
                   profit = json_number_value(FIELD(r, "profit"));
            if (k == 2 && sales <= 0)
                continue;
            ADD(points, point(field(r, "date"),
                              k == 0   ? sales
                              : k == 1 ? profit
                                       : 100 * profit / sales,
                              field(r, "source")));
        }
        add_metric(data, ids[k], names[k], k == 2 ? "%" : "亿美元", "Amazon IR", "财季",
                   "亚马逊披露的 AWS 分部季度业绩。", url, points);
    }
    return data;
}
static json_t *occ_day(Desk *a, const char *sym, const char *date, char until[11], bool *ok, Error *e) {
    char url[320];
    snprintf(url, sizeof url,
             "https://marketdata.theocc.com/"
             "volume-query?reportDate=%.4s%.2s%.2s&format=csv&volumeQueryType=O&symbolType=U&symbol=%s&"
             "reportType=D&accountType=ALL&productKind=OSTK&porc=BOTH",
             date, date + 5, date + 8, sym);
    *ok = false;
    until[0] = 0;
    char *text = get_text(a, url, e);
    if (!text)
        return NULL;
    reflex_occ_result_t r;
    bool found = reflex_parse_occ_csv(text, sym, date, &r);
    char *hint = strcasestr(text, "cannot be greater than ");
    if (hint) {
        char us[20] = {0};
        sscanf(hint + strlen("cannot be greater than "), "%19[0-9/]", us);
        reflex_parse_us_date(us, until);
    }
    *ok = found || *until || strcasestr(text, "no data") || strcasestr(text, "no records") ||
          strcasestr(text, "no results") || (!strncmp(text, "quantity,underlying,", 20) && !r.error_msg[0]);
    free(text);
    if (!found) {
        if (!*ok)
            fail(e, "OCC 日报尚未通过核验");
        return NULL;
    }
    return json_pack("{s:s,s:s,s:I,s:I}", "date", date, "url", url, "calls", (json_int_t)r.call_vol, "puts",
                     (json_int_t)r.put_vol);
}
static json_t *options(Desk *a, const char *sym, json_t *prev, Error *e) {
    char date[11], until[11], next[11];
    market_day(date);
    bool ok = false;
    json_auto_t *reports = json_array();
    json_auto_t *last = NULL;
    for (int i = 0; i < 6; i++) {
        last = occ_day(a, sym, date, until, &ok, e);
        if (last)
            break;
        if (!ok)
            return NULL;
        if (*until && !strcmp(until, date))
            break;
        if (*until && strcmp(until, date) < 0)
            memcpy(date, until, 11);
        else {
            reflex_prior_workday(date, next);
            memcpy(date, next, 11);
        }
    }
    if (!last) {
        fail(e, "最近交易日没有此代码的 OCC 成交记录");
        return NULL;
    }
    json_array_append(reports, last);
    char through[11];
    const char *old = field(prev, "through");
    if (!*old)
        old = field(find_metric(prev, "calls"), "date");
    if (reflex_iso_day_valid(old))
        memcpy(through, old, 11);
    else {
        reflex_prior_workday(date, next);
        reflex_prior_workday(next, through);
    }
    json_t *data = payload();
    json_auto_t *missing = json_array();
    for (int i = 0; i < 3 && reflex_next_workday(through, next) && strcmp(next, date) < 0; i++) {
        json_auto_t *past = occ_day(a, sym, next, until, &ok, e);
        if (!ok) {
            ADD(missing, json_sprintf("OCC %s 历史日报", next));
            break;
        }
        if (*until && strcmp(until, next) < 0)
            break;
        if (past)
            json_array_append(reports, past);
        memcpy(through, next, 11);
    }
    if (reflex_next_workday(through, next) && strcmp(next, date) >= 0 && strcmp(through, date) < 0)
        memcpy(through, date, 11);
    const char *keys[] = {"calls", "puts", "pc"},
               *names[] = {"看涨期权成交量", "看跌期权成交量", "Put/Call 成交量比"};
    for (size_t i = 0; i < 3; i++) {
        json_auto_t *map = json_object();
        size_t j;
        json_t *p;
        EACH(FIELD(find_metric(prev, keys[i]), "history"), j, p) json_object_set(map, field(p, "date"), p);
        EACH(reports, j, p) {
            double call = number(p, "calls"), put = number(p, "puts");
            if (i == 2 && call == 0)
                continue;
            const char *d = field(p, "date");
            SET(map, d, point(d, i == 0 ? call : i == 1 ? put : put / call, field(p, "url")));
        }
        json_auto_t *points = order_points(map, 60);
        add_metric(data, keys[i], names[i], i == 2 ? "倍" : "张", "OCC", "交易日报",
                   "OCC 全部账户的清算合约数，按双边记录除以二。", NULL, points);
    }
    SET(data, "symbol", json_string(sym));
    SET(data, "through", json_string(through));
    json_object_set(data, "missing", missing);
    if (strcmp(through, date) < 0)
        SET(data, "note", json_sprintf("正在补齐历史交易日，已检查至 %s。", through));
    return data;
}
json_t *fetch_markets(Desk *a, const char *id, const char *sym, json_t *previous, Error *e) {
    if (!strcmp(id, "curve"))
        return yield_curve(a, previous, e);
    if (!strcmp(id, "aws"))
        return aws(a, previous, e);
    if (!strcmp(id, "policyNews"))
        return news(a, previous, e);
    return options(a, sym, previous, e);
}

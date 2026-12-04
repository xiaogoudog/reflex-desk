#include "desk.h"
#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *const global_feeds[] = {
    "macro",  "inflation", "growth",      "activity", "claims",  "curve",    "policyNews",
    "rates",  "overnight", "liquidity",   "balance",  "yields",  "credit",   "industry",
    "cycles", "aws",       "googleCloud", "azure",    "markets", "fxEnergy", NULL};
const char *const company_feeds[] = {"fundamentals", "filings", "optionsVolume", NULL};
const char *const default_symbols[] = {"AMZN", "GOOGL", "MSFT", "NVDA", "AMD", "AAPL", "META", NULL};
static bool contains(const char *const *list, const char *s) {
    for (; *list; list++)
        if (!strcmp(*list, s))
            return true;
    return false;
}
bool company_feed(const char *s) { return contains(company_feeds, s); }
bool known_feed(const char *s) { return company_feed(s) || contains(global_feeds, s); }
int ttl_seconds(const char *s) {
    static const char *const fast[] = {"policyNews", "aws", "filings", "googleCloud", "azure", NULL};
    return contains(fast, s) ? 60 : 300;
}
bool ticker_valid(const char *s) {
    if (!s || strlen(s) > 10 || *s < 'A' || *s > 'Z')
        return false;
    return s[strspn(s, "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-")] == '\0';
}
Millis now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    return (Millis)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}
void market_day(char out[11]) {
    time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    strftime(out, 11, "%Y-%m-%d", &tm); /* TZ set once at startup to America/New_York */
}
const char *strval(const json_t *v) {
    const char *s = json_string_value(v);
    return s ? s : "";
}
const char *field(const json_t *o, const char *k) { return strval(FIELD(o, k)); }
Millis number(const json_t *o, const char *k) { return json_integer_value(FIELD(o, k)); }
void fail(Error *e, const char *fmt, ...) {
    if (!e)
        return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(e->text, sizeof e->text, fmt, ap);
    va_end(ap);
}
char *get_text(Desk *a, const char *url, Error *e) { return a->fetch(url, a->user_agent, e); }
json_t *get_json(Desk *a, const char *url, Error *e) {
    char *s = get_text(a, url, e);
    if (!s)
        return NULL;
    json_t *j = json_loads(s, 0, NULL);
    free(s);
    if (!j)
        fail(e, "官方来源返回了无法解析的 JSON");
    return j;
}
json_t *payload(void) { return json_pack("{s:[],s:[],s:[]}", "metrics", "events", "legacy"); }
json_t *point(const char *date, double value, const char *url) {
    if (!isfinite(value) || !date || !*date)
        return NULL;
    json_t *p = json_pack("{s:s,s:f}", "date", date, "value", reflex_round(value, 4));
    if (url && *url)
        SET(p, "url", json_string(url));
    return p;
}
static int keycmp(const void *a, const void *b) {
    return strcmp(*(const char *const *)a, *(const char *const *)b);
}
json_t *order_points(json_t *map, size_t limit) {
    size_t n = json_object_size(map), i = 0;
    json_t *a = json_array();
    if (!n)
        return a;
    const char **keys = calloc(n, sizeof *keys);
    if (!keys) {
        json_decref(a);
        return NULL;
    }
    const char *k;
    json_t *v;
    json_object_foreach(map, k, v) keys[i++] = k;
    qsort(keys, n, sizeof *keys, keycmp);
    for (i = limit && n > limit ? n - limit : 0; i < n; i++)
        json_array_append(a, FIELD(map, keys[i]));
    free(keys);
    return a;
}
json_t *find_metric(json_t *data, const char *id) {
    size_t i;
    json_t *m;
    EACH(FIELD(data, "metrics"), i, m) if (!strcmp(field(m, "id"), id)) return m;
    return NULL;
}
void add_metric(json_t *data, const char *id, const char *name, const char *unit, const char *provider,
                const char *frequency, const char *desc, const char *url, json_t *points) {
    size_t n = json_array_size(points);
    if (!n)
        return;
    json_t *m = json_copy(ITEM(points, n - 1)), *history = json_array();
    SET(m, "id", json_string(id));
    SET(m, "name", json_string(name));
    SET(m, "unit", json_string(unit));
    SET(m, "provider", json_string(provider));
    SET(m, "frequency", json_string(frequency));
    SET(m, "desc", json_string(desc));
    if (!*field(m, "url") && url)
        SET(m, "url", json_string(url));
    for (size_t i = n > 60 ? n - 60 : 0; i < n; i++)
        json_array_append(history, ITEM(points, i));
    SET(m, "history", history);
    ADD(FIELD(data, "metrics"), m);
}
json_t *read_source(Desk *a, const char *id, const char *sym, json_t *prev, Error *e) {
    if (!strcmp(id, "policyNews") || !strcmp(id, "aws") || !strcmp(id, "curve") ||
        !strcmp(id, "optionsVolume"))
        return fetch_markets(a, id, sym, prev, e);
    if (company_feed(id) || !strcmp(id, "azure") || !strcmp(id, "googleCloud"))
        return fetch_disclosure(a, id, sym, prev, e);
    return fetch_series(a, id, prev, e);
}

#ifndef REFLEX_DESK_SERVER_H
#define REFLEX_DESK_SERVER_H
#include "reflex_core.h"
#include <jansson.h>
#include <sqlite3.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <time.h>

typedef struct {
    char text[256];
} Error;
typedef struct {
    const char *database;
    const char *user_agent;
    json_t *seeds; /* immutable after startup */
    char *(*fetch)(const char *, const char *, Error *);
} Desk;

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))
#define FIELD(o, k) json_object_get((o), (k))
#define ITEM(a, i) json_array_get((a), (i))
#define SET(o, k, v) json_object_set_new((o), (k), (v))
#define ADD(a, v) json_array_append_new((a), (v))
#define EACH(a, i, v) json_array_foreach((a), i, v)
typedef json_int_t Millis;
Millis now_ms(void);
void market_day(char out[11]);
const char *strval(const json_t *v);
const char *field(const json_t *o, const char *k);
Millis number(const json_t *o, const char *k);
bool ticker_valid(const char *s);
bool known_feed(const char *id);
bool company_feed(const char *id);
int ttl_seconds(const char *id);
extern const char *const global_feeds[];
extern const char *const company_feeds[];
extern const char *const default_symbols[];
void fail(Error *e, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
char *upstream(const char *url, const char *agent, Error *e);
char *get_text(Desk *app, const char *url, Error *e);
json_t *get_json(Desk *app, const char *url, Error *e);
json_t *payload(void);
json_t *point(const char *date, double value, const char *url);
json_t *order_points(json_t *by_date, size_t limit);
json_t *find_metric(json_t *data, const char *id);
void add_metric(json_t *data, const char *id, const char *name, const char *unit, const char *provider,
                const char *frequency, const char *desc, const char *url, json_t *points);
json_t *fetch_series(Desk *, const char *id, json_t *previous, Error *);
json_t *fetch_disclosure(Desk *, const char *id, const char *symbol, json_t *previous, Error *);
json_t *fetch_markets(Desk *, const char *id, const char *symbol, json_t *previous, Error *);
bool lookup_cik(Desk *, const char *symbol, char cik[11], Error *);
json_t *read_source(Desk *, const char *id, const char *symbol, json_t *previous, Error *);
sqlite3 *open_database(const char *path);
bool migrate(sqlite3 *db);
bool sql_do(sqlite3 *db, const char *sql, json_t *args);
json_t *sql_rows(sqlite3 *db, const char *sql, json_t *args);
json_t *sql_one(sqlite3 *db, const char *sql, json_t *args);
json_t *research(Desk *, sqlite3 *, const char *id, const char *symbol, Error *);
json_t *archive_page(sqlite3 *, Millis before, const char *feed, const char *series, const char *type);
json_t *watchlist(sqlite3 *);
json_t *set_watch(Desk *, sqlite3 *, const char *symbol, bool active, Error *);
json_t *collector_status(sqlite3 *, Millis id);
json_t *run_batch(Desk *, sqlite3 *, Millis requested, const char *origin, Error *);
void *schedule_loop(void *app);
void schedule_stop(void);
#endif

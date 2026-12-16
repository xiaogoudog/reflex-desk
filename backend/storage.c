#include "desk.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

sqlite3 *open_database(const char *path) {
    sqlite3 *db = NULL;
    if (sqlite3_open_v2(path, &db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, NULL) != SQLITE_OK) {
        fprintf(stderr, "open sqlite: %s\n", db ? sqlite3_errmsg(db) : "allocation failed");
        sqlite3_close(db);
        return NULL;
    }
    sqlite3_busy_timeout(db, 6000);
    return db;
}
/* args is an owned JSON array. Values are bound as typed SQLite parameters. */
json_t *sql_rows(sqlite3 *db, const char *sql, json_t *args) {
    sqlite3_stmt *s = NULL;
    json_t *rows = NULL;
    int rc = sqlite3_prepare_v2(db, sql, -1, &s, NULL);
    if (rc != SQLITE_OK || sqlite3_bind_parameter_count(s) != (int)json_array_size(args))
        goto done;
    size_t i;
    json_t *v;
    EACH(args, i, v) {
        int ix = (int)i + 1;
        if (json_is_null(v))
            rc = sqlite3_bind_null(s, ix);
        else if (json_is_integer(v))
            rc = sqlite3_bind_int64(s, ix, json_integer_value(v));
        else if (json_is_string(v))
            rc = sqlite3_bind_text(s, ix, strval(v), -1, SQLITE_TRANSIENT);
        else
            rc = SQLITE_MISMATCH;
        if (rc != SQLITE_OK)
            goto done;
    }
    rows = json_array();
    while ((rc = sqlite3_step(s)) == SQLITE_ROW) {
        json_t *row = json_object();
        for (int i = 0; i < sqlite3_column_count(s); i++) {
            json_t *v;
            switch (sqlite3_column_type(s, i)) {
            case SQLITE_INTEGER:
                v = json_integer(sqlite3_column_int64(s, i));
                break;
            case SQLITE_FLOAT:
                v = json_real(sqlite3_column_double(s, i));
                break;
            case SQLITE_TEXT:
                v = json_string((const char *)sqlite3_column_text(s, i));
                break;
            default:
                v = json_null();
                break;
            }
            SET(row, sqlite3_column_name(s, i), v);
        }
        ADD(rows, row);
    }
    if (rc != SQLITE_DONE) {
        json_decref(rows);
        rows = NULL;
    }
done:
    if (!rows)
        fprintf(stderr, "sqlite: %s\n", sqlite3_errmsg(db));
    sqlite3_finalize(s);
    json_decref(args);
    return rows;
}
bool sql_do(sqlite3 *db, const char *sql, json_t *args) {
    json_auto_t *r = sql_rows(db, sql, args);
    return r != NULL;
}
json_t *sql_one(sqlite3 *db, const char *sql, json_t *args) {
    json_auto_t *rows = sql_rows(db, sql, args);
    if (!rows)
        return NULL;
    json_t *first = ITEM(rows, 0);
    return json_incref(first ? first : json_null());
}
static bool apply_file(sqlite3 *db, const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) {
        perror(path);
        return false;
    }
    char sql[32768];
    size_t n = fread(sql, 1, sizeof sql - 1, f);
    bool ok = feof(f) && !ferror(f);
    fclose(f);
    sql[n] = 0;
    char *msg = NULL;
    if (ok)
        ok = sqlite3_exec(db, sql, NULL, NULL, &msg) == SQLITE_OK;
    if (msg) {
        fprintf(stderr, "migration: %s\n", msg);
        sqlite3_free(msg);
    }
    return ok;
}
bool migrate(sqlite3 *db) {
    if (!sql_do(db, "PRAGMA journal_mode=WAL", NULL) || !sql_do(db, "BEGIN IMMEDIATE", NULL))
        return false;
    const char *checks[] = {"SELECT 1 FROM sqlite_master WHERE type='table' AND name='research_feeds'",
                            "SELECT 1 FROM pragma_table_info('research_feeds') WHERE name='archive_hash'",
                            "SELECT 1 FROM sqlite_master WHERE type='table' AND name='research_clock'"};
    const char *files[] = {"drizzle/0000_typical_wrecker.sql", "drizzle/0001_married_vance_astro.sql",
                           "drizzle/0002_last_shen.sql"};
    for (size_t i = 0; i < COUNT(files); i++) {
        json_auto_t *exists = sql_one(db, checks[i], NULL);
        if (!exists || (json_is_null(exists) && !apply_file(db, files[i]))) {
            sql_do(db, "ROLLBACK", NULL);
            return false;
        }
    }
    return sql_do(db, "COMMIT", NULL);
}
json_t *archive_page(sqlite3 *db, Millis before, const char *feed, const char *series, const char *type) {
    const char *query =
        "SELECT id,feed,item,period,label,unit,reading,previous,source,provider,seen FROM research_changes "
        "WHERE (?1=0 OR id<?1) AND (?2='' OR feed=?2) AND (?3='' OR substr(item,1,length(?3)+1)=?3||'@') "
        "AND (?4!='revision' OR previous IS NOT NULL) AND (?4!='event' OR substr(item,1,6)='event@') ORDER "
        "BY id DESC LIMIT 41";
    json_auto_t *rows = sql_rows(db, query, json_pack("[I,s,s,s]", before, feed, series, type));
    if (!rows)
        return NULL;
    json_t *next = json_null();
    if (json_array_size(rows) > 40) {
        json_array_remove(rows, 40);
        next = FIELD(ITEM(rows, 39), "id");
    }
    return json_pack("{s:O,s:O}", "rows", rows, "next", next);
}
typedef struct {
    sqlite3_stmt *change, *update;
    int changed;
} Writer;
static bool write_item(Writer *w, const char *feed, const char *item, const char *period, const char *label,
                       const char *unit, const char *reading, const char *source, const char *provider,
                       Millis seen) {
    if (!*period || (strncmp(source, "https://", 8) && strncmp(source, "http://", 7)))
        return true;
    const char *values[] = {feed, item, period, label, unit, reading, source, provider};
    sqlite3_reset(w->change);
    for (size_t i = 0; i < COUNT(values); i++)
        if (sqlite3_bind_text(w->change, (int)i + 1, values[i], -1, SQLITE_TRANSIENT) != SQLITE_OK)
            return false;
    if (sqlite3_bind_int64(w->change, 9, seen) != SQLITE_OK || sqlite3_step(w->change) != SQLITE_DONE)
        return false;
    if (!sqlite3_changes(sqlite3_db_handle(w->change)))
        return true;
    w->changed++;
    sqlite3_reset(w->update);
    return sqlite3_bind_text(w->update, 1, feed, -1, SQLITE_TRANSIENT) == SQLITE_OK &&
           sqlite3_bind_text(w->update, 2, item, -1, SQLITE_TRANSIENT) == SQLITE_OK &&
           sqlite3_bind_text(w->update, 3, reading, -1, SQLITE_TRANSIENT) == SQLITE_OK &&
           sqlite3_step(w->update) == SQLITE_DONE;
}
static void numeric_text(double v, char out[96]) {
    snprintf(out, 96, "%.4f", v);
    char *end = out + strlen(out);
    while (end > out && end[-1] == '0')
        *--end = 0;
    if (end > out && end[-1] == '.')
        *--end = 0;
    if (!strcmp(out, "-0"))
        strcpy(out, "0");
}
static int event_order(const void *a, const void *b) {
    json_t *left = *(json_t *const *)a, *right = *(json_t *const *)b;
    int order = strcmp(field(left, "date"), field(right, "date"));
    return order ? order : strcmp(field(left, "url"), field(right, "url"));
}
static bool archive_data(sqlite3 *db, const char *feed, json_t *data, Millis seen, int *changed) {
    const char *insert =
        "INSERT INTO research_changes(feed,item,period,label,unit,reading,previous,source,provider,seen) "
        "SELECT ?1,?2,?3,?4,?5,?6,(SELECT reading FROM research_readings WHERE feed=?1 AND item=?2),?7,?8,?9 "
        "WHERE NOT EXISTS(SELECT 1 FROM research_readings WHERE feed=?1 AND item=?2 AND reading=?6)";
    const char *update = "INSERT INTO research_readings(feed,item,reading) VALUES(?,?,?) ON "
                         "CONFLICT(feed,item) DO UPDATE SET reading=excluded.reading";
    Writer w = {0};
    json_t **ordered = NULL;
    bool ok = false;
    if (sqlite3_prepare_v2(db, insert, -1, &w.change, NULL) != SQLITE_OK ||
        sqlite3_prepare_v2(db, update, -1, &w.update, NULL) != SQLITE_OK)
        goto done;
    size_t i, j;
    json_t *m, *p;
    EACH(FIELD(data, "metrics"), i, m) {
        json_t *history = FIELD(m, "history");
        size_t n = json_array_size(history);
        for (j = 0; j <= n; j++) {
            p = j == n ? m : ITEM(history, j);
            const char *date = field(p, "date");
            if (!*date || !json_is_number(FIELD(p, "value")))
                continue;
            /* The last history item and current metric describe the same date. */
            if (j < n && !strcmp(date, field(m, "date")))
                continue;
            const char *display = field(p, "display"), *url = field(p, "url");
            char value[96];
            if (*field(m, "display") && !*display)
                continue;
            if (!*url)
                url = field(m, "url");
            if (!*display) {
                numeric_text(json_number_value(FIELD(p, "value")), value);
                display = value;
            }
            json_auto_t *id = json_sprintf("%s@%s", field(m, "id"), date);
            if (!write_item(&w, feed, strval(id), date, field(m, "name"), field(m, "unit"), display, url,
                            field(m, "provider"), seen))
                goto done;
        }
    }
    /* Archive pages read descending IDs. Insert oldest first without changing the feed payload. */
    json_t *events = FIELD(data, "events");
    size_t count = json_array_size(events);
    if (count) {
        ordered = calloc(count, sizeof *ordered);
        if (!ordered)
            goto done;
        EACH(events, i, m) ordered[i] = m;
        qsort(ordered, count, sizeof *ordered, event_order);
    }
    for (i = 0; i < count; i++) {
        m = ordered[i];
        const char *url = field(m, "url");
        json_auto_t *id = json_sprintf("event@%s", url);
        if (!write_item(&w, feed, strval(id), field(m, "date"), field(m, "label"), "", field(m, "title"), url,
                        field(m, "provider"), seen))
            goto done;
    }
    *changed = w.changed;
    ok = true;
done:
    free(ordered);
    sqlite3_finalize(w.change);
    sqlite3_finalize(w.update);
    return ok;
}
static json_t *read_feed(sqlite3 *db, const char *key) {
    return sql_one(
        db, "SELECT payload,checked,success,issue,lease,archive_hash FROM research_feeds WHERE feed_key=?",
        json_pack("[s]", key));
}
static json_t *response(json_t *data, const char *mode, Millis checked, Millis success, const char *issue,
                        int ttl, bool archived, int changed) {
    Millis next = checked + (issue && *issue ? 30000 : ttl * 1000) - now_ms();
    json_t *r =
        json_pack("{s:O,s:s,s:i,s:i,s:b,s:i}", "data", data ? data : json_null(), "mode", mode, "nextCheck",
                  !strcmp(mode, "refreshing") ? 3
                  : next > 1000               ? (int)((next + 999) / 1000)
                                              : 1,
                  "interval", ttl, "archived", archived, "changed", changed);
    SET(r, "checkedAt", checked ? json_integer(checked) : json_null());
    SET(r, "successAt", success ? json_integer(success) : json_null());
    SET(r, "issue", issue && *issue ? json_string(issue) : json_null());
    return r;
}
json_t *research(Desk *app, sqlite3 *db, const char *id, const char *symbol, Error *e) {
    char key[80];
    snprintf(key, sizeof key, company_feed(id) ? "%s/%s" : "%s", id, symbol);
    json_t *seed = FIELD(app->seeds, key);
    if (!sql_do(db, "BEGIN IMMEDIATE", NULL))
        return NULL;
    json_auto_t *row = read_feed(db, key);
    if (!row) {
        sql_do(db, "ROLLBACK", NULL);
        return NULL;
    }
    json_auto_t *stored = json_loads(field(row, "payload"), 0, NULL);
    json_t *previous = stored ? stored : FIELD(seed, "data");
    Millis now = now_ms(), checked = number(row, "checked"), success = number(row, "success");
    if (!success)
        success = number(seed, "time");
    int ttl = ttl_seconds(id);
    const char *last_error = field(row, "issue"), *oldhash = field(row, "archive_hash");
    /* A restored database may predate the verified curve shipped with this build. */
    json_t *snapshot = FIELD(seed, "data");
    if (stored && !strcmp(id, "curve") &&
        strcmp(field(find_metric(stored, "ten"), "date"), field(find_metric(snapshot, "ten"), "date")) < 0) {
        previous = snapshot;
        success = number(seed, "time");
        oldhash = last_error = "";
    }
    bool archived = *oldhash != 0;
    const char *fallback = !previous                                 ? "unavailable"
                           : seed && success == number(seed, "time") ? "snapshot"
                                                                     : "stale";
    bool busy = number(row, "lease") > now;
    if (busy ||
        (checked && (archived || *last_error) && now - checked < (*last_error ? 30000 : ttl * 1000))) {
        if (!sql_do(db, "COMMIT", NULL))
            return NULL;
        const char *mode = busy ? "refreshing" : *last_error ? fallback : "cached";
        return response(previous, mode, checked, success, last_error, ttl, archived, 0);
    }
    unsigned char bytes[16];
    sqlite3_randomness(sizeof bytes, bytes);
    char token[65];
    reflex_sha256_hex(bytes, sizeof bytes, token);
    bool claimed = sql_do(db,
                          "INSERT INTO research_feeds(feed_key,lease,token) VALUES(?,?,?) ON "
                          "CONFLICT(feed_key) DO UPDATE SET lease=excluded.lease,token=excluded.token",
                          json_pack("[s,I,s]", key, now + 300000, token));
    if (!claimed || !sql_do(db, "COMMIT", NULL)) {
        sql_do(db, "ROLLBACK", NULL);
        return NULL;
    }
    Error source_error = {0};
    json_auto_t *fresh = read_source(app, id, symbol, previous, &source_error);
    checked = now_ms();
    Millis previous_success = success;
    if (fresh)
        success = checked;
    json_t *data = fresh ? fresh : previous;
    const char *issue = fresh ? NULL : (source_error.text[0] ? source_error.text : "数据源暂时不可用");
    char *serialized = data ? json_dumps(data, JSON_COMPACT | JSON_SORT_KEYS) : NULL;
    if (data && !serialized) {
        fail(e, "数据序列化失败");
        return NULL;
    }
    char digest[65] = "";
    if (serialized)
        reflex_sha256_hex((unsigned char *)serialized, strlen(serialized), digest);
    int changes = 0;
    bool ok = sql_do(db, "BEGIN IMMEDIATE", NULL);
    if (ok) {
        json_auto_t *owner =
            sql_one(db, "SELECT token FROM research_feeds WHERE feed_key=?", json_pack("[s]", key));
        if (!owner)
            ok = false;
        else if (strcmp(field(owner, "token"), token)) {
            sql_do(db, "ROLLBACK", NULL);
            free(serialized);
            return response(previous, "refreshing", now, previous_success, NULL, ttl, archived, 0);
        }
        if (ok && data && strcmp(digest, oldhash))
            ok = archive_data(db, key, data, success, &changes);
        if (ok)
            ok = sql_do(db,
                        "UPDATE research_feeds SET "
                        "payload=?,checked=?,success=?,issue=?,lease=0,token=NULL,archive_hash=? WHERE "
                        "feed_key=? AND token=?",
                        json_pack("[s?,I,I,s?,s?,s,s]", serialized, checked, success, issue,
                                  serialized ? digest : NULL, key, token));
        if (ok)
            ok = sql_do(db, "COMMIT", NULL);
        if (!ok)
            sql_do(db, "ROLLBACK", NULL);
    }
    free(serialized);
    if (!ok) {
        fail(e, "归档事务尚未完成");
        return NULL;
    }
    return response(data, fresh ? "live" : fallback, checked, success, issue, ttl, data != NULL, changes);
}

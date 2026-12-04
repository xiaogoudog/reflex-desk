#include "desk.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { SLOT_MS = 600000 };
static pthread_mutex_t timer_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t timer_wake = PTHREAD_COND_INITIALIZER;
static bool stopping;

json_t *watchlist(sqlite3 *db) {
    json_auto_t *changes = sql_rows(db, "SELECT symbol,active FROM research_watchlist ORDER BY symbol", NULL),
                *ordered = json_object();
    if (!changes)
        return NULL;
    for (const char *const *s = default_symbols; *s; s++)
        SET(ordered, *s, json_true());
    size_t i;
    json_t *r;
    EACH(changes, i, r) {
        const char *s = field(r, "symbol");
        if (number(r, "active"))
            SET(ordered, s, json_true());
        else
            json_object_del(ordered, s);
    }
    json_t *a = json_array();
    const char *s;
    json_object_foreach(ordered, s, r) ADD(a, json_string(s));
    return a;
}
json_t *set_watch(Desk *app, sqlite3 *db, const char *s, bool active, Error *e) {
    char cik[11];
    if (!ticker_valid(s)) {
        fail(e, "股票代码格式有误");
        return NULL;
    }
    if (active && !lookup_cik(app, s, cik, e))
        return NULL;
    if (!sql_do(db,
                "INSERT INTO research_watchlist(symbol,active,updated) VALUES(?,?,?) ON CONFLICT(symbol) DO "
                "UPDATE SET active=excluded.active,updated=excluded.updated",
                json_pack("[s,i,I]", s, active ? 1 : 0, now_ms())))
        return NULL;
    json_auto_t *symbols = watchlist(db);
    return symbols ? json_pack("{s:O}", "symbols", symbols) : NULL;
}
static json_t *run_info(sqlite3 *db, Millis id) {
    return sql_one(
        db,
        "SELECT r.id,r.started,r.finished,r.origin,COUNT(j.feed) AS total,"
        "COALESCE(SUM(j.status IN('ok','warning','error')),0) AS completed,COALESCE(SUM(j.status='ok'),0) AS "
        "ok,"
        "COALESCE(SUM(j.status IN('warning','error')),0) AS warnings,COALESCE(SUM(j.changed),0) AS changed "
        "FROM research_runs r LEFT JOIN research_jobs j ON j.run=r.id WHERE r.id=? GROUP BY r.id",
        json_pack("[I]", id));
}
json_t *collector_status(sqlite3 *db, Millis id) {
    if (!sql_do(db, "BEGIN", NULL))
        return NULL;
    json_auto_t *latest = sql_one(db, "SELECT id FROM research_runs ORDER BY id DESC LIMIT 1", NULL);
    if (!id)
        id = number(latest, "id");
    json_auto_t *run = run_info(db, id), *symbols = watchlist(db);
    json_auto_t *stats = sql_one(db,
                                 "SELECT (SELECT COUNT(*) FROM research_changes) AS entries,"
                                 "(SELECT COUNT(*) FROM research_readings) AS points,(SELECT COUNT(*) FROM "
                                 "research_changes WHERE previous IS NOT NULL) AS revisions",
                                 NULL);
    json_auto_t *issues = sql_rows(db,
                                   "SELECT feed,status,issue FROM research_jobs WHERE run=? AND status "
                                   "IN('warning','error') ORDER BY feed",
                                   json_pack("[I]", id));
    json_auto_t *clocks = sql_rows(
        db,
        "SELECT slot,started,finished,run_id AS runId,issue FROM research_clock ORDER BY slot DESC LIMIT 3",
        NULL);
    if (!latest || !run || !symbols || !stats || !issues || !clocks || !sql_do(db, "COMMIT", NULL)) {
        sql_do(db, "ROLLBACK", NULL);
        return NULL;
    }
    json_auto_t *op =
        json_pack("{s:s,s:s,s:s,s:s,s:{},s:s}", "revision", "2026-12-04.1", "guide",
                  "/collector-operations.txt", "method", "POST", "path", "/api/collector", "start", "resume",
                  "POST {runId} until run.finished, then GET /api/collector?runId=...");
    return json_pack("{s:i,s:O,s:O,s:O,s:O,s:O,s:O}", "intervalSeconds", SLOT_MS / 1000, "clocks", clocks,
                     "symbols", symbols, "run", run, "stats", stats, "issues", issues, "operation", op);
}
/* Called inside a short write transaction, so a restarted collector resumes the open round. */
static Millis open_run(sqlite3 *db, Millis requested, const char *origin, Error *e) {
    if (requested) {
        json_auto_t *hit =
            sql_one(db, "SELECT id FROM research_runs WHERE id=?", json_pack("[I]", requested));
        if (!number(hit, "id"))
            fail(e, "采集轮次不存在");
        return number(hit, "id");
    }
    json_auto_t *open =
        sql_one(db, "SELECT id FROM research_runs WHERE finished IS NULL ORDER BY id LIMIT 1", NULL);
    if (!open)
        return 0;
    if (!json_is_null(open))
        return number(open, "id");
    Millis now = now_ms(), slot = now - now % SLOT_MS;
    if (!sql_do(db, "INSERT OR IGNORE INTO research_runs(id,started,origin) VALUES(?,?,?)",
                json_pack("[I,I,s]", slot, now, origin)))
        return 0;
    if (!sqlite3_changes(db))
        return slot;
    json_auto_t *symbols = watchlist(db);
    if (!symbols)
        return 0;
    json_auto_t *jobs = json_array();
    for (const char *const *f = global_feeds; *f; f++)
        ADD(jobs, json_string(*f));
    size_t i;
    json_t *s;
    EACH(symbols, i, s)
    for (const char *const *f = company_feeds; *f; f++) ADD(jobs, json_sprintf("%s/%s", *f, strval(s)));
    char *encoded = json_dumps(jobs, JSON_COMPACT);
    bool ok = encoded && sql_do(db, "INSERT INTO research_jobs(run,feed) SELECT ?,value FROM json_each(?)",
                                json_pack("[I,s]", slot, encoded));
    free(encoded);
    return ok ? slot : 0;
}
static bool finish_job(Desk *app, sqlite3 *db, Millis run, json_t *task, Error *err) {
    char feed[80], *sym;
    snprintf(feed, sizeof feed, "%s", field(task, "feed"));
    sym = strchr(feed, '/');
    if (sym)
        *sym++ = 0;
    else
        sym = "AMZN";
    Error e = {0};
    json_auto_t *r = research(app, db, feed, sym, &e);
    const char *status = "ok", *issue = NULL;
    int tries = (int)number(task, "tries");
    if (!r) {
        status = tries < 2 ? "pending" : "error";
        issue = e.text[0] ? e.text : "本次数据库写入未完成";
    } else if (!strcmp(field(r, "mode"), "refreshing")) {
        status = tries < 4 ? "pending" : "warning";
        issue = "同一来源正在更新";
    } else if (!json_is_true(FIELD(r, "archived"))) {
        status = "error";
        issue = *field(r, "issue") ? field(r, "issue") : "本轮未取得可归档读数";
    } else if (*field(r, "issue") || json_array_size(FIELD(FIELD(r, "data"), "missing"))) {
        status = "warning";
        issue = *field(r, "issue") ? field(r, "issue") : field(FIELD(r, "data"), "note");
    }
    bool retry = !strcmp(status, "pending");
    bool ok = sql_do(db,
                     "UPDATE research_jobs SET status=?,lease=?,owner=NULL,changed=changed+?,issue=? WHERE "
                     "run=? AND feed=? AND owner=?",
                     json_pack("[s,I,I,s?,I,s,s]", status, retry ? now_ms() + 5000 : (Millis)0,
                               number(r, "changed"), issue, run, field(task, "feed"), field(task, "owner")));
    if (!ok)
        fail(err, "未能记录来源任务状态");
    return ok;
}
json_t *run_batch(Desk *app, sqlite3 *db, Millis requested, const char *origin, Error *e) {
    if (!sql_do(db, "BEGIN IMMEDIATE", NULL))
        return NULL;
    Millis run = open_run(db, requested, origin, e), now = now_ms();
    json_auto_t *jobs =
        run ? sql_rows(db,
                       "UPDATE research_jobs SET "
                       "status='working',tries=tries+1,lease=?,owner=lower(hex(randomblob(16))) "
                       "WHERE run=? AND feed IN (SELECT feed FROM research_jobs WHERE run=? AND status "
                       "IN('pending','working') AND lease<=? ORDER BY tries,feed LIMIT 2) "
                       "RETURNING feed,tries,owner",
                       json_pack("[I,I,I,I]", now + 600000, run, run, now))
            : NULL;
    if (!jobs || !sql_do(db, "COMMIT", NULL)) {
        sql_do(db, "ROLLBACK", NULL);
        return NULL;
    }
    size_t i;
    json_t *job;
    EACH(jobs, i, job) if (!finish_job(app, db, run, job, e)) return NULL;
    if (!sql_do(db,
                "UPDATE research_runs SET finished=? WHERE id=? AND finished IS NULL AND NOT EXISTS "
                "(SELECT 1 FROM research_jobs WHERE run=? AND status IN('pending','working'))",
                json_pack("[I,I,I]", now_ms(), run, run)))
        return NULL;
    json_auto_t *info = run_info(db, run);
    if (!json_is_object(info))
        return NULL;
    return json_pack("{s:O,s:I,s:i}", "run", info, "remaining",
                     number(info, "total") - number(info, "completed"), "retryAfterSeconds",
                     json_array_size(jobs) ? 0 : 3);
}
static bool wait_until(Millis until) {
    pthread_mutex_lock(&timer_lock);
    while (!stopping && now_ms() < until) {
        struct timespec ts = {.tv_sec = until / 1000, .tv_nsec = (until % 1000) * 1000000};
        pthread_cond_timedwait(&timer_wake, &timer_lock, &ts);
    }
    bool run = !stopping;
    pthread_mutex_unlock(&timer_lock);
    return run;
}
void schedule_stop(void) {
    pthread_mutex_lock(&timer_lock);
    stopping = true;
    pthread_cond_broadcast(&timer_wake);
    pthread_mutex_unlock(&timer_lock);
}
void *schedule_loop(void *arg) {
    Desk *app = arg;
    sqlite3 *db = open_database(app->database);
    if (!db)
        return NULL;
    while (wait_until(now_ms())) {
        Millis t = now_ms(), slot = t - t % SLOT_MS, run = 0;
        json_auto_t *prior =
            sql_one(db, "SELECT finished FROM research_clock WHERE slot=?", json_pack("[I]", slot));
        if (prior && !number(prior, "finished") &&
            sql_do(db, "INSERT OR IGNORE INTO research_clock(slot,started) VALUES(?,?)",
                   json_pack("[I,I]", slot, t))) {
            Error e = {0};
            while (wait_until(now_ms())) {
                json_auto_t *batch = run_batch(app, db, run, "server-cron", &e);
                if (!batch) {
                    sql_do(db, "UPDATE research_clock SET issue=? WHERE slot=?",
                           json_pack("[s,I]", e.text[0] ? e.text : "采集器暂时中断", slot));
                    break;
                }
                json_t *r = FIELD(batch, "run");
                run = number(r, "id");
                if (number(r, "finished")) {
                    sql_do(db, "UPDATE research_clock SET run_id=?,finished=?,issue=NULL WHERE slot=?",
                           json_pack("[I,I,I]", run, now_ms(), slot));
                    break;
                }
                if (!wait_until(now_ms() + 1000 * number(batch, "retryAfterSeconds")))
                    break;
            }
        }
        if (!wait_until(slot + SLOT_MS))
            break;
    }
    sqlite3_close(db);
    return NULL;
}

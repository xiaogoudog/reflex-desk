#include "desk.h"
#include <arpa/inet.h>
#include <ctype.h>
#include <curl/curl.h>
#include <errno.h>
#include <fcntl.h>
#include <microhttpd.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

typedef struct {
    char body[8193];
    size_t used;
    bool too_large;
} Request;
typedef struct MHD_Connection Connection;
typedef enum MHD_Result Result;
static Result send_response(Connection *c, unsigned code, struct MHD_Response *r, const char *mime) {
    if (!r)
        return MHD_NO;
    MHD_add_response_header(r, "Content-Type", mime);
    MHD_add_response_header(r, "Cache-Control", "private, no-cache, no-store");
    MHD_add_response_header(r, "X-Content-Type-Options", "nosniff");
    Result sent = MHD_queue_response(c, code, r);
    MHD_destroy_response(r);
    return sent;
}
static Result send_json(Connection *c, unsigned code, json_t *v) {
    char *body = json_dumps(v, JSON_COMPACT);
    json_decref(v);
    if (!body)
        return MHD_NO;
    return send_response(c, code, MHD_create_response_from_buffer(strlen(body), body, MHD_RESPMEM_MUST_FREE),
                         "application/json; charset=utf-8");
}
static Result error(Connection *c, unsigned status, const char *msg) {
    return send_json(c, status, json_pack("{s:s}", "error", msg));
}
static const char *param(Connection *c, const char *name) {
    const char *s = MHD_lookup_connection_value(c, MHD_GET_ARGUMENT_KIND, name);
    return s ? s : "";
}
static bool decimal_id(const char *s, Millis *out) {
    if (!*s) {
        *out = 0;
        return true;
    }
    if (s[strspn(s, "0123456789")])
        return false;
    errno = 0;
    long long n = strtoll(s, NULL, 10);
    if (errno || n <= 0 || n > 9007199254740991LL)
        return false;
    *out = n;
    return true;
}
static bool same_origin(Connection *c) {
    const char *site = MHD_lookup_connection_value(c, MHD_HEADER_KIND, "Sec-Fetch-Site");
    if (site && !strcasecmp(site, "cross-site"))
        return false;
    const char *origin = MHD_lookup_connection_value(c, MHD_HEADER_KIND, "Origin");
    if (!origin)
        return true;
    const char *host = MHD_lookup_connection_value(c, MHD_HEADER_KIND, "Host");
    const char *start = !strncasecmp(origin, "https://", 8)  ? origin + 8
                        : !strncasecmp(origin, "http://", 7) ? origin + 7
                                                             : NULL;
    return start && host && !strcasecmp(start, host);
}
static Result serve_file(Connection *c, const char *url) {
    const char *name = !strcmp(url, "/") ? "index.html" : url + 1;
    const char *dot = strrchr(name, '.');
    if (strlen(name) > 95 || !dot || name == dot || strstr(name, "..") ||
        name[strspn(name, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-")])
        return error(c, 404, "文件不存在");
    const char *mime = !strcmp(dot, ".html")  ? "text/html; charset=utf-8"
                       : !strcmp(dot, ".mjs") ? "text/javascript; charset=utf-8"
                       : !strcmp(dot, ".css") ? "text/css; charset=utf-8"
                       : !strcmp(dot, ".svg") ? "image/svg+xml"
                       : !strcmp(dot, ".txt") ? "text/plain; charset=utf-8"
                                              : NULL;
    if (!mime)
        return error(c, 404, "文件不存在");
    char path[110];
    snprintf(path, sizeof path, "public/%s", name);
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    struct stat st;
    if (fd < 0)
        return error(c, 404, "文件不存在");
    if (fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_size < 0) {
        close(fd);
        return error(c, 404, "文件不存在");
    }
    struct MHD_Response *r = MHD_create_response_from_fd64((uint64_t)st.st_size, fd);
    if (!r)
        close(fd);
    return send_response(c, 200, r, mime);
}
static Result route(Desk *app, Connection *c, const char *url, const char *method, Request *req) {
    bool get = !strcmp(method, "GET") || !strcmp(method, "HEAD"), post = !strcmp(method, "POST");
    if (strncmp(url, "/api/", 5))
        return get ? serve_file(c, url) : error(c, 405, "请求方法不支持");
    bool collecting = !strcmp(url, "/api/collector"), archive = !strcmp(url, "/api/archive"),
         reading = !strncmp(url, "/api/research/", 14);
    if (!collecting && !archive && !reading)
        return error(c, 404, "API 不存在");
    if (!get && !(post && collecting))
        return error(c, 405, "请求方法不支持");
    json_auto_t *body = NULL;
    Millis id = 0;
    const char *action = "";
    if (post) {
        if (!same_origin(c))
            return error(c, 403, "请求来源不匹配");
        const char *mime = MHD_lookup_connection_value(c, MHD_HEADER_KIND, "Content-Type");
        if (!mime || strncasecmp(mime, "application/json", 16) ||
            (mime[16] && mime[16] != ';' && !isspace((unsigned char)mime[16])))
            return error(c, 415, "需要 application/json");
        if (req->too_large)
            return error(c, 413, "请求体过大");
        body = json_loadb(req->body, req->used, JSON_REJECT_DUPLICATES, NULL);
        if (!json_is_object(body))
            return error(c, 400, "需要 JSON 对象");
        if (FIELD(body, "action")) {
            action = field(body, "action");
            if (strcmp(action, "watch"))
                return error(c, 400, "无此操作");
            if (!json_is_boolean(FIELD(body, "active")) || !ticker_valid(field(body, "symbol")))
                return error(c, 400, "代码或跟踪状态有误");
        } else if (FIELD(body, "runId") && !json_is_null(FIELD(body, "runId"))) {
            json_t *rid = FIELD(body, "runId");
            if (json_is_string(rid)) {
                if (!*strval(rid) || !decimal_id(strval(rid), &id))
                    return error(c, 400, "采集轮次无效");
            } else if (!json_is_integer(rid) || (id = json_integer_value(rid)) <= 0 ||
                       id > 9007199254740991LL)
                return error(c, 400, "采集轮次无效");
        }
    } else if (!decimal_id(param(c, archive ? "before" : "runId"), &id))
        return error(c, 400, "分页或轮次参数无效");
    char symbol[11] = "AMZN";
    if (reading) {
        if (!known_feed(url + 14))
            return error(c, 404, "数据源不存在");
        if (company_feed(url + 14) && *param(c, "symbol")) {
            const char *s = param(c, "symbol");
            while (isspace((unsigned char)*s))
                s++;
            size_t n = strlen(s);
            while (n && isspace((unsigned char)s[n - 1]))
                n--;
            if (n >= sizeof symbol)
                return error(c, 400, "股票代码格式有误");
            for (size_t i = 0; i < n; i++)
                symbol[i] = (char)toupper((unsigned char)s[i]);
            symbol[n] = 0;
            if (!ticker_valid(symbol))
                return error(c, 400, "股票代码格式有误");
        }
    }
    sqlite3 *db = open_database(app->database);
    if (!db)
        return error(c, 503, "归档数据库未连接");
    json_t *out = NULL;
    Error err = {0};
    unsigned code = 503;
    if (reading)
        out = research(app, db, url + 14, symbol, &err);
    else if (archive)
        out = archive_page(db, id, param(c, "feed"), param(c, "series"), param(c, "type"));
    else if (get)
        out = collector_status(db, id);
    else if (!strcmp(action, "watch")) {
        out = set_watch(app, db, field(body, "symbol"), json_is_true(FIELD(body, "active")), &err);
        if (strstr(err.text, "代码目录中没有"))
            code = 400;
    } else {
        out = run_batch(app, db, id, "service", &err);
        if (!strcmp(err.text, "采集轮次不存在"))
            code = 404;
    }
    sqlite3_close(db);
    return out ? send_json(c, 200, out) : error(c, code, err.text[0] ? err.text : "数据操作暂时无法完成");
}
static Result handle(void *arg, Connection *c, const char *url, const char *method, const char *version,
                     const char *chunk, size_t *len, void **ctx) {
    (void)version;
    if (!*ctx) {
        *ctx = calloc(1, sizeof(Request));
        return *ctx ? MHD_YES : MHD_NO;
    }
    Request *r = *ctx;
    if (*len) {
        if (*len > sizeof r->body - 1 - r->used)
            r->too_large = true;
        if (!r->too_large) {
            memcpy(r->body + r->used, chunk, *len);
            r->used += *len;
        }
        *len = 0;
        return MHD_YES;
    }
    return route(arg, c, url, method, r);
}
static void complete(void *arg, Connection *c, void **ctx, enum MHD_RequestTerminationCode termination) {
    (void)arg;
    (void)c;
    (void)termination;
    free(*ctx);
    *ctx = NULL;
}
static const char *setting(const char *name, const char *fallback) {
    const char *s = getenv(name);
    return s && *s ? s : fallback;
}
#ifdef REFLEX_TESTING
char *fixture_fetch(const char *, const char *, Error *);
#endif
int main(void) {
    setenv("TZ", "America/New_York", 1);
    tzset();
    sigset_t signals;
    sigemptyset(&signals);
    sigaddset(&signals, SIGTERM);
    sigaddset(&signals, SIGINT);
    pthread_sigmask(SIG_BLOCK, &signals, NULL);
    signal(SIGPIPE, SIG_IGN);
    if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK)
        return 1;
    const char *addr = setting("REFLEX_BIND", "127.0.0.1"), *port_text = setting("REFLEX_PORT", "8080");
    Millis port;
    if (!decimal_id(port_text, &port) || port < 1 || port > 65535) {
        fprintf(stderr, "Invalid REFLEX_PORT\n");
        return 1;
    }
    struct sockaddr_in bind_addr = {.sin_family = AF_INET, .sin_port = htons((uint16_t)port)};
    if (inet_pton(AF_INET, addr, &bind_addr.sin_addr) != 1) {
        fprintf(stderr, "REFLEX_BIND must be an IPv4 address\n");
        return 1;
    }
    Desk app = {.database = setting("REFLEX_DB", "reflex.sqlite3"),
                .user_agent = setting("REFLEX_SEC_USER_AGENT",
                                      "Reflex Desk research (https://github.com/xiaogoudog/reflex-desk)"),
                .fetch = upstream};
#ifdef REFLEX_TESTING
    if (getenv("REFLEX_FIXTURES"))
        app.fetch = fixture_fetch;
#endif
    app.seeds = json_load_file("server/verified.json", 0, NULL);
    sqlite3 *db = open_database(app.database);
    if (!json_is_object(app.seeds) || !db || !migrate(db)) {
        fprintf(stderr, "Cannot initialize archive or seed; start from project root\n");
        return 1;
    }
    sqlite3_close(db);
    struct MHD_Daemon *daemon = MHD_start_daemon(
        MHD_USE_INTERNAL_POLLING_THREAD | MHD_USE_ERROR_LOG, (uint16_t)port, NULL, NULL, handle, &app,
        MHD_OPTION_SOCK_ADDR, (struct sockaddr *)&bind_addr, MHD_OPTION_THREAD_POOL_SIZE, 8u,
        MHD_OPTION_CONNECTION_LIMIT, 128u, MHD_OPTION_CONNECTION_TIMEOUT, 180u, MHD_OPTION_NOTIFY_COMPLETED,
        complete, NULL, MHD_OPTION_END);
    if (!daemon) {
        fprintf(stderr, "Could not listen on %s:%lld\n", addr, (long long)port);
        return 1;
    }
    bool schedule = strcmp(setting("REFLEX_SCHEDULE", "1"), "0") != 0;
    pthread_t timer;
    if (schedule && pthread_create(&timer, NULL, schedule_loop, &app)) {
        MHD_stop_daemon(daemon);
        return 1;
    }
    fprintf(stderr, "Reflex Desk listening on %s:%lld (scheduler %s)\n", addr, (long long)port,
            schedule ? "on" : "off");
    int caught;
    sigwait(&signals, &caught);
    schedule_stop();
    MHD_stop_daemon(daemon);
    if (schedule)
        pthread_join(timer, NULL);
    json_decref(app.seeds);
    curl_global_cleanup();
    return 0;
}

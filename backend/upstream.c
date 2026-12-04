#include "desk.h"
#include <curl/curl.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    char *p;
    size_t used, capacity;
} Buffer;
static size_t receive(char *buf, size_t size, size_t count, void *arg) {
    Buffer *out = arg;
    size_t n = size * count;
    if (n > 64u * 1024 * 1024 - out->used)
        return 0;
    size_t need = out->used + n + 1;
    if (need > out->capacity) {
        size_t cap = need > 2 * out->capacity ? need : 2 * out->capacity;
        char *p = realloc(out->p, cap);
        if (!p)
            return 0;
        out->p = p;
        out->capacity = cap;
    }
    memcpy(out->p + out->used, buf, n);
    out->used += n;
    out->p[out->used] = 0;
    return n;
}
char *upstream(const char *url, const char *agent, Error *e) {
    CURL *h = curl_easy_init();
    if (!h) {
        fail(e, "无法初始化 HTTP 客户端");
        return NULL;
    }
    Buffer buf = {0};
    long status = 0;
    curl_easy_setopt(h, CURLOPT_URL, url);
    curl_easy_setopt(h, CURLOPT_PROTOCOLS_STR, "https");
    curl_easy_setopt(h, CURLOPT_USERAGENT, agent);
    curl_easy_setopt(h, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(h, CURLOPT_CONNECTTIMEOUT, 12L);
    curl_easy_setopt(h, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(h, CURLOPT_WRITEFUNCTION, receive);
    curl_easy_setopt(h, CURLOPT_WRITEDATA, &buf);
    /* The source URLs are fixed by the adapters. Accept only same-origin HTTPS redirects. */
    const char *path = strchr(url + strlen("https://"), '/');
    size_t origin_length = path ? (size_t)(path - url) : strlen(url);
    Millis deadline = now_ms() + 42000;
    CURLcode rc = CURLE_OK;
    bool retried = false;
    for (int redirects = 0; redirects <= 4;) {
        long remaining = (long)(deadline - now_ms());
        if (remaining <= 0) {
            rc = CURLE_OPERATION_TIMEDOUT;
            break;
        }
        curl_easy_setopt(h, CURLOPT_TIMEOUT_MS, remaining < 28000 ? remaining : 28000L);
        buf.used = 0;
        rc = curl_easy_perform(h);
        curl_easy_getinfo(h, CURLINFO_RESPONSE_CODE, &status);
        if (rc == CURLE_OK && status >= 300 && status < 400) {
            char *target = NULL;
            curl_easy_getinfo(h, CURLINFO_REDIRECT_URL, &target);
            if (!target || strncmp(target, url, origin_length) || target[origin_length] != '/')
                break;
            curl_easy_setopt(h, CURLOPT_URL, target);
            redirects++;
            continue;
        }
        if (!retried &&
            (rc == CURLE_OPERATION_TIMEDOUT || rc == CURLE_COULDNT_CONNECT || rc == CURLE_RECV_ERROR ||
             rc == CURLE_PARTIAL_FILE || status == 502 || status == 503)) {
            retried = true;
            continue;
        }
        break;
    }
    curl_easy_cleanup(h);
    if (rc != CURLE_OK || status != 200 || !buf.used) {
        if (rc != CURLE_OK)
            fail(e, "官方来源连接失败 (%s)", curl_easy_strerror(rc));
        else
            fail(e, "官方来源 HTTP %ld", status);
        free(buf.p);
        return NULL;
    }
    return buf.p;
}

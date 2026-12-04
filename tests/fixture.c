/* Only linked into reflex-test-server. Production always uses HTTPS. */
#include "desk.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

char *fixture_fetch(const char *url, const char *agent, Error *e) {
    (void)agent;
    char sha[65], file[1024];
    reflex_sha256_hex((const uint8_t *)url, strlen(url), sha);
    if (snprintf(file, sizeof file, "%s/%s", getenv("REFLEX_FIXTURES"), sha) >= (int)sizeof file)
        return NULL;
    FILE *f = fopen(file, "rb");
    if (!f) {
        fail(e, "Test upstream is unavailable");
        return NULL;
    }
    if (fseek(f, 0, SEEK_END)) {
        fclose(f);
        return NULL;
    }
    long n = ftell(f);
    if (n < 0 || n > 64L * 1024 * 1024 || fseek(f, 0, SEEK_SET)) {
        fclose(f);
        return NULL;
    }
    char *body = malloc((size_t)n + 1);
    if (!body || fread(body, 1, (size_t)n, f) != (size_t)n) {
        fclose(f);
        free(body);
        return NULL;
    }
    fclose(f);
    body[n] = 0;
    return body;
}

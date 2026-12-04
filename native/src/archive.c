#include "reflex_core.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int cmp_observation(const void *a, const void *b) {
    const reflex_observation_t *oa = (const reflex_observation_t *)a;
    const reflex_observation_t *ob = (const reflex_observation_t *)b;
    int p = strcmp(oa->period, ob->period);
    return (p != 0) ? p : strcmp(oa->item, ob->item);
}

void reflex_archive_sort(reflex_observation_t *rows, size_t count) {
    if (!rows || count < 2) return;
    qsort(rows, count, sizeof(reflex_observation_t), cmp_observation);
}

static void sha256_update_json_string(reflex_sha256_ctx_t *ctx, const char *s) {
    const uint8_t q = '"';
    reflex_sha256_update(ctx, &q, 1);
    for (const unsigned char *p = (const unsigned char *)s; *p; ++p) {
        if (*p == '"' || *p == '\\') {
            uint8_t esc[2] = {'\\', *p};
            reflex_sha256_update(ctx, esc, 2);
        } else if (*p == '\b') {
            reflex_sha256_update(ctx, (const uint8_t *)"\\b", 2);
        } else if (*p == '\f') {
            reflex_sha256_update(ctx, (const uint8_t *)"\\f", 2);
        } else if (*p == '\n') {
            reflex_sha256_update(ctx, (const uint8_t *)"\\n", 2);
        } else if (*p == '\r') {
            reflex_sha256_update(ctx, (const uint8_t *)"\\r", 2);
        } else if (*p == '\t') {
            reflex_sha256_update(ctx, (const uint8_t *)"\\t", 2);
        } else if (*p < 0x20) {
            char ubuf[7];
            snprintf(ubuf, sizeof(ubuf), "\\u%04x", *p);
            reflex_sha256_update(ctx, (const uint8_t *)ubuf, 6);
        } else {
            reflex_sha256_update(ctx, p, 1);
        }
    }
    reflex_sha256_update(ctx, &q, 1);
}

/* Produces exact SHA-256 hex matching JS:
   JSON.stringify(rows.map(p => [p.item, p.reading])) */
void reflex_archive_hash(const reflex_observation_t *sorted_rows, size_t count, char out_hex[65]) {
    static const char hex[] = "0123456789abcdef";
    reflex_sha256_ctx_t ctx;
    reflex_sha256_init(&ctx);

    const uint8_t lb = '[', rb = ']', comma = ',';
    reflex_sha256_update(&ctx, &lb, 1);
    for (size_t i = 0; i < count; ++i) {
        if (i > 0) reflex_sha256_update(&ctx, &comma, 1);
        reflex_sha256_update(&ctx, &lb, 1);
        sha256_update_json_string(&ctx, sorted_rows[i].item);
        reflex_sha256_update(&ctx, &comma, 1);
        sha256_update_json_string(&ctx, sorted_rows[i].reading);
        reflex_sha256_update(&ctx, &rb, 1);
    }
    reflex_sha256_update(&ctx, &rb, 1);

    uint8_t digest[32];
    reflex_sha256_final(&ctx, digest);
    for (int i = 0; i < 32; ++i) {
        out_hex[i * 2] = hex[(digest[i] >> 4) & 0x0f];
        out_hex[i * 2 + 1] = hex[digest[i] & 0x0f];
    }
    out_hex[64] = '\0';
}

size_t reflex_archive_diff(
    const reflex_observation_t *sorted_rows,
    size_t row_count,
    const reflex_reading_kv_t *prev_readings,
    size_t prev_count,
    reflex_change_t *out_changes,
    size_t max_changes
) {
    if (!sorted_rows || !out_changes || max_changes == 0) return 0;
    size_t written = 0;
    for (size_t i = 0; i < row_count && written < max_changes; ++i) {
        const reflex_reading_kv_t *found = NULL;
        for (size_t j = 0; j < prev_count; ++j) {
            if (strcmp(prev_readings[j].item, sorted_rows[i].item) == 0) {
                found = &prev_readings[j];
                break;
            }
        }
        if (!found) {
            out_changes[written].obs = sorted_rows[i];
            out_changes[written].is_revision = false;
            out_changes[written].previous[0] = '\0';
            written++;
        } else if (strcmp(found->reading, sorted_rows[i].reading) != 0) {
            out_changes[written].obs = sorted_rows[i];
            out_changes[written].is_revision = true;
            strncpy(out_changes[written].previous, found->reading, sizeof(out_changes[written].previous) - 1);
            out_changes[written].previous[sizeof(out_changes[written].previous) - 1] = '\0';
            written++;
        }
    }
    return written;
}

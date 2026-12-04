#include "reflex_core.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const char *ticker;
    uint64_t cik;
} known_cik_t;

static const known_cik_t KNOWN_CIKS[] = {
    {"AMZN", 1018724},
    {"GOOG", 1652044},
    {"GOOGL", 1652044},
    {"AAPL", 320193},
    {"MSFT", 789019},
    {"NVDA", 1045810},
    {"META", 1326801},
    {"TSLA", 1318605},
    {"AMD", 2488},
    {"AVGO", 1730168},
    {"ORCL", 1341439},
    {"INTC", 50863},
    {"PLTR", 1321655},
    {"BRK-B", 1067983},
};

bool reflex_edgar_lookup_known(const char *symbol, char cik_out[11]) {
    if (!symbol || !cik_out) return false;
    char norm[16];
    size_t len = strlen(symbol);
    if (len == 0 || len >= sizeof(norm)) return false;
    for (size_t i = 0; i < len; ++i) {
        norm[i] = (symbol[i] == '.') ? '-' : (char)toupper((unsigned char)symbol[i]);
    }
    norm[len] = '\0';
    for (size_t i = 0; i < sizeof(KNOWN_CIKS) / sizeof(KNOWN_CIKS[0]); ++i) {
        if (strcmp(norm, KNOWN_CIKS[i].ticker) == 0) {
            snprintf(cik_out, 11, "%010llu", (unsigned long long)KNOWN_CIKS[i].cik);
            return true;
        }
    }
    return false;
}

static bool safe_doc_name(const char *doc) {
    if (!doc || !doc[0]) return false;
    for (const char *p = doc; *p; ++p) {
        unsigned char c = (unsigned char)*p;
        if (!(isalnum(c) || c == '_' || c == '.' || c == '-')) return false;
    }
    return true;
}

bool reflex_edgar_filing_url(
    const char *cik,
    const char *accn,
    const char *document,
    char *out,
    size_t out_size
) {
    if (!cik || !accn || !out || out_size < 64) return false;
    unsigned long long cik_num = strtoull(cik, NULL, 10);
    char accn_nodash[32];
    size_t j = 0;
    for (size_t i = 0; accn[i] && j + 1 < sizeof(accn_nodash); ++i) {
        if (accn[i] != '-') accn_nodash[j++] = accn[i];
    }
    accn_nodash[j] = '\0';
    int n;
    if (safe_doc_name(document)) {
        n = snprintf(out, out_size, "https://www.sec.gov/Archives/edgar/data/%llu/%s/%s",
                     cik_num, accn_nodash, document);
    } else {
        n = snprintf(out, out_size, "https://www.sec.gov/Archives/edgar/data/%llu/%s/%s-index.htm",
                     cik_num, accn_nodash, accn);
    }
    return n > 0 && (size_t)n < out_size;
}

static bool is_valid_form(const char *form) {
    return strcmp(form, "10-Q") == 0 || strcmp(form, "10-K") == 0 ||
           strcmp(form, "10-Q/A") == 0 || strcmp(form, "10-K/A") == 0;
}

static int cmp_by_filed(const void *a, const void *b) {
    const reflex_xbrl_fact_t *fa = (const reflex_xbrl_fact_t *)a;
    const reflex_xbrl_fact_t *fb = (const reflex_xbrl_fact_t *)b;
    return strcmp(fa->filed, fb->filed);
}

static int cmp_by_end(const void *a, const void *b) {
    const reflex_xbrl_fact_t *fa = (const reflex_xbrl_fact_t *)a;
    const reflex_xbrl_fact_t *fb = (const reflex_xbrl_fact_t *)b;
    return strcmp(fa->end, fb->end);
}

static int cmp_by_start_end(const void *a, const void *b) {
    const reflex_xbrl_fact_t *fa = (const reflex_xbrl_fact_t *)a;
    const reflex_xbrl_fact_t *fb = (const reflex_xbrl_fact_t *)b;
    int s = strcmp(fa->start, fb->start);
    return s != 0 ? s : strcmp(fa->end, fb->end);
}

static int find_by_end(const reflex_xbrl_fact_t *arr, size_t n, const char *end) {
    for (size_t i = 0; i < n; ++i) {
        if (strcmp(arr[i].end, end) == 0) return (int)i;
    }
    return -1;
}

size_t reflex_edgar_derive_quarters(
    const reflex_xbrl_fact_t *facts,
    size_t fact_count,
    const char *asof_iso,
    reflex_xbrl_fact_t *out,
    size_t max_out
) {
    if (!facts || fact_count == 0 || !asof_iso || !out || max_out == 0) return 0;

    /* 1. Filter valid 10-Q / 10-K facts filed <= asof and sort by filed ascending */
    reflex_xbrl_fact_t *filtered = (reflex_xbrl_fact_t *)malloc(fact_count * sizeof(reflex_xbrl_fact_t));
    if (!filtered) return 0;
    size_t fcount = 0;
    for (size_t i = 0; i < fact_count; ++i) {
        const reflex_xbrl_fact_t *f = &facts[i];
        if (!reflex_iso_day_valid(f->start) || !reflex_iso_day_valid(f->end) || !reflex_iso_day_valid(f->filed))
            continue;
        if (strcmp(f->filed, asof_iso) > 0) continue;
        if (!is_valid_form(f->form)) continue;
        if (!isfinite(f->val)) continue;
        filtered[fcount++] = *f;
    }
    if (fcount == 0) {
        free(filtered);
        return 0;
    }
    qsort(filtered, fcount, sizeof(reflex_xbrl_fact_t), cmp_by_filed);

    /* 2. Deduplicate by (start, end), keeping latest filed */
    reflex_xbrl_fact_t *distinct = (reflex_xbrl_fact_t *)malloc(fcount * sizeof(reflex_xbrl_fact_t));
    if (!distinct) {
        free(filtered);
        return 0;
    }
    size_t dcount = 0;
    for (size_t i = 0; i < fcount; ++i) {
        int found = -1;
        for (size_t j = 0; j < dcount; ++j) {
            if (strcmp(distinct[j].start, filtered[i].start) == 0 &&
                strcmp(distinct[j].end, filtered[i].end) == 0) {
                found = (int)j;
                break;
            }
        }
        if (found >= 0) {
            distinct[found] = filtered[i];
        } else {
            distinct[dcount++] = filtered[i];
        }
    }
    free(filtered);

    /* 3. Extract direct single-quarter records (65..109 days) and collect YTD groups (65..382 days) */
    reflex_xbrl_fact_t *single = (reflex_xbrl_fact_t *)malloc((dcount + 1) * sizeof(reflex_xbrl_fact_t));
    reflex_xbrl_fact_t *ytd = (reflex_xbrl_fact_t *)malloc((dcount + 1) * sizeof(reflex_xbrl_fact_t));
    if (!single || !ytd) {
        free(distinct);
        free(single);
        free(ytd);
        return 0;
    }
    size_t scount = 0, ycount = 0;
    for (size_t i = 0; i < dcount; ++i) {
        int64_t duration = 0;
        if (!reflex_days_between(distinct[i].start, distinct[i].end, &duration)) continue;
        if (duration >= 65 && duration <= 109) {
            int idx = find_by_end(single, scount, distinct[i].end);
            if (idx < 0) {
                single[scount] = distinct[i];
                single[scount].derived = false;
                scount++;
            } else if (strcmp(distinct[i].filed, single[idx].filed) >= 0) {
                single[idx] = distinct[i];
                single[idx].derived = false;
            }
        }
        if (duration >= 65 && duration <= 382) {
            ytd[ycount++] = distinct[i];
        }
    }
    free(distinct);

    /* 4. Group YTD by start date (sort by start, then end) and derive missing quarters by subtraction */
    qsort(ytd, ycount, sizeof(reflex_xbrl_fact_t), cmp_by_start_end);
    size_t i = 0;
    while (i < ycount) {
        size_t j = i + 1;
        while (j < ycount && strcmp(ytd[j].start, ytd[i].start) == 0) j++;
        for (size_t k = i + 1; k < j; ++k) {
            const reflex_xbrl_fact_t *r = &ytd[k];
            const reflex_xbrl_fact_t *p = &ytd[k - 1];
            int64_t gap = 0, span = 0;
            if (!reflex_days_between(p->end, r->end, &gap)) continue;
            if (!reflex_days_between(r->start, r->end, &span)) continue;
            if (find_by_end(single, scount, r->end) >= 0) continue;
            if (gap < 66 || gap > 109 || span < 145 || span > 382) continue;
            if (span > 305 && strncmp(r->form, "10-K", 4) != 0) continue;

            reflex_xbrl_fact_t derived = *r;
            if (!reflex_next_day(p->end, derived.start)) continue;
            derived.val = r->val - p->val;
            derived.derived = true;
            single[scount++] = derived;
        }
        i = j;
    }
    free(ytd);

    /* 5. Sort output by end date ascending */
    qsort(single, scount, sizeof(reflex_xbrl_fact_t), cmp_by_end);
    size_t copy_n = scount < max_out ? scount : max_out;
    memcpy(out, single, copy_n * sizeof(reflex_xbrl_fact_t));
    free(single);
    return copy_n;
}

size_t reflex_edgar_combine_ratio(
    const reflex_xbrl_fact_t *num,
    size_t num_count,
    const reflex_xbrl_fact_t *den,
    size_t den_count,
    double scale,
    reflex_xbrl_fact_t *out,
    size_t max_out
) {
    if (!num || !den || !out || max_out == 0) return 0;
    size_t written = 0;
    for (size_t i = 0; i < num_count && written < max_out; ++i) {
        int idx = find_by_end(den, den_count, num[i].end);
        if (idx < 0) continue;
        if (strcmp(num[i].start, den[idx].start) != 0) continue;
        if (den[idx].val <= 0.0) continue;
        double v = scale * num[i].val / den[idx].val;
        if (!isfinite(v)) continue;
        out[written] = (strcmp(num[i].filed, den[idx].filed) >= 0) ? num[i] : den[idx];
        out[written].val = v;
        written++;
    }
    return written;
}

size_t reflex_edgar_combine_diff(
    const reflex_xbrl_fact_t *a,
    size_t a_count,
    const reflex_xbrl_fact_t *b,
    size_t b_count,
    reflex_xbrl_fact_t *out,
    size_t max_out
) {
    if (!a || !b || !out || max_out == 0) return 0;
    size_t written = 0;
    for (size_t i = 0; i < a_count && written < max_out; ++i) {
        int idx = find_by_end(b, b_count, a[i].end);
        if (idx < 0) continue;
        if (strcmp(a[i].start, b[idx].start) != 0) continue;
        double v = a[i].val - b[idx].val;
        if (!isfinite(v)) continue;
        out[written] = (strcmp(a[i].filed, b[idx].filed) >= 0) ? a[i] : b[idx];
        out[written].val = v;
        written++;
    }
    return written;
}

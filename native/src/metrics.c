#include "reflex_core.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

double reflex_round(double v, int decimals) {
    if (!isfinite(v)) return v;
    double factor = pow(10.0, (double)decimals);
    double r = round(v * factor) / factor;
    return (r == 0.0) ? 0.0 : r; /* avoid -0.0 */
}

static int find_point_by_date(const reflex_point_t *arr, size_t n, const char *date) {
    /* Linear fallback works for unsorted or small arrays; binary search if sorted.
       Scan from end so later duplicate overwrites earlier (matching JS Map semantics). */
    for (size_t i = n; i > 0; --i) {
        if (strcmp(arr[i - 1].date, date) == 0) {
            return (int)(i - 1);
        }
    }
    return -1;
}

size_t reflex_change_months(
    const reflex_point_t *in,
    size_t in_count,
    int lag_months,
    reflex_point_t *out,
    size_t max_out
) {
    if (!in || !out || max_out == 0) return 0;
    size_t written = 0;
    for (size_t i = 0; i < in_count && written < max_out; ++i) {
        if (!in[i].has_value || !isfinite(in[i].value)) continue;
        char base_date[11];
        if (!reflex_shift_month(in[i].date, lag_months, base_date)) continue;
        int idx = find_point_by_date(in, in_count, base_date);
        if (idx < 0 || !in[idx].has_value || !isfinite(in[idx].value) || in[idx].value == 0.0) {
            continue;
        }
        memcpy(out[written].date, in[i].date, 11);
        out[written].value = (in[i].value / in[idx].value - 1.0) * 100.0;
        out[written].has_value = true;
        written++;
    }
    return written;
}

size_t reflex_delta10(
    const reflex_point_t *in,
    size_t in_count,
    reflex_point_t *out,
    size_t max_out
) {
    if (!in || !out || max_out == 0) return 0;
    size_t written = 0;
    for (size_t i = 0; i < in_count && written < max_out; ++i) {
        if (!in[i].has_value || !isfinite(in[i].value)) continue;
        char prev_date[11];
        if (!reflex_shift_month(in[i].date, 1, prev_date)) continue;
        int idx = find_point_by_date(in, in_count, prev_date);
        if (idx < 0 || !in[idx].has_value || !isfinite(in[idx].value)) continue;
        memcpy(out[written].date, in[i].date, 11);
        out[written].value = (in[i].value - in[idx].value) / 10.0;
        out[written].has_value = true;
        written++;
    }
    return written;
}

size_t reflex_scale_series(
    const reflex_point_t *in,
    size_t in_count,
    double factor,
    reflex_point_t *out,
    size_t max_out
) {
    if (!in || !out || max_out == 0) return 0;
    size_t written = 0;
    for (size_t i = 0; i < in_count && written < max_out; ++i) {
        if (!in[i].has_value || !isfinite(in[i].value)) continue;
        memcpy(out[written].date, in[i].date, 11);
        out[written].value = in[i].value * factor;
        out[written].has_value = true;
        written++;
    }
    return written;
}

size_t reflex_finalize_history(
    const reflex_point_t *in,
    size_t in_count,
    size_t max_keep,
    reflex_point_t *out
) {
    if (!in || !out || max_keep == 0) return 0;
    /* Count valid finite points first */
    size_t valid_count = 0;
    for (size_t i = 0; i < in_count; ++i) {
        if (in[i].has_value && isfinite(in[i].value)) valid_count++;
    }
    size_t skip = (valid_count > max_keep) ? (valid_count - max_keep) : 0;
    size_t seen = 0, written = 0;
    for (size_t i = 0; i < in_count; ++i) {
        if (!in[i].has_value || !isfinite(in[i].value)) continue;
        if (seen++ < skip) continue;
        memcpy(out[written].date, in[i].date, 11);
        out[written].value = reflex_round(in[i].value, 4);
        out[written].has_value = true;
        written++;
    }
    return written;
}

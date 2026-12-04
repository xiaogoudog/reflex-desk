#include "reflex_core.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool is_leap_year(int y) {
    return (y % 4 == 0 && y % 100 != 0) || (y % 400 == 0);
}

static unsigned days_in_month(int y, unsigned m) {
    static const unsigned dm[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (m < 1 || m > 12) return 0;
    if (m == 2 && is_leap_year(y)) return 29;
    return dm[m - 1];
}

static void format_iso_date(int y, unsigned m, unsigned d, char out[11]) {
    char tmp[32];
    snprintf(tmp, sizeof(tmp), "%04d-%02u-%02u", y, m, d);
    memcpy(out, tmp, 10);
    out[10] = '\0';
}

static bool parse_iso_ymd(const char *s, int *y, unsigned *m, unsigned *d) {
    if (!s || strlen(s) != 10) return false;
    if (s[4] != '-' || s[7] != '-') return false;
    for (int i = 0; i < 10; i++) {
        if (i == 4 || i == 7) continue;
        if (!isdigit((unsigned char)s[i])) return false;
    }
    int yy = (s[0] - '0') * 1000 + (s[1] - '0') * 100 + (s[2] - '0') * 10 + (s[3] - '0');
    unsigned mm = (unsigned)((s[5] - '0') * 10 + (s[6] - '0'));
    unsigned dd = (unsigned)((s[8] - '0') * 10 + (s[9] - '0'));
    unsigned max_d = days_in_month(yy, mm);
    if (max_d == 0 || dd < 1 || dd > max_d) return false;
    if (y) *y = yy;
    if (m) *m = mm;
    if (d) *d = dd;
    return true;
}

bool reflex_iso_day_valid(const char *s) {
    return parse_iso_ymd(s, NULL, NULL, NULL);
}

/* Howard Hinnant's civil-to-days algorithm (days since 1970-01-01) */
int64_t reflex_days_from_civil(int y, unsigned m, unsigned d) {
    y -= (m <= 2);
    int64_t era = (y >= 0 ? y : y - 399) / 400;
    unsigned yoe = (unsigned)(y - era * 400);
    unsigned doy = (153 * (m + (m > 2 ? (unsigned)-3 : 9)) + 2) / 5 + d - 1;
    unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (int64_t)doe - 719468;
}

void reflex_civil_from_days(int64_t z, int *y, unsigned *m, unsigned *d) {
    z += 719468;
    int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    unsigned doe = (unsigned)(z - era * 146097);
    unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t yy = (int64_t)yoe + era * 400;
    unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    unsigned mp = (5 * doy + 2) / 153;
    unsigned dd = doy - (153 * mp + 2) / 5 + 1;
    unsigned mm = mp + (mp < 10 ? 3 : (unsigned)-9);
    yy += (mm <= 2);
    if (y) *y = (int)yy;
    if (m) *m = mm;
    if (d) *d = dd;
}

/* 0 = Sunday, 1 = Monday, ..., 6 = Saturday */
static int weekday_from_days(int64_t z) {
    int64_t w = (z + 4) % 7;
    return (int)(w < 0 ? w + 7 : w);
}

bool reflex_days_between(const char *start_iso, const char *end_iso, int64_t *out_days) {
    int y1, y2;
    unsigned m1, d1, m2, d2;
    if (!parse_iso_ymd(start_iso, &y1, &m1, &d1)) return false;
    if (!parse_iso_ymd(end_iso, &y2, &m2, &d2)) return false;
    if (out_days) {
        *out_days = reflex_days_from_civil(y2, m2, d2) - reflex_days_from_civil(y1, m1, d1);
    }
    return true;
}

bool reflex_add_days(const char *iso, int64_t delta, char out[11]) {
    int y;
    unsigned m, d;
    if (!parse_iso_ymd(iso, &y, &m, &d)) return false;
    int64_t z = reflex_days_from_civil(y, m, d) + delta;
    reflex_civil_from_days(z, &y, &m, &d);
    format_iso_date(y, m, d, out);
    return true;
}

bool reflex_next_day(const char *iso, char out[11]) {
    return reflex_add_days(iso, 1, out);
}

bool reflex_prior_workday(const char *iso, char out[11]) {
    int y;
    unsigned m, d;
    if (!parse_iso_ymd(iso, &y, &m, &d)) return false;
    int64_t z = reflex_days_from_civil(y, m, d);
    do {
        z--;
    } while (weekday_from_days(z) == 0 || weekday_from_days(z) == 6);
    reflex_civil_from_days(z, &y, &m, &d);
    format_iso_date(y, m, d, out);
    return true;
}

bool reflex_next_workday(const char *iso, char out[11]) {
    int y;
    unsigned m, d;
    if (!parse_iso_ymd(iso, &y, &m, &d)) return false;
    int64_t z = reflex_days_from_civil(y, m, d);
    do {
        z++;
    } while (weekday_from_days(z) == 0 || weekday_from_days(z) == 6);
    reflex_civil_from_days(z, &y, &m, &d);
    format_iso_date(y, m, d, out);
    return true;
}

bool reflex_shift_month(const char *iso, int lag_months, char out[11]) {
    int y;
    unsigned m, d;
    if (!parse_iso_ymd(iso, &y, &m, &d)) return false;
    int total_m = y * 12 + ((int)m - 1) - lag_months;
    int ny = total_m / 12;
    int nm0 = total_m % 12;
    if (nm0 < 0) {
        nm0 += 12;
        ny -= 1;
    }
    if (ny < 0 || ny > 9999) return false;
    format_iso_date(ny, (unsigned)(nm0 + 1), 1, out);
    return true;
}

bool reflex_parse_us_date(const char *us_date, char out[11]) {
    if (!us_date) return false;
    unsigned m = 0, d = 0, y = 0;
    char extra = 0;
    if (sscanf(us_date, "%u/%u/%u%c", &m, &d, &y, &extra) != 3) return false;
    if (y < 2000 || y > 2099) return false;
    unsigned max_d = days_in_month((int)y, m);
    if (max_d == 0 || d < 1 || d > max_d) return false;
    format_iso_date((int)y, m, d, out);
    return true;
}

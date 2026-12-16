#include "reflex_core.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Case-insensitive substring search */
static const char *strcasestr_local(const char *haystack, const char *needle) {
    if (!haystack || !needle) return NULL;
    size_t nlen = strlen(needle);
    if (nlen == 0) return haystack;
    for (; *haystack; ++haystack) {
        if (tolower((unsigned char)*haystack) == tolower((unsigned char)*needle)) {
            size_t i = 1;
            while (i < nlen && haystack[i] &&
                   tolower((unsigned char)haystack[i]) == tolower((unsigned char)needle[i])) {
                i++;
            }
            if (i == nlen) return haystack;
        }
    }
    return NULL;
}

static bool strncasecmp_local(const char *a, const char *b, size_t n) {
    for (size_t i = 0; i < n; ++i) {
        if (!a[i] || !b[i]) return a[i] == b[i];
        if (tolower((unsigned char)a[i]) != tolower((unsigned char)b[i])) return false;
    }
    return true;
}

static size_t encode_utf8(uint32_t cp, char *out, size_t avail) {
    if (cp > 0x10ffff) cp = 0x10ffff;
    if (cp < 0x80 && avail >= 1) {
        out[0] = (char)cp;
        return 1;
    } else if (cp < 0x800 && avail >= 2) {
        out[0] = (char)(0xc0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3f));
        return 2;
    } else if (cp < 0x10000 && avail >= 3) {
        out[0] = (char)(0xe0 | (cp >> 12));
        out[1] = (char)(0x80 | ((cp >> 6) & 0x3f));
        out[2] = (char)(0x80 | (cp & 0x3f));
        return 3;
    } else if (avail >= 4) {
        out[0] = (char)(0xf0 | (cp >> 18));
        out[1] = (char)(0x80 | ((cp >> 12) & 0x3f));
        out[2] = (char)(0x80 | ((cp >> 6) & 0x3f));
        out[3] = (char)(0x80 | (cp & 0x3f));
        return 4;
    }
    return 0;
}

/* Strip markup, decode entities and normalize whitespace in financial documents. */
size_t reflex_html_plain(const char *src, char *dst, size_t dst_size) {
    if (!dst || dst_size == 0) return 0;
    dst[0] = '\0';
    if (!src) return 0;

    size_t w = 0;
    bool prev_space = true; /* trims leading whitespace */
    const char *p = src;

    while (*p && w + 1 < dst_size) {
        /* Unwrap <![CDATA[...]]> */
        if (strncmp(p, "<![CDATA[", 9) == 0) {
            p += 9;
            continue;
        }
        if (strncmp(p, "]]>", 3) == 0) {
            p += 3;
            continue;
        }
        /* Strip HTML/XML tag <...> -> single space */
        if (*p == '<') {
            const char *close = strchr(p + 1, '>');
            if (close) {
                p = close + 1;
                if (!prev_space && w + 1 < dst_size) {
                    dst[w++] = ' ';
                    prev_space = true;
                }
                continue;
            }
        }
        /* Decode HTML entities */
        if (*p == '&') {
            const char *semi = strchr(p + 1, ';');
            if (semi && (size_t)(semi - p) <= 12) {
                size_t elen = (size_t)(semi - p - 1);
                const char *ent = p + 1;
                if ((elen == 4 && strncasecmp_local(ent, "nbsp", 4)) ||
                    (elen == 4 && strncasecmp_local(ent, "#160", 4)) ||
                    (elen == 4 && strncasecmp_local(ent, "#xA0", 4))) {
                    if (!prev_space && w + 1 < dst_size) {
                        dst[w++] = ' ';
                        prev_space = true;
                    }
                    p = semi + 1;
                    continue;
                } else if (elen == 3 && strncasecmp_local(ent, "amp", 3)) {
                    dst[w++] = '&';
                    prev_space = false;
                    p = semi + 1;
                    continue;
                } else if (elen == 4 && strncasecmp_local(ent, "quot", 4)) {
                    dst[w++] = '"';
                    prev_space = false;
                    p = semi + 1;
                    continue;
                } else if ((elen == 5 && strncasecmp_local(ent, "rsquo", 5)) ||
                           (elen == 4 && strncasecmp_local(ent, "apos", 4))) {
                    dst[w++] = '\'';
                    prev_space = false;
                    p = semi + 1;
                    continue;
                } else if ((elen == 5 && strncasecmp_local(ent, "ndash", 5)) ||
                           (elen == 5 && strncasecmp_local(ent, "mdash", 5))) {
                    dst[w++] = '-';
                    prev_space = false;
                    p = semi + 1;
                    continue;
                } else if (elen >= 2 && ent[0] == '#') {
                    char *endptr = NULL;
                    unsigned long cp = 0;
                    if ((ent[1] == 'x' || ent[1] == 'X') && elen >= 3) {
                        cp = strtoul(ent + 2, &endptr, 16);
                    } else if (isdigit((unsigned char)ent[1])) {
                        cp = strtoul(ent + 1, &endptr, 10);
                    }
                    if (endptr == semi) {
                        if (cp == 0xA0 || (cp < 128 && isspace((unsigned char)cp))) {
                            if (!prev_space && w + 1 < dst_size) {
                                dst[w++] = ' ';
                                prev_space = true;
                            }
                        } else {
                            size_t n = encode_utf8((uint32_t)cp, dst + w, dst_size - 1 - w);
                            w += n;
                            prev_space = false;
                        }
                        p = semi + 1;
                        continue;
                    }
                }
            }
        }
        /* SEC exhibits may contain literal UTF-8 nonbreaking spaces as well as entities. */
        bool nbsp = (unsigned char)p[0] == 0xc2 && (unsigned char)p[1] == 0xa0;
        if (nbsp || isspace((unsigned char)*p)) {
            if (!prev_space && w + 1 < dst_size) {
                dst[w++] = ' ';
                prev_space = true;
            }
            p += nbsp ? 2 : 1;
            continue;
        }
        dst[w++] = *p++;
        prev_space = false;
    }

    /* Trim trailing space */
    while (w > 0 && dst[w - 1] == ' ') w--;
    dst[w] = '\0';
    return w;
}

bool reflex_xml_tag(const char *xml, const char *tag_name, char *dst, size_t dst_size) {
    if (!xml || !tag_name || !dst || dst_size == 0) return false;
    dst[0] = '\0';

    char open_pat[128], close_pat[128];
    snprintf(open_pat, sizeof(open_pat), "<%s", tag_name);
    snprintf(close_pat, sizeof(close_pat), "</%s>", tag_name);
    size_t olen = strlen(open_pat);

    const char *p = xml;
    while ((p = strcasestr_local(p, open_pat)) != NULL) {
        char next = p[olen];
        if (next == '>' || isspace((unsigned char)next)) {
            const char *gt = strchr(p + olen, '>');
            if (!gt) return false;
            const char *end = strcasestr_local(gt + 1, close_pat);
            if (!end) return false;
            size_t raw_len = (size_t)(end - (gt + 1));
            char *tmp = (char *)malloc(raw_len + 1);
            if (!tmp) return false;
            memcpy(tmp, gt + 1, raw_len);
            tmp[raw_len] = '\0';
            reflex_html_plain(tmp, dst, dst_size);
            free(tmp);
            return true;
        }
        p += olen;
    }
    return false;
}

bool reflex_parse_frac(const char *s, double *out_val) {
    if (!s || !out_val) return false;
    while (isspace((unsigned char)*s)) s++;
    if (!isdigit((unsigned char)*s)) return false;

    char *end1 = NULL;
    double whole = strtod(s, &end1);
    if (end1 == s) return false;

    if (*end1 == '-' || *end1 == ' ') {
        const char *num_s = end1 + 1;
        char *slash = NULL;
        long num = strtol(num_s, &slash, 10);
        if (slash && *slash == '/') {
            char *end2 = NULL;
            long den = strtol(slash + 1, &end2, 10);
            if (den > 0 && end2 != slash + 1) {
                *out_val = whole + (double)num / (double)den;
                return true;
            }
        }
    }
    *out_val = whole;
    return true;
}

static bool parse_double_strict(const char *s, double *out) {
    if (!s) return false;
    while (isspace((unsigned char)*s)) s++;
    if (!*s || strcmp(s, ".") == 0) return false;
    char *end = NULL;
    double v = strtod(s, &end);
    if (end == s) return false;
    while (isspace((unsigned char)*end)) end++;
    if (*end != '\0' || !isfinite(v)) return false;
    *out = v;
    return true;
}

size_t reflex_parse_fred_csv(
    const char *csv,
    const char *series_id,
    const char *end_date_iso,
    reflex_point_t *out,
    size_t max_out
) {
    if (!csv || !series_id || !out || max_out == 0) return 0;

    /* Skip UTF-8 BOM if present */
    if ((unsigned char)csv[0] == 0xEF && (unsigned char)csv[1] == 0xBB && (unsigned char)csv[2] == 0xBF) {
        csv += 3;
    }
    while (*csv == '\r' || *csv == '\n' || *csv == ' ') csv++;

    const char *eol = strpbrk(csv, "\r\n");
    if (!eol) return 0;

    /* Find column index of series_id in header */
    int target_col = -1;
    int col = 0;
    const char *p = csv;
    while (p <= eol) {
        const char *comma = (const char *)memchr(p, ',', (size_t)(eol - p));
        const char *seg_end = comma ? comma : eol;
        size_t slen = (size_t)(seg_end - p);
        if (slen == strlen(series_id) && strncmp(p, series_id, slen) == 0) {
            target_col = col;
            break;
        }
        if (!comma) break;
        p = comma + 1;
        col++;
    }
    if (target_col < 0) return 0;

    size_t written = 0;
    p = eol;
    while (*p && written < max_out) {
        while (*p == '\r' || *p == '\n') p++;
        if (!*p) break;
        const char *line_end = strpbrk(p, "\r\n");
        if (!line_end) line_end = p + strlen(p);

        /* Parse columns 0 (date) and target_col (value) */
        char date_buf[16] = {0};
        char val_buf[64] = {0};
        int cur = 0;
        const char *c = p;
        while (c <= line_end) {
            const char *comma = (const char *)memchr(c, ',', (size_t)(line_end - c));
            const char *seg_end = comma ? comma : line_end;
            size_t slen = (size_t)(seg_end - c);
            if (cur == 0 && slen < sizeof(date_buf)) {
                memcpy(date_buf, c, slen);
                date_buf[slen] = '\0';
            }
            if (cur == target_col && slen < sizeof(val_buf)) {
                memcpy(val_buf, c, slen);
                val_buf[slen] = '\0';
            }
            if (!comma) break;
            c = comma + 1;
            cur++;
        }

        double val = 0.0;
        if (reflex_iso_day_valid(date_buf) &&
            (!end_date_iso || !end_date_iso[0] || strcmp(date_buf, end_date_iso) <= 0) &&
            parse_double_strict(val_buf, &val)) {
            memcpy(out[written].date, date_buf, 11);
            out[written].value = val;
            out[written].has_value = true;
            written++;
        }
        p = line_end;
    }
    return written;
}

static int cmp_curve_row(const void *a, const void *b) {
    return strcmp(((const reflex_curve_row_t *)a)->date, ((const reflex_curve_row_t *)b)->date);
}

size_t reflex_parse_treasury_csv(
    const char *csv,
    const char *end_date_iso,
    reflex_curve_row_t *out,
    size_t max_out
) {
    if (!csv || !out || max_out == 0) return 0;
    while (*csv == '\r' || *csv == '\n' || *csv == ' ') csv++;
    const char *eol = strpbrk(csv, "\r\n");
    if (!eol) return 0;

    int two_col = -1, ten_col = -1, col = 0;
    const char *p = csv;
    while (p <= eol) {
        const char *comma = (const char *)memchr(p, ',', (size_t)(eol - p));
        const char *seg_end = comma ? comma : eol;
        char hdr[64] = {0};
        size_t j = 0;
        for (const char *q = p; q < seg_end && j + 1 < sizeof(hdr); ++q) {
            if (*q != '"') hdr[j++] = *q;
        }
        hdr[j] = '\0';
        if (strcmp(hdr, "2 Yr") == 0) two_col = col;
        if (strcmp(hdr, "10 Yr") == 0) ten_col = col;
        if (!comma) break;
        p = comma + 1;
        col++;
    }
    if (two_col < 0 || ten_col < 0) return 0;

    size_t written = 0;
    p = eol;
    while (*p && written < max_out) {
        while (*p == '\r' || *p == '\n') p++;
        if (!*p) break;
        const char *line_end = strpbrk(p, "\r\n");
        if (!line_end) line_end = p + strlen(p);

        char date_raw[32] = {0}, two_s[32] = {0}, ten_s[32] = {0};
        int cur = 0;
        const char *c = p;
        while (c <= line_end) {
            const char *comma = (const char *)memchr(c, ',', (size_t)(line_end - c));
            const char *seg_end = comma ? comma : line_end;
            size_t slen = (size_t)(seg_end - c);
            if (cur == 0 && slen < sizeof(date_raw)) { memcpy(date_raw, c, slen); date_raw[slen] = '\0'; }
            if (cur == two_col && slen < sizeof(two_s)) { memcpy(two_s, c, slen); two_s[slen] = '\0'; }
            if (cur == ten_col && slen < sizeof(ten_s)) { memcpy(ten_s, c, slen); ten_s[slen] = '\0'; }
            if (!comma) break;
            c = comma + 1;
            cur++;
        }

        char iso[11];
        double two_v = 0.0, ten_v = 0.0;
        if (reflex_parse_us_date(date_raw, iso) &&
            (!end_date_iso || !end_date_iso[0] || strcmp(iso, end_date_iso) <= 0) &&
            parse_double_strict(two_s, &two_v) && parse_double_strict(ten_s, &ten_v)) {
            memcpy(out[written].date, iso, 11);
            out[written].two_yr = two_v;
            out[written].ten_yr = ten_v;
            out[written].spread_bp = (int)llround((ten_v - two_v) * 100.0);
            written++;
        }
        p = line_end;
    }

    qsort(out, written, sizeof(reflex_curve_row_t), cmp_curve_row);
    return written;
}

size_t reflex_parse_treasury_xml(
    const char *xml,
    const char *end_date_iso,
    reflex_curve_row_t *out,
    size_t max_out
) {
    if (!xml || !out || max_out == 0) return 0;
    size_t written = 0;
    const char *p = xml;
    while ((p = strcasestr_local(p, "<m:properties>")) != NULL && written < max_out) {
        const char *end = strcasestr_local(p, "</m:properties>");
        if (!end) break;
        size_t len = (size_t)(end - p);
        char *block = (char *)malloc(len + 1);
        if (!block) break;
        memcpy(block, p, len);
        block[len] = '\0';

        char d_str[64] = {0}, two_s[32] = {0}, ten_s[32] = {0};
        reflex_xml_tag(block, "d:NEW_DATE", d_str, sizeof(d_str));
        reflex_xml_tag(block, "d:BC_2YEAR", two_s, sizeof(two_s));
        reflex_xml_tag(block, "d:BC_10YEAR", ten_s, sizeof(ten_s));
        free(block);

        d_str[10] = '\0';
        double two_v = 0.0, ten_v = 0.0;
        if (reflex_iso_day_valid(d_str) &&
            (!end_date_iso || !end_date_iso[0] || strcmp(d_str, end_date_iso) <= 0) &&
            parse_double_strict(two_s, &two_v) && parse_double_strict(ten_s, &ten_v)) {
            memcpy(out[written].date, d_str, 11);
            out[written].two_yr = two_v;
            out[written].ten_yr = ten_v;
            out[written].spread_bp = (int)llround((ten_v - two_v) * 100.0);
            written++;
        }
        p = end + 15;
    }
    qsort(out, written, sizeof(reflex_curve_row_t), cmp_curve_row);
    return written;
}

bool reflex_parse_occ_csv(
    const char *csv,
    const char *symbol,
    const char *target_day_iso,
    reflex_occ_result_t *out
) {
    if (!csv || !symbol || !target_day_iso || !out) return false;
    memset(out, 0, sizeof(*out));
    strncpy(out->date, target_day_iso, 10);

    while (*csv == '\r' || *csv == '\n' || *csv == ' ') csv++;
    const char *expected_hdr = "quantity,underlying,symbol,actype,porc,exchange,actdate";
    if (strncmp(csv, expected_hdr, strlen(expected_hdr)) != 0) {
        strncpy(out->error_msg, "OCC 报表暂时无法读取", sizeof(out->error_msg) - 1);
        return false;
    }

    const char *p = strpbrk(csv, "\r\n");
    if (!p) return false;

    int64_t call_sum = 0, put_sum = 0, count = 0;
    while (*p) {
        while (*p == '\r' || *p == '\n') p++;
        if (!*p) break;
        const char *line_end = strpbrk(p, "\r\n");
        if (!line_end) line_end = p + strlen(p);

        char cols[7][32];
        memset(cols, 0, sizeof(cols));
        int ci = 0;
        const char *c = p;
        while (c <= line_end && ci < 7) {
            const char *comma = (const char *)memchr(c, ',', (size_t)(line_end - c));
            const char *seg_end = comma ? comma : line_end;
            size_t slen = (size_t)(seg_end - c);
            if (slen >= sizeof(cols[ci])) slen = sizeof(cols[ci]) - 1;
            memcpy(cols[ci], c, slen);
            cols[ci][slen] = '\0';
            ci++;
            if (!comma) break;
            c = comma + 1;
        }

        if (ci >= 7) {
            const char *qty_s = cols[0];
            const char *underlying = cols[1];
            const char *acct = cols[3];
            const char *right = cols[4];
            const char *stamp = cols[6];
            char iso[11];
            bool all_digits = qty_s[0] != '\0';
            for (const char *q = qty_s; *q; ++q) {
                if (!isdigit((unsigned char)*q)) { all_digits = false; break; }
            }
            if (all_digits &&
                strcmp(underlying, symbol) == 0 &&
                (strcmp(acct, "C") == 0 || strcmp(acct, "F") == 0 || strcmp(acct, "M") == 0) &&
                (strcmp(right, "C") == 0 || strcmp(right, "P") == 0) &&
                reflex_parse_us_date(stamp, iso) &&
                strcmp(iso, target_day_iso) == 0) {
                int64_t qty = strtoll(qty_s, NULL, 10);
                if (right[0] == 'C') call_sum += qty;
                else put_sum += qty;
                count++;
            }
        }
        p = line_end;
    }

    if (count == 0) return false;
    if ((call_sum % 2) != 0 || (put_sum % 2) != 0) {
        strncpy(out->error_msg, "OCC 双边合计未能核对，等待报表补齐", sizeof(out->error_msg) - 1);
        return false;
    }

    out->call_vol = call_sum / 2;
    out->put_vol = put_sum / 2;
    out->pc_ratio = (out->call_vol > 0) ? ((double)out->put_vol / (double)out->call_vol) : NAN;
    out->valid = true;
    return true;
}

size_t reflex_parse_rss(
    const char *xml,
    const char *expected_host,
    reflex_rss_item_t *out,
    size_t max_out
) {
    if (!xml || !expected_host || !out || max_out == 0) return 0;
    char prefix[256];
    snprintf(prefix, sizeof(prefix), "https://%s/", expected_host);
    size_t prefix_len = strlen(prefix);

    size_t written = 0;
    const char *p = xml;
    while ((p = strcasestr_local(p, "<item")) != NULL && written < max_out) {
        const char *gt = strchr(p, '>');
        if (!gt) break;
        const char *end = strcasestr_local(gt + 1, "</item>");
        if (!end) break;

        size_t len = (size_t)(end - (gt + 1));
        char *block = (char *)malloc(len + 1);
        if (!block) break;
        memcpy(block, gt + 1, len);
        block[len] = '\0';

        reflex_rss_item_t item;
        memset(&item, 0, sizeof(item));
        bool ok_t = reflex_xml_tag(block, "title", item.title, sizeof(item.title));
        bool ok_l = reflex_xml_tag(block, "link", item.url, sizeof(item.url));
        bool ok_d = reflex_xml_tag(block, "pubDate", item.pub_date, sizeof(item.pub_date));
        free(block);

        if (ok_t && ok_l && ok_d && item.title[0] && strncmp(item.url, prefix, prefix_len) == 0) {
            out[written++] = item;
        }
        p = end + 7;
    }
    return written;
}

/* Parse numbers like "$12,345", "(456)", "-12.3" from a cell */
static bool parse_accounting_number(const char *cell, double *out) {
    if (!cell) return false;
    char buf[64];
    size_t j = 0;
    bool neg = false;
    for (const char *p = cell; *p && j + 1 < sizeof(buf); ++p) {
        if (*p == '$' || *p == ',' || isspace((unsigned char)*p)) continue;
        if (*p == '(') { neg = true; continue; }
        if (*p == ')') continue;
        buf[j++] = *p;
    }
    buf[j] = '\0';
    if (j == 0) return false;
    double v = 0.0;
    if (!parse_double_strict(buf, &v)) return false;
    *out = neg ? -v : v;
    return true;
}

static int month_name_to_num(const char *s, size_t len) {
    static const char *names[12] = {
        "january", "february", "march", "april", "may", "june",
        "july", "august", "september", "october", "november", "december"
    };
    if (len < 3) return 0;
    for (int i = 0; i < 12; ++i) {
        if (strncasecmp_local(names[i], s, len)) return i + 1;
    }
    return 0;
}

static bool extract_quarter_md(const char *summary, char md_out[6]) {
    const char *p = strcasestr_local(summary, "three months ended");
    if (!p) p = strcasestr_local(summary, "quarter ended");
    if (!p) return false;
    const char *scan = p + 12;
    /* Scan ahead up to 80 chars for "<Month> <Day>" */
    for (size_t off = 0; scan[off] && off < 80; ++off) {
        if (!isalpha((unsigned char)scan[off])) continue;
        size_t wlen = 0;
        while (isalpha((unsigned char)scan[off + wlen])) wlen++;
        int m = month_name_to_num(scan + off, wlen);
        if (m >= 1 && m <= 12) {
            const char *after = scan + off + wlen;
            while (*after == ' ' || *after == '.') after++;
            if (isdigit((unsigned char)*after)) {
                unsigned day = (unsigned)strtoul(after, NULL, 10);
                if (day >= 1 && day <= 31) {
                    snprintf(md_out, 6, "%02d-%02u", m, day);
                    return true;
                }
            }
        }
        off += wlen;
    }
    return false;
}

static void push_cloud_point(reflex_cloud_point_t **arr, size_t *count, const char *date, double val) {
    for (size_t i = 0; i < *count; ++i) {
        if (strcmp((*arr)[i].date, date) == 0) {
            (*arr)[i].value = val;
            return;
        }
    }
    reflex_cloud_point_t *n = (reflex_cloud_point_t *)realloc(*arr, (*count + 1) * sizeof(reflex_cloud_point_t));
    if (!n) return;
    *arr = n;
    memcpy((*arr)[*count].date, date, 11);
    (*arr)[*count].value = val;
    (*count)++;
}

/* The table is a private writable copy. Bound the visible text after stripping tags. */
static void table_cell_text(char *table, const char *start, const char *end, char *text, size_t capacity) {
    size_t stop = (size_t)(end - table);
    char saved = table[stop];
    table[stop] = '\0';
    reflex_html_plain(start, text, capacity);
    table[stop] = saved;
}

bool reflex_parse_cloud_html(
    const char *html,
    const char *symbol,
    reflex_cloud_series_t *out
) {
    if (!html || !symbol || !out) return false;
    memset(out, 0, sizeof(*out));
    bool found = false;

    const char *tp = html;
    while ((tp = strcasestr_local(tp, "<table")) != NULL) {
        const char *t_end = strcasestr_local(tp, "</table>");
        if (!t_end) break;

        size_t tlen = (size_t)(t_end - tp);
        char *tbl = (char *)malloc(tlen + 1);
        if (!tbl) break;
        memcpy(tbl, tp, tlen);
        tbl[tlen] = '\0';

        char *summary = (char *)malloc(tlen + 1);
        if (summary) {
            reflex_html_plain(tbl, summary, tlen + 1);
        }

        char md[6] = {0};
        if (summary && extract_quarter_md(summary, md)) {
            /* Extract years (first row with >= 2 tokens matching 20XX) */
            char years[4][5];
            int ycount = 0;
            const char *rp = tbl;
            while ((rp = strcasestr_local(rp, "<tr")) != NULL) {
                const char *r_end = strcasestr_local(rp, "</tr>");
                if (!r_end) break;
                int row_years = 0;
                char tmp_y[4][5];
                const char *cp = rp;
                while ((cp = strcasestr_local(cp, "<t")) != NULL && cp < r_end) {
                    if (tolower((unsigned char)cp[2]) != 'd' && tolower((unsigned char)cp[2]) != 'h') {
                        cp += 2;
                        continue;
                    }
                    const char *gt = strchr(cp, '>');
                    if (!gt || gt >= r_end) break;
                    const char *c_end = strcasestr_local(gt + 1, cp[2] == 'd' || cp[2] == 'D' ? "</td>" : "</th>");
                    if (!c_end || c_end > r_end) break;
                    char clean[128];
                    table_cell_text(tbl, gt + 1, c_end, clean, sizeof(clean));
                    if (strlen(clean) == 4 && clean[0] == '2' && clean[1] == '0' &&
                        isdigit((unsigned char)clean[2]) && isdigit((unsigned char)clean[3]) &&
                        row_years < 4) {
                        memcpy(tmp_y[row_years++], clean, 5);
                    }
                    cp = c_end + 5;
                }
                if (row_years >= 2) {
                    ycount = row_years;
                    memcpy(years, tmp_y, sizeof(years));
                    break;
                }
                rp = r_end + 5;
            }

            if (ycount >= 2) {
                int group = 0; /* 1 = sales, 2 = profit */
                rp = tbl;
                while ((rp = strcasestr_local(rp, "<tr")) != NULL) {
                    const char *r_end = strcasestr_local(rp, "</tr>");
                    if (!r_end) break;
                    char cells[16][128];
                    int ccount = 0;
                    const char *cp = rp;
                    while ((cp = strcasestr_local(cp, "<t")) != NULL && cp < r_end && ccount < 16) {
                        if (tolower((unsigned char)cp[2]) != 'd' && tolower((unsigned char)cp[2]) != 'h') {
                            cp += 2;
                            continue;
                        }
                        const char *gt = strchr(cp, '>');
                        if (!gt || gt >= r_end) break;
                        const char *c_end = strcasestr_local(gt + 1, cp[2] == 'd' || cp[2] == 'D' ? "</td>" : "</th>");
                        if (!c_end || c_end > r_end) break;
                        char clean[128];
                        table_cell_text(tbl, gt + 1, c_end, clean, sizeof(clean));
                        if (clean[0]) {
                            memcpy(cells[ccount], clean, sizeof(cells[ccount]));
                            ccount++;
                        }
                        cp = c_end + 5;
                    }

                    if (ccount > 0) {
                        if (strcmp(symbol, "MSFT") == 0) {
                            if (strcmp(cells[0], "Azure") == 0) {
                                double vals[4];
                                int vcount = 0;
                                for (int k = 1; k < ccount && vcount < 4; ++k) {
                                    if (parse_accounting_number(cells[k], &vals[vcount])) vcount++;
                                }
                                if (vcount >= 2) {
                                    for (int yi = 0; yi < 2; ++yi) {
                                        char dt[16];
                                        snprintf(dt, sizeof(dt), "%.4s-%.5s", years[yi], md);
                                        push_cloud_point(&out->sales, &out->sales_count, dt, vals[yi] / 100.0);
                                    }
                                    found = true;
                                }
                            }
                        } else {
                            if (strncasecmp_local(cells[0], "Revenues", 8) && strchr(cells[0], ':')) group = 1;
                            if (strncasecmp_local(cells[0], "Operating income", 16) && strchr(cells[0], ':')) group = 2;
                            if (group > 0 && strcmp(cells[0], "Google Cloud") == 0) {
                                double vals[4];
                                int vcount = 0;
                                for (int k = 1; k < ccount && vcount < 4; ++k) {
                                    if (parse_accounting_number(cells[k], &vals[vcount])) vcount++;
                                }
                                if (vcount >= 2) {
                                    for (int yi = 0; yi < 2; ++yi) {
                                        char dt[16];
                                        snprintf(dt, sizeof(dt), "%.4s-%.5s", years[yi], md);
                                        if (group == 1)
                                            push_cloud_point(&out->sales, &out->sales_count, dt, vals[yi] / 100.0);
                                        else
                                            push_cloud_point(&out->profit, &out->profit_count, dt, vals[yi] / 100.0);
                                    }
                                    found = true;
                                }
                            }
                        }
                    }
                    rp = r_end + 5;
                }
            }
        }
        free(summary);
        free(tbl);
        tp = t_end + 8;
    }
    return found;
}

void reflex_cloud_series_free(reflex_cloud_series_t *s) {
    if (!s) return;
    free(s->sales);
    free(s->profit);
    s->sales = NULL;
    s->profit = NULL;
    s->sales_count = 0;
    s->profit_count = 0;
}

static size_t extract_dollar_nums(const char *row, double *vals, size_t max_vals) {
    size_t n = 0;
    const char *p = row;
    while (*p && n < max_vals) {
        const char *dollar = strchr(p, '$');
        if (!dollar) break;
        const char *q = dollar + 1;
        while (*q == ' ') q++;
        char token[64];
        size_t j = 0;
        while (*q && (isdigit((unsigned char)*q) || *q == ',' || *q == '.' || *q == '-' || *q == '(' || *q == ')') &&
               j + 1 < sizeof(token)) {
            token[j++] = *q++;
        }
        token[j] = '\0';
        double v = 0.0;
        if (parse_accounting_number(token, &v)) {
            vals[n++] = v / 100.0;
        }
        p = q;
    }
    return n;
}

size_t reflex_parse_aws_html(
    const char *html,
    reflex_aws_quarter_t *out,
    size_t max_out
) {
    if (!html || !out || max_out == 0) return 0;

    /* Collect all <tr> plain text rows */
    size_t cap = 128, rcount = 0;
    char **rows = (char **)malloc(cap * sizeof(char *));
    if (!rows) return 0;

    const char *p = html;
    while ((p = strcasestr_local(p, "<tr")) != NULL) {
        const char *gt = strchr(p, '>');
        if (!gt) break;
        const char *end = strcasestr_local(gt + 1, "</tr>");
        if (!end) break;
        size_t len = (size_t)(end - (gt + 1));
        char *raw = (char *)malloc(len + 1);
        char *clean = (char *)malloc(len + 1);
        if (!raw || !clean) {
            free(raw);
            free(clean);
            break;
        }
        memcpy(raw, gt + 1, len);
        raw[len] = '\0';
        reflex_html_plain(raw, clean, len + 1);
        free(raw);

        if (rcount == cap) {
            cap *= 2;
            char **nr = (char **)realloc(rows, cap * sizeof(char *));
            if (!nr) { free(clean); break; }
            rows = nr;
        }
        rows[rcount++] = clean;
        p = end + 5;
    }

    int ix = -1;
    for (size_t i = 0; i < rcount; ++i) {
        if (strncasecmp_local(rows[i], "AWS Segment", 11) && strchr(rows[i], ':')) {
            ix = (int)i;
            break;
        }
    }

    size_t written = 0;
    if (ix >= 0) {
        /* Scan backwards up to 55 rows for Q[1-4] 20XX headers */
        char quarters[16][16];
        size_t qcount = 0;
        int start_back = (ix > 55) ? (ix - 55) : 0;
        for (int k = ix - 1; k >= start_back; --k) {
            const char *s = rows[k];
            size_t found_q = 0;
            while (*s && found_q < 16) {
                if ((s[0] == 'Q' || s[0] == 'q') && s[1] >= '1' && s[1] <= '4' && s[2] == ' ') {
                    const char *yp = s + 3;
                    while (*yp == ' ') yp++;
                    if (yp[0] == '2' && yp[1] == '0' && isdigit((unsigned char)yp[2]) && isdigit((unsigned char)yp[3])) {
                        snprintf(quarters[found_q++], 16, "%.4s-Q%c", yp, s[1]);
                        s = yp + 4;
                        continue;
                    }
                }
                s++;
            }
            if (found_q >= 2) {
                qcount = found_q;
                break;
            }
        }

        double sales[16] = {0}, profits[16] = {0};
        size_t scount = 0, pcount = 0;
        size_t end_fwd = (size_t)ix + 13;
        if (end_fwd > rcount) end_fwd = rcount;
        for (size_t k = (size_t)ix + 1; k < end_fwd; ++k) {
            if (scount == 0 && strncasecmp_local(rows[k], "Net sales", 9)) {
                scount = extract_dollar_nums(rows[k], sales, 16);
            }
            if (pcount == 0 && strncasecmp_local(rows[k], "Operating income", 16)) {
                pcount = extract_dollar_nums(rows[k], profits, 16);
            }
        }

        if (qcount >= 2 && scount == qcount && pcount == qcount) {
            for (size_t k = 0; k < qcount && written < max_out; ++k) {
                strncpy(out[written].date, quarters[k], sizeof(out[written].date) - 1);
                out[written].sales = sales[k];
                out[written].profit = profits[k];
                out[written].margin = (sales[k] > 0.0) ? (profits[k] / sales[k] * 100.0) : 0.0;
                written++;
            }
        }
    }

    for (size_t i = 0; i < rcount; ++i) free(rows[i]);
    free(rows);
    return written;
}

#include "reflex_core.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *read_stdin_all(size_t *out_len) {
    size_t cap = 4096, len = 0;
    char *buf = (char *)malloc(cap);
    if (!buf) return NULL;
    size_t n;
    while ((n = fread(buf + len, 1, cap - len - 1, stdin)) > 0) {
        len += n;
        if (cap - len - 1 == 0) {
            cap *= 2;
            char *nb = (char *)realloc(buf, cap);
            if (!nb) { free(buf); return NULL; }
            buf = nb;
        }
    }
    buf[len] = '\0';
    if (out_len) *out_len = len;
    return buf;
}

static reflex_strategy_t parse_strategy(const char *s) {
    if (strcmp(s, "stock") == 0) return REFLEX_STRAT_STOCK;
    if (strcmp(s, "call") == 0) return REFLEX_STRAT_CALL;
    if (strcmp(s, "put") == 0) return REFLEX_STRAT_PUT;
    if (strcmp(s, "collar") == 0) return REFLEX_STRAT_COLLAR;
    if (strcmp(s, "coveredCall") == 0) return REFLEX_STRAT_COVERED_CALL;
    if (strcmp(s, "bullCall") == 0) return REFLEX_STRAT_BULL_CALL;
    if (strcmp(s, "bearPut") == 0) return REFLEX_STRAT_BEAR_PUT;
    if (strcmp(s, "straddle") == 0) return REFLEX_STRAT_STRADDLE;
    if (strcmp(s, "strangle") == 0) return REFLEX_STRAT_STRANGLE;
    return REFLEX_STRAT_COUNT;
}

static double parse_number(const char *value) {
    char *end;
    double parsed = strtod(value, &end);
    return value != end && !*end && isfinite(parsed) ? parsed : NAN;
}

static int64_t parse_quantity(const char *value) {
    double parsed = parse_number(value);
    return parsed >= 0 && parsed <= 1e9 && floor(parsed) == parsed ? (int64_t)parsed : -1;
}

static void print_limit(double value) {
    if (isfinite(value)) printf("%.15g", value);
    else printf("null");
}

static void print_json_escaped(const char *s) {
    putchar('"');
    for (const unsigned char *p = (const unsigned char *)s; *p; ++p) {
        if (*p == '"' || *p == '\\') { putchar('\\'); putchar(*p); }
        else if (*p == '\n') fputs("\\n", stdout);
        else if (*p == '\r') fputs("\\r", stdout);
        else if (*p == '\t') fputs("\\t", stdout);
        else putchar(*p);
    }
    putchar('"');
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr,
            "Usage: reflex_core_cli <command> [args...]\n"
            "Commands:\n"
            "  sha256                                      Hash stdin bytes to hex\n"
            "  plain                                       Strip HTML/entities from stdin\n"
            "  fred <series_id> <end_date> [op]            Parse FRED CSV from stdin (op: raw|yoy|mom|delta10|scale:<f>)\n"
            "  treasury-csv <end_date>                     Parse US Treasury CSV from stdin\n"
            "  treasury-xml <end_date>                     Parse US Treasury XML from stdin\n"
            "  occ <symbol> <day_iso>                      Parse OCC options CSV from stdin\n"
            "  cik <symbol>                                Lookup known SEC CIK\n"
            "  payoff <type> <equity> <budget> <spot> <shares> <contracts> <callK> <callP> <putK> <putP> <end> [shortK shortP]\n"
            "  aws                                         Parse Amazon IR AWS HTML from stdin\n"
            "  cloud <MSFT|GOOGL>                          Parse SEC 8-K cloud HTML from stdin\n");
        return 1;
    }

    const char *cmd = argv[1];

    if (strcmp(cmd, "sha256") == 0) {
        size_t len = 0;
        char *in = read_stdin_all(&len);
        if (!in) return 2;
        char hex[65];
        reflex_sha256_hex((const uint8_t *)in, len, hex);
        puts(hex);
        free(in);
        return 0;
    }

    if (strcmp(cmd, "plain") == 0) {
        size_t len = 0;
        char *in = read_stdin_all(&len);
        if (!in) return 2;
        char *out = (char *)malloc(len + 64);
        if (!out) { free(in); return 2; }
        reflex_html_plain(in, out, len + 64);
        puts(out);
        free(out);
        free(in);
        return 0;
    }

    if (strcmp(cmd, "cik") == 0 && argc >= 3) {
        char cik[11];
        if (!reflex_edgar_lookup_known(argv[2], cik)) return 1;
        puts(cik);
        return 0;
    }

    if (strcmp(cmd, "fred") == 0 && argc >= 4) {
        size_t len = 0;
        char *in = read_stdin_all(&len);
        if (!in) return 2;
        reflex_point_t *raw = (reflex_point_t *)calloc(4096, sizeof(reflex_point_t));
        reflex_point_t *proc = (reflex_point_t *)calloc(4096, sizeof(reflex_point_t));
        size_t n = reflex_parse_fred_csv(in, argv[2], argv[3], raw, 4096);
        size_t m = n;
        const reflex_point_t *src = raw;
        if (argc >= 5) {
            if (strcmp(argv[4], "yoy") == 0) {
                m = reflex_change_months(raw, n, 12, proc, 4096);
                src = proc;
            } else if (strcmp(argv[4], "mom") == 0) {
                m = reflex_change_months(raw, n, 1, proc, 4096);
                src = proc;
            } else if (strcmp(argv[4], "delta10") == 0) {
                m = reflex_delta10(raw, n, proc, 4096);
                src = proc;
            } else if (strncmp(argv[4], "scale:", 6) == 0) {
                double f = strtod(argv[4] + 6, NULL);
                m = reflex_scale_series(raw, n, f, proc, 4096);
                src = proc;
            }
        }
        putchar('[');
        for (size_t i = 0; i < m; ++i) {
            if (i > 0) putchar(',');
            printf("{\"date\":\"%s\",\"value\":%.6f}", src[i].date, reflex_round(src[i].value, 4));
        }
        puts("]");
        free(raw);
        free(proc);
        free(in);
        return 0;
    }

    if ((strcmp(cmd, "treasury-csv") == 0 || strcmp(cmd, "treasury-xml") == 0) && argc >= 3) {
        size_t len = 0;
        char *in = read_stdin_all(&len);
        if (!in) return 2;
        reflex_curve_row_t *rows = (reflex_curve_row_t *)calloc(1024, sizeof(reflex_curve_row_t));
        size_t n = (strcmp(cmd, "treasury-csv") == 0)
            ? reflex_parse_treasury_csv(in, argv[2], rows, 1024)
            : reflex_parse_treasury_xml(in, argv[2], rows, 1024);
        putchar('[');
        for (size_t i = 0; i < n; ++i) {
            if (i > 0) putchar(',');
            printf("{\"date\":\"%s\",\"two\":%.4f,\"ten\":%.4f,\"spread\":%d}",
                   rows[i].date, rows[i].two_yr, rows[i].ten_yr, rows[i].spread_bp);
        }
        puts("]");
        free(rows);
        free(in);
        return 0;
    }

    if (strcmp(cmd, "occ") == 0 && argc >= 4) {
        size_t len = 0;
        char *in = read_stdin_all(&len);
        if (!in) return 2;
        reflex_occ_result_t res;
        if (!reflex_parse_occ_csv(in, argv[2], argv[3], &res)) {
            printf("{\"valid\":false,\"error\":");
            print_json_escaped(res.error_msg);
            puts("}");
            free(in);
            return 0;
        }
        printf("{\"valid\":true,\"date\":\"%s\",\"call\":%lld,\"put\":%lld,\"pc\":%.6f}\n",
               res.date, (long long)res.call_vol, (long long)res.put_vol, res.pc_ratio);
        free(in);
        return 0;
    }

    if (strcmp(cmd, "payoff") == 0 && argc >= 13) {
        reflex_risk_t r;
        memset(&r, 0, sizeof(r));
        strncpy(r.symbol, "AMZN", sizeof(r.symbol) - 1);
        r.type = parse_strategy(argv[2]);
        r.equity = parse_number(argv[3]);
        r.stock_budget = parse_number(argv[4]);
        r.spot = parse_number(argv[5]);
        r.shares = parse_quantity(argv[6]);
        r.contracts = parse_quantity(argv[7]);
        r.call_k = parse_number(argv[8]);
        r.call_premium = parse_number(argv[9]);
        r.put_k = parse_number(argv[10]);
        r.put_premium = parse_number(argv[11]);
        double end_price = parse_number(argv[12]);
        if (argc == 15) {
            r.short_k = parse_number(argv[13]);
            r.short_premium = parse_number(argv[14]);
        }
        if ((argc != 13 && argc != 15) || !isfinite(end_price) || end_price < 0.0) {
            puts("{\"error\":\"请检查到期股价及参数数量。\"}");
            return 0;
        }

        const char *err = reflex_risk_validate(&r);
        if (err[0]) {
            printf("{\"error\":");
            print_json_escaped(err);
            puts("}");
            return 0;
        }
        reflex_payoff_t pf = reflex_payoff(&r, end_price);
        reflex_risk_stats_t st = reflex_risk_stats(&r);
        printf("{\"payoff\":{\"end\":%.4f,\"stock\":%.4f,\"options\":%.4f,\"total\":%.4f,\"share\":%.6f},"
               "\"stats\":{\"invested\":%.4f,\"premium\":%.4f,\"cash\":%.4f,\"maxLoss\":%.4f,"
               "\"equityOver\":%s,\"optionsOver\":%s,\"maxProfit\":",
               pf.end, pf.stock, pf.options, pf.total, pf.share,
               st.invested, st.premium, st.cash, st.max_loss,
               st.equity_over ? "true" : "false", st.options_over ? "true" : "false");
        print_limit(st.max_profit);
        printf(",\"breakEvens\":[");
        for (size_t index = 0; index < st.break_even_count; ++index) {
            if (index) putchar(',');
            putchar('[');
            print_limit(st.break_evens[index][0]);
            putchar(',');
            print_limit(st.break_evens[index][1]);
            putchar(']');
        }
        puts("]}}");
        return 0;
    }

    if (strcmp(cmd, "aws") == 0) {
        size_t len = 0;
        char *in = read_stdin_all(&len);
        if (!in) return 2;
        reflex_aws_quarter_t qs[16];
        size_t n = reflex_parse_aws_html(in, qs, 16);
        putchar('[');
        for (size_t i = 0; i < n; ++i) {
            if (i > 0) putchar(',');
            printf("{\"date\":\"%s\",\"sales\":%.4f,\"profit\":%.4f,\"margin\":%.4f}",
                   qs[i].date, qs[i].sales, qs[i].profit, qs[i].margin);
        }
        puts("]");
        free(in);
        return 0;
    }

    if (strcmp(cmd, "cloud") == 0 && argc >= 3) {
        size_t len = 0;
        char *in = read_stdin_all(&len);
        if (!in) return 2;
        reflex_cloud_series_t s;
        bool ok = reflex_parse_cloud_html(in, argv[2], &s);
        printf("{\"found\":%s,\"sales\":[", ok ? "true" : "false");
        for (size_t i = 0; i < s.sales_count; ++i) {
            if (i > 0) putchar(',');
            printf("{\"date\":\"%s\",\"value\":%.4f}", s.sales[i].date, s.sales[i].value);
        }
        printf("],\"profit\":[");
        for (size_t i = 0; i < s.profit_count; ++i) {
            if (i > 0) putchar(',');
            printf("{\"date\":\"%s\",\"value\":%.4f}", s.profit[i].date, s.profit[i].value);
        }
        puts("]}");
        reflex_cloud_series_free(&s);
        free(in);
        return 0;
    }

    fprintf(stderr, "Unknown command or missing arguments: %s\n", cmd);
    return 1;
}

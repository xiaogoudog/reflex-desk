#include "reflex_core.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static int approx(double a, double b, double eps) {
    return fabs(a - b) <= eps;
}

static void test_dates(void) {
    assert(reflex_iso_day_valid("2024-02-29") == true);
    assert(reflex_iso_day_valid("2025-02-29") == false);
    assert(reflex_iso_day_valid("2026-11-26") == true);
    assert(reflex_iso_day_valid("2026-13-01") == false);

    int64_t diff = 0;
    assert(reflex_days_between("2026-01-01", "2026-03-31", &diff) && diff == 89);

    char out[11];
    assert(reflex_next_day("2024-02-28", out) && strcmp(out, "2024-02-29") == 0);
    assert(reflex_next_day("2024-02-29", out) && strcmp(out, "2024-03-01") == 0);

    /* 2026-11-23 is Monday -> prior workday is Friday 2026-11-20 */
    assert(reflex_prior_workday("2026-11-23", out) && strcmp(out, "2026-11-20") == 0);
    /* 2026-11-20 is Friday -> next workday is Monday 2026-11-23 */
    assert(reflex_next_workday("2026-11-20", out) && strcmp(out, "2026-11-23") == 0);

    assert(reflex_shift_month("2026-01-01", 1, out) && strcmp(out, "2025-12-01") == 0);
    assert(reflex_shift_month("2026-03-01", 12, out) && strcmp(out, "2025-03-01") == 0);
    assert(reflex_parse_us_date("11/24/2026", out) && strcmp(out, "2026-11-24") == 0);
    assert(reflex_parse_us_date("2/5/2026", out) && strcmp(out, "2026-02-05") == 0);
    printf("[PASS] test_dates\n");
}

static void test_sha256(void) {
    char hex[65];
    reflex_sha256_hex((const uint8_t *)"", 0, hex);
    assert(strcmp(hex, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855") == 0);

    const char *msg = "abc";
    reflex_sha256_hex((const uint8_t *)msg, 3, hex);
    assert(strcmp(hex, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad") == 0);
    printf("[PASS] test_sha256\n");
}

static void test_parsers(void) {
    char plain[256];
    reflex_html_plain("<p>Hello&nbsp;<b>World</b> &amp; &#x41; &mdash; <![CDATA[OK]]></p>", plain, sizeof(plain));
    assert(strcmp(plain, "Hello World & A - OK") == 0);

    char tag_val[128];
    assert(reflex_xml_tag("<item><title>Fed &amp; FOMC</title></item>", "title", tag_val, sizeof(tag_val)));
    assert(strcmp(tag_val, "Fed & FOMC") == 0);

    double f = 0.0;
    assert(reflex_parse_frac("3-3/4", &f) && approx(f, 3.75, 1e-9));
    assert(reflex_parse_frac("4 1/4", &f) && approx(f, 4.25, 1e-9));
    assert(reflex_parse_frac("3.50", &f) && approx(f, 3.50, 1e-9));

    const char *fred_csv =
        "\xEF\xBB\xBF" "DATE,CPIAUCNS,UNRATE\n"
        "2025-01-01,310.0,4.0\n"
        "2025-02-01,311.5,.\n"
        "2026-01-01,319.3,4.2\n"
        "2026-12-01,999.0,9.9\n";
    reflex_point_t pts[16];
    size_t n = reflex_parse_fred_csv(fred_csv, "CPIAUCNS", "2026-11-26", pts, 16);
    assert(n == 3);
    assert(strcmp(pts[0].date, "2025-01-01") == 0 && approx(pts[0].value, 310.0, 1e-9));
    assert(strcmp(pts[2].date, "2026-01-01") == 0 && approx(pts[2].value, 319.3, 1e-9));

    reflex_point_t yoy[16];
    size_t yn = reflex_change_months(pts, n, 12, yoy, 16);
    assert(yn == 1);
    assert(strcmp(yoy[0].date, "2026-01-01") == 0);
    assert(approx(yoy[0].value, (319.3 / 310.0 - 1.0) * 100.0, 1e-6));

    const char *ust_csv =
        "\"Date\",\"1 Mo\",\"2 Yr\",\"10 Yr\"\n"
        "11/24/2026,4.50,4.63,4.91\n"
        "11/23/2026,4.51,4.63,4.92\n";
    reflex_curve_row_t crows[8];
    size_t cn = reflex_parse_treasury_csv(ust_csv, "2026-11-26", crows, 8);
    assert(cn == 2);
    assert(strcmp(crows[0].date, "2026-11-23") == 0 && crows[0].spread_bp == 29);
    assert(strcmp(crows[1].date, "2026-11-24") == 0 && crows[1].spread_bp == 28);

    const char *occ_csv =
        "quantity,underlying,symbol,actype,porc,exchange,actdate\n"
        "200,AMZN,AMZN,C,C,CBOE,11/24/2026\n"
        "100,AMZN,AMZN,M,P,CBOE,11/24/2026\n"
        "50,MSFT,MSFT,C,C,CBOE,11/24/2026\n";
    reflex_occ_result_t occ;
    assert(reflex_parse_occ_csv(occ_csv, "AMZN", "2026-11-24", &occ));
    assert(occ.valid && occ.call_vol == 100 && occ.put_vol == 50 && approx(occ.pc_ratio, 0.5, 1e-9));

    const char *aws_html =
        "<table>"
        "<tr><td>Segment</td><td>Q2 2026</td><td>Q3 2026</td></tr>"
        "<tr><td>AWS Segment:</td></tr>"
        "<tr><td>Net sales</td><td>$42,232</td><td>$45,984</td></tr>"
        "<tr><td>Operating income</td><td>$16,621</td><td>$17,773</td></tr>"
        "</table>";
    reflex_aws_quarter_t awsq[4];
    size_t an = reflex_parse_aws_html(aws_html, awsq, 4);
    assert(an == 2);
    assert(strcmp(awsq[0].date, "2026-Q2") == 0 && approx(awsq[0].sales, 422.32, 1e-6));
    assert(strcmp(awsq[1].date, "2026-Q3") == 0 && approx(awsq[1].profit, 177.73, 1e-6));

    const char *gcp_html =
        "<table>"
        "<tr><th colspan='3'>Three Months Ended September 30,</th></tr>"
        "<tr><th>Segment</th><th>2025</th><th>2026</th></tr>"
        "<tr><td>Revenues:</td></tr>"
        "<tr><td>Google Cloud</td><td>$11,353</td><td>$15,200</td></tr>"
        "<tr><td>Operating income (loss):</td></tr>"
        "<tr><td>Google Cloud</td><td>$1,947</td><td>$3,100</td></tr>"
        "</table>";
    reflex_cloud_series_t gcp;
    assert(reflex_parse_cloud_html(gcp_html, "GOOGL", &gcp));
    assert(gcp.sales_count == 2 && gcp.profit_count == 2);
    assert(strcmp(gcp.sales[0].date, "2025-09-30") == 0 && approx(gcp.sales[0].value, 113.53, 1e-6));
    assert(strcmp(gcp.profit[1].date, "2026-09-30") == 0 && approx(gcp.profit[1].value, 31.0, 1e-6));
    reflex_cloud_series_free(&gcp);

    printf("[PASS] test_parsers\n");
}

static void test_edgar(void) {
    char cik[11];
    assert(reflex_edgar_lookup_known("AMZN", cik) && strcmp(cik, "0001018724") == 0);
    assert(reflex_edgar_lookup_known("BRK.B", cik) && strcmp(cik, "0001067983") == 0);

    char url[256];
    assert(reflex_edgar_filing_url("0001018724", "0001018724-26-000012", "amzn-20260930.htm", url, sizeof(url)));
    assert(strcmp(url, "https://www.sec.gov/Archives/edgar/data/1018724/000101872426000012/amzn-20260930.htm") == 0);

    /* Q1 standalone, Q3 YTD (9m), FY 10-K (12m) -> derive Q4 = FY - 9m */
    reflex_xbrl_fact_t facts[3] = {
        {"2025-01-01", "2025-03-31", "2025-05-01", "10-Q", "0001-25-01", 100e8, false},
        {"2025-01-01", "2025-09-30", "2025-11-01", "10-Q", "0001-25-03", 320e8, false},
        {"2025-01-01", "2025-12-31", "2026-02-01", "10-K", "0001-26-01", 460e8, false},
    };
    reflex_xbrl_fact_t derived[8];
    size_t dn = reflex_edgar_derive_quarters(facts, 3, "2026-11-26", derived, 8);
    assert(dn == 2);
    assert(strcmp(derived[0].end, "2025-03-31") == 0 && !derived[0].derived && approx(derived[0].val, 100e8, 1.0));
    assert(strcmp(derived[1].end, "2025-12-31") == 0 && derived[1].derived &&
           strcmp(derived[1].start, "2025-10-01") == 0 && approx(derived[1].val, 140e8, 1.0));
    printf("[PASS] test_edgar\n");
}

static void test_risk_and_brier(void) {
    reflex_risk_t r = {
        .symbol = "AMZN",
        .equity = 100000.0,
        .stock_budget = 70.0,
        .spot = 200.0,
        .shares = 100,
        .type = REFLEX_STRAT_CALL,
        .contracts = 1,
        .call_k = 210.0,
        .call_premium = 8.0,
        .put_k = 185.0,
        .put_premium = 5.0,
        .move = -20.0
    };
    assert(strcmp(reflex_risk_validate(&r), "") == 0);
    assert(approx(reflex_option_cost(&r), 800.0, 1e-9));

    reflex_payoff_t pf = reflex_payoff(&r, 250.0);
    /* stock = 100*(250-200) = 5000; options = (250-210)*100 - 800 = 3200; total = 8200 */
    assert(approx(pf.stock, 5000.0, 1e-6));
    assert(approx(pf.options, 3200.0, 1e-6));
    assert(approx(pf.total, 8200.0, 1e-6));
    assert(approx(pf.share, 8.2, 1e-6));

    reflex_risk_stats_t st = reflex_risk_stats(&r);
    assert(approx(st.invested, 20000.0, 1e-6));
    assert(approx(st.premium, 800.0, 1e-6));
    assert(approx(st.cash, 79200.0, 1e-6));
    assert(approx(st.max_loss, 20800.0, 1e-6));
    assert(!st.equity_over && !st.options_over);

    reflex_thesis_score_t ts[3] = {{60.0, 1}, {20.0, 0}, {50.0, -1}};
    double bs = 0.0;
    assert(reflex_brier_score(ts, 3, &bs));
    /* ((0.6-1)^2 + (0.2-0)^2) / 2 = (0.16 + 0.04) / 2 = 0.10 */
    assert(approx(bs, 0.10, 1e-9));

    const char *days[2] = {"2026-11-20", "2026-11-24"};
    char next_d[11];
    bool due = false;
    assert(reflex_recall_next_day(days, 2, "2026-11-26", next_d, &due));
    assert(strcmp(next_d, "2026-11-27") == 0 && !due);
    printf("[PASS] test_risk_and_brier\n");
}

static void test_archive(void) {
    reflex_observation_t obs[2] = {
        {"cpi-yoy@2026-02-01", "2026-02-01", "CPI 同比", "%", "2.8", "https://fred.stlouisfed.org/series/CPIAUCNS", "FRED"},
        {"cpi-yoy@2026-01-01", "2026-01-01", "CPI 同比", "%", "3.0", "https://fred.stlouisfed.org/series/CPIAUCNS", "FRED"},
    };
    reflex_archive_sort(obs, 2);
    assert(strcmp(obs[0].period, "2026-01-01") == 0);

    char hash[65];
    reflex_archive_hash(obs, 2, hash);
    assert(strlen(hash) == 64);

    reflex_reading_kv_t prev[1] = {{"cpi-yoy@2026-01-01", "2.9"}};
    reflex_change_t ch[4];
    size_t cn = reflex_archive_diff(obs, 2, prev, 1, ch, 4);
    assert(cn == 2);
    assert(ch[0].is_revision && strcmp(ch[0].previous, "2.9") == 0);
    assert(!ch[1].is_revision);
    printf("[PASS] test_archive\n");
}

int main(void) {
    test_dates();
    test_sha256();
    test_parsers();
    test_edgar();
    test_risk_and_brier();
    test_archive();
    printf("All C11 reflex_core unit tests passed!\n");
    return 0;
}

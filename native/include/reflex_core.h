#ifndef REFLEX_CORE_H
#define REFLEX_CORE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* =========================================================================
 * 1. Date & Calendar Engine (date_util.c)
 * ========================================================================= */

bool reflex_iso_day_valid(const char *s);
int64_t reflex_days_from_civil(int y, unsigned m, unsigned d);
void reflex_civil_from_days(int64_t z, int *y, unsigned *m, unsigned *d);
bool reflex_days_between(const char *start_iso, const char *end_iso, int64_t *out_days);
bool reflex_add_days(const char *iso, int64_t delta, char out[11]);
bool reflex_next_day(const char *iso, char out[11]);
bool reflex_prior_workday(const char *iso, char out[11]);
bool reflex_next_workday(const char *iso, char out[11]);
bool reflex_shift_month(const char *iso, int lag_months, char out[11]);
bool reflex_parse_us_date(const char *us_date, char out[11]);

/* =========================================================================
 * 2. SHA-256 Engine (sha256.c)
 * ========================================================================= */

typedef struct {
    uint32_t state[8];
    uint64_t bitlen;
    uint8_t data[64];
    size_t datalen;
} reflex_sha256_ctx_t;

void reflex_sha256_init(reflex_sha256_ctx_t *ctx);
void reflex_sha256_update(reflex_sha256_ctx_t *ctx, const uint8_t *data, size_t len);
void reflex_sha256_final(reflex_sha256_ctx_t *ctx, uint8_t hash[32]);
void reflex_sha256_hex(const uint8_t *data, size_t len, char out_hex[65]);

/* =========================================================================
 * 3. Text, HTML, XML, RSS, CSV Parsers (text_parser.c)
 * ========================================================================= */

size_t reflex_html_plain(const char *src, char *dst, size_t dst_size);
bool reflex_xml_tag(const char *xml, const char *tag_name, char *dst, size_t dst_size);
bool reflex_parse_frac(const char *s, double *out_val);

typedef struct {
    char date[11];
    double value;
    bool has_value;
} reflex_point_t;

typedef struct {
    char date[11];
    double two_yr;
    double ten_yr;
    int spread_bp;
} reflex_curve_row_t;

typedef struct {
    char date[11];
    int64_t call_vol;
    int64_t put_vol;
    double pc_ratio;
    bool valid;
    char error_msg[128];
} reflex_occ_result_t;

typedef struct {
    char title[512];
    char url[512];
    char pub_date[64];
} reflex_rss_item_t;

typedef struct {
    char date[11];
    double value;
} reflex_cloud_point_t;

typedef struct {
    reflex_cloud_point_t *sales;
    size_t sales_count;
    reflex_cloud_point_t *profit;
    size_t profit_count;
} reflex_cloud_series_t;

typedef struct {
    char date[16]; /* YYYY-QN */
    double sales;
    double profit;
    double margin;
} reflex_aws_quarter_t;

size_t reflex_parse_fred_csv(
    const char *csv,
    const char *series_id,
    const char *end_date_iso,
    reflex_point_t *out,
    size_t max_out
);

size_t reflex_parse_treasury_csv(
    const char *csv,
    const char *end_date_iso,
    reflex_curve_row_t *out,
    size_t max_out
);

size_t reflex_parse_treasury_xml(
    const char *xml,
    const char *end_date_iso,
    reflex_curve_row_t *out,
    size_t max_out
);

bool reflex_parse_occ_csv(
    const char *csv,
    const char *symbol,
    const char *target_day_iso,
    reflex_occ_result_t *out
);

size_t reflex_parse_rss(
    const char *xml,
    const char *expected_host,
    reflex_rss_item_t *out,
    size_t max_out
);

bool reflex_parse_cloud_html(
    const char *html,
    const char *symbol,
    reflex_cloud_series_t *out
);
void reflex_cloud_series_free(reflex_cloud_series_t *s);

size_t reflex_parse_aws_html(
    const char *html,
    reflex_aws_quarter_t *out,
    size_t max_out
);

/* =========================================================================
 * 4. Time-Series & Indicator Math Engine (metrics.c)
 * ========================================================================= */

double reflex_round(double v, int decimals);

size_t reflex_change_months(
    const reflex_point_t *in,
    size_t in_count,
    int lag_months,
    reflex_point_t *out,
    size_t max_out
);

size_t reflex_delta10(
    const reflex_point_t *in,
    size_t in_count,
    reflex_point_t *out,
    size_t max_out
);

size_t reflex_scale_series(
    const reflex_point_t *in,
    size_t in_count,
    double factor,
    reflex_point_t *out,
    size_t max_out
);

size_t reflex_finalize_history(
    const reflex_point_t *in,
    size_t in_count,
    size_t max_keep,
    reflex_point_t *out
);

/* =========================================================================
 * 5. SEC EDGAR XBRL Quarterly Derivation Engine (edgar.c)
 * ========================================================================= */

typedef struct {
    char start[11];
    char end[11];
    char filed[11];
    char form[16];
    char accn[32];
    double val;
    bool derived;
} reflex_xbrl_fact_t;

bool reflex_edgar_lookup_known(const char *symbol, char cik_out[11]);
bool reflex_edgar_filing_url(
    const char *cik,
    const char *accn,
    const char *document,
    char *out,
    size_t out_size
);

size_t reflex_edgar_derive_quarters(
    const reflex_xbrl_fact_t *facts,
    size_t fact_count,
    const char *asof_iso,
    reflex_xbrl_fact_t *out,
    size_t max_out
);

size_t reflex_edgar_combine_ratio(
    const reflex_xbrl_fact_t *num,
    size_t num_count,
    const reflex_xbrl_fact_t *den,
    size_t den_count,
    double scale,
    reflex_xbrl_fact_t *out,
    size_t max_out
);

size_t reflex_edgar_combine_diff(
    const reflex_xbrl_fact_t *a,
    size_t a_count,
    const reflex_xbrl_fact_t *b,
    size_t b_count,
    reflex_xbrl_fact_t *out,
    size_t max_out
);

/* =========================================================================
 * 6. Reflexivity Risk, Payoff, Brier & Recall Engine (risk_model.c)
 * ========================================================================= */

typedef enum {
    REFLEX_STRAT_STOCK = 0,
    REFLEX_STRAT_CALL = 1,
    REFLEX_STRAT_PUT = 2,
    REFLEX_STRAT_COLLAR = 3,
    REFLEX_STRAT_COVERED_CALL,
    REFLEX_STRAT_BULL_CALL,
    REFLEX_STRAT_BEAR_PUT,
    REFLEX_STRAT_STRADDLE,
    REFLEX_STRAT_STRANGLE,
    REFLEX_STRAT_COUNT
} reflex_strategy_t;

typedef struct {
    char symbol[16];
    double equity;
    double stock_budget;
    double spot;
    int64_t shares;
    reflex_strategy_t type;
    int64_t contracts;
    double call_k;
    double call_premium;
    double put_k;
    double put_premium;
    double move;
    double short_k;
    double short_premium;
} reflex_risk_t;

typedef struct {
    double end;
    double stock;
    double options;
    double total;
    double share;
} reflex_payoff_t;

typedef struct {
    double invested;
    double premium;
    double cash;
    double max_loss;
    bool equity_over;
    bool options_over;
    double max_profit;
    size_t break_even_count;
    double break_evens[2][2];
} reflex_risk_stats_t;

const char *reflex_risk_validate(const reflex_risk_t *r);
double reflex_option_cost(const reflex_risk_t *r);
reflex_payoff_t reflex_payoff(const reflex_risk_t *r, double end_price);
reflex_risk_stats_t reflex_risk_stats(const reflex_risk_t *r);

typedef struct {
    double prob;     /* 0..100 */
    int result;      /* 1 = yes, 0 = no, -1 = pending/void */
} reflex_thesis_score_t;

bool reflex_brier_score(
    const reflex_thesis_score_t *theses,
    size_t count,
    double *out_brier
);

bool reflex_recall_next_day(
    const char **unique_sorted_days,
    size_t day_count,
    const char *today_iso,
    char out_next_day[11],
    bool *out_due
);

/* =========================================================================
 * 7. Observation Archive & Diff Engine (archive.c)
 * ========================================================================= */

typedef struct {
    char item[160];
    char period[32];
    char label[128];
    char unit[32];
    char reading[256];
    char source[512];
    char provider[64];
} reflex_observation_t;

typedef struct {
    char item[160];
    char reading[256];
} reflex_reading_kv_t;

typedef struct {
    reflex_observation_t obs;
    bool is_revision;
    char previous[256];
} reflex_change_t;

void reflex_archive_sort(reflex_observation_t *rows, size_t count);
void reflex_archive_hash(const reflex_observation_t *sorted_rows, size_t count, char out_hex[65]);
size_t reflex_archive_diff(
    const reflex_observation_t *sorted_rows,
    size_t row_count,
    const reflex_reading_kv_t *prev_readings,
    size_t prev_count,
    reflex_change_t *out_changes,
    size_t max_changes
);

#ifdef __cplusplus
}
#endif

#endif /* REFLEX_CORE_H */

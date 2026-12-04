#include "desk.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef enum { LEVEL, YOY, MOM, DELTA, LOW, HIGH } Operation;
typedef struct {
    const char *feed, *fred, *id, *name, *unit, *frequency, *description;
    Operation op;
    double scale;
} Series;
static const Series catalog[] = {
#include "series_definitions.inc"
};
#define MAX_OBS 2048
typedef struct {
    Desk *app;
    const Series *series;
    const char *day;
    reflex_point_t *points;
    size_t n;
    Error error;
} Download;
static void *download(void *arg) {
    Download *d = arg;
    char url[200];
    int years = !strcmp(d->series->feed, "growth") ? 4 : 3;
    snprintf(url, sizeof url, "https://fred.stlouisfed.org/graph/fredgraph.csv?id=%s&cosd=%d-01-01",
             d->series->fred, atoi(d->day) - years);
    char *csv = get_text(d->app, url, &d->error);
    if (csv) {
        d->points = calloc(MAX_OBS, sizeof *d->points);
        if (d->points)
            d->n = reflex_parse_fred_csv(csv, d->series->fred, d->day, d->points, MAX_OBS);
        free(csv);
    }
    return NULL;
}
static void rate_range(json_t *data, Download *low, Download *high, const char *url) {
    json_auto_t *points = json_array();
    size_t l = 0, h = 0;
    double prev_lo = -1, prev_hi = -1;
    json_auto_t *last = NULL;
    while (l < low->n && h < high->n) {
        reflex_point_t *a = low->points + l, *b = high->points + h;
        int c = strcmp(a->date, b->date);
        if (c < 0) {
            l++;
            continue;
        }
        if (c > 0) {
            h++;
            continue;
        }
        json_t *p = point(a->date, b->value, url);
        SET(p, "display", json_sprintf("%.2f–%.2f", a->value, b->value));
        ADD(points, p);
        json_decref(last);
        last = json_pack("{s:s,s:s,s:f,s:f,s:s,s:b}", "kind", "fed", "date", a->date, "low", a->value, "high",
                         b->value, "source", url, "automatic", 1);
        if (prev_lo != a->value || prev_hi != b->value)
            json_array_append(FIELD(data, "legacy"), last);
        prev_lo = a->value;
        prev_hi = b->value;
        l++;
        h++;
    }
    json_t *legacy = FIELD(data, "legacy");
    size_t n = json_array_size(legacy);
    if (last && n && strcmp(field(ITEM(legacy, n - 1), "date"), field(last, "date")))
        json_array_append(legacy, last);
    const Series *s = high->series;
    add_metric(data, s->id, s->name, s->unit, "FRED", s->frequency, s->description, url, points);
}
json_t *fetch_series(Desk *app, const char *id, json_t *previous, Error *e) {
    char day[11];
    market_day(day);
    Download work[8] = {0};
    pthread_t threads[8];
    bool started[8] = {0};
    size_t n = 0;
    for (size_t i = 0; i < COUNT(catalog); i++) {
        if (strcmp(catalog[i].feed, id))
            continue;
        if (n >= COUNT(work))
            break;
        work[n] = (Download){.app = app, .series = &catalog[i], .day = day};
        started[n] = pthread_create(&threads[n], NULL, download, &work[n]) == 0;
        if (!started[n])
            download(&work[n]);
        n++;
    }
    for (size_t i = 0; i < n; i++)
        if (started[i])
            pthread_join(threads[i], NULL);
    json_auto_t *data = payload(), *missing = json_array();
    Download *low = NULL;
    size_t good = 0;
    for (size_t i = 0; i < n; i++) {
        Download *d = work + i;
        const Series *s = d->series;
        char url[150];
        snprintf(url, sizeof url, "https://fred.stlouisfed.org/series/%s", s->fred);
        if (s->op == LOW) {
            low = d;
            continue;
        }
        if (s->op == HIGH && low)
            rate_range(data, low, d, url);
        else if (d->n) {
            reflex_point_t *out = calloc(d->n, sizeof *out);
            size_t count = 0;
            if (out) {
                if (s->op == YOY || s->op == MOM)
                    count = reflex_change_months(d->points, d->n, s->op == YOY ? 12 : 1, out, d->n);
                else if (s->op == DELTA)
                    count = reflex_delta10(d->points, d->n, out, d->n);
                else
                    count = reflex_scale_series(d->points, d->n, s->scale, out, d->n);
            }
            json_auto_t *points = json_array();
            for (size_t j = count > 60 ? count - 60 : 0; j < count; j++)
                ADD(points, point(out[j].date, out[j].value, url));
            free(out);
            add_metric(data, s->id, s->name, s->unit, "FRED", s->frequency, s->description, url, points);
        }
        if (find_metric(data, s->id)) {
            good++;
            continue;
        }
        ADD(missing, json_string(s->name));
        json_t *prior = find_metric(previous, s->id);
        if (prior)
            json_array_append(FIELD(data, "metrics"), prior);
        if (s->op == HIGH && FIELD(previous, "legacy"))
            json_object_set(data, "legacy", FIELD(previous, "legacy"));
    }
    for (size_t i = 0; i < n; i++)
        free(work[i].points);
    if (!good) {
        fail(e, "本次未取得可核验的 FRED 数据");
        return NULL;
    }
    json_object_set(data, "missing", missing);
    if (json_array_size(missing))
        SET(data, "note", json_string("部分序列暂缺，已保留上次成功的读数。"));
    return json_incref(data);
}

/*
 * The operations of bench.c with mpdecimal (libmpdec), on the same data,
 * for the comparison in README.md. Needs libmpdec installed:
 *
 *     make bench-mpdec
 *
 * The mpd_t values are allocated once and reused, so the loops do not
 * allocate, except to_str (mpd_to_sci returns a malloc'd string) and the
 * last line, which makes a new result each time. Context: 38 digits, which
 * keeps add/sub/mul of these values exact; rounding to a scale is a
 * rescale after the operation, as with Python's quantize().
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <mpdecimal.h>
#include "sdec.h"

#define N 4096
#define ROUNDS 2000

static mpd_t *price[N], *amount[N], *quote[N], *rate[N], *bal[N];
static char str[N][32];
static volatile long sink;

static double now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec * 1e-9;
}

#define BENCH(name, body)                                                   \
    do {                                                                    \
        long acc = 0;                                                       \
        double t0 = now();                                                  \
        for (int k = 0; k < ROUNDS; k++)                                    \
            for (int i = 0; i < N; i++) {                                   \
                int j = (i + k) & (N - 1);                                  \
                (void)j;                                                    \
                body;                                                       \
            }                                                               \
        double t = now() - t0;                                              \
        sink = acc;                                                         \
        printf("%-40s %6.2f ns\n", name, t * 1e9 / ((double)N * ROUNDS));   \
    } while (0)

static mpd_t *to_mpd(dec_t d)
{
    mpd_context_t c;
    uint32_t st = 0;
    mpd_maxcontext(&c);
    mpd_t *m = mpd_qnew();
    mpd_qset_string(m, dec_str(d, false), &c, &st);
    return m;
}

/* the mpd_t as a string in sdec's form */
static int same(const mpd_t *m, dec_t d)
{
    char *s = mpd_to_sci(m, 0);
    int eq = strcmp(s, dec_str(d, false)) == 0;
    mpd_free(s);
    return eq;
}

int main(void)
{
    dec_t dp[N], da[N], dq[N], dr[N];
    srand(42);
    for (int i = 0; i < N; i++) {           /* the data of bench.c */
        long p = 1 + rand() % 10000000;
        long a = 1 + ((long)rand() * 1000 + rand() % 1000) % 1000000000;
        dec_t db;
        dec_make(&dp[i], p, 2);
        dec_make(&da[i], a, 6);
        dec_mul(&dq[i], dp[i], da[i], 8, DEC_ROUND_DOWN);
        dec_make(&dr[i], 10 + rand() % 30, 4);
        dec_make(&db, (int64_t)rand() * 1000, 8);
        dec_to_str(str[i], sizeof(str[i]), dq[i], false);
        price[i] = to_mpd(dp[i]);
        amount[i] = to_mpd(da[i]);
        quote[i] = to_mpd(dq[i]);
        rate[i] = to_mpd(dr[i]);
        bal[i] = to_mpd(db);
    }

    mpd_context_t ctx;
    mpd_maxcontext(&ctx);
    ctx.prec = 38;
    mpd_t *r = mpd_qnew(), *t = mpd_qnew();
    uint32_t st = 0;

    BENCH("add, same scale", { mpd_qadd(r, bal[i], quote[j], &ctx, &st); acc += r->digits; });
    BENCH("cmp, same scale", { acc += mpd_qcmp(bal[i], quote[j], &st); });
    BENCH("add, scales 2 and 6", { mpd_qadd(r, price[i], amount[j], &ctx, &st); acc += r->digits; });
    BENCH("mul price(2) x amount(6) -> 8, exact", { mpd_qmul(r, price[i], amount[j], &ctx, &st); acc += r->digits; });
    ctx.round = MPD_ROUND_UP;
    BENCH("mul quote(8) x rate(4) -> 8, UP", { mpd_qmul(t, quote[i], rate[j], &ctx, &st); mpd_qrescale(r, t, -8, &ctx, &st); acc += r->digits; });
    ctx.round = MPD_ROUND_HALF_EVEN;
    BENCH("mul price(2) x amount(6) -> 4, HALF_EVEN", { mpd_qmul(t, price[i], amount[j], &ctx, &st); mpd_qrescale(r, t, -4, &ctx, &st); acc += r->digits; });
    ctx.round = MPD_ROUND_DOWN;     /* DOWN to 38 digits, then DOWN to the scale: exact truncation */
    BENCH("div quote(8) / amount(6) -> 2, DOWN", { mpd_qdiv(t, quote[i], amount[j], &ctx, &st); mpd_qrescale(r, t, -2, &ctx, &st); acc += r->digits; });
    BENCH("div quote(8) / amount(6) -> 8, DOWN", { mpd_qdiv(t, quote[i], amount[j], &ctx, &st); mpd_qrescale(r, t, -8, &ctx, &st); acc += r->digits; });
    BENCH("rescale 8 -> 2, DOWN", { mpd_qrescale(r, quote[i], -2, &ctx, &st); acc += r->digits; });
    BENCH("rescale 2 -> 8", { mpd_qrescale(r, price[i], -8, &ctx, &st); acc += r->digits; });
    BENCH("to_str (8 decimals)", { char *s = mpd_to_sci(quote[i], 0); acc += s[0]; mpd_free(s); });
    BENCH("from_str (8 decimals)", { mpd_qset_string(r, str[i], &ctx, &st); acc += r->digits; });
    BENCH("mul exact, new result (qnew/del)", { mpd_t *x = mpd_qnew(); mpd_qmul(x, price[i], amount[j], &ctx, &st); acc += x->digits; mpd_del(x); });

    /* the two give the same answers */
    int differ = 0;
    for (int i = 0; i < N; i++) {
        int j = (i * 7 + 3) & (N - 1);
        dec_t x;
        ctx.round = MPD_ROUND_UP;
        mpd_qmul(t, quote[i], rate[j], &ctx, &st);
        mpd_qrescale(r, t, -8, &ctx, &st);
        dec_mul(&x, dq[i], dr[j], 8, DEC_ROUND_UP);
        differ += !same(r, x);
        ctx.round = MPD_ROUND_DOWN;
        mpd_qdiv(t, quote[i], amount[j], &ctx, &st);
        mpd_qrescale(r, t, -8, &ctx, &st);
        dec_div(&x, dq[i], da[j], 8, DEC_ROUND_DOWN);
        differ += !same(r, x);
    }
    printf("results %s sdec's\n", differ ? "DIFFER from" : "same as");
    printf("mpdecimal %s: sizeof(mpd_t) %zu, coefficient of a small value %lld bytes on the heap\n",
           mpd_version(), sizeof(mpd_t), (long long)price[0]->alloc * (long long)sizeof(mpd_uint_t));
    return differ != 0;
}

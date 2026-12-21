/*
 * Randomness and continuous signals: Strudel's signal.mjs, in integers.
 *
 * Strudel's random numbers come from the time: xorwise(trunc(frac(t / 300) x 2^29)).
 * Here they are computed exactly from the rational time. JavaScript divides doubles: its
 * t / 300 x 2^29 is off by up to about |t| / 300 x 2^-23, while the exact one is a whole
 * number or at least 1 / (75 m) from one, m the odd part of t's denominator. So the two
 * agree while m |t| < 2^25: m up to ~33000 at cycle 1000, up to 33 at cycle 1,000,000
 * (halves, quarters, triplets, fifths all agree there).
 *
 * A signal (Strudel's signal(f)) answers a query with one hap with no whole, its part the
 * query span, its value f(span begin). Values are fractions with denominator 65536,
 * rounded to the nearest; sine and perlin are computed in fixed point.
 */
#include "sp_int.h"
#include "rat.h"

static const sp_time ONE = {1, 1};

/* ---- Strudel's random numbers ---- */

static uint32_t sra(uint32_t x, int k)   /* JavaScript's x >> k on int32: arithmetic */
{
    return (x >> k) | ((x & 0x80000000u) ? ~(0xffffffffu >> k) : 0);
}

uint32_t xorwise(uint32_t x)
{
    uint32_t a = (x << 13) ^ x;
    uint32_t b = sra(a, 17) ^ a;
    return (b << 5) ^ b;
}

/* floor(r / d x 2^bits), for 0 <= r < d < 2^63: long division, a bit at a time */
static uint64_t frac_bits(uint64_t r, uint64_t d, int bits)
{
    uint64_t q = 0;
    for (int i = 0; i < bits; i++) {
        r <<= 1;
        q <<= 1;
        if (r >= d) { r -= d; q |= 1; }
    }
    return q;
}

static uint64_t mag(int64_t x) { return x < 0 ? (uint64_t)0 - (uint64_t)x : (uint64_t)x; }

int32_t time_to_int_seed(sp_time t, int *err)
{
    /* |t| / 300 = I / 300 + r / den; its fraction is ((I mod 300) den + r) / (300 den) */
    uint64_t a = mag(t.num), den = (uint64_t)t.den;
    if (t.den <= 0 || den > (uint64_t)INT64_MAX / 300) {
        *err = 1;
        return 0;
    }
    uint64_t m = frac_bits((a / den) % 300 * den + a % den, 300 * den, 29);
    int32_t seed = t.num < 0 ? -(int32_t)m : (int32_t)m;   /* trunc keeps the sign */
    return (int32_t)xorwise((uint32_t)seed);
}

sp_time int_seed_to_rand(int32_t seed)
{
    int e = 0;
    return rat(seed % 536870912, 536870912, &e);   /* C's % keeps the sign, as JavaScript's */
}

sp_time time_to_rand(sp_time t, int *err)
{
    sp_time r = int_seed_to_rand(time_to_int_seed(t, err));
    if (r.num < 0) r.num = -r.num;
    return r;
}

/* ---- fixed point ---- */

static sp_time q16(int64_t x)   /* x / 65536 */
{
    int e = 0;
    return rat(x, SIG_ONE, &e);
}

/* x / 2^k rounded to the nearest (halves away from zero), k >= 1 */
static int64_t round_shift(int64_t x, int k)
{
    uint64_t m = (mag(x) + ((uint64_t)1 << (k - 1))) >> k;
    return x < 0 ? -(int64_t)m : (int64_t)m;
}

static int64_t mulq(int64_t a, int64_t b, int k) { return a * b / ((int64_t)1 << k); }   /* Qk x Qk */

/* r / den in 65536ths, for |r| < den, rounded to the nearest */
static int64_t ratio_q16(int64_t r, int64_t den)
{
    int64_t m = (int64_t)((frac_bits(mag(r), (uint64_t)den, 17) + 1) >> 1);
    return r < 0 ? -m : m;
}

static int64_t floor_mod(int64_t num, int64_t den)   /* in [0, den) */
{
    int64_t r = num % den;
    return r < 0 ? r + den : r;
}

/* sin(pi/2 z) for z in [0, 1], both Q30: its Taylor series to z^11 (error under 6e-8) */
static int64_t quarter_sine(int64_t z)
{
    static const int64_t c[6] = {1686629713, -693598668, 85569306, -5026995, 172272, -3864};
    int64_t z2 = mulq(z, z, 30), acc = c[5];
    for (int i = 4; i >= 0; i--) acc = mulq(acc, z2, 30) + c[i];
    return mulq(acc, z, 30);
}

/* sine = (sin(2 pi t) + 1) / 2 */
static int64_t sine_q16(sp_time t)
{
    uint64_t ph = frac_bits((uint64_t)floor_mod(t.num, t.den), (uint64_t)t.den, 32);   /* Q32 phase */
    int64_t z = (int64_t)(ph & 0x3fffffff), quarter = (int64_t)1 << 30, s;
    switch (ph >> 30) {
    case 0: s = quarter_sine(z); break;
    case 1: s = quarter_sine(quarter - z); break;
    case 2: s = -quarter_sine(z); break;
    default: s = -quarter_sine(quarter - z); break;
    }
    int64_t v = round_shift(s + quarter, 15);   /* (s + 1) / 2, Q30 -> Q16 */
    return v < 0 ? 0 : v > SIG_ONE ? SIG_ONE : v;
}

/* rand at t as Q29 */
static int64_t rand_q29(sp_time t, int *err)
{
    sp_time r = time_to_rand(t, err);
    return r.num * (536870912 / r.den);
}

/* perlin: a + smootherStep(t - floor t) (b - a), a and b rand at floor t and floor t + 1 */
static int64_t perlin_q16(sp_time t, int *err)
{
    sp_time ta = rat_floor(t);
    int64_t a = rand_q29(ta, err), b = rand_q29(rat_add(ta, ONE, err), err);
    int64_t x = (int64_t)frac_bits((uint64_t)floor_mod(t.num, t.den), (uint64_t)t.den, 28);   /* Q28 */
    int64_t h = mulq(6 * x - ((int64_t)15 << 28), x, 28) + ((int64_t)10 << 28);   /* 6x^2 - 15x + 10 */
    int64_t s = mulq(h, mulq(mulq(x, x, 28), x, 28), 28);                         /* x^3 h */
    return round_shift(a + mulq(s, b - a, 28), 13);                               /* Q29 -> Q16 */
}

/* the value of signal sig at t, in 65536ths */
static int64_t signal_q16(int sig, sp_time t, int *err)
{
    int64_t r = t.num % t.den;   /* t % 1, as JavaScript: the sign of t */
    switch (sig) {
    case SIG_SINE: return sine_q16(t);
    case SIG_SAW: return ratio_q16(r, t.den);
    case SIG_ISAW: return SIG_ONE - ratio_q16(r, t.den);
    case SIG_SQUARE:   /* floor((t * 2) % 2) = floor(2 r / den), 2 r / den in (-2, 2) */
        if (r >= 0) return mag(r) >= (uint64_t)t.den - mag(r) ? SIG_ONE : 0;
        return mag(r) <= (uint64_t)t.den - mag(r) ? -SIG_ONE : -2 * SIG_ONE;
    case SIG_RAND: return round_shift(rand_q29(t, err), 13);
    default: return perlin_q16(t, err);   /* SIG_PERLIN */
    }
}

/* ---- builders ---- */

static node_t with_kids(sp_part *p, uint8_t kind, const node_t *kids, uint16_t n, uint32_t payload)
{
    for (uint16_t i = 0; i < n; i++)
        if (!kids[i]) return 0;
    node_t r = node_new(p, kind, n, payload);
    if (r)
        for (uint16_t i = 0; i < n; i++) node_at(p, r)->kid[i] = kids[i];
    return r;
}

node_t n_signal(sp_part *p, int sig)
{
    if (sig == SIG_COSINE) {   /* sine._early(1/4) */
        node_t quarter = n_pure_with(p, 0, V_NUM, (sp_time){1, 4});
        return quarter ? n_early(p, quarter, n_signal(p, SIG_SINE)) : 0;
    }
    if (sig == SIG_TRI) {      /* fastcat(saw, isaw) */
        node_t k[2] = {n_signal(p, SIG_SAW), n_signal(p, SIG_ISAW)};
        return k[0] && k[1] ? n_fastcat(p, k, 2) : 0;
    }
    if (sig < 0 || sig > SIG_PERLIN) return 0;
    node_t n = node_new(p, N_SIGNAL, 0, 8);
    if (n) *(uint8_t *)node_payload(node_at(p, n)) = (uint8_t)sig;
    return n;
}

typedef struct { sp_time initial; uint32_t index; int32_t min, max, step; } slider_pay;

node_t n_slider(sp_part *p, sp_time initial, int32_t min, int32_t max, int32_t step)
{
    node_t n = node_new(p, N_SLIDER, 0, sizeof(slider_pay));
    if (!n) return 0;
    slider_pay *s = node_payload(node_at(p, n));
    s->initial = initial;
    s->index = 0;
    s->min = min;
    s->max = max;
    s->step = step;
    return n;
}

void slider_bind(sp_part *p, node_t n, uint32_t index)
{
    slider_pay *s = node_payload(node_at(p, n));
    s->index = index;
    p->slider[index] = s->initial;
    p->slider_min[index] = s->min;
    p->slider_max[index] = s->max;
    p->slider_step[index] = s->step;
}

/* pure(1).withValue(() => slider).innerJoin(): one pure hap per cycle of the span */
static SP_NOINLINE haps_t q_slider(qctx_t *q, const node_hdr *h, span_t s)
{
    const slider_pay *sl = node_payload((node_hdr *)h);
    haps_t r = {scratch_mark(), 0};
    const value_t *v = val_with(q, 0, h->aux ? h->aux : V_NUM, q->p->slider[sl->index]);
    if (!v) return r;
    return pure_haps(q, v, s);
}

node_t n_irand(sp_part *p, node_t n) { return with_kids(p, N_IRAND, &n, 1, 0); }

node_t n_range(sp_part *p, node_t min, node_t max, node_t pat)
{
    node_t k[3] = {min, max, pat};
    return with_kids(p, N_RANGE, k, 3, 0);
}

/* pat.struct(pure(true)._fast(rate)) */
node_t n_segment(sp_part *p, node_t rate, node_t pat)
{
    node_t t = n_pure_with(p, 0, V_NUM, ONE);
    node_t k[2] = {t ? n_fast(p, rate, t) : 0, pat};
    return with_kids(p, N_SEGMENT, k, 2, 0);
}

typedef struct { uint32_t seed, below; } degrade_t;   /* N_DEGRADE's payload */

static node_t degrade(sp_part *p, node_t amount, node_t pat, uint32_t seed, uint32_t below)
{
    node_t k[2] = {amount, pat};
    node_t n = with_kids(p, N_DEGRADE, k, 2, sizeof(degrade_t));
    if (n) *(degrade_t *)node_payload(node_at(p, n)) = (degrade_t){seed, below};
    return n;
}

node_t n_degrade(sp_part *p, node_t amount, node_t pat, uint32_t seed) { return degrade(p, amount, pat, seed, 0); }
node_t n_undegrade(sp_part *p, node_t amount, node_t pat) { return degrade(p, amount, pat, 0, 1); }

node_t n_struct(sp_part *p, node_t structure, node_t pat)
{
    node_t k[2] = {structure, pat};
    return with_kids(p, N_SEGMENT, k, 2, 0);
}

node_t n_choose(sp_part *p, const node_t *kids, uint32_t n, uint32_t seed)
{
    node_t r = n > 0 && n <= 0xffff ? with_kids(p, N_CHOOSE, kids, (uint16_t)n, 8) : 0;
    if (r) *(uint32_t *)node_payload(node_at(p, r)) = seed;
    return r;
}

sp_time seed_offset(uint32_t seed)
{
    int e = 0;
    return rat(3 * (int64_t)seed, 10000, &e);
}

static uint32_t node_seed(const node_hdr *h) { return *(const uint32_t *)node_payload((node_hdr *)h); }

/* ---- queries ---- */

static uint16_t out_field(const node_hdr *h) { return h->aux ? h->aux : V_NUM; }

/* one hap with no whole, its part s, its value x in the node's field */
static haps_t continuous(qctx_t *q, const node_hdr *h, span_t s, sp_time x)
{
    haps_t r = {scratch_mark(), 0};
    const value_t *v = val_with(q, 0, out_field(h), x);
    hap_t *hp = v ? hap_new(q) : 0;
    if (!hp) return r;
    hp->part = hp->whole = s;
    hp->has_whole = 0;
    hp->v = v;
    r.n = 1;
    return r;
}

static SP_NOINLINE haps_t q_signal(qctx_t *q, const node_hdr *h, span_t s)
{
    int e = 0;
    int64_t x = signal_q16(*(const uint8_t *)node_payload((node_hdr *)h), s.b, &e);
    haps_t r = {scratch_mark(), 0};
    if (e) { q_fail(q, MSG_OVERFLOW); return r; }
    return continuous(q, h, s, q16(x));
}

/* rand.fmap(x => Math.trunc(x * n)), for one n */
static SP_NOINLINE haps_t apply_irand(qctx_t *q, node_t n, const value_t *arg, span_t s)
{
    const node_hdr *h = node_at(q->p, n);
    haps_t r = {scratch_mark(), 0};
    sp_time k, x;
    int e = 0;
    if (val_fields(arg) != V_NUM || val_get(arg, V_NUM, &k)) { q_fail(q, "irand: argument is not a number"); return r; }
    x = rat_mul(time_to_rand(s.b, &e), k, &e);
    if (e) { q_fail(q, MSG_OVERFLOW); return r; }
    x.num /= x.den;   /* Math.trunc */
    x.den = 1;
    return continuous(q, h, s, x);
}

/* pat.mul(max - min).add(min), each Strudel's appLeft with a pure number: a hap is cut
 * where its whole (or part) crosses a cycle */
static SP_NOINLINE haps_t apply_range(qctx_t *q, node_t n, const value_t *lo, const value_t *hi, span_t s)
{
    const node_hdr *h = node_at(q->p, n);
    haps_t r = {scratch_mark(), 0};
    sp_time mn, mx, d;
    int e = 0;
    if (val_fields(lo) != V_NUM || val_fields(hi) != V_NUM) { q_fail(q, "range: arguments are not numbers"); return r; }
    val_get(lo, V_NUM, &mn);
    val_get(hi, V_NUM, &mx);
    d = rat_sub(mx, mn, &e);
    r = query(q, h->kid[2], s);
    haps_t out = {r.h + r.n, 0};
    for (uint32_t i = 0; i < r.n && !q->fail && !e; i++) {
        sp_time x;
        uint16_t f = val_fields(r.h[i].v);
        if (f != V_NUM) {
            q_fail(q, f & V_SYM ? "range: arithmetic on a word" : "range: can't do arithmetic on a control pattern");
            break;
        }
        val_get(r.h[i].v, V_NUM, &x);
        x = rat_add(rat_mul(x, d, &e), mn, &e);
        const value_t *v = e ? 0 : val_with(q, 0, out_field(h), x);
        if (!v) break;
        cycles_t c;
        span_t piece, part;
        cycles_init(&c, whole_or_part(&r.h[i]));
        while (cycles_next(q, &c, &piece)) {
            if (!span_sect(r.h[i].part, piece, &part)) continue;
            hap_t *nh = hap_new(q);
            if (!nh) break;
            *nh = r.h[i];
            nh->part = part;
            nh->v = v;
            out.n++;
        }
    }
    if (e) q_fail(q, MSG_OVERFLOW);
    haps_t res = {r.h, 0};
    settle(&res, out);
    return res;
}

/* range(min, max, pat): register's join, min.fmap(...).appLeft(max).innerJoin(), unless
 * both are pure */
static SP_NOINLINE haps_t q_range(qctx_t *q, node_t n, span_t s)
{
    const node_hdr *h = node_at(q->p, n);
    node_hdr *lo = node_at(q->p, h->kid[0]), *hi = node_at(q->p, h->kid[1]);
    if (lo->kind == N_PURE && hi->kind == N_PURE)
        return apply_range(q, n, node_payload(lo), node_payload(hi), s);

    haps_t outer = {scratch_mark(), 0};
    settle(&outer, query(q, h->kid[0], s));
    haps_t res = {outer.h + outer.n, 0};
    for (uint32_t i = 0; i < outer.n && !q->fail; i++) {
        hap_t o = outer.h[i];
        haps_t m = query(q, h->kid[1], whole_or_part(&o));
        uint32_t k = 0;
        for (uint32_t j = 0; j < m.n; j++)   /* max's haps, cut to the min hap's part */
            if (span_sect(o.part, m.h[j].part, &m.h[k].part)) m.h[k++].v = m.h[j].v;
        haps_t got = {m.h + k, 0};
        for (uint32_t j = 0; j < k && !q->fail; j++)
            settle(&got, apply_range(q, n, o.v, m.h[j].v, m.h[j].part));
        settle(&res, got);   /* over max's haps, no longer needed */
    }
    haps_t r = {outer.h, 0};
    settle(&r, res);
    return r;
}

/* pat.struct(structure) = pat.keepif.out(structure): Strudel's appRight; each true structure
 * hap queries pat over its whole and keeps pat's haps cut to its part, with its whole */
static SP_NOINLINE haps_t q_segment(qctx_t *q, node_t n, span_t s)
{
    const node_hdr *h = node_at(q->p, n);
    haps_t st = {scratch_mark(), 0};
    settle(&st, query(q, h->kid[0], s));
    haps_t res = {st.h + st.n, 0};
    for (uint32_t i = 0; i < st.n && !q->fail; i++) {
        hap_t t = st.h[i];
        if (!val_truthy(t.v)) continue;   /* keepif: b ? a : undefined, then removeUndefineds */
        haps_t r = query(q, h->kid[1], whole_or_part(&t));
        uint32_t k = 0;
        for (uint32_t j = 0; j < r.n; j++) {
            span_t part;
            if (!span_sect(r.h[j].part, t.part, &part)) continue;
            r.h[k] = r.h[j];
            r.h[k].whole = t.whole;
            r.h[k].has_whole = t.has_whole;
            r.h[k].part = part;
            k++;
        }
        r.n = k;
        settle(&res, r);
    }
    haps_t r = {st.h, 0};
    settle(&r, res);
    return r;
}

/* pat._degradeByWith(rand.early(offset), x): keep a hap when rand at the start of its whole
 * (or part), plus the seed's offset, is above x. Below: _undegradeBy(1 - x), whose
 * _degradeByWith(rand.fmap(r => 1 - r), 1 - x) keeps 1 - r > 1 - x, that is r < x (with
 * JavaScript's doubles too: r is a multiple of 2^-29, never within 2^-52 of a decimal x) */
static SP_NOINLINE haps_t apply_degrade(qctx_t *q, node_t n, const value_t *arg, span_t s)
{
    haps_t r = {scratch_mark(), 0};
    const degrade_t *d = node_payload(node_at(q->p, n));
    sp_time x, off = seed_offset(d->seed);
    int e = 0;
    if (val_fields(arg) != V_NUM || val_get(arg, V_NUM, &x)) {
        q_fail(q, d->below ? "sometimesBy: argument is not a number" : "degradeBy: argument is not a number");
        return r;
    }
    r = query(q, node_at(q->p, n)->kid[1], s);
    uint32_t k = 0;
    for (uint32_t i = 0; i < r.n; i++) {
        span_t w = whole_or_part(&r.h[i]), part;
        sp_time t = rat_add(w.b, off, &e);
        int c = rat_cmp(time_to_rand(t, &e), x);
        if ((d->below ? c >= 0 : c <= 0) || !span_sect(r.h[i].part, w, &part)) continue;
        r.h[k] = r.h[i];
        r.h[k++].part = part;
    }
    r.n = k;
    if (e) { q_fail(q, MSG_OVERFLOW); r.n = 0; }
    return r;
}

/* chooseInWith(rand.early(offset).segment(1), kids): each cycle (piece of the query) plays
 * kid floor(rand(cycle + offset) x n) over that piece */
static SP_NOINLINE haps_t q_choose(qctx_t *q, node_t n, span_t s)
{
    const node_hdr *h = node_at(q->p, n);
    sp_time off = seed_offset(node_seed(h));
    haps_t acc = {scratch_mark(), 0};
    cycles_t c;
    span_t piece;
    int e = 0;
    cycles_init(&c, s);
    while (cycles_next(q, &c, &piece)) {
        sp_time t = rat_add(rat_floor(piece.b), off, &e);
        sp_time r = rat_mul(time_to_rand(t, &e), (sp_time){h->nkids, 1}, &e);
        if (e) break;
        int64_t i = rat_floor(r).num;   /* rand is below 1, so i < nkids */
        settle(&acc, query(q, h->kid[i], piece));
    }
    if (e) q_fail(q, MSG_OVERFLOW);
    return acc;
}

SP_NOINLINE haps_t query_signal(qctx_t *q, node_t n, span_t s)
{
    const node_hdr *h = node_at(q->p, n);
    haps_t r = {scratch_mark(), 0};
    switch (h->kind) {
    case N_SIGNAL: return q_signal(q, h, s);
    case N_SLIDER: return q_slider(q, h, s);
    case N_IRAND: return join_arg(q, n, s, apply_irand);   /* reify(n).fmap(...).innerJoin(): no shortcut */
    case N_RANGE: return q_range(q, n, s);
    case N_SEGMENT: return q_segment(q, n, s);
    case N_DEGRADE: return with_arg(q, n, s, apply_degrade);
    case N_CHOOSE: return q_choose(q, n, s);
    default: q_fail(q, "internal: node kind not handled"); return r;
    }
}

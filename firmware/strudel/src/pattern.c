/*
 * Query core: Strudel's pattern.mjs model, "a pattern is a function from a
 * time span to haps". Nodes live in the part's tree pool; haps in the shared
 * scratch pool.
 *
 * Scratch discipline: a composite query gathers its children's haps with
 * settle(), which moves each child's result down to the end of what has been
 * gathered so far and frees everything above it. A query so leaves little
 * behind but its result, and children's results end up side by side. Values
 * made during a query live at the pool's other end (value_new), out of reach.
 */
#include "sp_int.h"
#include "rat.h"

#define MSG_CYCLES   "query too big: too many cycles"

/* Not in Strudel: firmware must not overflow its stack or hang. Strudel itself would be
 * unusably slow long before any of these limits (sp.h): SP_MAX_NEST nested queries (which
 * sp_compile already guarantees), SP_MAX_PIECES cycle pieces (spanCycles) and SP_MAX_VISITS
 * node visits in one top-level query. */
#define MSG_VISITS "query too big: too many pattern nodes visited"

_Static_assert(sizeof(hap_t) % 8 == 0, "haps are packed back to back in scratch");
_Static_assert(SP_TREE_BYTES <= 0xffff, "node handles and payload sizes are 16 bits");

static const sp_time ZERO = {0, 1}, ONE = {1, 1};

/* ---- errors ---- */

void sp_err_set(sp_error *e, uint16_t line, uint16_t col, const char *msg)
{
    uint32_t i = 0;
    if (!e) return;
    e->line = line;
    e->col = col;
    for (; msg[i] && i < sizeof e->msg - 1; i++) e->msg[i] = msg[i];
    e->msg[i] = 0;
}

void sp_err_name(sp_error *e, uint16_t line, uint16_t col, const char *name, uint32_t len, const char *msg)
{
    char buf[sizeof e->msg];
    uint32_t i = 0;
    for (; i < len && i < sizeof buf - 1; i++) buf[i] = name[i];
    for (; *msg && i < sizeof buf - 1; i++) buf[i] = *msg++;
    buf[i] = 0;
    sp_err_set(e, line, col, buf);
}

void q_fail(qctx_t *q, const char *msg)
{
    if (q->fail) return;
    q->fail = 1;
    sp_err_set(q->err, 0, 0, msg);   /* a query error has no source position */
}

/* ---- nodes ---- */

static uint32_t kids_bytes(uint32_t nkids) { return (nkids * (uint32_t)sizeof(node_t) + 7u) & ~7u; }

node_hdr *node_at(const sp_part *p, node_t n) { return (node_hdr *)(void *)((uint8_t *)p->tree + n); }

void *node_payload(node_hdr *h) { return (uint8_t *)h + sizeof *h + kids_bytes(h->nkids); }

node_t node_new(sp_part *p, uint8_t kind, uint16_t nkids, uint32_t payload_bytes)
{
    if (payload_bytes > SP_TREE_BYTES) return 0;
    if (p->tree_used == 0 && !tree_alloc(p, 8)) return 0;   /* offset 0 is never a node */
    node_hdr *h = tree_alloc(p, (uint32_t)sizeof *h + kids_bytes(nkids) + payload_bytes);
    if (!h) return 0;
    h->kind = kind;
    h->aux = 0;
    h->nkids = nkids;
    h->payload = (uint16_t)payload_bytes;
    h->mark = 0;
    for (uint32_t i = 0; i < nkids; i++) h->kid[i] = 0;
    return (node_t)((uint8_t *)h - p->tree);
}

/* ---- values ---- */

/* has, then the present fields' values in bit order (V_NUM first) */
struct value { uint16_t has; uint16_t cell; uint8_t source_note, pad[3]; sp_time f[]; };
#define V_ALL 0x1ff
_Static_assert(V_ALL == (1 << V_BITS) - 1, "V_BITS fields");

static uint32_t nbits(uint32_t x)
{
    uint32_t n = 0;
    for (; x; x &= x - 1) n++;
    return n;
}

static int one_field(uint16_t field) { return field && !(field & (field - 1)) && !(field & ~V_ALL); }
static uint32_t size_of(uint16_t has) { return (uint32_t)sizeof(value_t) + nbits(has) * (uint32_t)sizeof(sp_time); }

uint8_t val_source_note(const value_t *v) { return v ? v->source_note : 0; }
void val_mark_pitch(value_t *v, sp_time pitch)
{
    if (v && !v->source_note && pitch.den == 1 && pitch.num >= 0 && pitch.num < 128)
        v->source_note = (uint8_t)(pitch.num+1);
}
uint16_t val_cell(const value_t *v) { return v ? v->cell : 0; }
void val_set_cell(value_t *v, uint16_t cell) { v->cell = cell; }
uint16_t val_fields(const value_t *v) { return v->has; }
uint32_t val_size(const value_t *v) { return size_of(v->has); }

int val_get(const value_t *v, uint16_t field, sp_time *out)
{
    if (!one_field(field) || !(v->has & field)) return -1;
    *out = v->f[nbits(v->has & (field - 1u))];
    return 0;
}

uint16_t val_sym(const value_t *v)
{
    sp_time t;
    return val_get(v, V_SYM, &t) == 0 ? (uint16_t)t.num : 0;
}

/* all fields, indexed by bit */
static void load(const value_t *v, sp_time t[V_BITS])
{
    for (uint32_t b = 0, k = 0; b < V_BITS; b++)
        if (v && (v->has & (1u << b))) t[b] = v->f[k++];
}

static void store(value_t *v, const value_t *from, uint16_t has, const sp_time t[V_BITS])
{
    v->has = has;
    v->cell = val_cell(from);
    v->source_note = val_source_note(from);
    v->pad[0] = v->pad[1] = v->pad[2] = 0;
    for (uint32_t b = 0, k = 0; b < V_BITS; b++)
        if (has & (1u << b)) v->f[k++] = t[b];
}

/* the fields of from plus field = x; 0 when field is not one V_ bit (or 0) */
static uint16_t with(const value_t *from, uint16_t field, sp_time x, sp_time t[V_BITS])
{
    uint16_t has = from ? from->has : 0;
    if (field && !one_field(field)) return 0xffff;
    load(from, t);
    if (field) {
        has |= field;
        t[nbits(field - 1u)] = x;
    }
    return has;
}

value_t *val_with_tree(sp_part *p, const value_t *from, uint16_t field, sp_time x)
{
    sp_time t[V_BITS];
    uint16_t has = with(from, field, x, t);
    value_t *v = has == 0xffff ? 0 : tree_alloc(p, size_of(has));
    if (v) store(v, from, has, t);
    return v;
}

SP_NOINLINE value_t *val_with(qctx_t *q, const value_t *from, uint16_t field, sp_time x)
{
    sp_time t[V_BITS];
    uint16_t has = with(from, field, x, t);
    if (has == 0xffff) { q_fail(q, "internal: bad value field"); return 0; }
    value_t *v = scratch_alloc_hi(size_of(has));
    if (!v) { q_fail(q, MSG_SCRATCH); return 0; }
    store(v, from, has, t);
    return v;
}

value_t *value_new(qctx_t *q, const value_t *from) { return val_with(q, from, 0, ZERO); }

uint16_t val_load(const value_t *v, sp_time t[V_BITS])
{
    load(v, t);
    return v ? v->has : 0;
}

SP_NOINLINE value_t *val_store(qctx_t *q, const value_t *from, uint16_t has, const sp_time t[V_BITS])
{
    if (has & ~V_ALL) { q_fail(q, "internal: bad value field"); return 0; }
    value_t *v = scratch_alloc_hi(size_of(has));
    if (!v) { q_fail(q, MSG_SCRATCH); return 0; }
    store(v, from, has, t);
    return v;
}

int val_rename(value_t *v, uint16_t from, uint16_t to)
{
    sp_time t[V_BITS];
    if (!one_field(from) || !one_field(to) || !(v->has & from) || (v->has & to)) return -1;
    load(v, t);
    t[nbits(to - 1u)] = t[nbits(from - 1u)];
    store(v, v, (uint16_t)((v->has & ~from) | to), t);
    return 0;
}

int val_set(value_t *v, uint16_t field, sp_time x)
{
    if (!one_field(field) || !(v->has & field)) return -1;
    v->f[nbits(v->has & (field - 1u))] = x;
    return 0;
}

node_t n_pure_with(sp_part *p, const value_t *from, uint16_t field, sp_time x)
{
    sp_time t[V_BITS];
    uint16_t has = with(from, field, x, t);
    node_t n = has == 0xffff ? 0 : node_new(p, N_PURE, 0, size_of(has));
    if (n) store(node_payload(node_at(p, n)), from, has, t);
    return n;
}

node_t n_pure_fields(sp_part *p, uint16_t has, const sp_time t[V_BITS])
{
    node_t n = has & ~V_ALL ? 0 : node_new(p, N_PURE, 0, size_of(has));
    if (n) store(node_payload(node_at(p, n)), 0, has, t);
    return n;
}

node_t n_pure(sp_part *p, const value_t *v) { return n_pure_with(p, v, 0, ZERO); }

node_t n_silence(sp_part *p) { return node_new(p, N_SILENCE, 0, 0); }

static node_t list(sp_part *p, uint8_t kind, const node_t *kids, uint32_t n)
{
    if (n > 0xffff) return 0;
    for (uint32_t i = 0; i < n; i++)
        if (!kids[i]) return 0;
    node_t r = node_new(p, kind, (uint16_t)n, 0);
    if (r) {
        node_hdr *h = node_at(p, r);
        for (uint32_t i = 0; i < n; i++) h->kid[i] = kids[i];
    }
    return r;
}

/* As Strudel: cat of nothing plays nothing, cat of one pattern is that
 * pattern (so a pure argument stays pure for register's shortcut). */
node_t n_slowcat(sp_part *p, const node_t *kids, uint32_t n)
{
    if (n == 0) return n_silence(p);
    if (n == 1) return kids[0];
    return list(p, N_SLOWCAT, kids, n);
}

node_t n_fastcat(sp_part *p, const node_t *kids, uint32_t n)
{
    if (n == 0) return n_silence(p);
    if (n == 1) return kids[0];
    return list(p, N_FASTCAT, kids, n);
}

/* stack(x) is a new pattern in Strudel, not x: it is no longer pure */
node_t n_stack(sp_part *p, const node_t *kids, uint32_t n)
{
    if (n == 0) return n_silence(p);
    return list(p, N_STACK, kids, n);
}

static node_t two(sp_part *p, uint8_t kind, node_t arg, node_t pat)
{
    node_t k[2] = {arg, pat};
    return list(p, kind, k, 2);
}

node_t n_fast(sp_part *p, node_t factor_pat, node_t pat) { return two(p, N_FAST, factor_pat, pat); }
node_t n_slow(sp_part *p, node_t factor_pat, node_t pat) { return two(p, N_SLOW, factor_pat, pat); }
node_t n_early(sp_part *p, node_t offset_pat, node_t pat) { return two(p, N_EARLY, offset_pat, pat); }
node_t n_late(sp_part *p, node_t offset_pat, node_t pat) { return two(p, N_LATE, offset_pat, pat); }

/* a node with kids and a payload of n times */
static node_t timed(sp_part *p, uint8_t kind, const node_t *kids, uint32_t nk, const sp_time *t, uint32_t nt)
{
    for (uint32_t i = 0; i < nk; i++)
        if (!kids[i]) return 0;
    node_t r = node_new(p, kind, (uint16_t)nk, nt * (uint32_t)sizeof(sp_time));
    if (r) {
        node_hdr *h = node_at(p, r);
        sp_time *pt = node_payload(h);
        for (uint32_t i = 0; i < nk; i++) h->kid[i] = kids[i];
        for (uint32_t i = 0; i < nt; i++) pt[i] = t[i];
    }
    return r;
}

node_t n_compress(sp_part *p, sp_time b, sp_time e, node_t pat)
{
    sp_time t[2] = {b, e};
    return timed(p, N_COMPRESS, &pat, 1, t, 2);
}

node_t n_repeat(sp_part *p, sp_time n, node_t pat) { return timed(p, N_REPEAT, &pat, 1, &n, 1); }

node_t n_poly(sp_part *p, node_t steps, sp_time weight, node_t pat)
{
    node_t k[2] = {steps, pat};
    return timed(p, N_POLY, k, 2, &weight, 1);
}

node_t n_pair_args(sp_part *p, uint8_t kind, node_t a, node_t b, node_t pat)
{
    node_t k[3] = {a, b, pat};
    return list(p, kind, k, 3);
}

node_t n_echo(sp_part *p, const node_t *kids) { return list(p, N_ECHO, kids, 4); }

node_t n_euclid(sp_part *p, node_t pulses, node_t steps, node_t rotation, node_t pat)
{
    node_t k[4] = {pulses, steps, rotation, pat};
    return rotation ? list(p, N_EUCLID, k, 4) : n_pair_args(p, N_EUCLID, pulses, steps, pat);
}

node_t n_rangeseq(sp_part *p, node_t from, node_t to)
{
    node_t k[2] = {from, to};
    return timed(p, N_RANGESEQ, k, 2, 0, 0);
}

/* ---- haps in scratch ---- */

hap_t *hap_new(qctx_t *q)
{
    hap_t *h = scratch_alloc(sizeof *h);
    if (!h) q_fail(q, MSG_SCRATCH);
    return h;
}

/* Copy n haps down from src to dst (dst <= src; the two may overlap). */
static void move_down(hap_t *dst, const hap_t *src, uint32_t n)
{
    if (dst == src || n == 0) return;
    if ((uintptr_t)src - (uintptr_t)dst >= sizeof(hap_t)) {
        for (uint32_t i = 0; i < n; i++) dst[i] = src[i];   /* each copy is between disjoint haps */
    } else {
        uint8_t *d = (uint8_t *)dst;
        const uint8_t *s = (const uint8_t *)src;
        for (uint32_t i = 0; i < n * (uint32_t)sizeof(hap_t); i++) d[i] = s[i];
    }
}

/* Append r (a child's result, at or above the end of acc) to acc; free the scratch above. */
void settle(haps_t *acc, haps_t r)
{
    hap_t *dst = acc->h + acc->n;
    move_down(dst, r.h, r.n);
    acc->n += r.n;
    scratch_release(dst + r.n);
}

/* hap times (whole and part) times k, or plus k */
static void haps_time(haps_t r, sp_time k, int mul, int *e)
{
    for (uint32_t i = 0; i < r.n; i++) {
        span_t *sp[2] = {&r.h[i].part, r.h[i].has_whole ? &r.h[i].whole : 0};
        for (int j = 0; j < 2; j++) {
            if (!sp[j]) continue;
            sp[j]->b = mul ? rat_mul(sp[j]->b, k, e) : rat_add(sp[j]->b, k, e);
            sp[j]->e = mul ? rat_mul(sp[j]->e, k, e) : rat_add(sp[j]->e, k, e);
        }
    }
}

int span_sect(span_t a, span_t b, span_t *out)
{
    sp_time lo = rat_max(a.b, b.b), hi = rat_min(a.e, b.e);
    int c = rat_cmp(lo, hi);
    if (c > 0) return 0;
    if (c == 0) {
        if (rat_cmp(lo, a.e) == 0 && rat_cmp(a.b, a.e) < 0) return 0;
        if (rat_cmp(lo, b.e) == 0 && rat_cmp(b.b, b.e) < 0) return 0;
    }
    out->b = lo;
    out->e = hi;
    return 1;
}

/* ---- Strudel's TimeSpan.spanCycles, as an iterator ---- */

static uint32_t depth, pieces, visits, visit_peak, depth_peak;

uint32_t sp__visit_peak(void) { return visit_peak; }
void sp__visit_peak_reset(void) { visit_peak = 0; depth_peak = 0; }
uint32_t sp__depth_peak(void) { return depth_peak; }

void cycles_init(cycles_t *c, span_t s)
{
    int cmp = rat_cmp(s.b, s.e);
    c->s = s;
    c->state = cmp == 0 ? 2 : cmp > 0 ? 1 : 0;   /* a backwards span has no cycles */
}

int cycles_next(qctx_t *q, cycles_t *c, span_t *piece)
{
    int e = 0;
    if (c->state == 1 || q->fail) return 0;
    if (++pieces > SP_MAX_PIECES) { q_fail(q, MSG_CYCLES); return 0; }
    if (c->state == 2 || rat_cmp(rat_floor(c->s.b), rat_floor(c->s.e)) == 0) {
        *piece = c->s;
        c->state = 1;
        return 1;
    }
    sp_time next = rat_add(rat_floor(c->s.b), ONE, &e);
    if (e) { q_fail(q, MSG_OVERFLOW); return 0; }
    piece->b = c->s.b;
    piece->e = next;
    c->s.b = next;
    if (rat_cmp(c->s.e, next) <= 0) c->state = 1;
    return 1;
}

/* ---- queries ---- */

typedef haps_t (*qfn)(qctx_t *q, node_t n, span_t s);

haps_t pure_haps(qctx_t *q, const value_t *v, span_t s)
{
    haps_t r = {scratch_mark(), 0};
    cycles_t c;
    span_t piece;
    int e = 0;
    cycles_init(&c, s);
    while (cycles_next(q, &c, &piece)) {
        hap_t *h = hap_new(q);
        if (!h) break;
        h->whole.b = rat_floor(piece.b);
        h->whole.e = rat_add(h->whole.b, ONE, &e);
        h->part = piece;
        h->has_whole = 1;
        h->v = v;
        r.n++;
    }
    if (e) q_fail(q, MSG_OVERFLOW);
    return r;
}

/* Strudel's _early: query time + t, hap time - t */
SP_NOINLINE haps_t q_early(qctx_t *q, sp_time t, node_t n, span_t s)
{
    haps_t r = {scratch_mark(), 0};
    int e = 0;
    s.b = rat_add(s.b, t, &e);
    s.e = rat_add(s.e, t, &e);
    sp_time back = rat_sub(ZERO, t, &e);
    if (e) { q_fail(q, MSG_OVERFLOW); return r; }
    r = query(q, n, s);
    haps_time(r, back, 0, &e);
    if (e) q_fail(q, MSG_OVERFLOW);
    return r;
}

/* plyWith binds the count over the whole transformed pattern. Only
 * the first count transforms are queried, even across a cycle boundary. */
static int64_t cat_size(qctx_t *q, const node_hdr *h)
{
    if (h->kind != N_PLYCAT) return h->nkids;
    const value_t *v = arg_value(q, h->kid[0]);
    int64_t count;
    if (!v || every_count(v, &count) || count >= h->nkids) {
        q_fail(q, "plyWith: live count must be 1..8");
        return 0;
    }
    return count;
}

/* slowcat: split at cycles; cycle c plays pattern c mod k, shifted so that
 * each pattern's own cycles are not skipped (Strudel's offset) */
static SP_NOINLINE haps_t q_slowcat(qctx_t *q, node_t n, span_t s)
{
    const node_hdr *h = node_at(q->p, n);
    int64_t k = cat_size(q, h);
    const node_t *kids = h->kid + (h->kind == N_PLYCAT);
    haps_t acc = {scratch_mark(), 0};
    cycles_t c;
    span_t piece;
    if (k == 0) return acc;
    cycles_init(&c, s);
    while (cycles_next(q, &c, &piece)) {
        int64_t sam = rat_floor(piece.b).num;
        int64_t i = sam % k, fl = sam / k;
        if (i < 0) { i += k; fl--; }
        settle(&acc, q_early(q, (sp_time){fl - sam, 1}, kids[i], piece));
    }
    return acc;
}

/* Strudel's _fast: query time * f, hap time / f; fast(0) is silence */
static SP_NOINLINE haps_t q_fast(qctx_t *q, sp_time f, qfn fn, node_t n, span_t s)
{
    haps_t r = {scratch_mark(), 0};
    int e = 0;
    if (f.num == 0) return r;
    s.b = rat_mul(s.b, f, &e);
    s.e = rat_mul(s.e, f, &e);
    sp_time inv = rat_div(ONE, f, &e);
    if (e) { q_fail(q, MSG_OVERFLOW); return r; }
    r = fn(q, n, s);
    haps_time(r, inv, 1, &e);
    if (e) q_fail(q, MSG_OVERFLOW);
    return r;
}

/* fast/slow/early/late with one plain argument value */
static SP_NOINLINE haps_t q_apply(qctx_t *q, node_t n, const value_t *v, span_t s)
{
    const node_hdr *nh = node_at(q->p, n);
    uint8_t kind = nh->kind;
    node_t pat = nh->kid[1];
    static const char *const msg[] = {
        "fast: argument is not a number", "slow: argument is not a number",
        "early: argument is not a number", "late: argument is not a number",
    };
    haps_t r = {scratch_mark(), 0};
    int e = 0;
    sp_time t;
    if (val_get(v, V_NUM, &t)) { q_fail(q, msg[kind - N_FAST]); return r; }
    switch (kind) {
    case N_FAST: return q_fast(q, t, query, pat, s);
    case N_SLOW:
        if (t.num == 0) return r;   /* slow(0) is silence */
        t = rat_div(ONE, t, &e);
        if (e) { q_fail(q, MSG_OVERFLOW); return r; }
        return q_fast(q, t, query, pat, s);
    case N_EARLY: return q_early(q, t, pat, s);
    default:   /* N_LATE: _early(0 - t) */
        t = rat_sub(ZERO, t, &e);
        if (e) { q_fail(q, MSG_OVERFLOW); return r; }
        return q_early(q, t, pat, s);
    }
}

/* A patterned first argument, as Strudel's register joins it: a pure argument
 * is applied directly; otherwise argPat.fmap(x => f(x, pat)).innerJoin(),
 * which queries f(x, pat) over each argument hap's part and keeps the inner
 * haps' wholes and parts. */
haps_t with_arg(qctx_t *q, node_t n, span_t s, apply_t f)
{
    const value_t *v = arg_value(q, node_at(q->p, n)->kid[0]);
    return v ? f(q, n, v, s) : join_arg(q, n, s, f);
}

haps_t join_arg(qctx_t *q, node_t n, span_t s, apply_t f)
{
    node_t arg = node_at(q->p, n)->kid[0];
    haps_t outer = {scratch_mark(), 0};
    settle(&outer, query(q, arg, s));
    haps_t inner = {outer.h + outer.n, 0};
    for (uint32_t i = 0; i < outer.n && !q->fail; i++)
        settle(&inner, f(q, n, outer.h[i].v, outer.h[i].part));
    haps_t r = {outer.h, 0};
    settle(&r, inner);
    return r;
}

/* ---- mini-notation's structures ---- */

static int64_t floor_div(int64_t a, int64_t b)   /* b > 0 */
{
    int64_t d = a / b;
    return a % b < 0 ? d - 1 : d;
}

/* Translate and scale an interval. Keep the 64-bit rational arithmetic in
 * one place: compression, zoom and squeezeJoin all need both directions. */
typedef struct { sp_time start, len, base; } window_t;

static SP_NOINLINE void map_span(span_t *s, const window_t *w, int inverse, int *e)
{
    sp_time *ends[] = {&s->b, &s->e};
    for (int i = 0; i < 2; i++) {
        sp_time x = *ends[i];
        *ends[i] = inverse
            ? rat_add(w->base, rat_div(rat_sub(x, w->start, e), w->len, e), e)
            : rat_add(w->start, rat_mul(rat_sub(x, w->base, e), w->len, e), e);
    }
}

static window_t focus_window(const hap_t *o, int *e)
{
    return (window_t){o->whole.b, rat_sub(o->whole.e, o->whole.b, e), rat_floor(o->whole.b)};
}

span_t focus_in(const hap_t *o, int *e)
{
    window_t w = focus_window(o, e);
    span_t in = o->part;
    map_span(&in, &w, 1, e);
    return in;
}

/* Return from the inner cycle to the outer event and intersect both spans. */
void focus_out(haps_t *r, const hap_t *o, int *e)
{
    window_t w = focus_window(o, e);
    uint32_t m = 0;
    for (uint32_t j = 0; j < r->n && !*e; j++) {
        hap_t *a = &r->h[j];
        map_span(&a->part, &w, 0, e);
        if (!span_sect(a->part, o->part, &a->part)) continue;
        if (a->has_whole) {
            map_span(&a->whole, &w, 0, e);
            if (!span_sect(a->whole, o->whole, &a->whole)) continue;
        }
        r->h[m++] = *a;
    }
    r->n = m;
}

/* zoom stretches a selected interval to one cycle. Mini-notation's
 * compress does the reverse, leaving the rest of each cycle silent. */
static SP_NOINLINE haps_t cycle_window(qctx_t *q, node_t pat, span_t s, sp_time b, sp_time end, int zoom)
{
    haps_t acc = {scratch_mark(), 0};
    cycles_t c;
    span_t piece;
    int e = 0;
    sp_time len = rat_sub(end, b, &e);
    cycles_init(&c, s);
    while (!e && len.num > 0 && cycles_next(q, &c, &piece)) {
        sp_time d = rat_floor(piece.b);
        window_t w = {rat_add(d, b, &e), len, d};
        if (!zoom && !span_sect(piece, (span_t){w.start, rat_add(d, end, &e)}, &piece)) continue;
        map_span(&piece, &w, !zoom, &e);
        if (e) break;
        haps_t r = query(q, pat, piece);
        for (uint32_t i = 0; i < r.n && !e; i++) {
            hap_t *a = &r.h[i];
            span_t *sp[] = {&a->part, &a->whole};
            for (int j = 0; j <= a->has_whole; j++) {
                if (zoom) {   /* TimeSpan.withCycle uses each span's own start */
                    w.base = rat_floor(sp[j]->b);
                    w.start = rat_add(w.base, b, &e);
                }
                map_span(sp[j], &w, zoom, &e);
            }
        }
        settle(&acc, r);
    }
    if (e) q_fail(q, MSG_OVERFLOW);
    return acc;
}

static haps_t apply_zoom(qctx_t *q, node_t n, const value_t *const *args, span_t s)
{
    node_hdr *h = node_at(q->p, n);
    sp_time b, end;
    if (val_get(args[0], V_NUM, &b) || val_get(args[1], V_NUM, &end) || end.num < 0) {
        q_fail(q, "zoom/linger: expected a numeric start and nonnegative end");
        return (haps_t){scratch_mark(), 0};
    }
    return cycle_window(q, h->kid[2], s, b, end, 1);
}

/* index.appLeft(count).squeezeJoin(): the index gives the whole even
 * when a slice count changes in the middle of it. */
static SP_NOINLINE haps_t q_bite(qctx_t *q, node_t n, span_t s)
{
    node_hdr *h = node_at(q->p, n);
    haps_t indices = query(q, h->kid[0], s);
    haps_t res = {indices.h + indices.n, 0};
    int e = 0;
    for (uint32_t i = 0; i < indices.n && !e && !q->fail; i++) {
        hap_t o = indices.h[i];
        if (!o.has_whole) continue;
        haps_t counts = query(q, h->kid[1], o.whole);
        haps_t got = {counts.h + counts.n, 0};
        for (uint32_t j = 0; j < counts.n && !e && !q->fail; j++) {
            sp_time idx, count;
            if (!span_sect(indices.h[i].part, counts.h[j].part, &o.part)) continue;
            if (val_get(o.v, V_NUM, &idx) || val_get(counts.h[j].v, V_NUM, &count) || count.num <= 0) {
                q_fail(q, "bite: need a positive count and numeric slices");
                break;
            }
            sp_time b = rat_div(idx, count, &e);
            b.num %= b.den;
            sp_time end = rat_add(b, rat_div(ONE, count, &e), &e);
            span_t in = focus_in(&o, &e);
            if (e) break;
            haps_t r = cycle_window(q, h->kid[2], in, b, end, 1);
            focus_out(&r, &o, &e);
            settle(&got, r);
        }
        settle(&res, got);
    }
    if (e) q_fail(q, MSG_OVERFLOW);
    haps_t r = {indices.h, 0};
    settle(&r, res);
    return r;
}

/* Feedback from a live knob can have a denominator of 65536. Bound
 * growing powers before they overflow the next multiply or MIDI scaling.
 * Keep small rational gains exact, including half-velocity ties. */
static sp_time echo_gain(sp_time x, int *e)
{
    if (x.den <= (1LL << 30) && x.num >= -(1LL << 30) && x.num <= (1LL << 30)) return x;
    int32_t q16;
    if (rat_q16(x, &q16)) { *e = 1; return ZERO; }
    return rat(q16, 65536, e);
}

/* Re-query each delayed voice. Echo sets gain, including unity on the dry hit. */
static SP_NOINLINE haps_t apply_echo(qctx_t *q, node_t n, const value_t *const *args, span_t s)
{
    haps_t acc = {scratch_mark(), 0};
    int64_t count;
    sp_time delay, feedback, shift = ZERO, gain = ONE;
    if (every_count(args[0], &count) || count > 16 ||
        val_get(args[1], V_NUM, &delay) || val_get(args[2], V_NUM, &feedback)) {
        q_fail(q, "echo: count 1..16, numeric delay and feedback");
        return acc;
    }
    int e = 0;
    feedback = echo_gain(feedback, &e);
    for (int i = 0; i < count && !q->fail; i++) {
        if (i) {
            shift = rat_sub(shift, delay, &e);
            gain = echo_gain(rat_mul(gain, feedback, &e), &e);
            if (e) { q_fail(q, MSG_OVERFLOW); break; }
        }
        haps_t r = q_early(q, shift, node_at(q->p, n)->kid[3], s);
        for (uint32_t j = 0; j < r.n && !q->fail; j++)
            r.h[j].v = val_with(q, r.h[j].v, V_GAIN, gain);
        settle(&acc, r);
    }
    return acc;
}

/* _repeatCycles(n): cycle c plays pat's cycle floor(c / n), moved to c */
static SP_NOINLINE haps_t q_repeat(qctx_t *q, node_t n, span_t s)
{
    node_hdr *h = node_at(q->p, n);
    sp_time k = *(const sp_time *)node_payload(h);
    haps_t acc = {scratch_mark(), 0};
    cycles_t c;
    span_t piece;
    int e = 0;
    if (k.num == 0) { q_fail(q, "repeatCycles: division by zero"); return acc; }
    cycles_init(&c, s);
    while (!e && cycles_next(q, &c, &piece)) {
        sp_time cyc = rat_floor(piece.b);
        sp_time delta = rat_sub(rat_floor(rat_div(cyc, k, &e)), cyc, &e);
        if (!e) settle(&acc, q_early(q, delta, h->kid[0], piece));
    }
    if (e) { q_fail(q, MSG_OVERFLOW); acc.n = 0; }
    return acc;
}

/* "{...}": pat._fast(steps / weight), for one steps value */
static SP_NOINLINE haps_t apply_poly(qctx_t *q, node_t n, const value_t *arg, span_t s)
{
    node_hdr *h = node_at(q->p, n);
    haps_t r = {scratch_mark(), 0};
    sp_time x;
    int e = 0;
    if (val_fields(arg) != V_NUM || val_get(arg, V_NUM, &x)) { q_fail(q, "mini: '%' steps are not a number"); return r; }
    x = rat_div(x, *(const sp_time *)node_payload(h), &e);
    if (e) { q_fail(q, MSG_OVERFLOW); return r; }
    return q_fast(q, x, query, h->kid[1], s);
}

/* Several patterned arguments, as register joins them: arg0.fmap(f).appLeft(arg1).appLeft(arg2)
 * ...innerJoin(). Each further argument is queried over the first one's whole (or the part so
 * far, when it has none), the parts intersected; f then plays over the final part. */
static SP_NOINLINE haps_t join_level(qctx_t *q, node_t n, uint32_t nargs, uint32_t k, const value_t **vals,
                         const hap_t *first, span_t part, span_t s, applyn_t f)
{
    node_hdr *h = node_at(q->p, n);
    haps_t args = {scratch_mark(), 0};
    settle(&args, query(q, h->kid[k], k == 0 ? s : first->has_whole ? first->whole : part));
    haps_t res = {args.h + args.n, 0};
    for (uint32_t i = 0; i < args.n && !q->fail; i++) {
        const hap_t *a = &args.h[i];   /* stays put: res grows above args */
        span_t p = a->part;
        if (k > 0 && !span_sect(part, a->part, &p)) continue;
        vals[k] = a->v;
        if (k + 1 == nargs) settle(&res, f(q, n, vals, p));
        else settle(&res, join_level(q, n, nargs, k + 1, vals, k == 0 ? a : first, p, s, f));
    }
    haps_t r = {args.h, 0};
    settle(&r, res);
    return r;
}

SP_NOINLINE haps_t with_args(qctx_t *q, node_t n, span_t s, applyn_t f)
{
    node_hdr *h = node_at(q->p, n);
    uint32_t nargs = h->nkids - 1u, pure = 1;
    const value_t *vals[3] = {0, 0, 0};
    for (uint32_t i = 0; i < nargs; i++) {
        vals[i] = arg_value(q, h->kid[i]);
        if (!vals[i]) pure = 0;
    }
    if (pure) return f(q, n, vals, s);
    return join_level(q, n, nargs, 0, vals, 0, s, s, f);
}

/* A fixed segment grid samples its source over each entire step. Restricting
 * the query to a loop's part therefore preserves the samples, even through
 * value renaming and a literal scale or transpose. Avoid materializing every
 * bar of a long query once per loop in the fixed scratch pool. */
static int fixed_grid(const sp_part *p, node_t pat)
{
    const node_hdr *h = node_at(p, pat);
    while (h->kind == N_RENAME || h->kind == N_TONAL) {
        if (h->kind == N_TONAL) {
            const node_hdr *arg = node_at(p, h->kid[0]);
            if (arg->kind == N_STACK && arg->nkids == 1) arg = node_at(p, arg->kid[0]);   /* mini literal */
            if (arg->kind != N_PURE) return 0;
        }
        h = node_at(p, h->kid[h->nkids - 1]);
    }
    if (h->kind != N_SEGMENT) return 0;
    h = node_at(p, h->kid[0]);
    return h->kind == N_FAST && node_at(p, h->kid[0])->kind == N_PURE && node_at(p, h->kid[1])->kind == N_PURE;
}

/* Timing only, for ribbon and subdivisions of an event. */
static haps_t q_unit(qctx_t *q, node_t n, span_t s)
{
    (void)n;
    return pure_haps(q, 0, s);
}

/* Both operators squeeze an inner rhythm into the original event.
 * pressBy keeps only the last (1 - f) of it. */
static SP_NOINLINE haps_t apply_ply(qctx_t *q, node_t n, const value_t *arg, span_t s)
{
    node_hdr *h = node_at(q->p, n);
    haps_t acc = {scratch_mark(), 0};
    sp_time f;
    int e = 0;
    if (val_fields(arg) != V_NUM || val_get(arg, V_NUM, &f)) {
        q_fail(q, h->kind == N_PRESS ? "press: argument is not a number" : "ply: argument is not a number");
        return acc;
    }
    int press = h->kind == N_PRESS;
    if (press ? (f.num < 0 || rat_cmp(f, ONE) >= 0) : !f.num) return acc;
    haps_t outer = query(q, h->kid[1], s);
    haps_t res = {outer.h + outer.n, 0};
    for (uint32_t i = 0; i < outer.n && !q->fail && !e; i++) {
        const hap_t *o = &outer.h[i];
        if (!o->has_whole) continue;
        span_t in = focus_in(o, &e);
        if (e) break;
        haps_t r = press ? pure_haps(q, o->v, in) : q_fast(q, f, q_unit, n, in);
        uint32_t m = 0;
        for (uint32_t j = 0; j < r.n; j++) {
            hap_t *a = &r.h[j];
            a->v = o->v;
            if (press) {
                a->whole.b = rat_add(a->whole.b, f, &e);
                if (!span_sect(a->part, a->whole, &a->part)) continue;
            }
            r.h[m++] = *a;
        }
        r.n = m;
        focus_out(&r, o, &e);
        settle(&res, r);
    }
    if (e) q_fail(q, MSG_OVERFLOW);
    settle(&acc, res);
    return acc;
}

/* ribbon: pat.early(offset).restart(pure(1).slow(cycles)). Each loop
 * shifts the query back to the same origin and clips both whole and part.
 * beat: pat.fmap(x => pure(x)._compress(b, e)).innerJoin(). Here the
 * source is outer, and the beat supplies the whole, even for a short part. */
static SP_NOINLINE haps_t apply_window(qctx_t *q, node_t n, const value_t *const *args, span_t s)
{
    const node_hdr *h = node_at(q->p, n);
    node_t pat = h->kid[2];
    int beat = h->kind == N_BEAT, err = 0;
    sp_time start, length, end = ZERO;
    haps_t acc = {scratch_mark(), 0};
    if (val_fields(args[0]) != V_NUM || val_fields(args[1]) != V_NUM) {
        q_fail(q, beat ? "beat: expected numbers" : "ribbon: expected numbers");
        return acc;
    }
    val_get(args[0], V_NUM, &start);
    val_get(args[1], V_NUM, &length);
    if (length.num <= 0) {
        if (beat && !length.num) q_fail(q, "beat: division by zero");
        return acc;
    }
    sp_time rate = rat_div(ONE, length, &err);
    if (beat) {
        start = rat_div(start, length, &err);
        start.num %= start.den;   /* Fraction(position).mod(div) / div, signed remainder */
        end = rat_add(start, rate, &err);
        if (err) { q_fail(q, MSG_OVERFLOW); return acc; }
        if (start.num < 0 || rat_cmp(end, ONE) > 0) return acc;   /* _compress */
    }
    haps_t outer = beat ? query(q, pat, s) : q_fast(q, rate, q_unit, n, s);
    int narrow = !beat && outer.n > 1 && fixed_grid(q->p, pat);
    haps_t out = {outer.h + outer.n, 0};
    for (uint32_t i = 0; i < outer.n && !err && !q->fail; i++) {
        const hap_t *o = &outer.h[i];
        /* restartJoin queries the original span before intersecting. This
         * matters for signals sampled at the beginning of the query. */
        haps_t r = beat ? pure_haps(q, o->v, o->part)
                        : q_early(q, rat_sub(start, o->whole.b, &err), pat, narrow ? o->part : s);
        uint32_t m = 0;
        for (uint32_t j = 0; j < r.n; j++) {
            hap_t *a = &r.h[j];
            if (beat) {
                a->whole.e = rat_add(a->whole.b, end, &err);
                a->whole.b = rat_add(a->whole.b, start, &err);
                if (!span_sect(a->part, a->whole, &a->part)) continue;
            } else {
                if (!span_sect(a->part, o->part, &a->part)) continue;
                if (a->has_whole && !span_sect(a->whole, o->whole, &a->whole)) continue;
            }
            r.h[m++] = *a;
        }
        r.n = m;
        settle(&out, r);
    }
    if (err) q_fail(q, MSG_OVERFLOW);
    settle(&acc, out);
    return acc;
}

/* Strudel's bjorklund (euclid.mjs), whose groups stay all alike: x and y are the bit strings
 * of the two kinds of group, ons and offs how many of each. At most 256 steps. */
typedef struct { uint32_t w[8]; uint32_t n; } bits_t;

static int bit(const bits_t *b, uint32_t i) { return (int)(b->w[i >> 5] >> (i & 31)) & 1; }
static void bit_push(bits_t *b, int v) { if (v) b->w[b->n >> 5] |= 1u << (b->n & 31); b->n++; }
static void bits_cat(bits_t *d, const bits_t *a) { for (uint32_t i = 0; i < a->n; i++) bit_push(d, bit(a, i)); }

static void bjorklund(int64_t ons, int64_t steps, bits_t *out)
{
    int inverted = ons < 0;
    int64_t a = inverted ? -ons : ons, offs = steps - a;
    bits_t x = {{1}, 1}, y = {{0}, 1};
    while ((a < offs ? a : offs) > 1) {
        bits_t xy = x;
        bits_cat(&xy, &y);
        if (a > offs) {   /* left */
            int64_t t = a - offs;
            y = x;
            a = offs;
            offs = t;
        } else {          /* right */
            offs -= a;
        }
        x = xy;
    }
    *out = (bits_t){{0}, 0};
    for (int64_t i = 0; i < a; i++) bits_cat(out, &x);
    for (int64_t i = 0; i < offs; i++) bits_cat(out, &y);
    if (inverted)
        for (uint32_t i = 0; i < out->n; i++) out->w[i >> 5] ^= 1u << (i & 31);
}

/* apply_euclid's structure: fastcat of the bits, rotated as JavaScript's rotate(bits, -rotation)
 * (slice semantics, rotation truncated), as haps without values on top of scratch. 0 if q
 * failed. Not inlined: its locals stay off the frame of every nesting level of the query. */
static SP_NOINLINE int euclid_structure(qctx_t *q, uint32_t nargs, const value_t *const *args, span_t s, haps_t *st)
{
    haps_t acc = {scratch_mark(), 0};
    sp_time v[3] = {ZERO, ZERO, ZERO};
    *st = acc;
    for (uint32_t i = 0; i < nargs; i++)
        if (val_fields(args[i]) != V_NUM || val_get(args[i], V_NUM, &v[i])) {
            q_fail(q, "euclid: arguments are not numbers");
            return 0;
        }
    int64_t ons = v[0].num, steps = v[1].num;
    if (v[0].den != 1 || v[1].den != 1 || ons < -steps || ons > steps) {   /* JavaScript's Array(n) throws */
        q_fail(q, "euclid: needs whole numbers, |pulses| <= steps");
        return 0;
    }
    if (steps > 256) { q_fail(q, "euclid: more than 256 steps"); return 0; }
    bits_t bits;
    bjorklund(ons, steps, &bits);
    int64_t len = (int64_t)bits.n, rot = 0;
    if (len == 0) return 1;
    int64_t sl = -(v[2].num / v[2].den);   /* slice(-rotation): ToIntegerOrInfinity truncates */
    rot = sl < 0 ? (len + sl > 0 ? len + sl : 0) : (sl < len ? sl : len);

    cycles_t c;
    span_t piece;
    int e = 0;
    sp_time k = {len, 1};
    cycles_init(&c, (span_t){rat_mul(s.b, k, &e), rat_mul(s.e, k, &e)});
    while (!e && cycles_next(q, &c, &piece)) {   /* the structure: fastcat of the bits */
        int64_t g = rat_floor(piece.b).num;
        if (!bit(&bits, (uint32_t)((g - floor_div(g, len) * len + rot) % len))) continue;
        hap_t *t = hap_new(q);
        if (!t) break;
        t->whole.b = rat_div((sp_time){g, 1}, k, &e);
        t->whole.e = rat_div(rat_add((sp_time){g, 1}, ONE, &e), k, &e);
        t->part.b = rat_div(piece.b, k, &e);
        t->part.e = rat_div(piece.e, k, &e);
        t->has_whole = 1;
        t->v = 0;
        st->n++;
    }
    if (e) { q_fail(q, MSG_OVERFLOW); return 0; }
    return !q->fail;
}

/* pat.struct(_euclidRot(pulses, steps, rotation)) */
static SP_NOINLINE haps_t apply_euclid(qctx_t *q, node_t n, const value_t *const *args, span_t s)
{
    node_hdr *h = node_at(q->p, n);
    uint32_t nargs = h->nkids - 1u;
    haps_t st;
    if (!euclid_structure(q, nargs, args, s, &st)) return (haps_t){st.h, 0};
    return apply_structure(q, h->kid[nargs], st);
}

/* "a .. b": a.squeezeBind(a => b.bind(b => fastcat(a, a +- 1, ..., length floor(|b - a|) + 1))).
 * Each hap of a (with a whole W) squeezes the cycle of the inner pattern into W. */
static SP_NOINLINE haps_t q_rangeseq(qctx_t *q, node_t n, span_t s)
{
    node_hdr *h = node_at(q->p, n);
    uint16_t field = h->aux ? h->aux : V_NUM;
    haps_t outer = {scratch_mark(), 0};
    settle(&outer, query(q, h->kid[0], s));
    haps_t res = {outer.h + outer.n, 0};
    int e = 0;
    for (uint32_t i = 0; i < outer.n && !q->fail && !e; i++) {
        hap_t o = outer.h[i];
        sp_time a;
        if (!o.has_whole || val_get(o.v, V_NUM, &a)) continue;   /* discreteOnly; not a number: no range */
        span_t in = focus_in(&o, &e);
        if (e) break;
        haps_t m = query(q, h->kid[1], in);
        haps_t got = {m.h + m.n, 0};
        for (uint32_t j = 0; j < m.n && !q->fail && !e; j++) {
            hap_t hb = m.h[j];
            sp_time b, d;
            if (val_get(hb.v, V_NUM, &b)) continue;
            d = rat_sub(b, a, &e);
            if (d.num < 0) d.num = -d.num;
            sp_time k = rat_add(rat_floor(d), ONE, &e);
            int64_t cnt = k.num, dir = rat_cmp(a, b) < 0 ? 1 : -1;
            cycles_t c;
            span_t piece;
            cycles_init(&c, (span_t){rat_mul(hb.part.b, k, &e), rat_mul(hb.part.e, k, &e)});
            while (!e && cycles_next(q, &c, &piece)) {   /* fastcat of the range over hb's part */
                int64_t g = rat_floor(piece.b).num;
                hap_t r;
                r.whole = (span_t){rat_div((sp_time){g, 1}, k, &e), rat_div(rat_add((sp_time){g, 1}, ONE, &e), k, &e)};
                r.part = (span_t){rat_div(piece.b, k, &e), rat_div(piece.e, k, &e)};
                r.has_whole = hb.has_whole;   /* bind: the intersection of the two wholes */
                if (hb.has_whole && !span_sect(r.whole, hb.whole, &r.whole)) continue;
                int64_t idx = g - floor_div(g, cnt) * cnt;
                r.v = val_with(q, 0, field, rat_add(a, (sp_time){dir * idx, 1}, &e));
                hap_t *nh = r.v ? hap_new(q) : 0;
                if (!nh) break;
                *nh = r;
                got.n++;
            }
        }
        focus_out(&got, &o, &e);
        settle(&res, got);
    }
    if (e) q_fail(q, MSG_OVERFLOW);
    haps_t r = {outer.h, 0};
    settle(&r, res);
    return r;
}

static haps_t query_node(qctx_t *q, node_t n, span_t s)
{
    node_hdr *h = node_at(q->p, n);
    haps_t acc = {scratch_mark(), 0};
    switch (h->kind) {
    case N_PURE: return pure_haps(q, node_payload(h), s);
    case N_SLOWCAT: return q_slowcat(q, n, s);
    case N_PLYCAT: case N_FASTCAT: return q_fast(q, (sp_time){cat_size(q, h), 1}, q_slowcat, n, s);
    case N_STACK:
        for (uint32_t i = 0; i < h->nkids && !q->fail; i++) settle(&acc, query(q, h->kid[i], s));
        return acc;
    case N_FAST: case N_SLOW: case N_EARLY: case N_LATE: return with_arg(q, n, s, q_apply);
    case N_COMPRESS: {
        const sp_time *be = node_payload(h);
        return cycle_window(q, h->kid[0], s, be[0], be[1], 0);
    }
    case N_BITE: return q_bite(q, n, s);
    case N_ZOOM: return with_args(q, n, s, apply_zoom);
    case N_ECHO: return with_args(q, n, s, apply_echo);
    case N_PLY: case N_PRESS: return with_arg(q, n, s, apply_ply);
    case N_REPEAT: return q_repeat(q, n, s);
    case N_POLY: return join_arg(q, n, s, apply_poly);
    case N_EUCLID: return with_args(q, n, s, apply_euclid);
    case N_RIBBON: case N_BEAT: return with_args(q, n, s, apply_window);
    case N_RANGESEQ: return q_rangeseq(q, n, s);
    case N_REV: case N_SQUEEZE: case N_ITER: case N_EVERY: case N_MASK: case N_BIND: case N_BOUND: case N_RENAME:
        return query_structure(q, n, s);
    case N_OP: case N_TONAL: return query_tonal(q, n, s);
    case N_SILENCE: case N_PARAM: return acc;
    default: return query_signal(q, n, s);
    }
}

haps_t query(qctx_t *q, node_t pat, span_t s)
{
    haps_t r = {scratch_mark(), 0};
    if (q->fail || !pat) return r;
    if (depth == 0) pieces = visits = 0;
    if (++visits > SP_MAX_VISITS) { q_fail(q, MSG_VISITS); return r; }
    if (visits > visit_peak) visit_peak = visits;
    if (depth >= SP_MAX_NEST || SP_STACK_LOW()) { q_fail(q, MSG_DEPTH); return r; }
    if (++depth > depth_peak) depth_peak = depth;
    r = query_node(q, pat, s);
    depth--;
    if (q->fail) r.n = 0;
    return r;
}

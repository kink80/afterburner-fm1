/*
 * Time and structure combinators from Strudel's pattern.mjs (rev, ply, iter, every / firstOf /
 * lastOf, mask), the binding of a patterned argument that a function's result is built from
 * (off, sometimesBy), n() / note() of a lambda's parameter, and compile-time lambdas.
 */
#include "sp_int.h"
#include "rat.h"

static const sp_time ONE = {1, 1};

/* ---- builders ---- */

static node_t make(sp_part *p, uint8_t kind, const node_t *kids, uint16_t n, uint32_t payload)
{
    for (uint16_t i = 0; i < n; i++)
        if (!kids[i]) return 0;
    node_t r = node_new(p, kind, n, payload);
    if (r)
        for (uint16_t i = 0; i < n; i++) node_at(p, r)->kid[i] = kids[i];
    return r;
}

static node_t two(sp_part *p, uint8_t kind, node_t a, node_t b)
{
    node_t k[2] = {a, b};
    return make(p, kind, k, 2, 0);
}

node_t n_rev(sp_part *p, node_t pat) { return make(p, N_REV, &pat, 1, 0); }
node_t n_ply(sp_part *p, node_t factor, node_t pat) { return two(p, N_PLY, factor, pat); }
node_t n_iter(sp_part *p, node_t times, node_t pat) { return two(p, N_ITER, times, pat); }
node_t n_mask(sp_part *p, node_t mask, node_t pat) { return two(p, N_MASK, mask, pat); }

node_t n_every(sp_part *p, node_t n, node_t pat, node_t fpat, int which)
{
    node_t k[3] = {n, pat, fpat};
    node_t r = make(p, N_EVERY, k, 3, 0);
    if (r) node_at(p, r)->aux = (uint8_t)which;
    return r;
}

node_t n_bound(sp_part *p)
{
    node_t r = node_new(p, N_BOUND, 0, 8);
    if (r) *(uint16_t *)node_payload(node_at(p, r)) = r;
    return r;
}

node_t n_bind(sp_part *p, node_t arg, node_t bound, node_t body)
{
    node_t k[2] = {arg, body};
    node_t r = bound ? make(p, N_BIND, k, 2, 8) : 0;
    if (r) *(uint16_t *)node_payload(node_at(p, r)) = bound;
    return r;
}

node_t n_rename(sp_part *p, node_t pat, uint16_t field)
{
    node_t r = make(p, N_RENAME, &pat, 1, 0);
    if (r) node_at(p, r)->aux = (uint8_t)field;
    return r;
}

_Static_assert(V_CONTROLS <= 0xff, "N_RENAME's aux holds a V_ field");

/* ---- compile-time lambdas ---- */

void node_unmark(sp_part *p, node_t n)
{
    node_hdr *h = node_at(p, n);
    if (!h->mark) return;
    h->mark = 0;
    for (uint32_t i = 0; i < h->nkids; i++) node_unmark(p, h->kid[i]);
}

/* The most nodes on a path down from n (query() nests once per node, each into a kid), memoized
 * in the marks so a DAG is walked once; above: the nodes over n on this path. 0 when a path
 * would pass SP_MAX_NEST, without walking deeper. A node being walked is marked 0xffff, so
 * node_unmark finds the marks below it even when the walk stops. */
static uint32_t nest_height(sp_part *p, node_t n, uint32_t above)
{
    node_hdr *h = node_at(p, n);
    if (h->mark) return h->mark != 0xffff && above + h->mark <= SP_MAX_NEST ? h->mark : 0;
    if (above + 1 > SP_MAX_NEST) return 0;
    h->mark = 0xffff;
    uint32_t most = 0;
    for (uint32_t i = 0; i < h->nkids; i++) {
        uint32_t k = nest_height(p, h->kid[i], above + 1);
        if (!k) return 0;
        if (k > most) most = k;
    }
    h->mark = (uint16_t)(most + 1);
    return most + 1;
}

int node_too_deep(sp_part *p, node_t n)
{
    int r = nest_height(p, n, 0) == 0;
    node_unmark(p, n);
    return r;
}

typedef struct { sp_part *p; uint16_t param; node_t arg; int deep; } subst_t;

/* The result for a node already visited: its mark (1: the node itself) */
static node_t result(const sp_part *p, node_t n)
{
    uint16_t m = node_at(p, n)->mark;
    return m == 1 ? n : m;
}

/* n with the parameter replaced, the copies memoized in the marks (so a body that uses a node
 * twice, as superimpose does, stays a DAG and is walked once): mark 1 while visiting and when
 * nothing below changes, else the copy's handle. 0 on failure. */
static node_t subst(subst_t *c, node_t n, uint32_t depth)
{
    node_hdr *h = node_at(c->p, n);
    if (h->mark) return result(c->p, n);
    if (depth >= SP_MAX_NEST) { c->deep = 1; return 0; }
    h->mark = 1;
    if (h->kind == N_PARAM && *(const uint16_t *)node_payload(h) == c->param) {
        h->mark = c->arg;
        return c->arg;
    }
    int changed = 0;
    for (uint32_t i = 0; i < h->nkids; i++) {
        node_t k = subst(c, h->kid[i], depth + 1);
        if (!k) return 0;
        if (k != h->kid[i]) changed = 1;
    }
    if (!changed) return n;
    node_t r = node_new(c->p, h->kind, h->nkids, h->payload);
    if (!r) return 0;
    node_hdr *nh = node_at(c->p, r);
    const uint8_t *from = node_payload(h);
    uint8_t *to = node_payload(nh);
    nh->aux = h->aux;
    for (uint32_t i = 0; i < h->nkids; i++) nh->kid[i] = result(c->p, h->kid[i]);
    for (uint32_t i = 0; i < h->payload; i++) to[i] = from[i];
    h->mark = r;
    return r;
}

node_t func_apply(sp_part *p, const functmpl_t *f, node_t arg, sp_error *err)
{
    subst_t c = {p, f->param, arg, 0};
    if (!f->body || !arg) return 0;
    node_t r = subst(&c, f->body, 0);
    node_unmark(p, f->body);
    if (!r && c.deep) sp_err_set(err, 0, 0, MSG_DEPTH);
    return r;
}

/* ---- values ---- */

int val_truthy(const value_t *v)
{
    sp_time x;
    return !v || val_fields(v) != V_NUM || val_get(v, V_NUM, &x) || x.num != 0;
}

int every_count(const value_t *v, int64_t *n)
{
    sp_time x;
    if (val_fields(v) != V_NUM || val_get(v, V_NUM, &x) || x.den != 1 || x.num < 1 || x.num > ((int64_t)1 << 32))
        return -1;
    *n = x.num;
    return 0;
}

/* ---- the binding of N_BIND / N_BOUND: a stack, as queries nest (they are not reentrant) ---- */

static struct { uint16_t id; const value_t *v; } binds[SP_MAX_NEST];
static uint32_t nbinds;

const value_t *arg_value(qctx_t *q, node_t n)
{
    node_hdr *h = node_at(q->p, n);
    if (h->kind == N_PURE) return node_payload(h);
    if (h->kind != N_BOUND) return 0;
    uint16_t id = *(const uint16_t *)node_payload(h);
    for (uint32_t i = nbinds; i-- > 0;)
        if (binds[i].id == id) return binds[i].v;
    return 0;
}

/* arg.fmap(x => body(x)).innerJoin(): the body over each argument hap's part, x bound */
static SP_NOINLINE haps_t q_bind(qctx_t *q, node_t n, span_t s)
{
    node_hdr *h = node_at(q->p, n);
    uint16_t id = *(const uint16_t *)node_payload(h);
    haps_t outer = {scratch_mark(), 0};
    settle(&outer, query(q, h->kid[0], s));
    haps_t inner = {outer.h + outer.n, 0};
    for (uint32_t i = 0; i < outer.n && !q->fail; i++) {
        if (nbinds == SP_MAX_NEST) { q_fail(q, MSG_DEPTH); break; }
        binds[nbinds].id = id;
        binds[nbinds++].v = outer.h[i].v;
        haps_t r = query(q, h->kid[1], outer.h[i].part);
        nbinds--;
        settle(&inner, r);
    }
    haps_t r = {outer.h, 0};
    settle(&r, inner);
    return r;
}

/* ---- queries ---- */

/* rev: each cycle piece [b, e) of cycle c queries [2c + 1 - e, 2c + 1 - b) and reflects the
 * haps back (splitQueries, then Strudel's reflect) */
static SP_NOINLINE haps_t q_rev(qctx_t *q, node_t n, span_t s)
{
    node_hdr *h = node_at(q->p, n);
    haps_t acc = {scratch_mark(), 0};
    cycles_t c;
    span_t piece;
    int e = 0;
    cycles_init(&c, s);
    while (!e && cycles_next(q, &c, &piece)) {
        sp_time cyc = rat_floor(piece.b);
        sp_time sum = rat_add(rat_add(cyc, cyc, &e), ONE, &e);
        span_t rs = {rat_sub(sum, piece.e, &e), rat_sub(sum, piece.b, &e)};
        if (e) break;
        haps_t r = query(q, h->kid[0], rs);
        for (uint32_t i = 0; i < r.n && !e; i++) {
            hap_t *hp = &r.h[i];
            span_t *sp[2] = {&hp->part, hp->has_whole ? &hp->whole : 0};
            for (int j = 0; j < 2; j++) {
                if (!sp[j]) continue;
                sp_time b = sp[j]->b;
                sp[j]->b = rat_sub(sum, sp[j]->e, &e);
                sp[j]->e = rat_sub(sum, b, &e);
            }
        }
        settle(&acc, r);
    }
    if (e) { q_fail(q, MSG_OVERFLOW); acc.n = 0; }
    return acc;
}

/* ply, for one factor f: each hap of pat (with a whole W) squeezes pure(value)._fast(f) into W:
 * outer time t is inner time sam(W.b) + (t - W.b) / |W|; the inner haps' wholes are cut to W
 * and their parts to the outer part (squeezeJoin's munge) */
static SP_NOINLINE haps_t apply_ply(qctx_t *q, node_t n, const value_t *arg, span_t s)
{
    node_hdr *h = node_at(q->p, n);
    haps_t outer = {scratch_mark(), 0};
    sp_time f;
    int e = 0;
    if (val_fields(arg) != V_NUM || val_get(arg, V_NUM, &f)) { q_fail(q, "ply: argument is not a number"); return outer; }
    if (f.num == 0) return outer;   /* _fast(0) is silence */
    settle(&outer, query(q, h->kid[1], s));
    haps_t res = {outer.h + outer.n, 0};
    for (uint32_t i = 0; i < outer.n && !q->fail && !e; i++) {
        hap_t o = outer.h[i];
        if (!o.has_whole) continue;   /* discreteOnly */
        sp_time sam = rat_floor(o.whole.b), len = rat_sub(o.whole.e, o.whole.b, &e);
        if (len.num <= 0) { q_fail(q, "ply: an event of no length"); break; }
        span_t in = {rat_add(sam, rat_div(rat_sub(o.part.b, o.whole.b, &e), len, &e), &e),
                     rat_add(sam, rat_div(rat_sub(o.part.e, o.whole.b, &e), len, &e), &e)};
        cycles_t c;
        span_t piece;
        cycles_init(&c, (span_t){rat_mul(in.b, f, &e), rat_mul(in.e, f, &e)});
        while (!e && cycles_next(q, &c, &piece)) {
            sp_time g = rat_floor(piece.b);
            hap_t r;
            r.whole = (span_t){rat_div(g, f, &e), rat_div(rat_add(g, ONE, &e), f, &e)};
            r.part = (span_t){rat_div(piece.b, f, &e), rat_div(piece.e, f, &e)};
            span_t *sp[2] = {&r.whole, &r.part};
            for (int x = 0; x < 2; x++) {   /* back to outer time */
                sp[x]->b = rat_add(o.whole.b, rat_mul(rat_sub(sp[x]->b, sam, &e), len, &e), &e);
                sp[x]->e = rat_add(o.whole.b, rat_mul(rat_sub(sp[x]->e, sam, &e), len, &e), &e);
            }
            if (e) break;
            if (!span_sect(r.whole, o.whole, &r.whole) || !span_sect(r.part, o.part, &r.part)) continue;
            r.has_whole = 1;
            r.v = o.v;
            hap_t *nh = hap_new(q);
            if (!nh) break;
            *nh = r;
            res.n++;
        }
    }
    if (e) q_fail(q, MSG_OVERFLOW);
    haps_t r = {outer.h, 0};
    settle(&r, res);
    return r;
}

/* iter, for one times t: slowcat of k = trunc(t) patterns (Array.from's length; none when
 * t < 1), pattern i being pat.early(i / t). Cycle c plays i = c mod k, its query moved back
 * by slowcat's offset c - floor(c / k) and on by i / t. */
static SP_NOINLINE haps_t apply_iter(qctx_t *q, node_t n, const value_t *arg, span_t s)
{
    node_hdr *h = node_at(q->p, n);
    haps_t acc = {scratch_mark(), 0};
    sp_time t;
    int e = 0;
    if (val_fields(arg) != V_NUM || val_get(arg, V_NUM, &t)) { q_fail(q, "iter: argument is not a number"); return acc; }
    int64_t k = t.num / t.den;
    if (k < 1) return acc;
    cycles_t c;
    span_t piece;
    cycles_init(&c, s);
    while (!e && cycles_next(q, &c, &piece)) {
        int64_t sam = rat_floor(piece.b).num, i = sam % k, fl = sam / k;
        if (i < 0) { i += k; fl--; }
        sp_time shift = rat_sub(rat_div((sp_time){i, 1}, t, &e), (sp_time){sam - fl, 1}, &e);
        span_t qs = {rat_add(piece.b, shift, &e), rat_add(piece.e, shift, &e)};
        if (e) break;
        haps_t r = query(q, h->kid[1], qs);
        for (uint32_t j = 0; j < r.n && !e; j++) {
            hap_t *hp = &r.h[j];
            hp->part.b = rat_sub(hp->part.b, shift, &e);
            hp->part.e = rat_sub(hp->part.e, shift, &e);
            if (hp->has_whole) {
                hp->whole.b = rat_sub(hp->whole.b, shift, &e);
                hp->whole.e = rat_sub(hp->whole.e, shift, &e);
            }
        }
        settle(&acc, r);
    }
    if (e) { q_fail(q, MSG_OVERFLOW); acc.n = 0; }
    return acc;
}

/* every / firstOf / lastOf, for one n: slowcatPrime of n patterns, f(pat) first (last for
 * lastOf). Cycle c plays pattern Math.floor(c) % n, JavaScript's remainder: in cycles before
 * 0 it is negative (or -0) and there is no such pattern, so those cycles are silent, but for
 * the ones where it is -0 (pattern 0). */
static SP_NOINLINE haps_t apply_every(qctx_t *q, node_t n, const value_t *arg, span_t s)
{
    node_hdr *h = node_at(q->p, n);
    static const char *const msg[] = {
        "firstOf: needs a whole number of cycles, at least 1", "lastOf: needs a whole number of cycles, at least 1",
        "every: needs a whole number of cycles, at least 1",
    };
    haps_t acc = {scratch_mark(), 0};
    int64_t k;
    if (every_count(arg, &k)) { q_fail(q, msg[h->aux > EVERY_EVERY ? EVERY_EVERY : h->aux]); return acc; }
    cycles_t c;
    span_t piece;
    cycles_init(&c, s);
    while (cycles_next(q, &c, &piece)) {
        int64_t i = rat_floor(piece.b).num % k;
        if (i < 0) continue;
        int f = h->aux == EVERY_LAST ? i == k - 1 : i <= (h->aux > EVERY_EVERY ? h->aux - EVERY_EVERY : 0);
        settle(&acc, query(q, h->kid[f ? 2 : 1], piece));
    }
    return acc;
}

/* pat.mask(mask) = pat.keepif.in(mask): Strudel's appLeft. Each hap of pat queries the mask
 * over its whole (or part); each true mask hap keeps it, its part cut to the mask hap's. */
static SP_NOINLINE haps_t q_mask(qctx_t *q, node_t n, span_t s)
{
    node_hdr *h = node_at(q->p, n);
    haps_t pat = {scratch_mark(), 0};
    settle(&pat, query(q, h->kid[1], s));
    haps_t res = {pat.h + pat.n, 0};
    for (uint32_t i = 0; i < pat.n && !q->fail; i++) {
        hap_t a = pat.h[i];
        haps_t m = query(q, h->kid[0], whole_or_part(&a));
        uint32_t k = 0;
        for (uint32_t j = 0; j < m.n; j++) {
            span_t part;
            if (!val_truthy(m.h[j].v) || !span_sect(a.part, m.h[j].part, &part)) continue;
            m.h[k] = a;
            m.h[k++].part = part;
        }
        m.n = k;
        settle(&res, m);
    }
    haps_t r = {pat.h, 0};
    settle(&r, res);
    return r;
}

/* n(x) / note(x) / gain(x) ... of values only known while querying (a lambda's parameter,
 * arithmetic, scale): as map_values does to literals at compile time, the plain number becomes
 * the control (createParam's withVal: {value: x, ...} gives {control: x, ...}), a note name a
 * MIDI note for note. Values that already hold the control are an error (Strudel would make
 * {n: {n: ...}}, which plays nothing); so is n of a note name, a word or the name scale and
 * transpose make (Strudel plays the note's nearest step in the part scale's scale, which this
 * engine does not do). */
static const char *control_name(uint16_t to)
{
    switch (to) {
    case V_N: return "n";
    case V_NOTE: return "note";
    case V_GAIN: return "gain";
    case V_VEL: return "velocity";
    default: return "clip";
    }
}

static SP_NOINLINE void rename_fail(qctx_t *q, uint16_t to, const char *msg, const char *word)
{
    sp_error e;
    char buf[sizeof e.msg];
    uint32_t i = 0;
    const char *part[3] = {control_name(to), msg, word ? word : ""};
    for (int k = 0; k < 3; k++)
        for (const char *x = part[k]; *x && i < sizeof buf - 1; x++) buf[i++] = *x;
    buf[i] = 0;
    q_fail(q, buf);
}

static SP_NOINLINE const value_t *renamed(qctx_t *q, const value_t *v, uint16_t to)
{
    sp_time t[V_BITS];
    uint16_t f = val_load(v, t);
    if ((f & (V_SYM | V_NUM)) == V_SYM && !(f & V_CONTROLS)) {
        const char *w = sym_str(q->p, val_sym(v));
        uint32_t len = 0;
        int32_t midi;
        for (const char *x = w; *x; x++, len++)
            if (*x == ':') { rename_fail(q, to, ": ':' only in scale names", 0); return 0; }
        if (to == V_N) { rename_fail(q, to, ": note names need note(...), not n(...)", 0); return 0; }
        if (to != V_NOTE) { rename_fail(q, to, ": expects numbers", 0); return 0; }
        if (note_name_info(w, len, &midi, &t[VI_NAME])) { rename_fail(q, to, ": not a note: ", w); return 0; }
        t[VI_NOTE] = (sp_time){midi, 1};
        return val_store(q, v, (uint16_t)((f & ~V_SYM) | V_NOTE | V_NAME), t);
    }
    if (!(f & V_CONTROLS) && (f & (V_NAME | V_SCALE)) && to != V_NOTE) {   /* a plain note name (scale, transpose) */
        rename_fail(q, to, to == V_N ? ": note names need note(...), not n(...)" : ": expects numbers", 0);
        return 0;
    }
    if (!(f & V_NUM) || (f & to)) { rename_fail(q, to, ": the pattern already holds controls", 0); return 0; }
    value_t *nv = value_new(q, v);
    if (nv) val_rename(nv, V_NUM, to);
    return nv;
}

static SP_NOINLINE haps_t q_rename(qctx_t *q, node_t n, span_t s)
{
    node_hdr *h = node_at(q->p, n);
    haps_t r = query(q, h->kid[0], s);
    const value_t *last = 0, *made = 0;
    for (uint32_t i = 0; i < r.n && !q->fail; i++) {
        const value_t *v = r.h[i].v;
        if (v != last) {   /* haps of one literal share its value */
            made = renamed(q, v, h->aux);
            last = v;
        }
        r.h[i].v = made;
    }
    if (q->fail) r.n = 0;
    return r;
}

SP_NOINLINE haps_t query_structure(qctx_t *q, node_t n, span_t s)
{
    node_hdr *h = node_at(q->p, n);
    haps_t r = {scratch_mark(), 0};
    const value_t *v;
    switch (h->kind) {
    case N_REV: return q_rev(q, n, s);
    case N_PLY: return with_arg(q, n, s, apply_ply);
    case N_ITER: return with_arg(q, n, s, apply_iter);
    case N_EVERY: return with_arg(q, n, s, apply_every);
    case N_MASK: return q_mask(q, n, s);
    case N_BIND: return q_bind(q, n, s);
    case N_BOUND:
        v = arg_value(q, n);
        if (v) return pure_haps(q, v, s);
        q_fail(q, "internal: unbound argument");
        return r;
    case N_RENAME: return q_rename(q, n, s);
    default: q_fail(q, "internal: node kind not handled"); return r;
    }
}

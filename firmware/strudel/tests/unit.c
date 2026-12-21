#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "../src/rat.h"
#include "../src/sp_int.h"
#include "../src/scales.h"

static int is(sp_time t, int64_t n, int64_t d) { return t.num == n && t.den == d; }

/* ---- query core (Task 2) ---- */

static sp_part qpart;
static sp_part *fresh(void) { memset(&qpart, 0, sizeof qpart); return &qpart; }

static sp_time T(int64_t n, int64_t d) { int e = 0; return rat(n, d, &e); }
static node_t num(sp_part *p, int64_t n, int64_t d) { return n_pure_with(p, NULL, V_NUM, T(n, d)); }
static node_t nn(sp_part *p, int64_t n) { return n_pure_with(p, NULL, V_N, T(n, 1)); }
static const value_t *vn(sp_part *p, int64_t n, int64_t d) { return val_with_tree(p, NULL, V_N, T(n, d)); }
static int vget(const value_t *v, uint16_t field, int64_t n, int64_t d) { sp_time t; return val_get(v, field, &t) == 0 && is(t, n, d); }

static sp_error qerr;
static int run(sp_part *p, node_t root, sp_time b, sp_time e, sp_event *out, uint32_t max)
{
    memset(&qerr, 0, sizeof qerr);
    assert(sp__set_root(p, root) == 0);
    return sp_query(p, b, e, out, max, &qerr);
}
static int ev(const sp_event *x, int64_t bn, int64_t bd, int64_t en, int64_t ed, int note, int vel)
{
    return is(x->begin, bn, bd) && is(x->end, en, ed) && x->note == note && x->velocity == vel;
}
static int same_ev(const sp_event *a, const sp_event *b)
{
    return rat_cmp(a->begin, b->begin) == 0 && rat_cmp(a->end, b->end) == 0 &&
           a->note == b->note && a->velocity == b->velocity;
}
/* query [0,1) equals [0,1/3) followed by [1/3,1): each event comes once, from the span holding its start */
static void split_invariant(sp_part *p, node_t root)
{
    sp_event all[64], a[64], b[64];
    int n = run(p, root, T(0, 1), T(1, 1), all, 64);
    int na = run(p, root, T(0, 1), T(1, 3), a, 64);
    int nb = run(p, root, T(1, 3), T(1, 1), b, 64);
    assert(n >= 0 && na >= 0 && nb >= 0 && n == na + nb);
    for (int i = 0; i < na; i++) assert(same_ev(&all[i], &a[i]));
    for (int i = 0; i < nb; i++) assert(same_ev(&all[na + i], &b[i]));
}

static void test_query(void)
{
    sp_part *p;
    sp_event o[64];
    node_t k[3], root;
    int n;

    /* fastcat(0 2 4) of n values */
    p = fresh();
    k[0] = nn(p, 0); k[1] = nn(p, 2); k[2] = nn(p, 4);
    root = n_fastcat(p, k, 3);
    assert(root);
    n = run(p, root, T(0, 1), T(1, 1), o, 64);
    assert(n == 3 && qerr.msg[0] == 0);
    assert(ev(&o[0], 0, 1, 1, 3, 48, 114));
    assert(ev(&o[1], 1, 3, 2, 3, 50, 114));
    assert(ev(&o[2], 2, 3, 1, 1, 52, 114));
    split_invariant(p, root);

    /* max smaller than the event count: an error, never a silent truncation; exactly max is fine */
    n = run(p, root, T(0, 1), T(1, 1), o, 2);
    assert(n == -1 && strcmp(qerr.msg, "sp_query: more events than max") == 0 && qerr.line == 0 && qerr.col == 0);
    assert(run(p, root, T(0, 1), T(1, 1), NULL, 0) == -1 && strstr(qerr.msg, "more events than max"));
    assert(run(p, root, T(0, 1), T(1, 1), o, 3) == 3 && qerr.msg[0] == 0);
    assert(run(p, root, T(1, 1), T(1, 1), NULL, 0) == 0 && qerr.msg[0] == 0);   /* nothing to return */

    /* slowcat(a, b): a, b, a */
    p = fresh();
    k[0] = nn(p, 0); k[1] = nn(p, 2);
    root = n_slowcat(p, k, 2);
    for (int c = 0; c < 3; c++) {
        n = run(p, root, T(c, 1), T(c + 1, 1), o, 64);
        assert(n == 1 && ev(&o[0], c, 1, c + 1, 1, c == 1 ? 50 : 48, 114));
    }
    split_invariant(p, root);
    /* cycles before 0 count backwards: slowcat(a,b,c) gives c at -1, b at -2 */
    k[2] = nn(p, 4);
    root = n_slowcat(p, k, 3);
    assert(run(p, root, T(-1, 1), T(0, 1), o, 64) == 1 && o[0].note == 52);
    assert(run(p, root, T(-2, 1), T(-1, 1), o, 64) == 1 && o[0].note == 50);
    /* one query over several cycles */
    n = run(p, root, T(0, 1), T(4, 1), o, 64);
    assert(n == 4 && o[0].note == 48 && o[1].note == 50 && o[2].note == 52 && o[3].note == 48);
    assert(ev(&o[3], 3, 1, 4, 1, 48, 114));

    /* nested slowcat keeps its own cycles: slowcat(slowcat(a,b), c) = a c b c a */
    p = fresh();
    k[0] = nn(p, 0); k[1] = nn(p, 2);
    k[0] = n_slowcat(p, k, 2); k[1] = nn(p, 4);
    root = n_slowcat(p, k, 2);
    {
        static const int want[5] = {48, 52, 50, 52, 48};
        for (int c = 0; c < 5; c++)
            assert(run(p, root, T(c, 1), T(c + 1, 1), o, 64) == 1 && o[0].note == want[c]);
    }

    /* fast(2, fastcat(a, b)): 4 events */
    p = fresh();
    k[0] = nn(p, 0); k[1] = nn(p, 2);
    root = n_fast(p, num(p, 2, 1), n_fastcat(p, k, 2));
    n = run(p, root, T(0, 1), T(1, 1), o, 64);
    assert(n == 4);
    assert(ev(&o[0], 0, 1, 1, 4, 48, 114) && ev(&o[1], 1, 4, 1, 2, 50, 114));
    assert(ev(&o[2], 1, 2, 3, 4, 48, 114) && ev(&o[3], 3, 4, 1, 1, 50, 114));
    split_invariant(p, root);

    /* late(1/4, a): one event at 1/4, none at 0 */
    p = fresh();
    root = n_late(p, num(p, 1, 4), nn(p, 0));
    n = run(p, root, T(0, 1), T(1, 1), o, 64);
    assert(n == 1 && ev(&o[0], 1, 4, 5, 4, 48, 114));
    split_invariant(p, root);

    /* early(1/3, fastcat(a b c)) = b c a */
    p = fresh();
    k[0] = nn(p, 0); k[1] = nn(p, 2); k[2] = nn(p, 4);
    root = n_early(p, num(p, 1, 3), n_fastcat(p, k, 3));
    n = run(p, root, T(0, 1), T(1, 1), o, 64);
    assert(n == 3 && ev(&o[0], 0, 1, 1, 3, 50, 114) && ev(&o[1], 1, 3, 2, 3, 52, 114) &&
           ev(&o[2], 2, 3, 1, 1, 48, 114));
    split_invariant(p, root);

    /* slow(2, fastcat(a b)) */
    p = fresh();
    k[0] = nn(p, 0); k[1] = nn(p, 2);
    root = n_slow(p, num(p, 2, 1), n_fastcat(p, k, 2));
    n = run(p, root, T(0, 1), T(2, 1), o, 64);
    assert(n == 2 && ev(&o[0], 0, 1, 1, 1, 48, 114) && ev(&o[1], 1, 1, 2, 1, 50, 114));

    /* patterned factors, joined as Strudel's register joins them (innerJoin); values from Strudel */
    p = fresh();
    k[0] = nn(p, 0); k[1] = nn(p, 2);
    {
        node_t ab = n_fastcat(p, k, 2), f[2];
        f[0] = num(p, 1, 1); f[1] = num(p, 2, 1);
        root = n_fast(p, n_fastcat(p, f, 2), ab);            /* "0 2".fast("1 2") */
        n = run(p, root, T(0, 1), T(1, 1), o, 64);
        assert(n == 3 && ev(&o[0], 0, 1, 1, 2, 48, 114) && ev(&o[1], 1, 2, 3, 4, 48, 114) &&
               ev(&o[2], 3, 4, 1, 1, 50, 114));
        split_invariant(p, root);

        root = n_fast(p, n_slowcat(p, f, 2), ab);            /* "0 2".fast("<1 2>") */
        n = run(p, root, T(0, 1), T(2, 1), o, 64);
        assert(n == 6 && ev(&o[0], 0, 1, 1, 2, 48, 114) && ev(&o[1], 1, 2, 1, 1, 50, 114) &&
               ev(&o[2], 1, 1, 5, 4, 48, 114) && ev(&o[5], 7, 4, 2, 1, 50, 114));

        root = n_slow(p, n_fastcat(p, f, 2), ab);            /* "0 2".slow("1 2") */
        n = run(p, root, T(0, 1), T(2, 1), o, 64);
        assert(n == 2 && ev(&o[0], 0, 1, 1, 2, 48, 114) && ev(&o[1], 1, 1, 3, 2, 48, 114));

        f[0] = num(p, 0, 1); f[1] = num(p, 1, 4);
        root = n_late(p, n_fastcat(p, f, 2), ab);            /* "0 2".late("0 0.25") */
        n = run(p, root, T(0, 1), T(1, 1), o, 64);
        assert(n == 2 && ev(&o[0], 0, 1, 1, 2, 48, 114) && ev(&o[1], 3, 4, 5, 4, 50, 114));
        split_invariant(p, root);
    }

    /* stack: sorted by begin, then note */
    p = fresh();
    k[0] = nn(p, 4); k[1] = nn(p, 0);
    root = n_stack(p, k, 2);
    n = run(p, root, T(0, 1), T(1, 1), o, 64);
    assert(n == 2 && ev(&o[0], 0, 1, 1, 1, 48, 114) && ev(&o[1], 0, 1, 1, 1, 52, 114));
    root = n_stack(p, k, 1);
    assert(run(p, root, T(0, 1), T(1, 1), o, 64) == 1 && o[0].note == 52);

    /* zero and negative factors: fast(0) and fast(-1) are silent, fast(-1).fast(-1) plays */
    p = fresh();
    assert(run(p, n_fast(p, num(p, 0, 1), nn(p, 0)), T(0, 1), T(1, 1), o, 64) == 0);
    assert(run(p, n_slow(p, num(p, 0, 1), nn(p, 0)), T(0, 1), T(1, 1), o, 64) == 0);
    assert(run(p, n_fast(p, num(p, -1, 1), nn(p, 0)), T(0, 1), T(1, 1), o, 64) == 0);
    root = n_fast(p, num(p, -1, 1), n_fast(p, num(p, -1, 1), nn(p, 0)));
    assert(run(p, root, T(0, 1), T(1, 1), o, 64) == 1 && ev(&o[0], 0, 1, 1, 1, 48, 114));
    assert(qerr.msg[0] == 0);

    /* silence, no root, empty or backwards span */
    p = fresh();
    assert(run(p, n_silence(p), T(0, 1), T(1, 1), o, 64) == 0);
    assert(run(p, 0, T(0, 1), T(1, 1), o, 64) == 0);
    root = nn(p, 0);
    assert(run(p, root, T(1, 2), T(1, 2), o, 64) == 0);
    assert(run(p, root, T(1, 1), T(0, 1), o, 64) == 0);
    assert(run(p, root, T(1, 2), T(3, 2), o, 64) == 1 && ev(&o[0], 1, 1, 2, 1, 48, 114));

    /* output values: note rounds, n is C3 chromatic (48 + ceil n), gain x velocity, clip */
    p = fresh();
    {
        const value_t *v = vn(p, 1, 2);
        k[0] = n_pure(p, v);                                   /* n 0.5 -> 49 */
        v = vn(p, -1, 2); k[1] = n_pure(p, v);                 /* n -0.5 -> 48 */
        root = n_fastcat(p, k, 2);
        n = run(p, root, T(0, 1), T(1, 1), o, 64);
        assert(n == 2 && o[0].note == 49 && o[1].note == 48);

        v = val_with_tree(p, vn(p, 0, 1), V_NOTE, T(121, 2));
        v = val_with_tree(p, v, V_GAIN, T(1, 2));
        root = n_pure_with(p, v, V_CLIP, T(1, 2));                                       /* note 60.5 -> 61; 0.45*127 -> 57 */
        n = run(p, root, T(0, 1), T(1, 1), o, 64);
        assert(n == 1 && ev(&o[0], 0, 1, 1, 2, 61, 57));

        v = val_with_tree(p, vn(p, 0, 1), V_VEL, T(2, 1));    /* clamped to 1 */
        assert(run(p, n_pure(p, v), T(0, 1), T(1, 1), o, 64) == 1 && o[0].velocity == 127);
        v = val_with_tree(p, v, V_VEL, T(0, 1));              /* velocity 0 would be a note-off: dropped */
        assert(run(p, n_pure(p, v), T(0, 1), T(1, 1), o, 64) == 0);
        v = vn(p, 80, 1);                                      /* 128: no MIDI note, dropped */
        assert(run(p, n_pure(p, v), T(0, 1), T(1, 1), o, 64) == 0);
        assert(run(p, num(p, 3, 1), T(0, 1), T(1, 1), o, 64) == 0);   /* no n or note: dropped */
        assert(qerr.msg[0] == 0);
    }

    /* errors: scratch pool full, time overflow, a factor that is not a number */
    p = fresh();
    n = run(p, n_fast(p, num(p, 1000, 1), nn(p, 0)), T(0, 1), T(1, 1), o, 64);
    assert(n == -1 && strstr(qerr.msg, "scratch"));
    n = run(p, n_fast(p, num(p, INT64_MAX / 2, 1), nn(p, 0)), T(2, 1), T(3, 1), o, 64);
    assert(n == -1 && strstr(qerr.msg, "overflow"));
    n = run(p, n_fast(p, nn(p, 2), nn(p, 0)), T(0, 1), T(1, 1), o, 64);
    assert(n == -1 && strstr(qerr.msg, "fast"));
    assert(strlen(qerr.msg) < sizeof qerr.msg);
    root = nn(p, 0);                                           /* the part still plays after an error */
    assert(run(p, root, T(0, 1), T(1, 1), o, 64) == 1 && qerr.msg[0] == 0);

    /* builders: 0 when the tree pool is full, and a 0 child gives 0 */
    p = fresh();
    root = nn(p, 0);
    assert(root != 0);
    while (n_silence(p)) {}
    assert(nn(p, 0) == 0 && n_silence(p) == 0);
    k[0] = 0; k[1] = root;
    assert(n_fastcat(p, k, 2) == 0 && n_stack(p, k, 2) == 0 && n_fast(p, 0, root) == 0);

    /* haps point at their value: a literal's haps share the value in the tree, no copy */
    p = fresh();
    {
        sp_error e2 = {0};
        qctx_t q = {p, &e2, 0};
        node_t a = nn(p, 2), k2[2] = {a, a};
        scratch_reset();
        haps_t hs = query(&q, n_fastcat(p, k2, 2), (span_t){T(0, 1), T(1, 1)});
        assert(!q.fail && hs.n == 2);
        assert(hs.h[0].v == node_payload(node_at(p, a)) && hs.h[1].v == hs.h[0].v);
        assert(sizeof(hap_t) == (sizeof(void *) == 8 ? 80 : 72));   /* README.md, Memory */

        /* a value made during a query sits at the far end of scratch: freeing haps cannot touch it */
        scratch_reset();
        void *m = scratch_mark();
        value_t *nv = value_new(&q, hs.h[0].v);
        assert(nv && val_fields(nv) == V_N && vget(nv, V_N, 2, 1));
        hap_t *h = scratch_alloc(sizeof *h);
        assert(h && (void *)h == m);                       /* haps still start at the bottom */
        memset(h, 0xff, sizeof *h);
        scratch_release(m);
        assert(val_fields(nv) == V_N && vget(nv, V_N, 2, 1));
        assert(val_fields(value_new(&q, NULL)) == 0);
        while (scratch_alloc(sizeof(hap_t))) {}            /* the two ends meet: both report full */
        while (scratch_alloc(8)) {}
        assert(value_new(&q, NULL) == NULL && q.fail && strstr(e2.msg, "scratch"));
        assert(val_fields(nv) == V_N && vget(nv, V_N, 2, 1));
        scratch_reset();
    }

    /* error messages are truncated to 63 characters plus NUL */
    {
        char m[101];
        memset(m, 'x', 100); m[100] = 0;
        sp_err_set(&qerr, 2, 4, m);
        assert(strlen(qerr.msg) == 63 && qerr.line == 2 && qerr.col == 4);
    }
}

/* ---- values: variable length, only the fields present ---- */

static void test_values(void)
{
    sp_part *p = fresh();
    sp_time t;
    const value_t *a = val_with_tree(p, NULL, V_NUM, T(3, 4));
    assert(a && val_fields(a) == V_NUM && val_size(a) == 8 + 16);
    assert(vget(a, V_NUM, 3, 4) && val_get(a, V_N, &t) != 0 && val_sym(a) == 0);
    assert(val_get(a, V_NUM | V_N, &t) != 0);                 /* one field at a time */

    /* fields added in any order read back the same; replacing one keeps the size */
    const value_t *b = val_with_tree(p, val_with_tree(p, a, V_CLIP, T(1, 2)), V_N, T(-5, 1));
    const value_t *c = val_with_tree(p, val_with_tree(p, val_with_tree(p, NULL, V_N, T(-5, 1)), V_CLIP, T(1, 2)), V_NUM, T(3, 4));
    assert(val_fields(b) == (V_NUM | V_N | V_CLIP) && val_size(b) == 8 + 3 * 16);
    assert(val_size(b) == val_size(c) && memcmp(b, c, val_size(b)) == 0);
    assert(vget(b, V_NUM, 3, 4) && vget(b, V_N, -5, 1) && vget(b, V_CLIP, 1, 2));
    const value_t *d = val_with_tree(p, b, V_N, T(7, 1));
    assert(val_size(d) == val_size(b) && vget(d, V_N, 7, 1) && vget(d, V_NUM, 3, 4) && vget(b, V_N, -5, 1));
    assert(val_with_tree(p, a, V_NUM | V_N, T(1, 1)) == NULL);   /* not one field */

    /* a copy, and words */
    const value_t *e = val_with_tree(p, b, 0, T(0, 1));
    assert(e != b && memcmp(e, b, val_size(b)) == 0);
    assert(val_sym(val_with_tree(p, NULL, V_SYM, T(40, 1))) == 40);

    /* rename in place: n("0") turns the literal's num into n */
    value_t *f = val_with_tree(p, b, V_GAIN, T(1, 4));
    uint32_t size = val_size(f);
    assert(val_rename(f, V_NUM, V_NOTE) == 0 && val_size(f) == size);
    assert(val_fields(f) == (V_N | V_NOTE | V_GAIN | V_CLIP));
    assert(vget(f, V_NOTE, 3, 4) && vget(f, V_N, -5, 1) && vget(f, V_GAIN, 1, 4) && vget(f, V_CLIP, 1, 2));
    assert(val_rename(f, V_NUM, V_N) == -1 && val_rename(f, V_N, V_NOTE) == -1);

    /* a pure node holds the value inline: 8 bytes of node header + 8 of value header + 16 per field */
    p = fresh();
    node_t n = num(p, 1, 1);
    uint32_t used = sp__tree_used(p);
    assert(n && used == 8 + 32);   /* 8: offset 0 is never a node */
    num(p, 2, 1);
    assert(sp__tree_used(p) == 8 + 2 * 32);
}

/*
 * How many one-field literals fit: "0 0 ... 0" (k numbers) takes 8 (reserved) + 32 per
 * literal + the fastcat node (8 + 2k rounded up to 8). 481 fit (16376 bytes); 482 do not.
 * (Before values were variable length a literal took 120 bytes: 134 fitted.)
 */
#define MAX_LITERALS 481
static void test_tree_capacity(void)
{
    static sp_part cp;
    static char src[2 * MAX_LITERALS + 8];
    sp_error e;
    for (uint32_t k = MAX_LITERALS; k <= MAX_LITERALS + 1; k++) {
        uint32_t len = 0;
        src[len++] = '"';
        for (uint32_t i = 0; i < k; i++) { src[len++] = '0'; src[len++] = ' '; }
        src[len - 1] = '"';
        memset(&e, 0, sizeof e);
        int r = sp_compile(&cp, src, len, &e);
        if (k == MAX_LITERALS) {
            assert(r == 0 && sp__tree_used(&cp) == 16 + 32 * k + ((2 * k + 7) & ~7u));
            assert(SP_TREE_BYTES - sp__tree_used(&cp) < 32);   /* not room for one more */
        } else {
            assert(r != 0 && strcmp(e.msg, SP_MSG_TREE_FULL) == 0 && e.line == 1 && e.col == 2);
        }
    }
}

/* ---- pool limits (Task 9) ---- */

/* Running out of either pool is an error with a message, never a crash, and the part
 * works again after it */
static void test_pools(void)
{
    static sp_part pp;
    static char src[16 * 2000 + 16];
    sp_error e;
    sp_event out[8];

    /* a tree that outgrows the pool: stack(n("0 1 2 3"), ... 2,000 times) */
    uint32_t len = 0;
    len += (uint32_t)snprintf(src + len, sizeof src - len, "stack(");
    for (int i = 0; i < 2000; i++) len += (uint32_t)snprintf(src + len, sizeof src - len, "n(\"0 1 2 3\"),");
    len += (uint32_t)snprintf(src + len, sizeof src - len, ")");
    assert(len < sizeof src);
    memset(&e, 0, sizeof e);
    assert(sp_compile(&pp, src, len, &e) != 0 && strstr(e.msg, "tree pool") && e.line == 1 && e.col > 1);
    assert(sp_query(&pp, T(0, 1), T(1, 1), out, 8, &e) == 0);   /* a failed compile plays nothing */

    /* a query that outgrows scratch */
    const char *big = "n(\"0*512\").ply(64)";
    memset(&e, 0, sizeof e);
    assert(sp_compile(&pp, big, (uint32_t)strlen(big), &e) == 0);
    assert(sp_query(&pp, T(0, 1), T(1, 1), out, 8, &e) == -1 && strcmp(e.msg, MSG_SCRATCH) == 0);

    /* and then the same part compiles and plays */
    const char *two = "n(\"0 2\")";
    memset(&e, 0, sizeof e);
    assert(sp_compile(&pp, two, (uint32_t)strlen(two), &e) == 0);
    assert(sp_query(&pp, T(0, 1), T(1, 1), out, 8, &e) == 2);
    assert(ev(&out[0], 0, 1, 1, 2, 48, 114) && ev(&out[1], 1, 2, 1, 1, 50, 114));

    /* the tree's high-water mark: setcps's argument is parsed, then dropped (rolled back) */
    const char *cps = "setcps(\"0 1 2 3 4 5 6 7\")\nn(\"0\")";
    sp__tree_peak_reset();
    assert(sp_compile(&pp, cps, (uint32_t)strlen(cps), &e) == 0);
    assert(sp__tree_peak() > sp__tree_used(&pp));
    sp__tree_peak_reset();
    assert(sp_compile(&pp, two, (uint32_t)strlen(two), &e) == 0 && sp__tree_peak() == sp__tree_used(&pp));
}

/* ---- compiler (Task 3) ---- */

static void test_compile(void)
{
    static sp_part cp;
    sp_error e;
    const char *src = "n(\"0\")\n  .foo()";
    memset(&e, 0, sizeof e);
    assert(sp_compile(&cp, src, (uint32_t)strlen(src), &e) != 0);
    assert(e.line == 2 && e.col == 4 && strcmp(e.msg, "foo: not supported") == 0);

    /* positions inside a mini string count from the source */
    src = "note(\"60\")\n.fast(\"1 [2 =\")";
    memset(&e, 0, sizeof e);
    assert(sp_compile(&cp, src, (uint32_t)strlen(src), &e) != 0);
    assert(e.line == 2 && e.col == 13 && strstr(e.msg, "mini"));

    /* a 100-character message is truncated to 63 characters plus NUL */
    char longname[160];
    memset(longname, 'a', 100);
    strcpy(longname + 100, "()");
    memset(&e, 'z', sizeof e);
    assert(sp_compile(&cp, longname, (uint32_t)strlen(longname), &e) != 0);
    assert(strlen(e.msg) == 63 && e.line == 1 && e.col == 1);

    /* a failed compile leaves nothing to play; a good one replaces it */
    sp_event ev[8];
    assert(sp_query(&cp, (sp_time){0, 1}, (sp_time){1, 1}, ev, 8, &e) == 0);
    src = "n(\"0 2\")";
    assert(sp_compile(&cp, src, (uint32_t)strlen(src), &e) == 0);
    assert(sp_query(&cp, (sp_time){0, 1}, (sp_time){1, 1}, ev, 8, &e) == 2);
    assert(ev[0].note == 48 && ev[1].note == 50);
}

/* ---- the contract in sp.h ---- */

static int compile_str(sp_part *p, const char *src, sp_error *e) { return sp_compile(p, src, (uint32_t)strlen(src), e); }

static void test_contract(void)
{
    static sp_part live, spare;
    static char src[2048];
    sp_error e, z;
    sp_event ev[256];

    /* err is written only on failure */
    memset(&z, 'z', sizeof z);
    e = z;
    assert(compile_str(&live, "n(\"0 2\")", &e) == 0 && memcmp(&e, &z, sizeof e) == 0);
    assert(sp_query(&live, T(0, 1), T(1, 1), ev, 8, &e) == 2 && memcmp(&e, &z, sizeof e) == 0);
    assert(sp_query(&live, T(0, 1), T(1, 1), ev, 1, &e) == -1 && e.line == 0 && e.col == 0);
    assert(compile_str(&live, "n(\"0 2\")", NULL) == 0 && sp_query(&live, T(0, 1), T(1, 1), ev, 1, NULL) == -1);

    /* the API takes NULL parts without crashing */
    sp_set_part_scale(NULL, 0, 0);
    sp_set_slider(NULL, 0, 0);
    assert(sp_slider_count(NULL) == 0);

    /* keep playing through a typo: compile into a spare part, copy it over the live one */
    assert(compile_str(&live, "n(\"0 2\")", &e) == 0);
    assert(compile_str(&spare, "n(\"0 2\").foo()", &e) != 0);   /* the typo: live is untouched */
    assert(sp_query(&live, T(0, 1), T(1, 1), ev, 8, &e) == 2 && ev[1].note == 50);
    assert(compile_str(&spare, "n(\"4 [5 7]\".add(slider(1, 0, 2))).every(2, x => x.rev())", &e) == 0);
    memcpy(&live, &spare, sizeof live);
    assert(compile_str(&spare, "n(\"9\")", &e) == 0);   /* the spare is free again */
    memset(&spare, 0xa5, sizeof spare);
    assert(sp_query(&live, T(0, 1), T(1, 1), ev, 8, &e) == 3 && ev[0].note == 56 && ev[2].note == 53);
    assert(sp_query(&live, T(1, 1), T(2, 1), ev, 8, &e) == 3 && ev[0].note == 53 && ev[2].note == 56);
    sp_set_slider(&live, 0, 0);
    assert(sp_query(&live, T(0, 1), T(1, 1), ev, 8, &e) == 3 && ev[0].note == 55);

    /* nesting: a pattern compiles only if every query can nest through it; n("0") is two nodes
     * (stack of a pure), each .fast(1) one more, so SP_MAX_NEST - 2 of them is the deepest */
    for (int k = SP_MAX_NEST - 4; k <= SP_MAX_NEST + 8; k++) {
        uint32_t len = (uint32_t)snprintf(src, sizeof src, "n(\"0\")");
        for (int i = 0; i < k; i++) len += (uint32_t)snprintf(src + len, sizeof src - len, ".fast(1)");
        assert(len < sizeof src);
        memset(&e, 0, sizeof e);
        int r = sp_compile(&live, src, len, &e);
        if (k <= SP_MAX_NEST - 2) {
            sp__visit_peak_reset();
            assert(r == 0 && sp_query(&live, T(0, 1), T(1, 1), ev, 8, &e) == 1);
            assert(sp__depth_peak() == (uint32_t)k + 2);   /* the check is exact here */
        } else {
            assert(r != 0 && strcmp(e.msg, "pattern nested too deeply") == 0 && e.line == 1 && e.col == 1);
            assert(sp_query(&live, T(0, 1), T(1, 1), ev, 8, &e) == 0);
        }
    }
    /* the same depth reached through a shared node (a DAG) and a lambda */
    {
        uint32_t len = (uint32_t)snprintf(src, sizeof src, "n(\"0\").superimpose(x => x");
        for (int i = 0; i < SP_MAX_NEST; i++) len += (uint32_t)snprintf(src + len, sizeof src - len, ".fast(1)");
        len += (uint32_t)snprintf(src + len, sizeof src - len, ")");
        assert(sp_compile(&live, src, len, &e) != 0 && strstr(e.msg, "nested too deeply"));
    }

    /* events with no length are dropped: clip 0 or less */
    assert(compile_str(&live, "n(\"0 1\").clip(\"<0 -1 0.5>\")", &e) == 0);
    assert(sp_query(&live, T(0, 1), T(2, 1), ev, 8, &e) == 0);
    assert(sp_query(&live, T(2, 1), T(3, 1), ev, 8, &e) == 2 && ev[0].end.num == 9 && ev[0].end.den == 4);

    /* the per-query event ceiling (sp.h): n events take n haps plus 4 bytes each of sort keys */
    uint32_t most = 0;
    for (uint32_t n = 1; (uint64_t)n * sizeof(hap_t) <= SP_SCRATCH_BYTES; n++)
        if (n * (uint32_t)sizeof(hap_t) + ((4 * n + 7) & ~7u) <= SP_SCRATCH_BYTES) most = n;
    for (uint32_t n = most - 2; n <= most + 2; n++) {
        snprintf(src, sizeof src, "n(\"0*%u\")", n);
        assert(compile_str(&live, src, &e) == 0);
        int r = sp_query(&live, T(0, 1), T(1, 1), ev, 256, &e);
        assert(n <= most ? r == (int)n : r == -1 && strcmp(e.msg, MSG_SCRATCH) == 0);
    }
    printf("unit: events per one-cycle query: at most %u (scratch %u bytes, a hap %u bytes)\n", most,
           SP_SCRATCH_BYTES, (unsigned)sizeof(hap_t));
}

/* ---- randomness and signals (Task 4) ---- */

/* 2^29 = 536870912; values printed by Node from signal.mjs's own functions */
static int is_rand(sp_time t, int64_t k)
{
    int e = 0;
    return rat_cmp(t, rat(k, 536870912, &e)) == 0 && !e;
}

/* the value of signal node n at time t (queried over [t, t + 1/1024)), as a double */
static double sample(sp_part *p, node_t n, sp_time t, int64_t *q16)
{
    sp_error e;
    qctx_t q = {p, &e, 0};
    int err = 0;
    scratch_reset();
    haps_t r = query(&q, n, (span_t){t, rat_add(t, T(1, 1024), &err)});
    sp_time v;
    assert(!q.fail && !err && r.n == 1 && !r.h[0].has_whole);
    assert(rat_cmp(r.h[0].part.b, t) == 0);
    assert(val_get(r.h[0].v, V_NUM, &v) == 0);
    assert(SIG_ONE % v.den == 0);   /* a fraction with denominator 65536 */
    *q16 = v.num * (SIG_ONE / v.den);
    return (double)v.num / (double)v.den;
}

#define PI 3.14159265358979323846

static double js_rand(double t)   /* signal.mjs's timeToRand, in doubles */
{
    double x = t / 300;
    x = (x - trunc(x)) * 536870912;
    int32_t a = (int32_t)trunc(x);
    a = (int32_t)((uint32_t)a << 13) ^ a;
    a = (a >> 17) ^ a;
    a = (int32_t)((uint32_t)a << 5) ^ a;
    return fabs((double)(a % 536870912) / 536870912);
}

static void test_signals(void)
{
    int err = 0;

    /* xorwise on int32, as JavaScript's << and >> */
    assert(xorwise(1) == 270369);
    assert(xorwise(0xffffffffu) == 253983);
    assert((int32_t)xorwise(0x7fffffff) == -2147213281);
    assert((int32_t)xorwise(123456789) == -1579999415);

    assert(time_to_int_seed(T(0, 1), &err) == 0);
    assert(time_to_int_seed(T(1, 3), &err) == 1254169133);
    assert(time_to_int_seed(T(7, 2), &err) == -1293831418);
    assert(time_to_int_seed(T(299, 1), &err) == -1331558661);
    assert(time_to_int_seed(T(1000000, 1), &err) == -1610125323);
    assert(time_to_int_seed(T(8000001, 8), &err) == -871842518);
    assert(time_to_int_seed(T(-1, 4), &err) == -1798116838);
    assert(time_to_int_seed(T(-7, 1), &err) == 1707116082);
    assert(!err);

    assert(is_rand(time_to_rand(T(0, 1), &err), 0));
    assert(is_rand(time_to_rand(T(1, 3), &err), 180427309));
    assert(is_rand(time_to_rand(T(7, 2), &err), 220089594));
    assert(is_rand(time_to_rand(T(299, 1), &err), 257816837));
    assert(is_rand(time_to_rand(T(1000000, 1), &err), 536383499));
    assert(is_rand(time_to_rand(T(-1, 4), &err), 187504102));
    assert(!err);
    assert(is_rand(int_seed_to_rand(-1293831418), -220089594));   /* JS % keeps the sign */
    assert(is_rand(int_seed_to_rand(1254169133), 180427309));

    /* a denominator too big to divide exactly is an error, not a wrong seed */
    time_to_int_seed((sp_time){1, (int64_t)1 << 60}, &err);
    assert(err == 1);
    err = 0;

    /* fixed-point sine and perlin against doubles, over 4 cycles in 1/997 steps */
    sp_part *p = fresh();
    node_t sine = n_signal(p, SIG_SINE), cosine = n_signal(p, SIG_COSINE), perlin = n_signal(p, SIG_PERLIN);
    node_t saw = n_signal(p, SIG_SAW), square = n_signal(p, SIG_SQUARE), rnd = n_signal(p, SIG_RAND);
    node_t tri = n_signal(p, SIG_TRI);
    assert(sine && cosine && perlin && saw && square && rnd && tri);
    double max_sine = 0, max_perlin = 0;
    int64_t q;
    for (int64_t k = -997; k < 4 * 997; k++) {
        sp_time t = T(k, 997);
        double x = (double)k / 997, d;
        d = fabs(sample(p, sine, t, &q) - (sin(2 * PI * x) + 1) / 2);
        if (d > max_sine) max_sine = d;
        d = fabs(sample(p, cosine, t, &q) - (sin(2 * PI * (x + 0.25)) + 1) / 2);
        if (d > max_sine) max_sine = d;
        double ta = floor(x), s = x - ta, ra = js_rand(ta), rb = js_rand(ta + 1);
        d = fabs(sample(p, perlin, t, &q) - (ra + (6 * pow(s, 5) - 15 * pow(s, 4) + 10 * pow(s, 3)) * (rb - ra)));
        if (d > max_perlin) max_perlin = d;
        assert(fabs(sample(p, rnd, t, &q) - js_rand(x)) <= 1.0 / 131072 + 1e-12);   /* rand, rounded to 65536ths */
        assert(fabs(sample(p, saw, t, &q) - fmod(x, 1)) <= 1.0 / 131072 + 1e-12);
        assert(sample(p, square, t, &q) == floor(fmod(x * 2, 2)));
    }
    printf("unit: fixed-point max error: sine %.2e, perlin %.2e (65536ths: %.2e)\n",
           max_sine, max_perlin, 1.0 / 65536);
    assert(max_sine < 1e-4 && max_perlin < 1e-4);

    /* exact where the value is exact: sine 0, 1/4, 1/2, 1/12; saw at 3/8; square below 0 */
    assert(sample(p, sine, T(0, 1), &q) == 0.5 && q == 32768);
    assert(sample(p, sine, T(1, 4), &q) == 1.0 && q == 65536);
    assert(sample(p, sine, T(3, 4), &q) == 0.0);
    assert(sample(p, sine, T(1, 12), &q) == 0.75);
    assert(sample(p, cosine, T(0, 1), &q) == 1.0);
    assert(sample(p, saw, T(11, 8), &q) == 0.375);
    assert(sample(p, saw, T(-1, 4), &q) == -0.25);     /* JS % keeps the sign */
    assert(sample(p, square, T(-1, 4), &q) == -1.0);
    assert(sample(p, tri, T(1, 4), &q) == 0.5 && sample(p, tri, T(3, 4), &q) == 0.5);
    assert(sample(p, tri, T(1, 8), &q) == 0.25 && sample(p, tri, T(5, 8), &q) == 0.75);
    sample(p, perlin, T(3, 1), &q);
    assert(q == (int64_t)floor(js_rand(3) * 65536 + 0.5));   /* at a whole cycle, rand there */
}

/* ---- note names, scales, part scale (Task 7) ---- */

/* Felucca's own masks, copied from engines/felucca/upstream/firmware/src/seq.c:17 (SCALE_MASK) */
static const uint16_t FELUCCA_MASK[] = {
    0xFFF,                                   /* CHR */
    (1 << 0) | (1 << 2) | (1 << 4) | (1 << 5) | (1 << 7) | (1 << 9) | (1 << 11),   /* MAJ */
    (1 << 0) | (1 << 2) | (1 << 3) | (1 << 5) | (1 << 7) | (1 << 8) | (1 << 10),   /* MIN */
    (1 << 0) | (1 << 2) | (1 << 3) | (1 << 5) | (1 << 7) | (1 << 9) | (1 << 10),   /* DOR */
    (1 << 0) | (1 << 2) | (1 << 4) | (1 << 5) | (1 << 7) | (1 << 9) | (1 << 10),   /* MIX */
    (1 << 0) | (1 << 2) | (1 << 4) | (1 << 7) | (1 << 9),                          /* PEN */
    (1 << 0) | (1 << 3) | (1 << 5) | (1 << 7) | (1 << 10),                         /* MPEN */
    (1 << 0) | (1 << 2) | (1 << 3) | (1 << 5) | (1 << 7) | (1 << 8) | (1 << 11),   /* HARM */
    (1 << 0) | (1 << 1) | (1 << 3) | (1 << 5) | (1 << 7) | (1 << 8) | (1 << 10),   /* PHRY */
    (1 << 0) | (1 << 2) | (1 << 4) | (1 << 6) | (1 << 7) | (1 << 9) | (1 << 11),   /* LYD */
    (1 << 0) | (1 << 1) | (1 << 3) | (1 << 5) | (1 << 6) | (1 << 8) | (1 << 10),   /* LOC */
    (1 << 0) | (1 << 2) | (1 << 3) | (1 << 5) | (1 << 7) | (1 << 9) | (1 << 11),   /* MEL (ascending) */
    (1 << 0) | (1 << 3) | (1 << 5) | (1 << 6) | (1 << 7) | (1 << 10),              /* BLUES (minor) */
    (1 << 0) | (1 << 2) | (1 << 4) | (1 << 6) | (1 << 8) | (1 << 10),              /* WHOLE */
    (1 << 0) | (1 << 1) | (1 << 3) | (1 << 4) | (1 << 6) | (1 << 7) | (1 << 9) | (1 << 10), /* DIMHW */
    (1 << 0) | (1 << 2) | (1 << 3) | (1 << 5) | (1 << 6) | (1 << 8) | (1 << 9) | (1 << 11), /* DIMWH */
};

static int midi_of(const char *s, int32_t want)
{
    int32_t m = -999;
    return note_name_midi(s, (uint32_t)strlen(s), &m) == 0 && m == want;
}

static int no_note(const char *s)
{
    int32_t m;
    return note_name_midi(s, (uint32_t)strlen(s), &m) != 0;
}

static int lookup(const char *s, int root, int oct, int scale)
{
    int r = -99, o = -99, k = -99;
    return scale_lookup(s, (uint32_t)strlen(s), &r, &o, &k) == 0 && r == root && o == oct && k == scale;
}

static int no_scale(const char *s)
{
    int r, o, k;
    return scale_lookup(s, (uint32_t)strlen(s), &r, &o, &k) != 0;
}

static void test_tonal(void)
{
    /* Felucca's 16 scales, in its SCALE order, are tonal's */
    assert(NSCALES_FELUCCA == sizeof FELUCCA_MASK / sizeof FELUCCA_MASK[0] && NSCALES > NSCALES_FELUCCA);
    for (int i = 0; i < NSCALES_FELUCCA; i++) {
        uint16_t m = 0;
        for (int k = 0; k < SCALES[i].nsteps; k++) m |= (uint16_t)(1u << SCALES[i].semitones[k]);
        assert(m == FELUCCA_MASK[i]);
    }

    /* noteToMidi, default octave 3 */
    assert(midi_of("c3", 48) && midi_of("eb4", 63) && midi_of("f#", 54) && midi_of("C", 48));
    assert(midi_of("a##-1", 11) && midi_of("cf", 47) && midi_of("bs3", 60) && midi_of("c#b", 48));
    assert(midi_of("gbb5", 77) && midi_of("B#3", 60) && midi_of("c10", 132));
    assert(no_note("") && no_note("h") && no_note("foo") && no_note("c-") && no_note("c3x") && no_note("3"));

    /* scale names: ':' read as a space; tonic optional (C, octave 3); type case-insensitive */
    assert(lookup("C:minor", 0, 3, 2) && lookup("C4:minor:pentatonic", 0, 4, 6) && lookup("major", 0, 3, 1));
    assert(lookup("Eb:dorian", 3, 3, 3) && lookup("B#:major", 12, 3, 1) && lookup("Cb2:major", -1, 2, 1));
    assert(lookup("c:Minor", 0, 3, 2) && lookup("a:half-whole:diminished", 9, 3, 14) && lookup("F#4:altered", 6, 4, 22));
    assert(lookup("C major", 0, 3, 1) && lookup("C##-1:blues", 2, -1, 18));
    assert(no_scale("C") && no_scale("C:nonesuch") && no_scale("C::major") && no_scale("Cx:major"));
    assert(no_scale("") && no_scale("C:") && no_scale(":major") && no_scale("H:major") && no_scale("C:ritusen"));
    /* tonal's aliases of table scales (Ruling K) */
    assert(lookup("C:pentatonic", 0, 3, 5) && lookup("D:dominant", 2, 3, 4) && lookup("A:Super:Locrian", 9, 3, 22));
    assert(lookup("whole-half:diminished", 0, 3, 15) && lookup("E4:vietnamese:2", 4, 4, 6));
    for (int k = 0; k < NSCALE_ALIASES; k++) assert(SCALE_ALIASES[k].scale < NSCALES);

    /* scaleStep: Math.ceil of the step, octaves carried */
    assert(scale_step(T(0, 1), 0, 3, 0) == 48 && scale_step(T(7, 1), 0, 3, 1) == 60);
    assert(scale_step(T(-1, 1), 0, 3, 1) == 47 && scale_step(T(-8, 1), 0, 3, 1) == 35);
    assert(scale_step(T(1, 2), 0, 3, 1) == 50 && scale_step(T(-1, 2), 0, 3, 1) == 48);
    assert(scale_step(T(6, 5), 0, 3, 1) == 52 && scale_step(T(2, 1), 9, 3, 2) == 60);
    assert(scale_step(T(5, 1), 0, 4, 6) == 72 && scale_step(T(1, 1), 12, 3, 1) == 62);
    assert(scale_step(T(INT64_MAX, 1), 0, 3, 1) > 127 && scale_step(T(-INT64_MAX, 1), 0, 3, 1) < 0);

    /* the part scale: n without a scale plays steps of it; out of range is ignored */
    static sp_part pp;
    sp_event ev[8];
    sp_error e;
    const char *src = "n(\"0 2 -1\")";
    assert(sp_compile(&pp, src, (uint32_t)strlen(src), &e) == 0);
    assert(sp_query(&pp, T(0, 1), T(1, 1), ev, 8, &e) == 3);
    assert(ev[0].note == 48 && ev[1].note == 50 && ev[2].note == 47);   /* default C chromatic */
    sp_set_part_scale(&pp, 9, 2);   /* A minor */
    assert(sp_query(&pp, T(0, 1), T(1, 1), ev, 8, &e) == 3);
    assert(ev[0].note == 57 && ev[1].note == 60 && ev[2].note == 55);
    sp_set_part_scale(&pp, 12, 16);   /* both out of range: unchanged */
    assert(sp_query(&pp, T(0, 1), T(1, 1), ev, 8, &e) == 3 && ev[1].note == 60);
    sp_set_part_scale(&pp, 2, 99);   /* root only */
    assert(sp_query(&pp, T(0, 1), T(1, 1), ev, 8, &e) == 3 && ev[0].note == 50 && ev[1].note == 53 && ev[2].note == 48);
}

static void test_sliders(void)
{
    static sp_part sp;
    sp_error e;
    sp_event ev[8];
    const char *src = "n(\"0 1\".add(slider(2, 0, 7)).add(slider(1, 0, 7)))";
    memset(&e, 0, sizeof e);
    assert(sp_compile(&sp, src, (uint32_t)strlen(src), &e) == 0);
    assert(sp_slider_count(&sp) == 2);
    /* the literals are the initial values: 0 + 2 + 1 = 3 (C3 chromatic: 51) */
    assert(sp_query(&sp, (sp_time){0, 1}, (sp_time){1, 1}, ev, 8, &e) == 2);
    assert(ev[0].note == 51 && ev[1].note == 52);
    /* a change shows in the next query, without compiling again; slider 1 is the second slider( */
    sp_set_slider(&sp, 1, 5 * 65536);
    assert(sp_query(&sp, (sp_time){0, 1}, (sp_time){1, 1}, ev, 8, &e) == 2);
    assert(ev[0].note == 55 && ev[1].note == 56);
    sp_set_slider(&sp, 0, 0);
    sp_set_slider(&sp, 2, 7 * 65536);    /* out of range: ignored */
    sp_set_slider(&sp, 99, 7 * 65536);
    assert(sp_query(&sp, (sp_time){0, 1}, (sp_time){1, 1}, ev, 8, &e) == 2);
    assert(ev[0].note == 53 && ev[1].note == 54);
    /* a fraction of 65536ths: 1/2 as n gives step ceil(1/2) = 1 */
    sp_set_slider(&sp, 0, 32768);
    sp_set_slider(&sp, 1, 0);
    assert(sp_query(&sp, (sp_time){0, 1}, (sp_time){1, 1}, ev, 8, &e) == 2);
    assert(ev[0].note == 49 + 0 && ev[1].note == 50);
    /* a new compile starts again: count and initial values */
    src = "n(slider(4, 0, 7))";
    assert(sp_compile(&sp, src, (uint32_t)strlen(src), &e) == 0);
    assert(sp_slider_count(&sp) == 1);
    assert(sp_query(&sp, (sp_time){0, 1}, (sp_time){1, 1}, ev, 8, &e) == 1 && ev[0].note == 52);
    src = "n(\"0\")";
    assert(sp_compile(&sp, src, (uint32_t)strlen(src), &e) == 0 && sp_slider_count(&sp) == 0);
    sp_set_slider(&sp, 0, 65536);   /* none: ignored */
    /* at most 4; slider( is counted in source order, also nested in another one's arguments */
    src = "n(\"0\".add(slider(1,0,1)).add(slider(1,0,1)).add(slider(1,0,1)).add(slider(1,0,1)).add(slider(1,0,1)))";
    assert(sp_compile(&sp, src, (uint32_t)strlen(src), &e) != 0 && strstr(e.msg, "slider: at most 4"));
    assert(sp_slider_count(&sp) == 0);
    /* a function applied twice reads the same slider */
    src = "n(\"0\".superimpose(x => x.add(slider(3, 0, 7))).add(slider(1, 0, 7)))";
    assert(sp_compile(&sp, src, (uint32_t)strlen(src), &e) == 0 && sp_slider_count(&sp) == 2);
    assert(sp_query(&sp, (sp_time){0, 1}, (sp_time){1, 1}, ev, 8, &e) == 2);
    assert(ev[0].note == 49 && ev[1].note == 52);
    sp_set_slider(&sp, 0, 4 * 65536);
    assert(sp_query(&sp, (sp_time){0, 1}, (sp_time){1, 1}, ev, 8, &e) == 2);
    assert(ev[0].note == 49 && ev[1].note == 53);
}

static void test_slider_info(void)
{
    static sp_part sp;
    sp_error e;
    sp_slider s;
    const char *src = "n(slider(3, 0, 7, 1))";
    memset(&e, 0, sizeof e);
    assert(sp_compile(&sp, src, (uint32_t)strlen(src), &e) == 0);
    assert(sp_slider_info(&sp, 0, &s) == 0);
    assert(s.value == 3 << 16 && s.min == 0 && s.max == 7 << 16 && s.step == 1 << 16);
    assert(sp_slider_info(&sp, 1, &s) == -1);
    src = "n(slider(0.5))";   /* Strudel's defaults: 0..1, no step */
    assert(sp_compile(&sp, src, (uint32_t)strlen(src), &e) == 0);
    assert(sp_slider_info(&sp, 0, &s) == 0);
    assert(s.value == 32768 && s.min == 0 && s.max == 65536 && s.step == 0);
    src = "n(\"0\".add(slider(2, 0, 7)).add(slider(1, -2, 2, 0.5)))";
    assert(sp_compile(&sp, src, (uint32_t)strlen(src), &e) == 0);
    assert(sp_slider_info(&sp, 0, &s) == 0 && s.value == 2 << 16 && s.max == 7 << 16 && s.step == 0);
    assert(sp_slider_info(&sp, 1, &s) == 0);
    assert(s.value == 1 << 16 && s.min == -(2 << 16) && s.max == 2 << 16 && s.step == 32768);
    assert(sp_slider_info(&sp, 4, &s) == -1);
    sp_set_slider(&sp, 0, 5 << 16);
    assert(sp_slider_info(&sp, 0, &s) == 0 && s.value == 5 << 16);
    /* clamped to [min, max]; the initial value is kept as written */
    sp_set_slider(&sp, 0, 9 << 16);
    assert(sp_slider_info(&sp, 0, &s) == 0 && s.value == 7 << 16);
    sp_set_slider(&sp, 1, -(5 << 16));
    assert(sp_slider_info(&sp, 1, &s) == 0 && s.value == -(2 << 16));
    src = "n(slider(9, 0, 7))";
    assert(sp_compile(&sp, src, (uint32_t)strlen(src), &e) == 0);
    assert(sp_slider_info(&sp, 0, &s) == 0 && s.value == 9 << 16);
    sp_set_slider(&sp, 0, 8 << 16);
    assert(sp_slider_info(&sp, 0, &s) == 0 && s.value == 7 << 16);
    src = "n(slider(1, 0, x))";
    assert(sp_compile(&sp, src, (uint32_t)strlen(src), &e) != 0 && strcmp(e.msg, "x: not supported") == 0);
    src = "n(slider(1, \"0 1\", 3))";
    assert(sp_compile(&sp, src, (uint32_t)strlen(src), &e) != 0 && strstr(e.msg, "slider: min, max and step must be numbers"));
    /* min == max or min > max: no clamping, any value is taken */
    src = "n(slider(3, 5, 5))";
    assert(sp_compile(&sp, src, (uint32_t)strlen(src), &e) == 0);
    sp_set_slider(&sp, 0, 9 << 16);
    assert(sp_slider_info(&sp, 0, &s) == 0 && s.value == 9 << 16 && s.min == 5 << 16 && s.max == 5 << 16);
    src = "n(slider(3, 7, 0))";
    assert(sp_compile(&sp, src, (uint32_t)strlen(src), &e) == 0);
    sp_set_slider(&sp, 0, -(4 << 16));
    assert(sp_slider_info(&sp, 0, &s) == 0 && s.value == -(4 << 16) && s.min == 7 << 16 && s.max == 0);
}

/* value, min, max and step are q16 in an int32: each literal must be within -32768..32767 */
static void test_slider_range(void)
{
    static sp_part sp;
    sp_error e;
    sp_slider s;
    static const char *const bad[] = {
        "n(slider(1, 0, 40000))", "n(slider(1, -40000, 1))", "n(slider(1, 0, 1, 32768))",
        "n(slider(40000, 0, 1))", "n(slider(-32769))", "n(slider(32767.5))", "n(slider(1, 0, 32767.00001))",
        "n(slider(1, 0, 999999999999999))", "n(slider(1, -999999999999999999, 1))",
        "n(slider(99999999999999999))",
    };
    for (uint32_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        memset(&e, 0, sizeof e);
        assert(sp_compile(&sp, bad[i], (uint32_t)strlen(bad[i]), &e) != 0);
        assert(strstr(e.msg, "slider: min, max and step must be within -32768..32767"));
        assert(sp_slider_count(&sp) == 0);
    }
    const char *src = "n(slider(32767, -32768, 32767, 32767))";
    assert(sp_compile(&sp, src, (uint32_t)strlen(src), &e) == 0);
    assert(sp_slider_info(&sp, 0, &s) == 0);
    assert(s.value == 32767 << 16 && s.min == INT32_MIN && s.max == 32767 << 16 && s.step == 32767 << 16);
    src = "n(slider(-32768, 0, 1))";
    assert(sp_compile(&sp, src, (uint32_t)strlen(src), &e) == 0);
    assert(sp_slider_info(&sp, 0, &s) == 0 && s.value == INT32_MIN);
    /* many decimals: x * 65536 truncated toward zero, without overflowing on the way */
    src = "n(slider(0.1234567890123456, -0.1234567890123456, 32766.9999999999999))";
    assert(sp_compile(&sp, src, (uint32_t)strlen(src), &e) == 0);
    assert(sp_slider_info(&sp, 0, &s) == 0);
    assert(s.value == 8090 && s.min == -8090 && s.max == 2147418111);
}

int main(void)
{
    int err;
    sp_time t, u;

    err = 0; assert(is(rat(2, 4, &err), 1, 2) && !err);
    err = 0; assert(is(rat(1, -2, &err), -1, 2) && !err);
    err = 0; rat(1, 0, &err); assert(err == 1);

    err = 0; assert(is(rat_add(rat(1, 3, &err), rat(1, 6, &err), &err), 1, 2) && !err);
    assert(is(rat_sub(rat(1, 3, &err), rat(1, 2, &err), &err), -1, 6) && !err);
    assert(is(rat_mul(rat(2, 3, &err), rat(3, 4, &err), &err), 1, 2) && !err);
    assert(is(rat_div(rat(1, 2, &err), rat(-1, 4, &err), &err), -2, 1) && !err);
    err = 0; rat_mul(rat(INT64_MAX / 2, 1, &err), rat(3, 1, &err), &err); assert(err == 1);
    err = 0; rat_div(rat(1, 2, &err), rat(0, 1, &err), &err); assert(err == 1);
    err = 0; rat_add(rat(INT64_MAX, 1, &err), rat(1, 1, &err), &err); assert(err == 1);

    err = 0; assert(rat_cmp(rat(1, 3, &err), rat(1, 2, &err)) < 0);
    assert(rat_cmp(rat(-1, 3, &err), rat(-1, 2, &err)) > 0);
    assert(rat_cmp(rat(2, 4, &err), rat(1, 2, &err)) == 0);
    assert(rat_cmp(rat(INT64_MAX - 1, INT64_MAX, &err), rat(INT64_MAX - 2, INT64_MAX - 1, &err)) > 0);
    { /* extreme negatives: no signed overflow in the comparison */
        sp_time m = rat(INT64_MIN + 1, 3, &err), m2 = rat(INT64_MIN + 2, 3, &err);
        assert(rat_cmp(m, m) == 0);
        assert(rat_cmp(m, m2) < 0 && rat_cmp(m2, m) > 0);
        assert(rat_cmp(m, rat(INT64_MIN + 1, 1, &err)) > 0);
        assert(rat_cmp(rat(INT64_MIN + 1, 1, &err), rat(INT64_MIN + 1, 1, &err)) == 0);
    }
    assert(is(rat_min(rat(1, 3, &err), rat(1, 2, &err)), 1, 3));
    assert(is(rat_max(rat(1, 3, &err), rat(1, 2, &err)), 1, 2));

    assert(is(rat_floor(rat(-1, 3, &err)), -1, 1));
    assert(is(rat_floor(rat(7, 2, &err)), 3, 1));
    assert(is(rat_floor(rat(-4, 2, &err)), -2, 1));

    assert(rat_parse_decimal("0.1", 3, &t) == 0 && is(t, 1, 10));
    assert(rat_parse_decimal("1.1", 3, &t) == 0 && is(t, 11, 10));
    assert(rat_parse_decimal("-0.25", 5, &t) == 0 && is(t, -1, 4));
    assert(rat_parse_decimal("-3", 2, &t) == 0 && is(t, -3, 1));
    assert(rat_parse_decimal("1.25", 4, &t) == 0 && is(t, 5, 4));
    assert(rat_parse_decimal("abc", 3, &u) != 0);
    assert(rat_parse_decimal("", 0, &u) != 0);
    assert(rat_parse_decimal("1.", 2, &u) != 0);
    assert(rat_parse_decimal("99999999999999999999", 20, &u) != 0);

    err = 0; assert(rat_mul_floor(rat(7, 3, &err), 2, &err) == 4 && !err);
    assert(rat_mul_floor(rat(-1, 3, &err), 2, &err) == -1 && !err);
    rat_mul_floor(rat(INT64_MAX, 1, &err), 2, &err); assert(err == 1);

    static sp_part part;
    assert(((uintptr_t)part.tree & 7) == 0);
    assert(tree_alloc(&part, SP_TREE_BYTES - 8) != NULL);
    assert(tree_alloc(&part, 9) == NULL);            /* rounds to 16 > 8 left */
    void *last = tree_alloc(&part, 8);
    assert(last != NULL && ((uintptr_t)last & 7) == 0);
    assert(tree_alloc(&part, 1) == NULL);
    assert(sp__tree_used(&part) == SP_TREE_BYTES);

    assert(scratch_alloc(SP_SCRATCH_BYTES + 8) == NULL);
    assert(scratch_alloc(SP_SCRATCH_BYTES) != NULL);
    assert(scratch_alloc(8) == NULL);
    scratch_reset();
    void *s = scratch_alloc(8);
    assert(s != NULL && ((uintptr_t)s & 7) == 0);
    assert(sp__scratch_peak() == SP_SCRATCH_BYTES);

    scratch_reset();
    test_query();
    test_values();
    test_tree_capacity();
    test_pools();
    test_compile();
    test_contract();
    test_signals();
    test_tonal();
    test_sliders();
    test_slider_info();
    test_slider_range();

    puts("unit: ok");
    return 0;
}

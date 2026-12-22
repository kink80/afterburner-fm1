/*
 * The function table: every name the compiler knows, its arguments and its builder.
 * Later tasks add rows. A name not in the table is "<name>: not supported".
 */
#include "sp_int.h"
#include "rat.h"

static node_t fail(sp_error *err, const char *msg)
{
    sp_err_set(err, 0, 0, msg);
    return 0;
}

/* ---- n, note: number literals become control values ---- */

static uint32_t slen(const char *s)
{
    uint32_t n = 0;
    while (s[n]) n++;
    return n;
}

/* Rewrite the literal values that pattern *slot plays (not the ones it uses as arguments,
 * like fast's factor) from V_NUM to the control `to`, and note names to MIDI notes for note;
 * nodes that make their values while querying (signals, irand, range) are told to make `to`
 * instead, and the ones whose values are only known then (a lambda's parameter, arithmetic,
 * scale) are wrapped in an N_RENAME, which does it at query time. A function's result can use
 * a node twice (superimpose: stack(pat, f(pat))), so the walk keeps its memo in the marks (1:
 * visited; else the node that replaces this one) and visits each node once. 0 ok. */
typedef struct { sp_part *p; uint16_t to; const char *name; sp_error *err; uint32_t nold; } mapc_t;

static int map_fail(mapc_t *m, const char *msg)
{
    sp_err_name(m->err, 0, 0, m->name, slen(m->name), msg);
    return -1;
}

static int has_colon(const char *w)
{
    for (; *w; w++)
        if (*w == ':') return 1;
    return 0;
}

/* a word: a note name, for note only (as Strudel's noteToMidi reads it at the output): a new
 * literal, note and its spelling (V_NAME). The old one's mark (the new one) is cleared after the
 * walk, which cannot reach it any more. */
static int map_word(mapc_t *m, node_t *slot, node_hdr *h, const value_t *v)
{
    const char *w = sym_str(m->p, val_sym(v));
    sp_time t[V_BITS];
    int32_t midi;
    if (has_colon(w)) return map_fail(m, ": ':' only in scale names");
    if (m->to == V_N) return map_fail(m, ": note names need note(...), not n(...)");
    if (m->to != V_NOTE) return map_fail(m, ": expects numbers");
    if (note_name_info(w, slen(w), &midi, &t[VI_NAME])) {
        char msg[sizeof m->err->msg];
        uint32_t i = 0;
        for (const char *x = ": not a note: "; *x && i < sizeof msg - 1; x++) msg[i++] = *x;
        for (; *w && i < sizeof msg - 1; w++) msg[i++] = *w;
        msg[i] = 0;
        return map_fail(m, msg);
    }
    t[VI_NOTE] = (sp_time){midi, 1};
    node_t r = n_pure_fields(m->p, V_NOTE | V_NAME, t);
    node_t *old = scratch_alloc(sizeof *old);
    if (!r || !old) return map_fail(m, ": " SP_MSG_TREE_FULL);
    *old = *slot;
    m->nold++;
    node_at(m->p, r)->mark = 1;
    h->mark = r;
    *slot = r;
    return 0;
}

/* Played children follow the arguments. Keep control renaming, sharing
 * detection and the played-fields walk on the same side of that boundary. */
static uint32_t first_played(const node_hdr *h)
{
    switch (h->kind) {
    case N_FASTCAT: case N_SLOWCAT: case N_STACK: case N_CHOOSE: return 0;
    case N_EVERY: return 1;   /* count, pattern, transformed pattern */
    case N_FAST: case N_SLOW: case N_EARLY: case N_LATE: case N_SEGMENT: case N_DEGRADE: case N_POLY:
    case N_PLY: case N_ITER: case N_MASK: case N_BIND: case N_COMPRESS: case N_REPEAT: case N_REV:
    case N_PRESS: case N_ZOOM: case N_BITE: case N_ECHO:
    case N_EUCLID: case N_RIBBON: case N_BEAT: return h->nkids - 1u;
    default: return h->nkids;   /* literal, generated or computed values */
    }
}

static int map_node(mapc_t *m, node_t *slot, uint32_t depth)
{
    node_hdr *h = node_at(m->p, *slot);
    if (h->mark) {
        if (h->mark != 1) *slot = h->mark;
        return 0;
    }
    if (depth >= SP_MAX_NEST) return map_fail(m, ": " MSG_DEPTH);
    h->mark = 1;
    switch (h->kind) {
    case N_PURE: {
        value_t *v = node_payload(h);
        uint16_t f = val_fields(v);
        if (f == V_SYM) return map_word(m, slot, h, v);
        if (!(f & V_NUM) || (f & m->to)) return map_fail(m, ": the pattern already holds controls");
        val_rename(v, V_NUM, m->to);
        return 0;
    }
    case N_SQUEEZE: case N_PARAM: case N_BOUND: case N_OP: case N_TONAL: {
        node_t r = n_rename(m->p, *slot, m->to);
        if (!r) return map_fail(m, ": " SP_MSG_TREE_FULL);
        node_at(m->p, r)->mark = 1;
        h->mark = r;
        *slot = r;
        return 0;
    }
    case N_SILENCE: return 0;
    case N_SIGNAL: case N_SLIDER: case N_IRAND: case N_RANGE: case N_RANGESEQ:
        if (h->aux) return map_fail(m, ": the pattern already holds controls");
        h->aux = (uint8_t)m->to;
        return 0;
    case N_RENAME:
        return map_fail(m, ": the pattern already holds controls");
    default:
        for (uint32_t i = first_played(h); i < h->nkids; i++)
            if (map_node(m, &h->kid[i], depth + 1)) return -1;
        return 0;
    }
}

/* Shared nodes (Ruling L). A function's result shares its pattern with nodes that use its values
 * as they are: "0 1".every(2, x => x.add(2)) is every(2, pat, add(2, pat)), and add needs pat's
 * plain numbers, which Strudel's n(), an fmap over the whole result, leaves alone. Renaming pat's
 * literals in place would make add see n's controls. So first find out, changing nothing, whether
 * a node map_node would visit (mark bit SH_PLAYED) is also reachable through a kid it does not
 * follow (an argument, a wrapped node's pattern; SH_OTHER marks those walked); rename in place
 * only if not. SH_SEEN: visited by the second walk. 1: shared (or too deep to tell, and then
 * too deep to compile: sp_compile rejects a pattern a query could not nest through). */
#define SH_PLAYED 1
#define SH_SEEN   2
#define SH_OTHER  4
static int sh_played(sp_part *p, node_t n, uint32_t depth)
{
    node_hdr *h = node_at(p, n);
    if (h->mark & SH_PLAYED) return 0;
    if (depth >= SP_MAX_NEST) return 1;
    h->mark |= SH_PLAYED;
    for (uint32_t i = first_played(h); i < h->nkids; i++)
        if (sh_played(p, h->kid[i], depth + 1)) return 1;
    return 0;
}

static int sh_other(sp_part *p, node_t n, uint32_t depth)
{
    node_hdr *h = node_at(p, n);
    if (h->mark & SH_PLAYED) return 1;
    if (h->mark & SH_OTHER) return 0;
    if (depth >= SP_MAX_NEST) return 1;
    h->mark |= SH_OTHER;
    for (uint32_t i = 0; i < h->nkids; i++)
        if (sh_other(p, h->kid[i], depth + 1)) return 1;
    return 0;
}

static int sh_scan(sp_part *p, node_t n, uint32_t depth)
{
    node_hdr *h = node_at(p, n);
    if (h->mark & SH_SEEN) return 0;
    if (depth >= SP_MAX_NEST) return 1;
    h->mark |= SH_SEEN;
    uint32_t first = first_played(h);
    for (uint32_t i = 0; i < h->nkids; i++)
        if (i >= first ? sh_scan(p, h->kid[i], depth + 1) : sh_other(p, h->kid[i], depth + 1)) return 1;
    return 0;
}

static int shared(sp_part *p, node_t pat)
{
    int r = sh_played(p, pat, 0) || sh_scan(p, pat, 0);
    node_unmark(p, pat);
    return r;
}

static int map_values(sp_part *p, node_t *pat, uint16_t to, const char *name, sp_error *err)
{
    if (shared(p, *pat)) {   /* Strudel's own way: rename what the whole pattern plays, while querying */
        node_t r = n_rename(p, *pat, to);
        if (!r) {
            sp_err_name(err, 0, 0, name, slen(name), ": " SP_MSG_TREE_FULL);
            return -1;
        }
        *pat = r;
        return 0;
    }
    mapc_t m = {p, to, name, err, 0};
    node_t *old = scratch_mark();   /* map_word's replaced literals, one 8-byte slot each */
    int r = map_node(&m, pat, 0);
    node_unmark(p, *pat);
    for (uint32_t i = 0; i < m.nold; i++) node_at(p, *(node_t *)(void *)((uint8_t *)old + 8 * i))->mark = 0;
    scratch_release(old);
    return r;
}

/* The fields the values pattern n plays may have (V_ bits; PF_UNKNOWN: values only known while
 * querying, a lambda's parameter), found without querying. lit, if set, sees each literal value
 * played (nonzero: stop, an error). The memo is in the marks (PF_MARK | fields), cleared after. */
#define PF_MARK    0x8000
#define PF_UNKNOWN 0x2000
_Static_assert(PF_UNKNOWN > (1 << V_BITS) && PF_MARK > PF_UNKNOWN, "played_fields' bits");
typedef struct { sp_part *p; int (*lit)(void *ctx, const value_t *v); void *ctx; int stop; } pf_t;

static uint16_t pf_node(pf_t *w, node_t n, uint32_t depth)
{
    node_hdr *h = node_at(w->p, n);
    uint16_t f = 0, k;
    if (h->mark) return (uint16_t)(h->mark & ~PF_MARK);
    if (w->stop) return 0;
    if (depth >= SP_MAX_NEST) return PF_UNKNOWN;   /* too deep: sp_compile rejects it (node_too_deep) */
    switch (h->kind) {
    case N_PURE:
        if (w->lit && w->lit(w->ctx, node_payload(h))) w->stop = 1;
        f = val_fields(node_payload(h));
        break;
    case N_SIGNAL: case N_SLIDER: case N_IRAND: case N_RANGE: case N_RANGESEQ:
        f = h->aux ? h->aux : V_NUM;
        break;
    case N_RENAME:
        k = pf_node(w, h->kid[0], depth + 1);
        f = (uint16_t)((k & ~(V_NUM | V_SYM)) | h->aux);
        break;
    case N_OP:
        f = (uint16_t)(pf_node(w, h->kid[0], depth + 1) | pf_node(w, h->kid[1], depth + 1));
        break;
    case N_TONAL:
        k = pf_node(w, h->kid[1], depth + 1);
        f = k;
        if (h->aux == TN_SCALE) {   /* an object's step becomes its note; a plain value the note */
            f = (uint16_t)(V_SCALE | V_NAME | (k & PF_UNKNOWN) | (k & (V_NUM | V_SYM | PF_UNKNOWN) ? V_NUM : 0));
            if (k & V_CONTROLS) f |= (uint16_t)((k & V_CONTROLS & ~V_N) | V_NOTE);
        }
        break;
    case N_SQUEEZE: case N_PARAM: case N_BOUND:
        f = PF_UNKNOWN;
        break;
    default:
        for (uint32_t i = first_played(h); i < h->nkids; i++)
            f |= pf_node(w, h->kid[i], depth + 1);
        break;
    }
    h->mark = (uint16_t)(PF_MARK | f);
    return f;
}

static uint16_t played_fields(sp_part *p, node_t n, int (*lit)(void *, const value_t *), void *ctx, int *stop)
{
    pf_t w = {p, lit, ctx, 0};
    uint16_t f = pf_node(&w, n, 0);
    node_unmark(p, n);
    if (stop) *stop = w.stop;
    return f;
}

/* n(pat) / note(pat) / gain(pat) ..., or pat.n() (createParam: fmap over pat), or pat.gain(x) =
 * pat.set(gain(x)). Strudel's control pattern is a new pattern, never pure. */
static node_t control(sp_part *p, const arg_t *a, node_t self, sp_error *err, uint16_t to, const char *name)
{
    node_t pat = self ? self : a[0].pat;
    if (self && a[0].pat) {
        node_t c = a[0].pat;
        if (map_values(p, &c, to, name, err)) return 0;
        return n_op(p, OP_SET, c, self);
    }
    if (!pat) {
        sp_err_name(err, 0, 0, name, slen(name), ": missing argument");
        return 0;
    }
    if (map_values(p, &pat, to, name, err)) return 0;
    return node_at(p, pat)->kind == N_PURE ? n_stack(p, &pat, 1) : pat;
}

static node_t b_n(sp_part *p, const arg_t *a, node_t self, sp_error *err) { return control(p, a, self, err, V_N, "n"); }
static node_t b_note(sp_part *p, const arg_t *a, node_t self, sp_error *err) { return control(p, a, self, err, V_NOTE, "note"); }
static node_t b_gain(sp_part *p, const arg_t *a, node_t self, sp_error *err) { return control(p, a, self, err, V_GAIN, "gain"); }
static node_t b_velocity(sp_part *p, const arg_t *a, node_t self, sp_error *err) { return control(p, a, self, err, V_VEL, "velocity"); }
static node_t b_clip(sp_part *p, const arg_t *a, node_t self, sp_error *err) { return control(p, a, self, err, V_CLIP, "clip"); }
static node_t b_legato(sp_part *p, const arg_t *a, node_t self, sp_error *err) { return control(p, a, self, err, V_CLIP, "legato"); }

/* ---- values: arithmetic, scales (tonal.c) ---- */

/* pat.add(x) ...: a plain number on a control pattern is Strudel's "Can't do arithmetic on
 * control pattern" (a warning, and no change), an error here; found now when it can be */
static node_t arith(sp_part *p, const arg_t *a, node_t self, sp_error *err, int op)
{
    uint16_t fs = played_fields(p, self, 0, 0, 0), fa = played_fields(p, a[0].pat, 0, 0, 0);
    if ((fs & V_CONTROLS) && fa && !(fa & (V_CONTROLS | PF_UNKNOWN))) {
        op_control_error(err, op);
        return 0;
    }
    return n_op(p, op, a[0].pat, self);
}

static node_t b_add(sp_part *p, const arg_t *a, node_t self, sp_error *err) { return arith(p, a, self, err, OP_ADD); }
static node_t b_sub(sp_part *p, const arg_t *a, node_t self, sp_error *err) { return arith(p, a, self, err, OP_SUB); }
static node_t b_mul(sp_part *p, const arg_t *a, node_t self, sp_error *err) { return arith(p, a, self, err, OP_MUL); }
static node_t b_div(sp_part *p, const arg_t *a, node_t self, sp_error *err) { return arith(p, a, self, err, OP_DIV); }

/* each scale name the argument plays must be in the table (the spec: checked when compiling) */
typedef struct { sp_part *p; sp_error *err; } scalec_t;

static int check_scale(void *ctx, const value_t *v)
{
    sp_error *err = ((scalec_t *)ctx)->err;
    int root, oct, k;
    if (val_fields(v) != V_SYM) {
        sp_err_set(err, 0, 0, "scale: expects a scale name, like \"C:minor\"");
        return -1;
    }
    const char *w = sym_str(((scalec_t *)ctx)->p, val_sym(v));
    if (scale_lookup(w, slen(w), &root, &oct, &k) == 0) return 0;
    char msg[sizeof err->msg];
    uint32_t i = 0;
    for (const char *x = "scale: unknown scale \""; *x && i < sizeof msg - 1; x++) msg[i++] = *x;
    for (; *w && i < sizeof msg - 2; w++) msg[i++] = *w;
    msg[i++] = '"';
    msg[i] = 0;
    sp_err_set(err, 0, 0, msg);
    return -1;
}

static node_t b_scale(sp_part *p, const arg_t *a, node_t self, sp_error *err)
{
    int stop;
    scalec_t c = {p, err};
    played_fields(p, a[0].pat, check_scale, &c, &stop);
    return stop ? 0 : n_tonal(p, TN_SCALE, a[0].pat, self);
}

static node_t b_scale_transpose(sp_part *p, const arg_t *a, node_t self, sp_error *err) { (void)err; return n_tonal(p, TN_STRANS, a[0].pat, self); }
static node_t b_transpose(sp_part *p, const arg_t *a, node_t self, sp_error *err) { (void)err; return n_tonal(p, TN_TRANSPOSE, a[0].pat, self); }

#define MSG_SLIDER_RANGE "slider: min, max and step must be within -32768..32767"

/* a literal number argument as q16 (def if omitted); 0 if it is not one, -1 if it is out of
 * -32768..32767 (q16 in an int32) */
static int slider_lit(const sp_part *p, node_t n, int32_t def, int32_t *out)
{
    sp_time x;
    if (!n) { *out = def; return 1; }
    const node_hdr *h = node_at((sp_part *)p, n);
    if (h->kind != N_PURE || val_fields(node_payload((node_hdr *)h)) != V_NUM || val_get(node_payload((node_hdr *)h), V_NUM, &x)) return 0;
    return rat_q16(x, out) ? -1 : 1;
}

/* slider(value, min, max, step): the value is a literal number (its initial value), so are min, max
 * and step (defaults 0, 1, none), kept for sp_slider_info. The parser numbers it (slider_bind). */
static node_t b_slider(sp_part *p, const arg_t *a, node_t self, sp_error *err)
{
    (void)self;
    node_hdr *h = a[0].pat ? node_at(p, a[0].pat) : 0;
    sp_time x;
    if (!h || h->kind != N_PURE || val_fields(node_payload(h)) != V_NUM || val_get(node_payload(h), V_NUM, &x)) {
        sp_err_set(err, 0, 0, "slider: the value must be a number");
        return 0;
    }
    int32_t mn, mx, st, v;
    int a1 = slider_lit(p, a[1].pat, 0, &mn), a2 = slider_lit(p, a[2].pat, 65536, &mx), a3 = slider_lit(p, a[3].pat, 0, &st);
    if (!a1 || !a2 || !a3) {
        sp_err_set(err, 0, 0, "slider: min, max and step must be numbers");
        return 0;
    }
    /* the value too, so sp_slider_info's q16 holds it */
    if (a1 < 0 || a2 < 0 || a3 < 0 || rat_q16(x, &v)) {
        sp_err_set(err, 0, 0, MSG_SLIDER_RANGE);
        return 0;
    }
    return n_slider(p, x, mn, mx, st);
}

/* ---- building ---- */

/* self (if any) then the arguments, as a node array in scratch (the parser frees it) */
static node_t *gather(const arg_t *a, node_t self, uint32_t *n)
{
    uint32_t k = 0;
    while (a[k].pat) k++;
    node_t *kids = scratch_alloc((k + 1) * (uint32_t)sizeof *kids);
    if (!kids) return 0;
    *n = 0;
    if (self) kids[(*n)++] = self;
    for (uint32_t i = 0; i < k; i++) kids[(*n)++] = a[i].pat;
    return kids;
}

static node_t list(sp_part *p, const arg_t *a, node_t self, sp_error *err,
                   node_t (*make)(sp_part *, const node_t *, uint32_t))
{
    uint32_t n;
    node_t *kids = gather(a, self, &n);
    return kids ? make(p, kids, n) : fail(err, "too many arguments for the scratch pool");
}

static node_t b_stack(sp_part *p, const arg_t *a, node_t self, sp_error *err) { return list(p, a, self, err, n_stack); }
static node_t b_slowcat(sp_part *p, const arg_t *a, node_t self, sp_error *err) { return list(p, a, self, err, n_slowcat); }
static node_t b_fastcat(sp_part *p, const arg_t *a, node_t self, sp_error *err) { return list(p, a, self, err, n_fastcat); }

static node_t b_silence(sp_part *p, const arg_t *a, node_t self, sp_error *err)
{
    (void)a;
    return self ? fail(err, "silence: not a method") : n_silence(p);
}

/* pure(value): only a number makes sense (pure of a mini string is a pattern of patterns) */
static node_t b_pure(sp_part *p, const arg_t *a, node_t self, sp_error *err)
{
    if (self) return fail(err, "pure: not a method");
    if (node_at(p, a[0].pat)->kind != N_PURE) return fail(err, "pure: expects a number");
    return a[0].pat;
}

/* ---- time ---- */

static node_t b_fast(sp_part *p, const arg_t *a, node_t self, sp_error *err) { (void)err; return n_fast(p, a[0].pat, self); }
static node_t b_slow(sp_part *p, const arg_t *a, node_t self, sp_error *err) { (void)err; return n_slow(p, a[0].pat, self); }
static node_t b_early(sp_part *p, const arg_t *a, node_t self, sp_error *err) { (void)err; return n_early(p, a[0].pat, self); }
static node_t b_late(sp_part *p, const arg_t *a, node_t self, sp_error *err) { (void)err; return n_late(p, a[0].pat, self); }

/* ---- randomness and signals ---- */

#define SIGNAL(fn, sig) \
    static node_t fn(sp_part *p, const arg_t *a, node_t self, sp_error *err) \
    { (void)a; return self ? fail(err, "a signal is not a method") : n_signal(p, sig); }
SIGNAL(b_sine, SIG_SINE)
SIGNAL(b_cosine, SIG_COSINE)
SIGNAL(b_saw, SIG_SAW)
SIGNAL(b_tri, SIG_TRI)
SIGNAL(b_square, SIG_SQUARE)
SIGNAL(b_rand, SIG_RAND)
SIGNAL(b_perlin, SIG_PERLIN)

static node_t b_irand(sp_part *p, const arg_t *a, node_t self, sp_error *err)
{
    return self ? fail(err, "irand: not a method") : n_irand(p, a[0].pat);
}

static node_t b_range(sp_part *p, const arg_t *a, node_t self, sp_error *err) { (void)err; return n_range(p, a[0].pat, a[1].pat, self); }
static node_t b_segment(sp_part *p, const arg_t *a, node_t self, sp_error *err) { (void)err; return n_segment(p, a[0].pat, self); }
static node_t b_degrade_by(sp_part *p, const arg_t *a, node_t self, sp_error *err) { (void)err; return n_degrade(p, a[0].pat, self, 0); }

/* ---- time and structure (structure.c) ---- */

static int is_pure(sp_part *p, node_t n) { return node_at(p, n)->kind == N_PURE; }

static node_t b_rev(sp_part *p, const arg_t *a, node_t self, sp_error *err) { (void)a; (void)err; return n_rev(p, self); }
static node_t b_ply(sp_part *p, const arg_t *a, node_t self, sp_error *err) { (void)err; return n_ply(p, a[0].pat, self); }
static node_t b_iter(sp_part *p, const arg_t *a, node_t self, sp_error *err) { (void)err; return n_iter(p, a[0].pat, self); }
static node_t b_struct(sp_part *p, const arg_t *a, node_t self, sp_error *err) { (void)err; return n_struct(p, a[0].pat, self); }
static node_t b_mask(sp_part *p, const arg_t *a, node_t self, sp_error *err) { (void)err; return n_mask(p, a[0].pat, self); }
static node_t b_ribbon(sp_part *p, const arg_t *a, node_t self, sp_error *err) { (void)err; return n_pair_args(p, N_RIBBON, a[0].pat, a[1].pat, self); }
static node_t b_beat(sp_part *p, const arg_t *a, node_t self, sp_error *err) { (void)err; return n_pair_args(p, N_BEAT, a[0].pat, a[1].pat, self); }
static node_t b_euclid(sp_part *p, const arg_t *a, node_t self, sp_error *err) { (void)err; return n_euclid(p, a[0].pat, a[1].pat, 0, self); }
static node_t b_euclid_rot(sp_part *p, const arg_t *a, node_t self, sp_error *err) { (void)err; return n_euclid(p, a[0].pat, a[1].pat, a[2].pat, self); }

/* Time combinators. Build a shared tree once, binding nonliteral arguments
 * at query time so both changes of speed see the same factor. */
static node_t number(sp_part *p, int num, int den)
{
    return n_pure_with(p, 0, V_NUM, (sp_time){num, den});
}

static node_t parameter(sp_part *p, node_t a)
{
    return a && !is_pure(p, a) ? n_bound(p) : a;
}

static node_t let_arg(sp_part *p, node_t a, node_t x, node_t body)
{
    return x == a ? body : n_bind(p, a, x, body);
}

static node_t b_palindrome(sp_part *p, const arg_t *a, node_t self, sp_error *err)
{
    (void)a; (void)err;
    return n_every(p, number(p, 2, 1), self, n_rev(p, self), EVERY_LAST);
}

static node_t b_brak(sp_part *p, const arg_t *a, node_t self, sp_error *err)
{
    (void)a; (void)err;
    node_t k[] = {self, n_silence(p)};
    node_t alt = n_late(p, number(p, 1, 4), n_fastcat(p, k, 2));
    return n_every(p, number(p, 2, 1), self, alt, EVERY_BRAK);
}

static node_t change_speed(sp_part *p, const arg_t *a, node_t self, sp_error *err, int outside)
{
    node_t f = parameter(p, a[0].pat);
    node_t inner = outside ? n_fast(p, f, self) : n_slow(p, f, self);
    node_t result = func_apply(p, a[1].fn, inner, err);
    return let_arg(p, a[0].pat, f, outside ? n_slow(p, f, result) : n_fast(p, f, result));
}

static node_t b_inside(sp_part *p, const arg_t *a, node_t self, sp_error *err)
{
    return change_speed(p, a, self, err, 0);
}

static node_t b_outside(sp_part *p, const arg_t *a, node_t self, sp_error *err)
{
    return change_speed(p, a, self, err, 1);
}

/* swingBy(x,n) = inside(n, late(seq(0, x/2))). */
static node_t swing_by(sp_part *p, node_t x, node_t n, node_t self)
{
    node_t f = parameter(p, n), amount = parameter(p, x);
    node_t offsets[] = {number(p, 0, 1), n_op(p, OP_DIV, number(p, 2, 1), amount)};
    node_t shifted = n_late(p, n_fastcat(p, offsets, 2), n_slow(p, f, self));
    return let_arg(p, x, amount, let_arg(p, n, f, n_fast(p, f, shifted)));
}

static node_t b_swing_by(sp_part *p, const arg_t *a, node_t self, sp_error *err)
{
    (void)err;
    return swing_by(p, a[0].pat, a[1].pat, self);
}

static node_t b_swing(sp_part *p, const arg_t *a, node_t self, sp_error *err)
{
    (void)err;
    return swing_by(p, number(p, 1, 3), a[0].pat, self);
}

static node_t b_press_by(sp_part *p, const arg_t *a, node_t self, sp_error *err)
{
    (void)err;
    return n_press(p, a[0].pat, self);
}

static node_t b_press(sp_part *p, const arg_t *a, node_t self, sp_error *err)
{
    (void)a; (void)err;
    return n_press(p, number(p, 1, 2), self);
}

static node_t b_zoom(sp_part *p, const arg_t *a, node_t self, sp_error *err)
{
    (void)err;
    return n_pair_args(p, N_ZOOM, a[0].pat, a[1].pat, self);
}

static node_t b_linger(sp_part *p, const arg_t *a, node_t self, sp_error *err)
{
    (void)err;
    node_t t = parameter(p, a[0].pat);
    node_t zoom = n_pair_args(p, N_ZOOM, number(p, 0, 1), t, self);
    return let_arg(p, a[0].pat, t, n_slow(p, t, zoom));
}

static node_t b_bite(sp_part *p, const arg_t *a, node_t self, sp_error *err)
{
    (void)err;
    return n_pair_args(p, N_BITE, a[1].pat, a[0].pat, self);
}

/* Compile successive transformations, without evaluating the source.
 * The bound value is the event being subdivided by squeezeJoin. */
static node_t b_ply_with(sp_part *p, const arg_t *a, node_t self, sp_error *err)
{
    node_t steps[17];
    node_t count = parameter(p, a[0].pat);
    if (!count) return 0;
    int live = count != a[0].pat;
    /* A variable count needs all possible branches in the tree. Limit
     * those to eight to leave room for the enclosing nodes on device. */
    int64_t max = 8;
    if (!live && (every_count(node_payload(node_at(p, count)), &max) || max > 16))
        return fail(err, "plyWith: use a count of 1..16");
    steps[0] = count;
    steps[1] = n_bound(p);
    for (int i = 2; i <= max; i++)
        if (!(steps[i] = func_apply(p, a[1].fn, steps[i - 1], err))) return 0;
    node_t cat = n_fastcat(p, steps + !live, (uint32_t)max + live);
    if (!cat) return 0;
    if (live) node_at(p, cat)->kind = N_PLYCAT;
    node_t r = n_bind(p, self, steps[1], cat);
    if (r) node_at(p, r)->kind = N_SQUEEZE;
    return let_arg(p, a[0].pat, count, r);
}

static node_t b_echo(sp_part *p, const arg_t *a, node_t self, sp_error *err)
{
    (void)err;
    node_t kids[] = {a[0].pat, a[1].pat, a[2].pat, self};
    return n_echo(p, kids);
}

/* off(time, f) = stack(pat, f(pat.late(time))), register'd: with a pure time, directly; else
 * time.fmap(t => stack(pat, f(pat.late(t)))).innerJoin(), f's result built once, reading t */
static node_t b_off(sp_part *p, const arg_t *a, node_t self, sp_error *err)
{
    int pure = is_pure(p, a[0].pat);
    node_t t = pure ? a[0].pat : n_bound(p);
    node_t k[2] = {self, t ? func_apply(p, a[1].fn, n_late(p, t, self), err) : 0};
    if (!k[1]) return 0;
    node_t body = n_stack(p, k, 2);
    return pure ? body : n_bind(p, a[0].pat, t, body);
}

/* superimpose(...fs) = stack(pat, ...fs.map(f => f(pat))); layer(...fs) = stack(...fs.map(f => f(pat))).
 * Pattern methods only: Strudel's top-level superimpose spreads its function (a TypeError)
 * and it has no top-level layer. */
static node_t stack_of(sp_part *p, const arg_t *a, node_t self, sp_error *err, int with_self, const char *msg)
{
    uint32_t k = 0, n = 0;
    if (!self) return fail(err, msg);
    while (a[k].fn) k++;
    node_t *kids = scratch_alloc((k + 1) * (uint32_t)sizeof *kids);
    if (!kids) return fail(err, "too many arguments for the scratch pool");
    if (with_self) kids[n++] = self;
    for (uint32_t i = 0; i < k; i++)
        if (!(kids[n++] = func_apply(p, a[i].fn, self, err))) return 0;
    return n_stack(p, kids, n);
}

static node_t b_superimpose(sp_part *p, const arg_t *a, node_t self, sp_error *err)
{
    return stack_of(p, a, self, err, 1, "superimpose: use it as a method, pat.superimpose(...)");
}

static node_t b_layer(sp_part *p, const arg_t *a, node_t self, sp_error *err)
{
    return stack_of(p, a, self, err, 0, "layer: use it as a method, pat.layer(...)");
}

/* firstOf / every / lastOf(n, f): slowcatPrime of f(pat) and n - 1 times pat, n register'd
 * (the function is pure, so a patterned n is innerJoined); f does not depend on n, so f(pat)
 * is built once. A pure n is checked now, where Strudel's Array(n - 1) throws. */
static node_t every(sp_part *p, const arg_t *a, node_t self, sp_error *err, int which, const char *msg)
{
    int64_t k;
    if (is_pure(p, a[0].pat) && every_count(node_payload(node_at(p, a[0].pat)), &k)) return fail(err, msg);
    node_t f = func_apply(p, a[1].fn, self, err);
    return f ? n_every(p, a[0].pat, self, f, which) : 0;
}

static node_t b_first_of(sp_part *p, const arg_t *a, node_t self, sp_error *err)
{
    return every(p, a, self, err, EVERY_FIRST, "firstOf: needs a whole number of cycles, at least 1");
}

static node_t b_last_of(sp_part *p, const arg_t *a, node_t self, sp_error *err)
{
    return every(p, a, self, err, EVERY_LAST, "lastOf: needs a whole number of cycles, at least 1");
}

/* FM-1 cycle window, starting on phase zero just like every(). */
static node_t b_every_for(sp_part *p, const arg_t *a, node_t self, sp_error *err)
{
    int64_t k, len;
    if (!is_pure(p, a[0].pat) || !is_pure(p, a[1].pat) ||
        every_count(node_payload(node_at(p, a[0].pat)), &k) ||
        every_count(node_payload(node_at(p, a[1].pat)), &len) || len > k || k > 16)
        return fail(err, "everyFor: need 1 <= length <= period <= 16");
    node_t f = func_apply(p, a[2].fn, self, err);
    return f ? n_every(p, a[0].pat, self, f, EVERY_EVERY + (int)len - 1) : 0;
}

static node_t b_every(sp_part *p, const arg_t *a, node_t self, sp_error *err)
{
    return every(p, a, self, err, EVERY_EVERY, "every: needs a whole number of cycles, at least 1");
}

/* ---- chance (signal.mjs) ---- */

static node_t b_degrade(sp_part *p, const arg_t *a, node_t self, sp_error *err)
{
    (void)a; (void)err;
    return n_degrade(p, n_pure_with(p, 0, V_NUM, (sp_time){1, 2}), self, 0);
}

/* sometimesBy(x, f) = x.fmap(x => stack(pat._degradeBy(x), f(pat._undegradeBy(1 - x)))).innerJoin():
 * rand with no seed, the same rand r for both: a hap plays unchanged when r > x, changed by f
 * when r < x, and not at all when r == x (as in Strudel: each half filters strictly).
 * With a pure x the join changes no onset, so it is built directly. */
static node_t sometimes_by(sp_part *p, node_t xpat, const functmpl_t *fn, node_t self, sp_error *err)
{
    if (!xpat) return 0;
    int pure = is_pure(p, xpat);
    node_t x = pure ? xpat : n_bound(p);
    node_t k[2] = {n_degrade(p, x, self, 0), x ? func_apply(p, fn, n_undegrade(p, x, self), err) : 0};
    if (!k[0] || !k[1]) return 0;
    node_t body = n_stack(p, k, 2);
    return pure ? body : n_bind(p, xpat, x, body);
}

static node_t b_sometimes_by(sp_part *p, const arg_t *a, node_t self, sp_error *err)
{
    return sometimes_by(p, a[0].pat, a[1].fn, self, err);
}

#define SOMETIMES(name, num, den) \
    static node_t name(sp_part *p, const arg_t *a, node_t self, sp_error *err) \
    { return sometimes_by(p, n_pure_with(p, 0, V_NUM, (sp_time){num, den}), a[0].fn, self, err); }
SOMETIMES(b_sometimes, 1, 2)
SOMETIMES(b_often, 3, 4)
SOMETIMES(b_rarely, 1, 4)
SOMETIMES(b_almost_never, 1, 10)
SOMETIMES(b_almost_always, 9, 10)

/* ---- the table ---- */

#define VAR(name, kind, method, fn) {name, F_VARARGS, {kind, kind, kind, kind}, method, fn}
#define NOFX(name) VAR(name, A_OPT_PAT, 0, 0)   /* sound and visuals: the knobs own the sound */

static const func_t funcs[] = {
    {"n", 1, {A_OPT_PAT}, 0, b_n},
    {"note", 1, {A_OPT_PAT}, 0, b_note},
    {"gain", 1, {A_OPT_PAT}, 0, b_gain},
    {"velocity", 1, {A_OPT_PAT}, 0, b_velocity},
    {"clip", 1, {A_OPT_PAT}, 0, b_clip},
    {"legato", 1, {A_OPT_PAT}, 0, b_legato},
    {"add", 1, {A_PAT}, 1, b_add},
    {"sub", 1, {A_PAT}, 1, b_sub},
    {"mul", 1, {A_PAT}, 1, b_mul},
    {"div", 1, {A_PAT}, 1, b_div},
    {"scale", 1, {A_PAT}, 1, b_scale},
    {"scaleTranspose", 1, {A_PAT}, 1, b_scale_transpose},
    {"scaleTrans", 1, {A_PAT}, 1, b_scale_transpose},
    {"strans", 1, {A_PAT}, 1, b_scale_transpose},
    {"transpose", 1, {A_PAT}, 1, b_transpose},
    {"trans", 1, {A_PAT}, 1, b_transpose},
    VAR("stack", A_PAT, 0, b_stack),
    VAR("cat", A_PAT, 0, b_slowcat),
    VAR("slowcat", A_PAT, 0, b_slowcat),
    VAR("seq", A_PAT, 0, b_fastcat),
    VAR("fastcat", A_PAT, 0, b_fastcat),
    {"silence", 0, {A_PAT}, 0, b_silence},
    {"pure", 1, {A_PAT}, 0, b_pure},
    {"fast", 1, {A_PAT}, 1, b_fast},
    {"slow", 1, {A_PAT}, 1, b_slow},
    {"early", 1, {A_PAT}, 1, b_early},
    {"late", 1, {A_PAT}, 1, b_late},
    {"sine", 0, {A_PAT}, 0, b_sine},
    {"cosine", 0, {A_PAT}, 0, b_cosine},
    {"saw", 0, {A_PAT}, 0, b_saw},
    {"tri", 0, {A_PAT}, 0, b_tri},
    {"square", 0, {A_PAT}, 0, b_square},
    {"rand", 0, {A_PAT}, 0, b_rand},
    {"perlin", 0, {A_PAT}, 0, b_perlin},
    {"slider", 4, {A_PAT, A_OPT_PAT, A_OPT_PAT, A_OPT_PAT}, 0, b_slider},
    {"irand", 1, {A_PAT}, 0, b_irand},
    {"range", 2, {A_PAT, A_PAT}, 1, b_range},
    {"segment", 1, {A_PAT}, 1, b_segment},
    {"seg", 1, {A_PAT}, 1, b_segment},
    {"degradeBy", 1, {A_PAT}, 1, b_degrade_by},
    {"degrade", 0, {A_PAT}, 1, b_degrade},
    {"sometimesBy", 2, {A_PAT, A_FUNC}, 1, b_sometimes_by},
    {"sometimes", 1, {A_FUNC}, 1, b_sometimes},
    {"often", 1, {A_FUNC}, 1, b_often},
    {"rarely", 1, {A_FUNC}, 1, b_rarely},
    {"almostNever", 1, {A_FUNC}, 1, b_almost_never},
    {"almostAlways", 1, {A_FUNC}, 1, b_almost_always},
    {"rev", 0, {A_PAT}, 1, b_rev},
    {"palindrome", 0, {A_PAT}, 1, b_palindrome},
    {"brak", 0, {A_PAT}, 1, b_brak},
    {"inside", 2, {A_PAT, A_FUNC}, 1, b_inside},
    {"outside", 2, {A_PAT, A_FUNC}, 1, b_outside},
    {"swingBy", 2, {A_PAT, A_PAT}, 1, b_swing_by},
    {"swing", 1, {A_PAT}, 1, b_swing},
    {"pressBy", 1, {A_PAT}, 1, b_press_by},
    {"press", 0, {A_PAT}, 1, b_press},
    {"zoom", 2, {A_PAT, A_PAT}, 1, b_zoom},
    {"linger", 1, {A_PAT}, 1, b_linger},
    {"bite", 2, {A_PAT, A_PAT}, 1, b_bite},
    {"plyWith", 2, {A_PAT, A_FUNC}, 1, b_ply_with},
    {"plywith", 2, {A_PAT, A_FUNC}, 1, b_ply_with},
    {"echo", 3, {A_PAT, A_PAT, A_PAT}, 1, b_echo},
    {"ply", 1, {A_PAT}, 1, b_ply},
    {"iter", 1, {A_PAT}, 1, b_iter},
    {"off", 2, {A_PAT, A_FUNC}, 1, b_off},
    VAR("superimpose", A_FUNC, 0, b_superimpose),
    VAR("layer", A_FUNC, 0, b_layer),
    {"struct", 1, {A_PAT}, 1, b_struct},
    {"mask", 1, {A_PAT}, 1, b_mask},
    {"rib", 2, {A_PAT, A_PAT}, 1, b_ribbon},
    {"ribbon", 2, {A_PAT, A_PAT}, 1, b_ribbon},
    {"beat", 2, {A_PAT, A_PAT}, 1, b_beat},
    {"euclid", 2, {A_PAT, A_PAT}, 1, b_euclid},
    {"euclidRot", 3, {A_PAT, A_PAT, A_PAT}, 1, b_euclid_rot},
    {"euclidrot", 3, {A_PAT, A_PAT, A_PAT}, 1, b_euclid_rot},
    {"firstOf", 2, {A_PAT, A_FUNC}, 1, b_first_of},
    {"everyFor", 3, {A_PAT, A_PAT, A_FUNC}, 1, b_every_for},
    {"every", 2, {A_PAT, A_FUNC}, 1, b_every},
    {"lastOf", 2, {A_PAT, A_FUNC}, 1, b_last_of},

};

/* Methods accepted for compatibility share one descriptor. The parser
 * uses the original token for diagnostics. Keep the names in flash
 * without a pointer and a full argument table per unused method. */
static const func_t nofx = NOFX("");
static const char nofx_names[] =
    "cutoff\0ctf\0lpf\0lp\0resonance\0lpq\0hcutoff\0hpf\0"
    "hp\0hresonance\0hpq\0bandf\0bpf\0bp\0bandq\0bpq\0"
    "lpenv\0lpattack\0lpdecay\0lpsustain\0lprelease\0lpa\0lpd\0lps\0"
    "lpr\0hpenv\0bpenv\0ftype\0vowel\0room\0size\0roomsize\0"
    "rsize\0sz\0roomfade\0roomlp\0roomdim\0dry\0delay\0delaytime\0"
    "delayt\0delayfeedback\0delayfb\0dfb\0attack\0att\0decay\0dec\0"
    "sustain\0sus\0release\0rel\0adsr\0shape\0distort\0dist\0"
    "crush\0coarse\0phaser\0phaserdepth\0phasercenter\0phasersweep\0tremolo\0vib\0"
    "vibmod\0compressor\0postgain\0pan\0orbit\0color\0pianoroll\0_pianoroll\0"
    "punchcard\0_punchcard\0";

const func_t *func_find(const char *name, uint32_t len)
{
    for (uint32_t i = 0; i < sizeof funcs / sizeof funcs[0]; i++) {
        const char *f = funcs[i].name;
        uint32_t k = 0;
        while (k < len && f[k] == name[k]) k++;
        if (k == len && f[k] == 0) return &funcs[i];
    }
    for (const char *f = nofx_names; *f; ) {
        uint32_t k = 0;
        while (k < len && f[k] == name[k]) k++;
        if (k == len && !f[k]) return &nofx;
        while (*f++) {}
    }
    return 0;
}

#ifndef SP_INT_H
#define SP_INT_H
#include "../include/sp.h"

void    *tree_alloc(sp_part *p, uint32_t bytes);   /* NULL when full; 8-byte aligned */
void    *scratch_alloc(uint32_t bytes);            /* NULL when full; 8-byte aligned */
void     scratch_reset(void);
void    *scratch_mark(void);                       /* the current top of the scratch pool */
void     scratch_release(void *mark);              /* free everything above mark (a pointer into the pool) */
void    *scratch_alloc_hi(uint32_t bytes);         /* from the pool's other end, kept until scratch_reset */

/* test hooks */
uint32_t sp__tree_used(const sp_part *p);
uint32_t sp__scratch_peak(void);   /* the most scratch used since the last reset */
void     sp__scratch_peak_reset(void);
uint32_t sp__tree_peak(void);      /* the most tree used by any part since the last reset (high-water) */
void     sp__tree_peak_reset(void);
uint32_t sp__visit_peak(void);   /* the most query() calls in one top-level query (pattern.c) */
void     sp__visit_peak_reset(void);  /* and the depth peak */
uint32_t sp__depth_peak(void);         /* the deepest query() nesting since the reset (stack use) */

/* ---- Patterns: Strudel's "pattern = function from a time span to haps" ---- */

typedef uint16_t node_t;   /* byte offset of a node in the part's tree; 0 = none (never a node) */

typedef struct { sp_time b, e; } span_t;

/* A value: some of these fields, each a fraction (V_SYM: {handle of the word's text, 1}).
 * Variable length, holding only the fields it has; the layout is private to pattern.c and
 * every read and write goes through the val_ helpers below. V_NUM and V_SYM are Strudel's
 * plain value (a number, a string); V_N .. V_CLIP its controls; V_SCALE is not a value but
 * the hap's context.scale (set by scale, read by scaleTranspose): {handle of the scale
 * name's text, 1}. Arrays of all fields (val_load, val_store) are indexed by VI_. */
enum { VI_NUM, VI_N, VI_NOTE, VI_GAIN, VI_VEL, VI_CLIP, VI_SYM, VI_SCALE, VI_NAME, V_BITS };   /* bit indices */
enum {
    V_NUM = 1 << VI_NUM, V_N = 1 << VI_N, V_NOTE = 1 << VI_NOTE, V_GAIN = 1 << VI_GAIN, V_VEL = 1 << VI_VEL,
    V_CLIP = 1 << VI_CLIP, V_SYM = 1 << VI_SYM, V_SCALE = 1 << VI_SCALE,
    V_NAME = 1 << VI_NAME,   /* the note (V_NOTE in an object, else the plain V_NUM) is a note name
                              * in Strudel, a string: a word given to note(), or transposed. Its value
                              * is the spelling (note_name_info), for transpose; n() and scale() reject
                              * it. (Scale's notes are names too, marked by V_SCALE instead.) */
};
#define V_CONTROLS (V_N | V_NOTE | V_GAIN | V_VEL | V_CLIP)   /* a value holding one is Strudel's object */
typedef struct value value_t;

/* v points at a literal's value in the tree, or at one made during the query by value_new.
 * Time and structure transforms copy the pointer; a value transform makes a new value. */
typedef struct { span_t whole; span_t part; uint8_t has_whole; const value_t *v; } hap_t;
typedef struct { hap_t *h; uint32_t n; } haps_t;

typedef struct { sp_part *p; sp_error *err; int fail; } qctx_t;

/* Node kinds. A node is a header (aux: a small per-kind integer, unused so far), its child
 * handles, then an 8-aligned payload (node_payload). N_PURE is what Strudel marks __pure:
 * register applies a pure first argument directly instead of joining it, so a builder must
 * only make N_PURE where Strudel's pattern would be __pure. */
enum {
    N_SILENCE = 1,
    N_PURE,       /* payload: value_t */
    N_FASTCAT,    /* kids: the steps; = _fast(nkids, slowcat(kids)), as Strudel's fastcat */
    N_SLOWCAT,    /* kids: one per cycle */
    N_STACK,      /* kids: played together */
    N_FAST,       /* kids: factor pattern, pattern */
    N_SLOW,       /* kids: factor pattern, pattern */
    N_EARLY,      /* kids: offset pattern, pattern */
    N_LATE,       /* kids: offset pattern, pattern */
    N_PARAM,      /* a lambda's parameter (payload: uint16_t id); substituted before any query (Task 6) */
    /* signal.c. aux of the kinds that make values: the V_ field they set (0: V_NUM), so n()
     * and note() can name it (see map_values in funcs.c). */
    N_SIGNAL,     /* payload: uint8_t SIG_ kind; Strudel's signal(f): f(span begin), no whole */
    N_IRAND,      /* kids: n pattern; trunc(rand x n), as irand */
    N_RANGE,      /* kids: min pattern, max pattern, pattern; x (max - min) + min, as range */
    N_SEGMENT,    /* kids: structure, pattern; pat.struct(structure) (segment: pure(true) fast rate) */
    N_DEGRADE,    /* kids: amount pattern, pattern; payload: uint32_t seed, uint32_t below. Keeps a hap
                   * when rand at its start (plus 0.0003 seed, as mini-notation's "?") is above the
                   * amount; below: when it is below (undegradeBy(1 - amount), as sometimesBy uses) */
    N_SLIDER,     /* payload: sp_time initial, uint32_t index, int32_t min, max, step (q16). The live value of p->slider[index] (read at every
                   * query), as Strudel's ref(() => sliderValues[id]): pure(1).withValue(..).innerJoin(), so never
                   * __pure and never baked in at compile time. aux as N_SIGNAL's */
    N_CHOOSE,     /* kids: the choices; payload: uint32_t seed. Mini-notation's "a | b": each cycle plays
                   * one, chooseInWith(rand.early(0.0003 seed).segment(1), kids) */
    /* pattern.c, for mini-notation and later rows of the function table */
    N_COMPRESS,   /* kids: pattern; payload: sp_time b, e. _compress(b, e): each cycle squeezed into [b, e) of it */
    N_REPEAT,     /* kids: pattern; payload: sp_time n. _repeatCycles(n): each cycle played n times */
    N_POLY,       /* kids: steps pattern, pattern; payload: sp_time weight. Mini-notation's "{ }":
                   * pat.fast(steps.fmap(x => x / weight)), always joined (never register's shortcut) */
    N_EUCLID,     /* kids: pulses, steps[, rotation], pattern. euclid / euclidRot: pat.struct(bjorklund) */
    N_RIBBON,     /* kids: offset, cycles, pattern. Restart the shifted pattern every cycles */
    N_BEAT,       /* kids: position, divisions, pattern. One division per source value */
    N_ZOOM, /* start, end, source. Stretch a section of each cycle */
    N_BITE,       /* slice index pattern, slice count, source */
    N_ECHO,       /* count, delay, feedback, source */
    N_PRESS,      /* offset within each event, source */
    N_PLYCAT,     /* bound count, then successive transforms for a live plyWith */
    N_SQUEEZE,    /* N_BIND with the body focused on the outer whole */
    N_RANGESEQ,   /* kids: from, to. Mini-notation's "a .. b": from.squeezeBind(a => to.bind(b =>
                   * fastcat(a, a +- 1, ... b))); aux: the V_ field it makes */
    /* structure.c */
    N_REV,        /* kids: pattern. rev: each cycle played backwards */
    N_PLY,        /* kids: factor, pattern. ply: pat.fmap(x => pure(x)._fast(factor)).squeezeJoin() */
    N_ITER,       /* kids: times, pattern. iter: slowcat(pat.early(i / times) for i in 0 .. times - 1) */
    N_EVERY,      /* kids: n, pattern, f(pattern); aux: EVERY_. slowcatPrime(f(pat), pat, ... pat) */
    N_MASK,       /* kids: mask, pattern. pat.mask(mask): keepif.in (structure from pat) */
    N_BIND,       /* kids: argument, body; payload: uint16_t id. arg.fmap(x => body(x)).innerJoin(),
                   * the body reading x through N_BOUND(id): for off and sometimesBy, whose function
                   * is applied to a pattern built from their patterned argument */
    N_BOUND,      /* payload: uint16_t id (its own handle). The value N_BIND(id) is querying for, as pure */
    N_RENAME,     /* kids: pattern; aux: a V_ control. n() / note() / gain() ... of what is only known
                   * while querying (a lambda's parameter, computed values) */
    /* tonal.c */
    N_OP,         /* kids: argument, pattern; aux: OP_. pat.add(arg) ...: Strudel's op.in, appLeft */
    N_TONAL,      /* kids: argument, pattern; aux: TN_. scale, scaleTranspose, transpose, register'd */
};
enum { OP_ADD, OP_SUB, OP_MUL, OP_DIV, OP_SET };      /* N_OP's aux; OP_SET: pat.gain(x) = pat.set(gain(x)) */
enum { TN_SCALE, TN_STRANS, TN_TRANSPOSE };           /* N_TONAL's aux */
enum { EVERY_FIRST, EVERY_LAST, EVERY_EVERY, EVERY_BRAK = 255 };   /* N_EVERY's aux: firstOf, lastOf, every (names errors) */
/* payload: its size in bytes. mark: 0, except during a compile-time walk of the tree (func_apply,
 * n() / note()), which keeps its memo there and clears it before returning. */
typedef struct { uint8_t kind, aux; uint16_t nkids; uint16_t payload, mark; node_t kid[]; } node_hdr;
/* SP_MAX_NEST (sp.h): nested nodes, in queries and compile-time walks of the tree. sp_compile
 * rejects a pattern whose longest path has more nodes (node_too_deep), so a query never fails
 * for its depth; a walk's mark holds a height, so the limit must fit a mark. */
_Static_assert(SP_MAX_NEST >= 1 && SP_MAX_NEST < 0xffff, "SP_MAX_NEST: 1 .. 65534");
#define MSG_DEPTH "pattern nested too deeply"
/* 0 if no path from n has more than SP_MAX_NEST nodes (what query() nests through), else 1 */
int    node_too_deep(sp_part *p, node_t n);
/* For a helper with big locals that the query recursion calls and returns from: kept out of
 * its caller's frame, so each nesting level of query() costs less stack (Task 9, make stack) */
#ifndef SP_STACK_LOW
#define SP_STACK_LOW() 0
#endif
#define SP_NOINLINE __attribute__((noinline))
/* SP_MAX_VISITS (sp.h): node visits (query calls) in one top-level query. A function's result
 * shares its pattern (superimpose: stack(pat, f(pat))), so k chained ones visit it 2^k times:
 * with silent leaves neither the cycle pieces nor the scratch pool would stop that. */

node_t    node_new(sp_part *p, uint8_t kind, uint16_t nkids, uint32_t payload_bytes);   /* 0 when the tree is full */
node_hdr *node_at(const sp_part *p, node_t n);
void     *node_payload(node_hdr *h);

/*
 * Query a pattern for a span. The haps live in the scratch pool, at or above
 * the scratch top at the time of the call, and the caller may change them in
 * place. On error q->fail is set (with q->err) and an empty result returned.
 */
haps_t query(qctx_t *q, node_t pat, span_t s);
haps_t pure_haps(qctx_t *q, const value_t *v, span_t s);   /* pure(v): one hap per cycle */
void   q_fail(qctx_t *q, const char *msg);   /* the first error wins */

/* ---- Values (field: one V_ bit) ---- */
uint8_t val_source_note(const value_t *v);
void val_mark_pitch(value_t *v, sp_time pitch);
uint16_t val_cell(const value_t *v);
void     val_set_cell(value_t *v, uint16_t cell);
uint16_t val_fields(const value_t *v);                            /* the V_ bits it has */
int      val_get(const value_t *v, uint16_t field, sp_time *out);  /* 0 if present */
uint16_t val_sym(const value_t *v);                               /* the word's handle, 0 if none */
uint32_t val_size(const value_t *v);                              /* bytes */
/* A copy of from (NULL: no fields) with field set to x (field 0: a plain copy).
 * At compile time, in the tree: NULL when full. */
value_t *val_with_tree(sp_part *p, const value_t *from, uint16_t field, sp_time x);
/* During a query, for the rest of it, at scratch's far end. Never scratch_alloc a value:
 * queries free the scratch above the haps they gather. NULL (and q fails) when full. */
value_t *val_with(qctx_t *q, const value_t *from, uint16_t field, sp_time x);
value_t *value_new(qctx_t *q, const value_t *from);              /* val_with(q, from, 0, -) */
/* All fields at once, indexed by bit (t[VI_x] is field V_x): read (NULL: none; returns the
 * fields), and make a new value during a query, as val_with (NULL, and q fails, when full) */
uint16_t val_load(const value_t *v, sp_time t[V_BITS]);
value_t *val_store(qctx_t *q, const value_t *from, uint16_t has, const sp_time t[V_BITS]);
/* In place, same size: field `from` becomes field `to`. 0 ok; -1 if from is absent or to present. */
int      val_rename(value_t *v, uint16_t from, uint16_t to);
int      val_set(value_t *v, uint16_t field, sp_time x);   /* in place, a field it has; 0 ok */
void   sp_err_set(sp_error *e, uint16_t line, uint16_t col, const char *msg);   /* msg truncated to 63 + NUL */
/* "<name><msg>", e.g. name "foo", msg ": not supported"; truncated as sp_err_set */
void   sp_err_name(sp_error *e, uint16_t line, uint16_t col, const char *name, uint32_t len, const char *msg);

/* Builders: each returns 0 when the tree pool is full or a child is 0 (the caller reports SP_MSG_TREE_FULL). */
#define SP_MSG_TREE_FULL "out of memory: pattern too big for the tree pool"
node_t n_pure(sp_part *p, const value_t *v);                                    /* a copy of v */
node_t n_pure_with(sp_part *p, const value_t *from, uint16_t field, sp_time x);  /* as val_with_tree */
node_t n_pure_fields(sp_part *p, uint16_t has, const sp_time t[V_BITS]);          /* as val_store */
node_t n_silence(sp_part *p);
node_t n_fastcat(sp_part *p, const node_t *kids, uint32_t n);
node_t n_slowcat(sp_part *p, const node_t *kids, uint32_t n);
node_t n_stack(sp_part *p, const node_t *kids, uint32_t n);
node_t n_fast(sp_part *p, node_t factor_pat, node_t pat);
node_t n_slow(sp_part *p, node_t factor_pat, node_t pat);
node_t n_early(sp_part *p, node_t offset_pat, node_t pat);
node_t n_late(sp_part *p, node_t offset_pat, node_t pat);

/* ---- signal.c: randomness and continuous signals (Strudel's signal.mjs) ---- */
enum { SIG_SINE, SIG_COSINE, SIG_SAW, SIG_ISAW, SIG_TRI, SIG_SQUARE, SIG_RAND, SIG_PERLIN };
#define SIG_ONE 65536   /* signal values are fractions with this denominator */
uint32_t xorwise(uint32_t x);                    /* on int32 bits, with JavaScript's << and >> */
int32_t  time_to_int_seed(sp_time t, int *err);  /* xorwise(trunc(frac(t / 300) x 2^29)) */
sp_time  int_seed_to_rand(int32_t seed);         /* (seed % 2^29) / 2^29, sign kept */
sp_time  time_to_rand(sp_time t, int *err);      /* |int_seed_to_rand(time_to_int_seed(t))| */
node_t n_signal(sp_part *p, int sig);            /* cosine and tri are built from the others */
node_t n_irand(sp_part *p, node_t n);
node_t n_range(sp_part *p, node_t min, node_t max, node_t pat);
node_t n_segment(sp_part *p, node_t rate, node_t pat);
node_t n_degrade(sp_part *p, node_t amount, node_t pat, uint32_t seed);   /* seed 0: degradeBy */
node_t n_undegrade(sp_part *p, node_t amount, node_t pat);   /* keeps rand < amount */
node_t n_struct(sp_part *p, node_t structure, node_t pat);    /* N_SEGMENT with this structure */
node_t n_slider(sp_part *p, sp_time initial, int32_t min, int32_t max, int32_t step);   /* q16 range */   /* index 0 until slider_bind */
void   slider_bind(sp_part *p, node_t n, uint32_t index);   /* the source-order index; p->slider[index] = initial */
node_t n_choose(sp_part *p, const node_t *kids, uint32_t n, uint32_t seed);
haps_t query_signal(qctx_t *q, node_t n, span_t s);   /* the kinds above, for pattern.c */

/* mini-notation's random seed offset: rand.early(0.0003 seed), which fraction.js makes 3 seed / 10000 */
sp_time seed_offset(uint32_t seed);

node_t n_compress(sp_part *p, sp_time b, sp_time e, node_t pat);
node_t n_repeat(sp_part *p, sp_time n, node_t pat);
node_t n_poly(sp_part *p, node_t steps, sp_time weight, node_t pat);
node_t n_euclid(sp_part *p, node_t pulses, node_t steps, node_t rotation, node_t pat);   /* rotation 0: euclid */
node_t n_pair_args(sp_part *p, uint8_t kind, node_t a, node_t b, node_t pat);
node_t n_rangeseq(sp_part *p, node_t from, node_t to);

/* ---- structure.c ---- */
node_t n_rev(sp_part *p, node_t pat);
node_t n_echo(sp_part *p, const node_t *kids);
node_t n_press(sp_part *p, node_t amount, node_t pat);
node_t n_ply(sp_part *p, node_t factor, node_t pat);
node_t n_iter(sp_part *p, node_t times, node_t pat);
node_t n_every(sp_part *p, node_t n, node_t pat, node_t fpat, int which);   /* which: EVERY_ */
node_t n_mask(sp_part *p, node_t mask, node_t pat);
node_t n_bound(sp_part *p);
node_t n_bind(sp_part *p, node_t arg, node_t bound, node_t body);   /* body reads arg's values through bound */
node_t n_rename(sp_part *p, node_t pat, uint16_t field);
haps_t query_structure(qctx_t *q, node_t n, span_t s);   /* the kinds above, for pattern.c */
/* A plain argument value: an N_PURE's, or what an N_BOUND is bound to now; NULL otherwise */
const value_t *arg_value(qctx_t *q, node_t n);
int    val_truthy(const value_t *v);   /* as JavaScript's: only the number 0 is false (NULL: true) */
/* every / firstOf / lastOf's n: a whole number, 1 .. 2^32 (JavaScript's Array(n - 1)). 0 ok */
int    every_count(const value_t *v, int64_t *n);
void   node_unmark(sp_part *p, node_t n);   /* clear the marks a compile-time walk left below n */

/* pattern.c's pieces that signal.c builds on */
static inline span_t whole_or_part(const hap_t *h) { return h->has_whole ? h->whole : h->part; }
/* Strudel's TimeSpan.intersection: 0 when they do not meet; a point at the end of a span
 * that is not a point does not count */
int    span_sect(span_t a, span_t b, span_t *out);
hap_t *hap_new(qctx_t *q);                       /* one more hap on top of scratch */
void   settle(haps_t *acc, haps_t r);            /* append r (at or above acc's end) to acc */
/* Strudel's spanCycles, as an iterator. state: 0 running, 1 done, 2 one zero-width piece */
typedef struct { span_t s; int state; } cycles_t;
void   cycles_init(cycles_t *c, span_t s);
int    cycles_next(qctx_t *q, cycles_t *c, span_t *piece);
/* register's patterned first argument: kid 0 of n. A pure one is applied directly, else
 * arg.fmap(x => f(x, pat)).innerJoin(): f over each argument hap's part. */
typedef haps_t (*apply_t)(qctx_t *q, node_t n, const value_t *arg, span_t s);
haps_t q_early(qctx_t *q, sp_time t, node_t n, span_t s);
span_t focus_in(const hap_t *o, int *e);
void focus_out(haps_t *r, const hap_t *o, int *e);
haps_t with_arg(qctx_t *q, node_t n, span_t s, apply_t f);
haps_t join_arg(qctx_t *q, node_t n, span_t s, apply_t f);   /* the same, never the shortcut */
/* Two or three registered arguments followed by the pattern. */
typedef haps_t (*applyn_t)(qctx_t *q, node_t n, const value_t *const *args, span_t s);
haps_t with_args(qctx_t *q, node_t n, span_t s, applyn_t f);
haps_t apply_structure(qctx_t *q, node_t pat, haps_t st);
#define MSG_SCRATCH  "out of memory: too many events for the scratch pool"
#define MSG_OVERFLOW "overflow: a time or value does not fit in 64 bits"

int sp__set_root(sp_part *p, node_t root);   /* test hook: set the root without compiling; 0 ok */

/* Lists built in scratch while compiling: push each element with scratch_alloc (8-byte
 * slots, contiguous as long as nested work releases its own scratch first), then pack the
 * n slots at base down to a plain array of elements of the given size. */
void scratch_pack(void *base, uint32_t n, uint32_t size);

/* ---- tonal.c: note names and scales (Strudel's tonal package and noteToMidi) ---- */
/* noteToMidi (packages/core/util.mjs): letter, accidentals # b s f, octave (default 3). 0 ok */
int     note_name_midi(const char *s, uint32_t len, int32_t *midi);
/* the same, and name: the V_NAME value (how it is spelled; NULL: not wanted) */
int     note_name_info(const char *s, uint32_t len, int32_t *midi, sp_time *name);
/* A scale name from the table (scales.h): [tonic[octave] ":"] type, ':' read as a space
 * (tonal.mjs getScale), e.g. "C:minor", "C4:minor:pentatonic", "major" (tonic C). root: the
 * tonic in semitones above C (Cb is -1, B# 12); octave: 3 if not given. 0 ok */
int     scale_lookup(const char *s, uint32_t len, int *root, int *octave, int *scale);
/* scaleStep (tonal.mjs): the MIDI note of step Math.ceil(step), octaves carried */
int32_t scale_step(sp_time step, int root, int octave, int scale);

node_t n_op(sp_part *p, int op, node_t arg, node_t pat);
node_t n_tonal(sp_part *p, int which, node_t arg, node_t pat);
haps_t query_tonal(qctx_t *q, node_t n, span_t s);   /* N_OP, N_TONAL, for pattern.c */
/* "add: control pattern; write n(\"0 2\".add(7)) or .add(n(7))" for op (OP_ADD .. OP_DIV), into err (Ruling J) */
void   op_control_error(sp_error *err, int op);

/* ---- Compiler: Strudel code -> nodes ---- */

/* A word from mini-notation, kept as text in the tree (value_t.sym is its handle). */
uint16_t    sym_new(sp_part *p, const char *s, uint32_t len);   /* NUL-terminated copy; 0 when full */
const char *sym_str(const sp_part *p, uint16_t sym);

/* Mini-notation; line/col: the source position of s[0]. 0 on error (err set). */
node_t mini_parse(sp_part *p, const char *s, uint32_t len, uint32_t line, uint32_t col, sp_error *err);
/* The whole source of one part. 0 on error (err set, with its position). */
node_t js_parse(sp_part *p, const char *src, uint32_t len, sp_error *err);

/* The function table (funcs.c). A builder gets its arguments (a[i].pat = 0 for an omitted
 * A_OPT_PAT, then a zeroed terminator) and self (the pattern a method is called on, or 0
 * for a plain call). It returns 0 on failure: with err->msg set (no position; the parser
 * adds the call's), or with err->msg empty when the tree pool is full. */
typedef enum { A_PAT, A_FUNC, A_OPT_PAT } argkind_t;
typedef struct { node_t body; uint16_t param; } functmpl_t;   /* body: nodes with N_PARAM(param) */
typedef struct { argkind_t kind; node_t pat; const functmpl_t *fn; } arg_t;
typedef struct {
    const char *name;
    uint8_t nargs;                 /* F_VARARGS: any number, all of kind[0] */
    uint8_t kind[4];                 /* argkind_t values, packed in the read-only method table */
    uint8_t is_method_only;        /* like Strudel's register: pat.name(args), or name(args, pat) */
    node_t (*build)(sp_part *, const arg_t *args, node_t self, sp_error *);   /* 0: accepted, no effect */
} func_t;
#define F_VARARGS 0xff
const func_t *func_find(const char *name, uint32_t len);   /* NULL when not supported */
/* f(arg): a copy of f's body with its parameter replaced by arg (the nodes on the way to it
 * copied, the rest shared). Strudel calls a function once, when the pattern is built; so does
 * every builder that takes one. 0 on failure: err->msg set, or empty when the tree is full. */
node_t func_apply(sp_part *p, const functmpl_t *f, node_t arg, sp_error *err);
#endif

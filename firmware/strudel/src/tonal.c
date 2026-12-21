/*
 * Values: note names (noteToMidi, packages/core/util.mjs), scales and the tonal functions
 * (packages/tonal/tonal.mjs: scale, scaleTranspose, transpose), and the arithmetic and set
 * operators (pattern.mjs's composers: add, sub, mul, div, set, all "in": appLeft).
 */
#include "sp_int.h"
#include "rat.h"
#include "scales.h"

static const int NATURAL[7] = {0, 2, 4, 5, 7, 9, 11};   /* C D E F G A B */

static int letter_of(char c)   /* C..B as 0..6, or -1 */
{
    switch (c | 32) {
    case 'c': return 0;
    case 'd': return 1;
    case 'e': return 2;
    case 'f': return 3;
    case 'g': return 4;
    case 'a': return 5;
    case 'b': return 6;
    default: return -1;
    }
}

#define FAR 100000   /* a step or octave this far out is no MIDI note; keeps the sums in range */

static int64_t clamp_far(int64_t x) { return x > FAR ? FAR : x < -FAR ? -FAR : x; }

static int64_t floor_div(int64_t a, int64_t b)   /* b > 0 */
{
    int64_t d = a / b;
    return a % b < 0 ? d - 1 : d;
}

static int is_digit(char c) { return c >= '0' && c <= '9'; }

/* "-"? digits, at most 6 of them, to the end. 0 ok */
static int octave_of(const char *s, uint32_t len, int *oct)
{
    uint32_t i = 0;
    int neg = 0, v = 0;
    if (i < len && s[i] == '-') { neg = 1; i++; }
    if (i == len || len - i > 6) return -1;
    for (; i < len; i++) {
        if (!is_digit(s[i])) return -1;
        v = v * 10 + (s[i] - '0');
    }
    *oct = neg ? -v : v;
    return 0;
}

/* tokenizeNote: /^([a-gA-G])([#bsf]*)(-?[0-9]*)$/, the octave 3 when it has none. name: the
 * V_NAME payload, how the note is spelled (for transpose, as tonal reads it) */
#define NAME_OCT   1   /* it has an octave */
#define NAME_TONAL 2   /* tonal can read it: its accidentals all "#" or all "b" */
int note_name_info(const char *s, uint32_t len, int32_t *midi, sp_time *name)
{
    uint32_t i = 1;
    int alt = 0, oct = 3, flags = NAME_TONAL, kinds = 0;
    if (len == 0 || len > 32 || letter_of(s[0]) < 0) return -1;
    for (; i < len; i++) {
        if (s[i] == '#' || s[i] == 's') alt++;
        else if (s[i] == 'b' || s[i] == 'f') alt--;
        else break;
        kinds |= s[i] == '#' ? 1 : s[i] == 'b' ? 2 : 4;
    }
    if (kinds == 3 || kinds >= 4) flags = 0;
    if (i < len) {
        if (octave_of(s + i, len - i, &oct)) return -1;   /* "c-": Number("-") is NaN */
        flags |= NAME_OCT;
    }
    *midi = (oct + 1) * 12 + NATURAL[letter_of(s[0])] + alt;
    if (name) *name = (sp_time){flags + 4 * (letter_of(s[0]) + 8 * (alt + 64)), 1};
    return 0;
}

int note_name_midi(const char *s, uint32_t len, int32_t *midi) { return note_name_info(s, len, midi, 0); }

/* Note.transpose(name, Interval.fromSemitones(x)), then noteToMidi: a note with an octave moves by
 * x; a pitch class stays one (in octave 3: "e" up 12 is "E", 52; "b" up 1 is "C", 48), spelled
 * as tonal spells the interval (1P 2m 2M 3m 3M 4P 5d 5P 6m 6M 7m 7M, octaves added). 0 ok */
static int name_transpose(sp_time *name, sp_time *midi, sp_time x)
{
    static const int STEP[12] = {0, 1, 1, 2, 2, 3, 4, 4, 5, 5, 6, 6};
    int64_t v = name->num, flags = v & 3, letter = (v >> 2) & 7, alt = (v >> 5) - 64;
    if (!(flags & NAME_TONAL) || x.den != 1 || x.num > FAR || x.num < -FAR) return -1;
    int64_t a = x.num < 0 ? -x.num : x.num, dir = x.num < 0 ? -1 : 1;
    int64_t idx = letter + dir * ((a / 12) * 7 + STEP[a % 12]);   /* the new letter, absolute */
    int64_t pitch = NATURAL[letter] + alt + x.num;
    int64_t nl = idx - floor_div(idx, 7) * 7;
    int64_t nalt = pitch - (NATURAL[nl] + 12 * floor_div(idx, 7));
    if (nalt < -60 || nalt > 60) return -1;
    if (flags & NAME_OCT) midi->num += x.num;
    else midi->num = 48 + NATURAL[nl] + nalt;
    *name = (sp_time){flags + 4 * (nl + 8 * (nalt + 64)), 1};
    return 0;
}

/* tonal's note name, as Scale.get reads a tonic: letter, "#"s or "b"s, octave. 0 ok */
static int tonic_of(const char *s, uint32_t len, int *letter, int *alt, int *oct)
{
    uint32_t i = 1;
    if (len == 0 || letter_of(s[0]) < 0) return -1;
    *letter = letter_of(s[0]);
    *alt = 0;
    *oct = 3;
    if (i < len && (s[i] == '#' || s[i] == 'b')) {
        char c = s[i];
        for (; i < len && s[i] == c; i++) *alt += c == '#' ? 1 : -1;
    }
    return i < len ? octave_of(s + i, len - i, oct) : 0;
}

/* does s (case-insensitive; ':' and ' ' alike) spell t? */
static int same_name(const char *s, uint32_t len, const char *t)
{
    uint32_t i = 0;
    for (; i < len && t[i]; i++) {
        char c = s[i] == ':' ? ' ' : (char)(s[i] >= 'A' && s[i] <= 'Z' ? s[i] | 32 : s[i]);
        if (c != t[i]) break;
    }
    return i == len && t[i] == 0;
}

/* the scale's type: a name in the table or one of tonal's aliases of it (Ruling K); -1 if neither */
static int scale_type(const char *s, uint32_t len)
{
    for (int k = 0; k < NSCALES; k++)
        if (same_name(s, len, SCALES[k].name)) return k;
    for (int k = 0; k < NSCALE_ALIASES; k++)
        if (same_name(s, len, SCALE_ALIASES[k].name)) return SCALE_ALIASES[k].scale;
    return -1;
}

/* Scale.get(name with ':' as ' '): the first word is the tonic if it is a note (else there is
 * none: C, octave 3), the rest the type. 0 ok */
static int scale_parse(const char *s, uint32_t len, int *letter, int *alt, int *oct, int *scale)
{
    uint32_t i = 0;
    while (i < len && s[i] != ':' && s[i] != ' ') i++;
    if (i < len && tonic_of(s, i, letter, alt, oct) == 0) {
        *scale = scale_type(s + i + 1, len - i - 1);
    } else {
        *letter = 0;
        *alt = 0;
        *oct = 3;
        *scale = scale_type(s, len);
    }
    return *scale < 0 ? -1 : 0;
}

int scale_lookup(const char *s, uint32_t len, int *root, int *octave, int *scale)
{
    int letter, alt;
    if (scale_parse(s, len, &letter, &alt, octave, scale)) return -1;
    *root = NATURAL[letter] + alt;
    return 0;
}

/* scaleStep: Math.ceil(step); its octave floor(step / n) above the tonic's, as tonal transposes */
int32_t scale_step(sp_time step, int root, int octave, int scale)
{
    const scale_def *sd = &SCALES[(unsigned)scale < NSCALES ? scale : 0];
    int64_t c = clamp_far(-rat_floor((sp_time){-step.num, step.den}).num);
    int64_t o = floor_div(c, sd->nsteps);
    int64_t midi = ((int64_t)octave + 1) * 12 + root + sd->semitones[c - o * sd->nsteps] + 12 * o;
    return (int32_t)clamp_far(midi);
}

/* scaleOffset (tonal.mjs): the note offset steps (rounded away from 0) along the scale, from
 * the scale note with its pitch class. Strudel steps the octave when a note's letter is C
 * (going up: arriving there; down: leaving it), so a scale without a C never changes octave.
 * 0 ok; -1: the note is not in the scale */
static int scale_offset(const char *name, uint32_t len, sp_time offset, sp_time note, sp_time *out)
{
    int letter, alt, oct, k;
    if (scale_parse(name, len, &letter, &alt, &oct, &k) || note.den != 1) return -1;
    const scale_def *sd = &SCALES[k];
    int n = sd->nsteps, lt[12], ac[12], from = -1, ncs = 0;
    int tonic = NATURAL[letter] + alt;
    for (int j = 0; j < n; j++) {   /* the scale's notes as tonal spells them */
        int d = letter + sd->degree[j];
        lt[j] = d % 7;
        ac[j] = tonic + sd->semitones[j] - (NATURAL[lt[j]] + 12 * (d / 7));
        if (lt[j] == 0) ncs++;
        if (from < 0 && (note.num - tonic - sd->semitones[j]) % 12 == 0) from = j;
    }
    if (from < 0 || note.num > FAR || note.num < -FAR) return -1;
    int64_t o = floor_div(note.num - NATURAL[lt[from]] - ac[from], 12) - 1;
    int64_t steps = -rat_floor((sp_time){offset.num < 0 ? offset.num : -offset.num, offset.den}).num;
    int dir = offset.num < 0 ? -1 : 1, i = from;
    o += dir * clamp_far(steps / n) * ncs;
    for (int64_t r = steps % n; r > 0; r--) {
        if (dir < 0 && lt[i] == 0) o--;
        i = (i + dir + n) % n;
        if (dir > 0 && lt[i] == 0) o++;
    }
    o = clamp_far(o);
    *out = (sp_time){(o + 1) * 12 + NATURAL[lt[i]] + ac[i], 1};
    return 0;
}

/* ---- builders ---- */

static node_t two(sp_part *p, uint8_t kind, int aux, node_t arg, node_t pat)
{
    if (!arg || !pat) return 0;
    node_t r = node_new(p, kind, 2, 0);
    if (r) {
        node_hdr *h = node_at(p, r);
        h->aux = (uint8_t)aux;
        h->kid[0] = arg;
        h->kid[1] = pat;
    }
    return r;
}

node_t n_op(sp_part *p, int op, node_t arg, node_t pat) { return two(p, N_OP, op, arg, pat); }
node_t n_tonal(sp_part *p, int which, node_t arg, node_t pat) { return two(p, N_TONAL, which, arg, pat); }

/* ---- the operators ---- */

static const char *const OP_NAME[] = {"add", "sub", "mul", "div", "set"};

void op_control_error(sp_error *err, int op)
{
    static const char *const msg[] = {
        "add: control pattern; write n(\"0 2\".add(7)) or .add(n(7))",
        "sub: control pattern; write n(\"0 2\".sub(7)) or .sub(n(7))",
        "mul: control pattern; write n(\"0 2\".mul(7)) or .mul(n(7))",
        "div: control pattern; write n(\"0 2\".div(7)) or .div(n(7))",
        "set: can't set a plain value on a control pattern",
    };
    sp_err_set(err, 0, 0, msg[op]);
}

static int has_colon(const sp_part *p, sp_time sym)
{
    for (const char *s = sym_str(p, (uint16_t)sym.num); *s; s++)
        if (*s == ':') return 1;
    return 0;
}

static uint32_t slen(const char *s)
{
    uint32_t n = 0;
    while (s[n]) n++;
    return n;
}

/* q fails with a, b and c run together (truncated as sp_err_set) */
static SP_NOINLINE void fail3(qctx_t *q, const char *a, const char *b, const char *c)
{
    char buf[sizeof q->err->msg];
    uint32_t i = 0;
    const char *part[3] = {a, b, c};
    for (int k = 0; k < 3; k++)
        for (const char *x = part[k]; *x && i < sizeof buf - 1; x++) buf[i++] = *x;
    buf[i] = 0;
    q_fail(q, buf);
}

/* a op b on one field (Strudel's numeralArgs: both numbers; a word is a note name or ':') */
static int field_op(qctx_t *q, int op, uint16_t fa, uint16_t fb, sp_time a, sp_time b, sp_time *out)
{
    int e = 0;
    if (op == OP_SET) { *out = b; return 0; }
    if ((fa | fb) & V_SYM) {
        sp_time w = fa & V_SYM ? a : b;
        fail3(q, OP_NAME[op], has_colon(q->p, w) ? ": ':' only in scale names" : ": arithmetic on a note name", "");
        return -1;
    }
    switch (op) {
    case OP_ADD: *out = rat_add(a, b, &e); break;
    case OP_SUB: *out = rat_sub(a, b, &e); break;
    case OP_MUL: *out = rat_mul(a, b, &e); break;
    default:
        if (b.num == 0) { fail3(q, OP_NAME[op], ": division by zero", ""); return -1; }
        *out = rat_div(a, b, &e);
    }
    if (e) { q_fail(q, MSG_OVERFLOW); return -1; }
    return 0;
}

/* where a value's note is: V_NOTE in an object, else the plain V_NUM */
static uint16_t note_slot(uint16_t f) { return (f & V_CONTROLS) ? V_NOTE : V_NUM; }
static int slot_index(uint16_t f) { return (f & V_CONTROLS) ? VI_NOTE : VI_NUM; }

/* _composeOp(a, b, op): two plain values combine; a plain b on an object a is Strudel's "Can't do
 * arithmetic on control pattern" (an error here); otherwise the union of the two objects (a plain
 * a being {value: a}), the fields both have combined, b's winning for set. The scale (context)
 * is a's if it has one (combineContext). A note name stays one only when it is not combined
 * (numeralArgs makes it a number). NULL when q fails. */
static SP_NOINLINE const value_t *compose(qctx_t *q, int op, const value_t *a, const value_t *b)
{
    sp_time ta[V_BITS], tb[V_BITS], tr[V_BITS];
    uint16_t fa = val_load(a, ta), fb = val_load(b, tb), fr = 0;
    const uint16_t plain = V_NUM | V_SYM;
    if ((fa & V_CONTROLS) && !(fb & V_CONTROLS)) {
        sp_error e;
        op_control_error(&e, op);
        q_fail(q, e.msg);
        return 0;
    }
    for (int bit = 0; bit < V_BITS; bit++) {
        uint16_t f = (uint16_t)(1u << bit);
        if (f == V_SCALE || f == V_NAME || f == V_SYM) continue;
        if (f == V_NUM) {   /* the plain value: V_NUM or V_SYM */
            uint16_t va = fa & plain, vb = fb & plain;
            int ia = va == V_SYM ? VI_SYM : VI_NUM, ib = vb == V_SYM ? VI_SYM : VI_NUM;
            if (va && vb && op != OP_SET) {
                if (field_op(q, op, va, vb, ta[ia], tb[ib], &tr[VI_NUM])) return 0;
                fr |= V_NUM;
            } else if (vb) {   /* b's alone, or b's over a's (set) */
                fr |= vb;
                tr[ib] = tb[ib];
            } else if (va) {   /* a's alone */
                fr |= va;
                tr[ia] = ta[ia];
            }
            continue;
        }
        if ((fa & f) && (fb & f)) {
            if (field_op(q, op, f, f, ta[bit], tb[bit], &tr[bit])) return 0;
        } else if (fa & f) {
            tr[bit] = ta[bit];
        } else if (fb & f) {
            tr[bit] = tb[bit];
        } else {
            continue;
        }
        fr |= f;
    }
    if ((fa | fb) & V_SCALE) {
        fr |= V_SCALE;
        tr[VI_SCALE] = fa & V_SCALE ? ta[VI_SCALE] : tb[VI_SCALE];
    }
    /* the result's note: still a name if one side's name passed unchanged; a number if combined
     * (numeralArgs), and then no scale's note either (tonal cannot place a number) */
    uint16_t x = note_slot(fr);
    if (fr & x) {
        int ina = (fa & x) != 0, inb = (fb & x) != 0;
        if (ina && inb && op != OP_SET) {
            fr &= (uint16_t)~V_SCALE;
        } else {
            int from_b = inb && (op == OP_SET || !ina);
            uint16_t fs = from_b ? fb : fa;
            const sp_time *ts = from_b ? tb : ta;
            if ((fs & V_NAME) && note_slot(fs) == x) {
                fr |= V_NAME;
                tr[VI_NAME] = ts[VI_NAME];
            }
        }
    }
    /* The left pattern supplies the event and its source step. */
    return val_store(q, a, fr, tr);
}

/* pat.op.in(arg) = pat.fmap(a => b => op(a, b)).appLeft(arg): each hap of pat queries arg over
 * its whole (or part); each arg hap that meets it gives a hap with pat's whole, the parts' meet */
static SP_NOINLINE haps_t q_op(qctx_t *q, node_t n, span_t s)
{
    node_hdr *h = node_at(q->p, n);
    haps_t pat = {scratch_mark(), 0};
    settle(&pat, query(q, h->kid[1], s));
    haps_t res = {pat.h + pat.n, 0};
    const value_t *la = 0, *lb = 0, *lr = 0;
    for (uint32_t i = 0; i < pat.n && !q->fail; i++) {
        hap_t a = pat.h[i];
        haps_t m = query(q, h->kid[0], whole_or_part(&a));
        uint32_t k = 0;
        for (uint32_t j = 0; j < m.n && !q->fail; j++) {
            span_t part;
            const value_t *b = m.h[j].v;
            if (!span_sect(a.part, m.h[j].part, &part)) continue;
            if (a.v != la || b != lb) {   /* haps of one literal share its value */
                lr = compose(q, h->aux, a.v, b);
                la = a.v;
                lb = b;
            }
            if (!lr) break;
            m.h[k] = a;
            m.h[k].part = part;
            m.h[k++].v = lr;
        }
        m.n = k;
        settle(&res, m);
    }
    haps_t r = {pat.h, 0};
    settle(&r, res);
    return r;
}

/* ---- scale, scaleTranspose, transpose: each value of pat, for one argument value ---- */

/* the scale's note for step x (scale's step case); 0 ok */
static SP_NOINLINE const value_t *to_scale(qctx_t *q, const value_t *v, const value_t *arg)
{
    sp_time t[V_BITS], x;
    uint16_t f = val_load(v, t), sym = val_sym(arg);
    int root, oct, k;
    if (!sym || val_fields(arg) != V_SYM) { q_fail(q, "scale: expects a scale name, like \"C:minor\""); return 0; }
    const char *name = sym_str(q->p, sym);
    if (scale_lookup(name, (uint32_t)slen(name), &root, &oct, &k)) {
        fail3(q, "scale: unknown scale \"", name, "\"");
        return 0;
    }
    /* Strudel quantizes a note name to the scale, and takes a note number for a step */
    if (f & V_NOTE) { q_fail(q, "scale: works on steps, n(\"0 2\"), not on note()"); return 0; }
    if (f & V_N) x = t[VI_N];
    else if (f & (V_SYM | V_NAME | V_SCALE)) {   /* a word, or a plain note (scale's, transpose's) */
        q_fail(q, "scale: note names are not supported; use steps, n(\"0 2\")");
        return 0;
    } else if (f & V_NUM) x = t[VI_NUM];
    else return v;   /* nothing to place: Strudel logs it and passes the hap on */
    uint16_t to = note_slot(f);   /* an object gets note; a plain value is the note */
    f = (uint16_t)((f & ~(V_N | V_NUM | V_SYM | V_NAME)) | to | V_SCALE);
    t[slot_index(f)] = (sp_time){scale_step(x, root, oct, k), 1};
    t[VI_SCALE] = (sp_time){sym, 1};
    return val_store(q, v, f, t);
}

/* transpose: a number plus the semitones; a note name (Note.transpose) stays a name, spelled as
 * tonal spells it, and a pitch class stays in octave 3 */
static SP_NOINLINE const value_t *to_transpose(qctx_t *q, const value_t *v, const value_t *arg)
{
    sp_time t[V_BITS], x;
    uint16_t f = val_load(v, t);
    int e = 0;
    if (val_fields(arg) != V_NUM || val_get(arg, V_NUM, &x)) {
        q_fail(q, "transpose: intervals by name are not supported; use semitones");
        return 0;
    }
    if (f & V_CONTROLS) {
        if (!(f & V_NOTE)) { q_fail(q, "transpose: works on notes, note(...), not n(...)"); return 0; }
    } else if ((f & (V_SYM | V_NUM)) == V_SYM) {   /* a plain note name: its MIDI note, still a name */
        const char *s = sym_str(q->p, val_sym(v));
        int32_t m;
        if (note_name_info(s, (uint32_t)slen(s), &m, &t[VI_NAME])) { fail3(q, "transpose: not a note: ", s, ""); return 0; }
        f = (uint16_t)((f & ~V_SYM) | V_NUM | V_NAME);
        t[VI_NUM] = (sp_time){m, 1};
    } else if (!(f & V_NUM)) {
        q_fail(q, "transpose: works on notes");
        return 0;
    }
    int i = slot_index(f);
    sp_time original = t[i];
    if (f & V_NAME) {
        if (name_transpose(&t[VI_NAME], &t[i], x)) { q_fail(q, "transpose: a note name tonal cannot move by this"); return 0; }
    } else {
        t[i] = rat_add(t[i], x, &e);
        if (e) { q_fail(q, MSG_OVERFLOW); return 0; }
    }
    value_t *result = val_store(q, v, f, t);
    val_mark_pitch(result, original);
    return result;
}

/* scaleTranspose: the scale's notes (arithmetic on one makes a number, and drops the scale) */
static SP_NOINLINE const value_t *to_strans(qctx_t *q, const value_t *v, const value_t *arg)
{
    sp_time t[V_BITS], x;
    uint16_t f = val_load(v, t);
    if (val_fields(arg) != V_NUM || val_get(arg, V_NUM, &x)) { q_fail(q, "scaleTranspose: offset is not a number"); return 0; }
    if (!(f & V_SCALE)) { q_fail(q, "scaleTranspose: needs scale's notes (arithmetic makes numbers)"); return 0; }
    int i = slot_index(f);
    const char *name = sym_str(q->p, (uint16_t)t[VI_SCALE].num);
    if (!(f & note_slot(f)) || scale_offset(name, (uint32_t)slen(name), x, t[i], &t[i])) {
        fail3(q, "scaleTranspose: a note not in scale ", name, "");
        return 0;
    }
    return val_store(q, v, f, t);
}

static SP_NOINLINE haps_t apply_tonal(qctx_t *q, node_t n, const value_t *arg, span_t s)
{
    node_hdr *h = node_at(q->p, n);
    haps_t r = query(q, h->kid[1], s);
    const value_t *last = 0, *made = 0;
    for (uint32_t i = 0; i < r.n && !q->fail; i++) {
        const value_t *v = r.h[i].v;
        if (v != last) {   /* haps of one literal share its value */
            made = h->aux == TN_SCALE ? to_scale(q, v, arg) : h->aux == TN_STRANS ? to_strans(q, v, arg)
                                                                                   : to_transpose(q, v, arg);
            last = v;
        }
        r.h[i].v = made;
    }
    if (q->fail) r.n = 0;
    return r;
}

SP_NOINLINE haps_t query_tonal(qctx_t *q, node_t n, span_t s)
{
    if (node_at(q->p, n)->kind == N_OP) return q_op(q, n, s);
    return with_arg(q, n, s, apply_tonal);
}

_Static_assert(NSCALES_FELUCCA == 16, "sp_set_part_scale takes Felucca's 16 scales");

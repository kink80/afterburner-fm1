/*
 * Mini-notation -> nodes, as Strudel's krill.pegjs parses it and mini.mjs builds it.
 *
 * The grammar, as krill has it (ws: spaces, tabs, newlines, U+00A0):
 *   stack_or_choose = sequence ((ws "," ws sequence)+ | (ws "|" ws sequence)+ | (ws "." ws sequence)+)?
 *   sequence = "^"? element+                      ("^" only marks steps: no effect here)
 *   element  = slice op*
 *   slice    = ws (word | "[" ws stack_or_choose ws "]" | "<" ws stack ws ">"
 *                  | "{" ws stack ws "}" ("%" slice)?) ws      (a word is never "." or "_")
 *   op       = ws ("@" | "_") number? | ws "!" number? | "*" slice | "/" slice | "?" number?
 *            | "(" ws element ws "," ws element ws ","? ws element? ws ")" | ".." slice | ":" slice
 * (":" only between words: see word())
 * Only "@", "_" and "!" may follow a space that the element has not already eaten.
 *
 * Strudel builds every sequence with stepcat (each element weighted, 1 unless "@", "_" or
 * "!" say otherwise): one element is that element under a new (not pure) pattern, equal
 * weights play like fastcat. Only an atom (and a sequence of elements all weighted 0) is
 * pure. "<a b>" is stack(seq._slow(weights)), "{a b, c}" stack(seq.fast(steps / weights)).
 * "?" and "|" take seeds from a counter per string, in the order krill's actions run: an
 * element's "?"s after everything inside it, a "|" or "." list after its sequences.
 */
#include "sp_int.h"
#include "rat.h"

/* SP_MAX_MINI_DEPTH (sp.h): nested slices (brackets, operator arguments); firmware stack */
#define MSG_MINI_DEPTH "mini: nested too deeply"

typedef struct {
    sp_part *p;
    sp_error *err;
    const char *s;
    uint32_t len, i, line, col, depth, seed;
    int fail;
    uint16_t cell;
} mp_t;

static uint16_t clamp16(uint32_t x) { return x > 0xffff ? 0xffff : (uint16_t)x; }

static void fail_at(mp_t *m, uint32_t at, const char *msg)
{
    uint32_t line = m->line, col = m->col;
    if (m->fail) return;
    m->fail = 1;
    for (uint32_t k = 0; k < at && k < m->len; k++) {
        if (m->s[k] == '\n') { line++; col = 1; } else { col++; }
    }
    sp_err_set(m->err, clamp16(line), clamp16(col), msg);
}

static void fail_char(mp_t *m, uint32_t at)
{
    char msg[] = "mini: unexpected 'x'";
    char c = m->s[at];
    if (c > ' ' && c < 127) {
        msg[sizeof msg - 3] = c;
        fail_at(m, at, msg);
    } else {
        fail_at(m, at, "mini: unexpected character");
    }
}

/* ---- words ---- */

uint16_t sym_new(sp_part *p, const char *s, uint32_t len)
{
    if (len > 0xfff0) return 0;
    if (p->tree_used == 0 && !tree_alloc(p, 8)) return 0;   /* handle 0 means none */
    char *d = tree_alloc(p, len + 1);
    if (!d) return 0;
    for (uint32_t i = 0; i < len; i++) d[i] = s[i];
    d[len] = 0;
    return (uint16_t)((uint8_t *)d - p->tree);
}

const char *sym_str(const sp_part *p, uint16_t sym) { return (const char *)p->tree + sym; }

/* krill's step_char: a letter (any non-ASCII byte counts), a digit, ~ - # . ^ _ */
static int step_char(unsigned char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c >= 0x80 ||
           c == '~' || c == '-' || c == '#' || c == '.' || c == '^' || c == '_';
}

static int is_space(const mp_t *m, uint32_t i)
{
    unsigned char c = (unsigned char)m->s[i];
    if (c == ' ' || c == '\t' || c == '\n' || c == '\r') return 1;
    return c == 0xc2 && i + 1 < m->len && (unsigned char)m->s[i + 1] == 0xa0;   /* U+00A0 */
}

static void skip_ws(mp_t *m)
{
    while (m->i < m->len && is_space(m, m->i)) m->i += (unsigned char)m->s[m->i] == 0xc2 ? 2 : 1;
}

static int digits(const char *s, uint32_t n, uint32_t *i, int base)
{
    uint32_t start = *i;
    for (; *i < n; (*i)++) {
        int c = (unsigned char)s[*i];
        int d = c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'z' ? (c | 32) - 'a' + 10 : 99;
        if (d >= base) break;
    }
    return *i > start;
}

/* Would JavaScript's Number(s) give a number? (mini.mjs: !isNaN(Number(source))) */
static int js_number(const char *s, uint32_t n)
{
    uint32_t i = 0;
    if (n > 2 && s[0] == '0' && ((s[1] | 32) == 'x' || (s[1] | 32) == 'o' || (s[1] | 32) == 'b')) {
        int base = (s[1] | 32) == 'x' ? 16 : (s[1] | 32) == 'o' ? 8 : 2;
        i = 2;
        return digits(s, n, &i, base) && i == n;
    }
    if (i < n && (s[i] == '-' || s[i] == '+')) i++;
    if (n - i == 8) {
        const char *inf = "Infinity";
        uint32_t k = 0;
        while (k < 8 && s[i + k] == inf[k]) k++;
        if (k == 8) return 1;
    }
    int any = digits(s, n, &i, 10);
    if (i < n && s[i] == '.') { i++; any |= digits(s, n, &i, 10); }
    if (!any) return 0;
    if (i < n && (s[i] | 32) == 'e') {
        i++;
        if (i < n && (s[i] == '-' || s[i] == '+')) i++;
        if (!digits(s, n, &i, 10)) return 0;
    }
    return i == n;
}

static node_t tree_full(mp_t *m, uint32_t at)
{
    fail_at(m, at, SP_MSG_TREE_FULL);
    return 0;
}

/* a word, and "a:b:c" (krill's ":" tail, which makes a list; here one word, the joined text,
 * which only a scale name may be: Ruling H) */
static node_t word(mp_t *m)
{
    uint32_t at = m->i;
    int tail = 0;
    for (;;) {
        while (m->i < m->len && step_char((unsigned char)m->s[m->i]) && !is_space(m, m->i)) m->i++;
        if (!(m->i + 1 < m->len && m->s[m->i] == ':' && step_char((unsigned char)m->s[m->i + 1]) &&
              !is_space(m, m->i + 1)))
            break;
        m->i++;
        tail = 1;
    }
    const char *w = m->s + at;
    uint32_t n = m->i - at;
    sp_time x;
    uint16_t field;
    node_t r;

    if (n == 1 && (w[0] == '~' || w[0] == '-')) {   /* rests */
        r = n_silence(m->p);
        return r ? r : tree_full(m, at);
    }
    if (n == 1 && (w[0] == '.' || w[0] == '_')) {   /* operators, never a step */
        fail_char(m, at);
        return 0;
    }
    if (!tail && js_number(w, n)) {
        uint32_t k = n;
        if (k > 1 && w[k - 1] == '.' && w[k - 2] >= '0' && w[k - 2] <= '9') k--;   /* "5." is 5 */
        if (rat_parse_decimal(w, k, &x) != 0) {
            fail_at(m, at, "mini: number format not supported");
            return 0;
        }
        field = V_NUM;
    } else {
        uint16_t sym = sym_new(m->p, w, n);
        if (!sym) return tree_full(m, at);
        field = V_SYM;
        x = (sp_time){sym, 1};
    }
    r = n_pure_with(m->p, 0, field, x);
    if (r) val_set_cell(node_payload(node_at(m->p, r)), m->cell);
    return r ? r : tree_full(m, at);
}

/* ---- the grammar's small pieces ---- */

static char peek(const mp_t *m) { return m->i < m->len ? m->s[m->i] : 0; }

static uint32_t step_end(const mp_t *m, uint32_t i)
{
    while (i < m->len && step_char((unsigned char)m->s[i]) && !is_space(m, i)) i++;
    return i;
}

/* Does a slice start at i (after spaces)? A word that is just "." or "_" is not one. */
static int slice_at(const mp_t *m, uint32_t i)
{
    while (i < m->len && is_space(m, i)) i += (unsigned char)m->s[i] == 0xc2 ? 2 : 1;
    if (i >= m->len) return 0;
    char c = m->s[i];
    if (c == '[' || c == '<' || c == '{') return 1;
    uint32_t e = step_end(m, i);
    return e > i && !(e == i + 1 && (c == '.' || c == '_'));
}

/* krill's number: "-"? ("0" | [1-9][0-9]*) ("." [0-9]+)? ([eE] [+-]? [0-9]+)?; 0 if none */
static uint32_t number_len(const mp_t *m, uint32_t i)
{
    uint32_t j = i;
    const char *s = m->s;
#define DIGIT(k) ((k) < m->len && s[k] >= '0' && s[k] <= '9')
    if (j < m->len && s[j] == '-') j++;
    if (!DIGIT(j)) return 0;
    if (s[j++] != '0')
        while (DIGIT(j)) j++;
    if (j + 1 < m->len && s[j] == '.' && DIGIT(j + 1))
        for (j++; DIGIT(j); j++) {}
    if (j < m->len && (s[j] | 32) == 'e') {
        uint32_t k = j + 1;
        if (k < m->len && (s[k] == '+' || s[k] == '-')) k++;
        if (DIGIT(k)) {
            while (DIGIT(k)) k++;
            j = k;
        }
    }
#undef DIGIT
    return j - i;
}

/* an operator's optional number, else dflt */
static sp_time opt_number(mp_t *m, sp_time dflt)
{
    uint32_t n = number_len(m, m->i);
    sp_time x = dflt;
    if (n && rat_parse_decimal(m->s + m->i, n, &x) != 0) fail_at(m, m->i, "mini: number format not supported");
    m->i += n;
    return x;
}

static sp_time wadd(mp_t *m, sp_time a, sp_time b)   /* a + b - 1 */
{
    int e = 0;
    sp_time r = rat_sub(rat_add(a, b, &e), (sp_time){1, 1}, &e);
    if (e) fail_at(m, m->i, "mini: number too big");
    return r;
}

static node_t num(mp_t *m, sp_time x)
{
    node_t r = n_pure_with(m->p, 0, V_NUM, x);
    return r ? r : tree_full(m, m->i);
}

/* ---- elements: a slice and its operators ---- */

static node_t slice(mp_t *m);
static node_t stack_or_choose(mp_t *m, char close, uint32_t open_at);

/* Scratch allocates these one by one on 8-byte boundaries. sequence()
 * then indexes the run as an array. PI32v2 aligns int64_t to only 4,
 * so without explicit alignment el[1] starts four bytes too early. */
typedef struct { node_t pat; _Alignas(8) sp_time w; } elem_t;
_Static_assert(sizeof(elem_t) == 24, "mini element must match the scratch stride");

enum { OP_NONE, OP_FAST, OP_SLOW, OP_REPLICATE, OP_EUCLID, OP_DEGRADE, OP_RANGE };
typedef struct { uint8_t type; node_t a, b, c; sp_time x; } op_t;   /* kept in scratch while parsing */

_Static_assert(sizeof(op_t) % 8 == 0, "mini operators must match the scratch stride");

static op_t *op_push(mp_t *m, uint8_t type, node_t a, node_t b, node_t c, sp_time x)
{
    op_t *o = scratch_alloc(sizeof *o);
    if (!o) {
        fail_at(m, m->i, "mini: too many operators for the scratch pool");
        return 0;
    }
    *o = (op_t){type, a, b, c, x};
    return o;
}

/* "(" pulses "," steps ","? rotation? ")"; the arguments' own operators parse but play no
 * part (mini.mjs enters only their slices) */
static int euclid_args(mp_t *m, node_t *a, uint32_t open_at);

/* slice op*. ops 0: parse the operators but leave them out (euclid's arguments). */
static int element(mp_t *m, elem_t *out, int ops)
{
    static const sp_time ONE = {1, 1}, TWO = {2, 1}, HALF = {1, 2};
    node_t pat = slice(m);
    sp_time w = ONE, reps = ONE;
    op_t *base = scratch_mark(), *rep = 0;
    uint32_t nops = 0, ndegrade = 0;
    while (pat && !m->fail) {
        uint32_t save = m->i;
        skip_ws(m);
        char c = peek(m);
        if (c == '@' || c == '_') {
            m->i++;
            w = wadd(m, w, opt_number(m, TWO));
            continue;
        }
        if (c == '!') {   /* x!a!b: one replicate, of 1 + (a - 1) + (b - 1), at the last "!"'s place */
            m->i++;
            reps = wadd(m, reps, opt_number(m, TWO));
            w = reps;
            if (rep) rep->type = OP_NONE;
            rep = op_push(m, OP_REPLICATE, 0, 0, 0, reps);
            nops++;
            continue;
        }
        m->i = save;   /* the other operators follow without a space */
        c = peek(m);
        node_t a[3] = {0, 0, 0};
        uint8_t type;
        sp_time x = HALF;
        uint32_t at = m->i;
        if (c == '*' || c == '/') {
            m->i++;
            a[0] = slice(m);
            type = c == '*' ? OP_FAST : OP_SLOW;
        } else if (c == '?') {
            m->i++;
            x = opt_number(m, HALF);
            type = OP_DEGRADE;
            ndegrade++;
        } else if (c == '(') {
            m->i++;
            euclid_args(m, a, at);
            type = OP_EUCLID;
        } else if (c == '.' && m->i + 1 < m->len && m->s[m->i + 1] == '.' && slice_at(m, m->i + 2)) {
            m->i += 2;
            a[0] = slice(m);
            type = OP_RANGE;
        } else if (c == ':') {
            fail_at(m, at, "mini: ':' only in scale names, between words: C:minor");
            break;
        } else {
            break;
        }
        if (m->fail) break;
        op_push(m, type, a[0], a[1], a[2], x);
        nops++;
    }

    /* krill's action: the "?"s take their seeds now, after everything inside the element */
    uint32_t seed = m->seed;
    m->seed += ndegrade;
    for (uint32_t i = 0; i < nops && ops && !m->fail; i++) {
        op_t o = base[i];
        switch (o.type) {
        case OP_FAST: pat = n_fast(m->p, o.a, pat); break;
        case OP_SLOW: pat = n_slow(m->p, o.a, pat); break;
        case OP_REPLICATE: pat = n_fast(m->p, num(m, o.x), n_repeat(m->p, o.x, pat)); break;   /* _repeatCycles(n)._fast(n) */
        case OP_EUCLID: pat = n_euclid(m->p, o.a, o.b, o.c, pat); break;
        case OP_DEGRADE: pat = n_degrade(m->p, num(m, o.x), pat, seed++); break;
        case OP_RANGE: pat = n_rangeseq(m->p, pat, o.a); break;
        default: break;
        }
        if (!pat) tree_full(m, m->i);
    }
    scratch_release(base);
    out->pat = pat;
    out->w = w;
    return !m->fail;
}

static int euclid_args3(mp_t *m, node_t *a, uint32_t open_at);

/* an argument's own "(...)" recurses here, not through slice(): count it too */
static int euclid_args(mp_t *m, node_t *a, uint32_t open_at)
{
    if (m->depth >= SP_MAX_MINI_DEPTH || SP_STACK_LOW()) {
        fail_at(m, open_at, MSG_MINI_DEPTH);
        return 0;
    }
    m->depth++;
    int ok = euclid_args3(m, a, open_at);
    m->depth--;
    return ok;
}

static int euclid_args3(mp_t *m, node_t *a, uint32_t open_at)
{
    elem_t e[3] = {{0, {0, 1}}, {0, {0, 1}}, {0, {0, 1}}};
    skip_ws(m);
    if (!element(m, &e[0], 0)) return 0;
    skip_ws(m);
    if (peek(m) != ',') goto bad;
    m->i++;
    skip_ws(m);
    if (!element(m, &e[1], 0)) return 0;
    skip_ws(m);
    if (peek(m) == ',') m->i++;
    if (slice_at(m, m->i) && !element(m, &e[2], 0)) return 0;
    skip_ws(m);
    if (peek(m) != ')') goto bad;
    m->i++;
    for (int i = 0; i < 3; i++) a[i] = e[i].pat;
    return 1;
bad:
    if (m->i >= m->len) fail_at(m, open_at, "mini: '(' is not closed");
    else fail_char(m, m->i);
    return 0;
}

/* ---- sequences ---- */

typedef struct { node_t pat; sp_time w; int weighted; } seq_t;
_Static_assert(sizeof(seq_t) % 8 == 0, "mini sequences must match the scratch stride");

static int is_one(sp_time x) { return x.num == 1 && x.den == 1; }

/* element+, as mini.mjs builds it: stepcat of the weighted elements (a weight of 0 counts
 * 1), or fastcat when every weight is 0 */
static int sequence(mp_t *m, seq_t *out)
{
    skip_ws(m);
    uint32_t start = m->i;
    if (peek(m) == '^') m->i++;
    elem_t *el = scratch_mark();
    uint32_t n = 0, weighted = 0, all_one = 1;
    sp_time total = {0, 1};
    int e = 0;
    while (!m->fail && slice_at(m, m->i)) {
        elem_t x;
        /* Count rests too. Alternates and subdivisions belong to their outer cell. */
        if (!m->depth) m->cell = clamp16(n + 1);
        if (!element(m, &x, 1)) break;
        elem_t *slot = scratch_alloc(sizeof *slot);
        if (!slot) {
            fail_at(m, m->i, "mini: too many steps");
            break;
        }
        *slot = x;
        n++;
        if (x.w.num) weighted = 1;
        if (x.w.num && !is_one(x.w)) all_one = 0;
        total = rat_add(total, x.w.num ? x.w : (sp_time){1, 1}, &e);
    }
    if (!m->fail && n == 0) {
        if (m->i < m->len) fail_char(m, m->i);
        else fail_at(m, m->i, "mini: unexpected end");
    }
    if (!m->fail && e) fail_at(m, m->i, "mini: number too big");
    node_t r = 0;
    node_t *kids = m->fail ? 0 : scratch_alloc(n * (uint32_t)sizeof *kids);
    if (!m->fail && !kids) fail_at(m, m->i, "mini: too many steps");
    if (!m->fail) {
        uint32_t k = 0;
        for (uint32_t i = 0; i < n; i++) kids[i] = el[i].pat;
        if (!weighted || (n > 1 && all_one)) {
            r = n_fastcat(m->p, kids, n);   /* one: the element itself */
        } else if (n == 1) {
            r = n_stack(m->p, kids, 1);     /* stepcat of one: a new pattern, not pure */
        } else if (total.num == 0) {
            fail_at(m, m->i, "mini: the weights add up to zero");
        } else {   /* stepcat: element i in [begin, end) / total; _compress gives silence outside [0, 1] */
            sp_time b = {0, 1};
            for (uint32_t i = 0; i < n && !e; i++) {
                sp_time end = rat_add(b, el[i].w.num ? el[i].w : (sp_time){1, 1}, &e);
                sp_time cb = rat_div(b, total, &e), ce = rat_div(end, total, &e);
                b = end;
                if (rat_cmp(cb, ce) > 0 || cb.num < 0 || ce.num < 0 || rat_cmp(cb, (sp_time){1, 1}) > 0 ||
                    rat_cmp(ce, (sp_time){1, 1}) > 0)
                    continue;
                kids[k++] = n_compress(m->p, cb, ce, el[i].pat);
            }
            r = e ? 0 : n_stack(m->p, kids, k);
            if (e) fail_at(m, m->i, "mini: number too big");
        }
        if (!r) tree_full(m, start);
    }
    scratch_release(el);
    out->pat = r;
    out->w = total;
    out->weighted = (int)weighted;
    return !m->fail;
}

/* sequence (("," | "|" | ".") sequence)*, one kind of separator; then close (0: the end) */
static node_t stack_or_choose(mp_t *m, char close, uint32_t open_at)
{
    void *base = scratch_mark();
    uint32_t n = 0;
    char sep = 0;
    for (;;) {
        seq_t sq;
        if (!sequence(m, &sq)) break;
        node_t *slot = scratch_alloc(sizeof *slot);
        if (!slot) {
            fail_at(m, m->i, "mini: too many steps");
            break;
        }
        *slot = sq.pat;
        n++;
        skip_ws(m);
        char c = peek(m);
        if (!(c == ',' || c == '|' || c == '.') || (sep && c != sep)) break;
        sep = c;
        m->i++;
    }
    if (!m->fail) {
        if (close && peek(m) == close) m->i++;
        else if (close && m->i >= m->len) fail_at(m, open_at, "mini: '[' is not closed");
        else if (m->i < m->len) fail_char(m, m->i);
    }
    node_t r = 0;
    if (!m->fail) {
        node_t *kids = base;
        scratch_pack(base, n, sizeof *kids);
        if (n == 1) r = kids[0];
        else if (sep == ',') r = n_stack(m->p, kids, n);
        else if (sep == '|') r = n_choose(m->p, kids, n, m->seed++);
        else { m->seed++; r = n_fastcat(m->p, kids, n); }   /* feet take a seed they do not use */
        if (!r) tree_full(m, open_at);
    }
    scratch_release(base);
    return m->fail ? 0 : r;
}

/* "<" or "{": sequences separated by ","; "{...}" may be followed by "%" slice */
static node_t polymeter(mp_t *m, char open, uint32_t open_at)
{
    char close = open == '<' ? '>' : '}';
    void *base = scratch_mark();
    uint32_t n = 0;
    for (;;) {
        seq_t sq;
        if (!sequence(m, &sq)) break;
        seq_t *slot = scratch_alloc(sizeof *slot);
        if (!slot) {
            fail_at(m, m->i, "mini: too many steps");
            break;
        }
        *slot = sq;
        n++;
        skip_ws(m);
        if (peek(m) != ',') break;
        m->i++;
    }
    if (!m->fail) {
        if (peek(m) == close) m->i++;
        else if (m->i >= m->len) fail_at(m, open_at, open == '<' ? "mini: '<' is not closed" : "mini: '{' is not closed");
        else fail_char(m, m->i);
    }
    seq_t *sq = base;
    node_t steps = 0;
    for (uint32_t i = 0; i < n && !m->fail; i++)
        if (!sq[i].weighted) fail_at(m, open_at, "mini: the weights add up to zero");   /* Strudel: division by zero */
    if (!m->fail && open == '{')
        steps = peek(m) == '%' ? (m->i++, slice(m)) : num(m, sq[0].w);
    node_t *kids = m->fail ? 0 : scratch_alloc(n * (uint32_t)sizeof *kids);
    if (!m->fail && !kids) fail_at(m, m->i, "mini: too many steps");
    node_t r = 0;
    if (!m->fail) {
        for (uint32_t i = 0; i < n; i++)
            kids[i] = open == '<' ? n_slow(m->p, num(m, sq[i].w), sq[i].pat) : n_poly(m->p, steps, sq[i].w, sq[i].pat);
        r = n_stack(m->p, kids, n);
        if (!r) tree_full(m, open_at);
    }
    scratch_release(base);
    return m->fail ? 0 : r;
}

/* ws (word | [ ] | < > | { }%) ws. Every recursion in the parser passes through here (the
 * slices of elements and of * / .. %) or through euclid_args; both count the depth. */
static node_t slice(mp_t *m)
{
    skip_ws(m);
    uint32_t at = m->i;
    char c = peek(m);
    node_t r;
    if (m->i >= m->len) {
        fail_at(m, at, "mini: unexpected end");
        return 0;
    }
    if (m->depth >= SP_MAX_MINI_DEPTH || SP_STACK_LOW()) {
        fail_at(m, at, MSG_MINI_DEPTH);
        return 0;
    }
    m->depth++;
    if (c == '[') {
        m->i++;
        r = stack_or_choose(m, ']', at);
    } else if (c == '<' || c == '{') {
        m->i++;
        r = polymeter(m, c, at);
    } else if (step_char((unsigned char)c)) {
        r = word(m);
    } else {
        r = 0;
        fail_char(m, at);
    }
    m->depth--;
    skip_ws(m);
    return m->fail ? 0 : r;
}

node_t mini_parse(sp_part *p, const char *s, uint32_t len, uint32_t line, uint32_t col, sp_error *err)
{
    mp_t m = {p, err, s, len, 0, line, col, 0, 0, 0, 0};
    skip_ws(&m);
    if (m.i >= len) {
        fail_at(&m, 0, "mini: empty pattern");
        return 0;
    }
    node_t r = stack_or_choose(&m, 0, 0);
    return m.fail ? 0 : r;
}

/*
 * The JavaScript subset (the spec's "Supported syntax") -> nodes, through funcs.c.
 *
 * program   := { statement [";" | new line] }       one pattern expression in all
 * statement := "setcps" "(" ... ")" | "setcpm" "(" ... ")" | ["$" ":"] expr
 * expr      := term { ("+" | "-") term }             arithmetic on numbers only, exact
 * term      := unary { ("*" | "/") unary }
 * unary     := ("-" | "+") unary | postfix
 * postfix   := primary { "." name "(" args ")" }
 * primary   := number | string (mini-notation) | name ["(" args ")"] | "(" expr ")"
 * function  := name "=>" expr | "(" name ")" "=>" expr | name | name "(" args ")"
 *              (the last two: a method used as a function, like rev or fast(2))
 */
#include "sp_int.h"
#include "rat.h"

/* SP_MAX_PARSE_DEPTH nested expressions (firmware stack), SP_MAX_LAMBDA_DEPTH nested lambdas (sp.h) */
#define MSG_CODE_DEPTH   "code nested too deeply"
#define MSG_LAMBDA_DEPTH "functions nested too deeply"

enum { T_EOF, T_NUM, T_STR, T_NAME, T_ARROW, T_PUNCT };

typedef struct {
    uint8_t kind, nl_before;
    char ch;                    /* T_PUNCT: the character; T_STR: the quote */
    uint32_t at, len;           /* the text (T_STR: between the quotes) */
    uint16_t line, col;         /* where the token starts */
} tok_t;

typedef struct { uint32_t i, line, col; tok_t t; } lex_t;

typedef struct {
    sp_part *p;
    sp_error *err;
    const char *src;
    uint32_t len;
    lex_t x;                    /* lexer position and current token */
    int fail;
    uint32_t depth, nscope;
    struct { uint32_t at, len; uint16_t id; } scope[SP_MAX_LAMBDA_DEPTH];
    uint16_t next_param;
} ps_t;

enum { EX_NONE, EX_NUM, EX_PAT };
typedef struct { int kind; sp_time num; node_t pat; } ex_t;

static const ex_t NONE = {EX_NONE, {0, 1}, 0};

static uint16_t clamp16(uint32_t x) { return x > 0xffff ? 0xffff : (uint16_t)x; }

/* ---- errors ---- */

static void fail_at(ps_t *ps, uint16_t line, uint16_t col, const char *msg)
{
    if (ps->fail) return;
    ps->fail = 1;
    sp_err_set(ps->err, line, col, msg);
}

static void fail(ps_t *ps, const tok_t *t, const char *msg) { fail_at(ps, t->line, t->col, msg); }

static void fail_name(ps_t *ps, const tok_t *t, const char *msg)
{
    if (ps->fail) return;
    ps->fail = 1;
    sp_err_name(ps->err, t->line, t->col, ps->src + t->at, t->len, msg);
}

static void fail_unexpected(ps_t *ps, const tok_t *t)
{
    char msg[] = "unexpected 'x'";
    switch (t->kind) {
    case T_EOF: fail(ps, t, "unexpected end of code"); break;
    case T_NUM: fail(ps, t, "unexpected number"); break;
    case T_STR: fail(ps, t, "unexpected string"); break;
    case T_NAME: fail_name(ps, t, ": unexpected here"); break;
    case T_ARROW: fail(ps, t, "unexpected '=>'"); break;
    default:
        msg[sizeof msg - 3] = t->ch;
        fail(ps, t, msg);
    }
}

static node_t tree_full(ps_t *ps, const tok_t *t)
{
    fail(ps, t, SP_MSG_TREE_FULL);
    return 0;
}

/* ---- lexer ---- */

static int is_digit(char c) { return c >= '0' && c <= '9'; }
static int name_start(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == '$'; }
static int name_char(char c) { return name_start(c) || is_digit(c); }

static char at(const ps_t *ps, uint32_t i) { return i < ps->len ? ps->src[i] : 0; }

static void adv(ps_t *ps)
{
    if (ps->src[ps->x.i] == '\n') { ps->x.line++; ps->x.col = 1; } else { ps->x.col++; }
    ps->x.i++;
}

static void lex_fail(ps_t *ps, uint32_t line, uint32_t col, const char *msg)
{
    fail_at(ps, clamp16(line), clamp16(col), msg);
    ps->x.t.kind = T_EOF;
}

/* the next token into ps->x.t */
static void next(ps_t *ps)
{
    tok_t *t = &ps->x.t;
    uint8_t nl = 0;
    for (;;) {   /* whitespace and comments */
        char c = at(ps, ps->x.i);
        if (ps->x.i >= ps->len) break;
        if (c == '\n') { nl = 1; adv(ps); continue; }
        if (c == ' ' || c == '\t' || c == '\r') { adv(ps); continue; }
        if (c == '/' && at(ps, ps->x.i + 1) == '/') {
            while (ps->x.i < ps->len && ps->src[ps->x.i] != '\n') adv(ps);
            continue;
        }
        if (c == '/' && at(ps, ps->x.i + 1) == '*') {
            uint32_t line = ps->x.line, col = ps->x.col;
            adv(ps); adv(ps);
            while (ps->x.i < ps->len && !(ps->src[ps->x.i] == '*' && at(ps, ps->x.i + 1) == '/')) {
                if (ps->src[ps->x.i] == '\n') nl = 1;
                adv(ps);
            }
            if (ps->x.i >= ps->len) { lex_fail(ps, line, col, "unterminated comment"); return; }
            adv(ps); adv(ps);
            continue;
        }
        break;
    }
    t->nl_before = nl;
    t->at = ps->x.i;
    t->len = 0;
    t->line = clamp16(ps->x.line);
    t->col = clamp16(ps->x.col);
    t->ch = 0;
    if (ps->fail || ps->x.i >= ps->len) { t->kind = T_EOF; return; }

    char c = ps->src[ps->x.i];
    if (is_digit(c) || (c == '.' && is_digit(at(ps, ps->x.i + 1)))) {
        while (is_digit(at(ps, ps->x.i))) adv(ps);
        if (at(ps, ps->x.i) == '.') {
            adv(ps);
            while (is_digit(at(ps, ps->x.i))) adv(ps);
        }
        t->kind = T_NUM;
        t->len = ps->x.i - t->at;
        /* 1e3, 0x10, 10n, legacy octal 010: not in the subset */
        if (name_char(at(ps, ps->x.i)) || (c == '0' && t->len > 1 && is_digit(ps->src[t->at + 1])))
            lex_fail(ps, t->line, t->col, "number format not supported");
        return;
    }
    if (name_start(c)) {
        while (name_char(at(ps, ps->x.i))) adv(ps);
        t->kind = T_NAME;
        t->len = ps->x.i - t->at;
        return;
    }
    if (c == '"' || c == '\'' || c == '`') {
        adv(ps);
        t->kind = T_STR;
        t->ch = c;
        t->at = ps->x.i;
        for (;;) {
            char d = at(ps, ps->x.i);
            if (ps->x.i >= ps->len || (d == '\n' && c != '`')) {
                lex_fail(ps, t->line, t->col, "unterminated string");
                return;
            }
            if (d == c) break;
            if (d == '\\') { lex_fail(ps, ps->x.line, ps->x.col, "escapes in strings are not supported"); return; }
            if (c == '`' && d == '$' && at(ps, ps->x.i + 1) == '{') {
                lex_fail(ps, ps->x.line, ps->x.col, "${...} in strings is not supported");
                return;
            }
            adv(ps);
        }
        t->len = ps->x.i - t->at;
        adv(ps);
        return;
    }
    if (c == '=' && at(ps, ps->x.i + 1) == '>') {
        adv(ps); adv(ps);
        t->kind = T_ARROW;
        t->len = 2;
        return;
    }
    if (c == '(' || c == ')' || c == ',' || c == '.' || c == ';' || c == '+' || c == '-' || c == '*' ||
        c == '/' || c == ':') {
        adv(ps);
        t->kind = T_PUNCT;
        t->ch = c;
        t->len = 1;
        return;
    }
    {
        char msg[] = "unexpected 'x'";
        msg[sizeof msg - 3] = c;
        lex_fail(ps, t->line, t->col, c > ' ' && c < 127 ? msg : "unexpected character");
    }
}

static int is_p(const ps_t *ps, char ch) { return ps->x.t.kind == T_PUNCT && ps->x.t.ch == ch; }

static int name_is(const ps_t *ps, const tok_t *t, const char *s)
{
    uint32_t k = 0;
    if (t->kind != T_NAME) return 0;
    while (k < t->len && s[k] == ps->src[t->at + k]) k++;
    return k == t->len && s[k] == 0;
}

/* the n tokens after the current one */
static void peek(ps_t *ps, tok_t *out, uint32_t n)
{
    lex_t save = ps->x;
    int f = ps->fail;
    for (uint32_t i = 0; i < n; i++) {
        next(ps);
        out[i] = ps->x.t;
    }
    ps->x = save;
    if (!f && ps->fail) ps->fail = 0;   /* reported again when really reached */
}

static void expect(ps_t *ps, char ch, const char *msg)
{
    if (is_p(ps, ch)) next(ps); else fail(ps, &ps->x.t, msg);
}

/* ---- values ---- */

static node_t to_pat(ps_t *ps, ex_t e, const tok_t *where)
{
    if (e.kind == EX_PAT) return e.pat;
    if (e.kind != EX_NUM) return 0;
    node_t n = n_pure_with(ps->p, 0, V_NUM, e.num);
    return n ? n : tree_full(ps, where);
}

static ex_t pat_ex(node_t n) { ex_t e = {EX_PAT, {0, 1}, n}; return e; }

static node_t new_param(ps_t *ps, uint16_t id, const tok_t *where)
{
    node_t n = node_new(ps->p, N_PARAM, 0, sizeof id);
    if (!n) return tree_full(ps, where);
    *(uint16_t *)node_payload(node_at(ps->p, n)) = id;
    return n;
}

static int find_param(const ps_t *ps, const tok_t *t)
{
    for (uint32_t i = ps->nscope; i-- > 0;) {
        if (ps->scope[i].len != t->len) continue;
        uint32_t k = 0;
        while (k < t->len && ps->src[ps->scope[i].at + k] == ps->src[t->at + k]) k++;
        if (k == t->len) return (int)i;
    }
    return -1;
}

/* ---- calls ---- */

static ex_t parse_expr(ps_t *ps);
static const functmpl_t *parse_function(ps_t *ps);
static int lambda_ahead(ps_t *ps);

/* Arguments are gathered in scratch, one 8-byte slot each, then packed into arg_t[]. */
#define ARG_SLOT ((uint32_t)((sizeof(arg_t) + 7u) & ~7u))

static arg_t *slot(void *base, uint32_t i) { return (arg_t *)(void *)((uint8_t *)base + i * ARG_SLOT); }

static arg_t *push_arg(ps_t *ps)
{
    arg_t *a = scratch_alloc(ARG_SLOT);
    if (!a) { fail(ps, &ps->x.t, "too many arguments"); return 0; }
    a->kind = A_PAT;
    a->pat = 0;
    a->fn = 0;
    return a;
}

/* f->build with the call's position on its errors; never after a parse error */
static node_t build(ps_t *ps, const func_t *f, const arg_t *args, node_t self, const tok_t *name)
{
    if (ps->fail) return 0;
    ps->err->msg[0] = 0;
    node_t r = f->build(ps->p, args, self, ps->err);
    if (!r) {
        char msg[sizeof ps->err->msg];
        for (uint32_t i = 0; i < sizeof msg; i++) msg[i] = ps->err->msg[i];
        fail(ps, name, msg[0] ? msg : SP_MSG_TREE_FULL);
    }
    return r;
}

/*
 * name(args) at "(": a plain call (self 0, method 0), a method call on self (method 1),
 * or a method used as a function (self an N_PARAM, method 1). Returns the built node.
 */
static node_t call(ps_t *ps, const func_t *f, const tok_t *name, node_t self, int method)
{
    void *base = scratch_mark();
    uint32_t tree_mark = ps->p->tree_used, n = 0;
    int self_last = !method && f->is_method_only;   /* fast(2, pat), as Strudel's register allows */
    /* Strudel's register: .fast() and .fast(a, b) mean .fast(sequence(...)) */
    int seq_args = method && f->is_method_only && f->nargs == 1 && f->kind[0] == A_PAT;
    node_t r = 0;

    next(ps);   /* ( */
    while (!ps->fail && !is_p(ps, ')')) {
        if (n > 0) {
            expect(ps, ',', "expected ',' or ')'");
            if (ps->fail || is_p(ps, ')')) break;   /* a trailing comma */
        }
        argkind_t kind;
        if (f->nargs == F_VARARGS) kind = f->kind[0];
        else if (n < f->nargs) kind = f->kind[n];
        else if ((self_last && n == f->nargs) || seq_args) kind = A_PAT;
        else { fail_name(ps, name, ": too many arguments"); break; }
        tok_t where = ps->x.t;
        arg_t *a = push_arg(ps);
        if (!a) break;
        a->kind = kind;
        if (kind == A_FUNC) {
            a->fn = parse_function(ps);
        } else {
            a->pat = to_pat(ps, parse_expr(ps), &where);
        }
        n++;
    }
    if (ps->fail) goto out;
    next(ps);   /* ) */
    if (ps->fail) goto out;

    arg_t *args = base;
    if (self_last) {
        if (n == 0) { fail_name(ps, name, ": missing the pattern argument"); goto out; }
        self = slot(base, --n)->pat;
        scratch_release((uint8_t *)base + n * ARG_SLOT);
    }
    if (!f->build) {   /* accepted, no effect: drop what the arguments built */
        ps->p->tree_used = tree_mark;
        r = self ? self : n_silence(ps->p);
        if (!r) tree_full(ps, name);
        goto out;
    }
    if (seq_args && n != 1) {
        node_t *kids = scratch_alloc((n + 1) * (uint32_t)sizeof(node_t));
        if (!kids) { fail(ps, name, "too many arguments"); goto out; }
        for (uint32_t i = 0; i < n; i++) kids[i] = slot(base, i)->pat;
        node_t seq = n_fastcat(ps->p, kids, n);
        if (!seq) { tree_full(ps, name); goto out; }
        scratch_release(base);
        arg_t *a = push_arg(ps);   /* at base again */
        if (!a) goto out;
        a->pat = seq;
        n = 1;
    }
    if (f->nargs != F_VARARGS) {
        uint32_t need = 0;
        while (need < f->nargs && f->kind[need] != A_OPT_PAT) need++;
        if (n < need) { fail_name(ps, name, ": missing argument"); goto out; }
    }
    /* zeroed slots: omitted optional arguments, then the terminator */
    uint32_t total = (f->nargs == F_VARARGS || n > f->nargs ? n : f->nargs) + 1;
    for (uint32_t i = n; i < total; i++) {
        arg_t *a = push_arg(ps);
        if (!a) goto out;
        if (f->nargs != F_VARARGS && i < f->nargs) a->kind = f->kind[i];
    }
    scratch_pack(base, total, sizeof(arg_t));

    r = build(ps, f, args, self, name);
out:
    scratch_release(base);
    return ps->fail ? 0 : r;
}

/* a name in expression position: a call, or a value like silence */
static ex_t parse_name(ps_t *ps)
{
    tok_t name = ps->x.t;
    if (lambda_ahead(ps)) { fail(ps, &name, "a function is not allowed here"); return NONE; }
    int pi = find_param(ps, &name);
    if (pi >= 0) {
        next(ps);
        node_t n = new_param(ps, ps->scope[pi].id, &name);
        return n ? pat_ex(n) : NONE;
    }
    const func_t *f = func_find(ps->src + name.at, name.len);
    if (!f) { fail_name(ps, &name, ": not supported"); return NONE; }
    next(ps);
    if (is_p(ps, '(')) {
        /* slider( is numbered by its place in the source: before its arguments are parsed, so a
         * slider inside them comes after. A function body is parsed once, so a function applied
         * twice (every, superimpose, off ...) reads the one slider. */
        int is_slider = name_is(ps, &name, "slider");
        uint32_t idx = ps->p->slider_count;
        if (is_slider) {
            if (idx >= SP_MAX_SLIDERS) { fail(ps, &name, "slider: at most 4"); return NONE; }
            ps->p->slider_count++;
        }
        node_t n = call(ps, f, &name, 0, 0);
        if (n && is_slider) slider_bind(ps->p, n, idx);
        return n ? pat_ex(n) : NONE;
    }
    if (f->nargs == 0 && !f->is_method_only && f->build) {
        arg_t none = {A_PAT, 0, 0};
        node_t n = build(ps, f, &none, 0, &name);
        return n ? pat_ex(n) : NONE;
    }
    fail_name(ps, &name, f->is_method_only ? ": use it as a method, pat.name(...)" : ": expected '('");
    return NONE;
}

/* x =>, (x) =>, and (the error cases) () =>, (x, y) => */
static int lambda_ahead(ps_t *ps)
{
    tok_t t[3];
    if (ps->x.t.kind == T_NAME) {
        peek(ps, t, 1);
        return t[0].kind == T_ARROW;
    }
    if (!is_p(ps, '(')) return 0;
    peek(ps, t, 3);
    if (t[0].kind == T_PUNCT && t[0].ch == ')') return t[1].kind == T_ARROW;
    if (t[0].kind != T_NAME || t[1].kind != T_PUNCT) return 0;
    return t[1].ch == ',' || (t[1].ch == ')' && t[2].kind == T_ARROW);
}

/* An A_FUNC argument: a lambda, a bare method name (rev) or a method call (fast(2)). */
static const functmpl_t *function_body(ps_t *ps);

static const functmpl_t *parse_function(ps_t *ps)
{
    /* method calls as functions nest without parse_unary: every(2, every(2, ...)) */
    if (ps->depth >= SP_MAX_PARSE_DEPTH || SP_STACK_LOW()) { fail(ps, &ps->x.t, MSG_CODE_DEPTH); return 0; }
    ps->depth++;
    const functmpl_t *f = function_body(ps);
    ps->depth--;
    return f;
}

static const functmpl_t *function_body(ps_t *ps)
{
    tok_t start = ps->x.t;
    uint16_t id = ps->next_param++;
    node_t body = 0;
    if (lambda_ahead(ps)) {
        tok_t param;
        if (is_p(ps, '(')) {
            next(ps);
            if (ps->x.t.kind != T_NAME) { fail(ps, &start, "a function takes one parameter: x => ..."); return 0; }
            param = ps->x.t;
            next(ps);
            if (!is_p(ps, ')')) { fail(ps, &start, "a function takes one parameter: x => ..."); return 0; }
            next(ps);
            if (ps->x.t.kind != T_ARROW) { fail(ps, &ps->x.t, "expected '=>'"); return 0; }
        } else {
            param = ps->x.t;
            next(ps);
        }
        next(ps);   /* => */
        if (ps->nscope == SP_MAX_LAMBDA_DEPTH) { fail(ps, &start, MSG_LAMBDA_DEPTH); return 0; }
        ps->scope[ps->nscope].at = param.at;
        ps->scope[ps->nscope].len = param.len;
        ps->scope[ps->nscope].id = id;
        ps->nscope++;
        tok_t where = ps->x.t;
        ex_t e = parse_expr(ps);
        ps->nscope--;
        if (ps->fail) return 0;
        if (e.kind != EX_PAT) { fail(ps, &where, "a function must give a pattern"); return 0; }
        body = e.pat;
    } else if (ps->x.t.kind == T_NAME && find_param(ps, &ps->x.t) < 0) {
        tok_t name = ps->x.t;
        const func_t *f = func_find(ps->src + name.at, name.len);
        if (!f) { fail_name(ps, &name, ": not supported"); return 0; }
        if (!f->is_method_only && f->build) { fail_name(ps, &name, ": not a function of a pattern"); return 0; }
        next(ps);
        node_t self = new_param(ps, id, &name);
        if (!self) return 0;
        if (is_p(ps, '(')) {
            body = call(ps, f, &name, self, 1);
        } else if (!f->build) {
            body = self;
        } else {
            uint32_t need = 0;
            while (f->nargs != F_VARARGS && need < f->nargs && f->kind[need] != A_OPT_PAT) need++;
            if (need) { fail_name(ps, &name, ": missing argument"); return 0; }
            arg_t none[5] = {{A_PAT, 0, 0}, {A_PAT, 0, 0}, {A_PAT, 0, 0}, {A_PAT, 0, 0}, {A_PAT, 0, 0}};
            for (uint32_t i = 0; f->nargs != F_VARARGS && i < f->nargs; i++) none[i].kind = f->kind[i];
            body = build(ps, f, none, self, &name);
        }
        if (!body) return 0;
    } else {
        fail(ps, &start, "expected a function, like x => x.fast(2)");
        return 0;
    }
    functmpl_t *fn = tree_alloc(ps->p, sizeof *fn);
    if (!fn) { tree_full(ps, &start); return 0; }
    fn->body = body;
    fn->param = id;
    return fn;
}

/* ---- expressions ---- */

static ex_t parse_primary(ps_t *ps)
{
    tok_t t = ps->x.t;
    ex_t e = NONE;
    switch (t.kind) {
    case T_NUM: {
        uint32_t len = t.len;
        if (ps->src[t.at + len - 1] == '.') len--;   /* 5. is 5 */
        if (rat_parse_decimal(ps->src + t.at, len, &e.num) != 0) { fail(ps, &t, "number too big"); return NONE; }
        e.kind = EX_NUM;
        next(ps);
        return e;
    }
    case T_STR: {
        node_t n = mini_parse(ps->p, ps->src + t.at, t.len, t.line, (uint32_t)t.col + 1, ps->err);
        if (!n) { ps->fail = 1; return NONE; }
        next(ps);
        return pat_ex(n);
    }
    case T_NAME:
        return parse_name(ps);
    case T_PUNCT:
        if (t.ch == '(') {
            if (lambda_ahead(ps)) { fail(ps, &t, "a function is not allowed here"); return NONE; }
            next(ps);
            e = parse_expr(ps);
            expect(ps, ')', "expected ')'");
            return ps->fail ? NONE : e;
        }
        break;
    default:
        break;
    }
    fail_unexpected(ps, &t);
    return NONE;
}

static ex_t parse_postfix(ps_t *ps)
{
    ex_t e = parse_primary(ps);
    while (!ps->fail && is_p(ps, '.')) {
        next(ps);
        tok_t name = ps->x.t;
        if (name.kind != T_NAME) { fail(ps, &name, "expected a name after '.'"); return NONE; }
        const func_t *f = func_find(ps->src + name.at, name.len);
        if (!f || name_is(ps, &name, "slider")) { fail_name(ps, &name, ": not supported"); return NONE; }
        next(ps);
        if (!is_p(ps, '(')) { fail(ps, &ps->x.t, "expected '('"); return NONE; }
        if (e.kind != EX_PAT) { fail_name(ps, &name, ": methods work on patterns, not numbers"); return NONE; }
        node_t n = call(ps, f, &name, e.pat, 1);
        if (!n) return NONE;
        e = pat_ex(n);
    }
    return e;
}

static ex_t parse_unary(ps_t *ps)
{
    ex_t e;
    if (ps->depth >= SP_MAX_PARSE_DEPTH || SP_STACK_LOW()) { fail(ps, &ps->x.t, MSG_CODE_DEPTH); return NONE; }
    ps->depth++;
    if (is_p(ps, '-') || is_p(ps, '+')) {
        tok_t op = ps->x.t;
        next(ps);
        e = parse_unary(ps);
        if (!ps->fail && e.kind != EX_NUM) { fail(ps, &op, "arithmetic (+ - * /) works on numbers only"); e = NONE; }
        if (!ps->fail && op.ch == '-') {
            int err = 0;
            e.num = rat_sub((sp_time){0, 1}, e.num, &err);
            if (err) { fail(ps, &op, "number too big"); e = NONE; }
        }
    } else {
        e = parse_postfix(ps);
    }
    ps->depth--;
    return ps->fail ? NONE : e;
}

static ex_t arith(ps_t *ps, ex_t a, ex_t b, const tok_t *op)
{
    int err = 0;
    if (ps->fail) return NONE;
    if (a.kind != EX_NUM || b.kind != EX_NUM) {
        fail(ps, op, "arithmetic (+ - * /) works on numbers only");
        return NONE;
    }
    switch (op->ch) {
    case '+': a.num = rat_add(a.num, b.num, &err); break;
    case '-': a.num = rat_sub(a.num, b.num, &err); break;
    case '*': a.num = rat_mul(a.num, b.num, &err); break;
    default:
        if (b.num.num == 0) { fail(ps, op, "division by zero"); return NONE; }
        a.num = rat_div(a.num, b.num, &err);
    }
    if (err) { fail(ps, op, "number too big"); return NONE; }
    return a;
}

static ex_t parse_term(ps_t *ps)
{
    ex_t a = parse_unary(ps);
    while (!ps->fail && (is_p(ps, '*') || is_p(ps, '/'))) {
        tok_t op = ps->x.t;
        next(ps);
        a = arith(ps, a, parse_unary(ps), &op);
    }
    return a;
}

static ex_t parse_expr(ps_t *ps)
{
    ex_t a = parse_term(ps);
    while (!ps->fail && (is_p(ps, '+') || is_p(ps, '-'))) {
        tok_t op = ps->x.t;
        next(ps);
        a = arith(ps, a, parse_term(ps), &op);
    }
    return a;
}

/* ---- program ---- */

/* setcps(...) / setcpm(...): the FM-1's tempo is the clock; parsed, then dropped */
static void tempo_call(ps_t *ps)
{
    uint32_t tree_mark = ps->p->tree_used;
    next(ps);   /* the name */
    next(ps);   /* ( */
    for (uint32_t n = 0; !ps->fail && !is_p(ps, ')'); n++) {
        if (n > 0) {
            expect(ps, ',', "expected ',' or ')'");
            if (ps->fail || is_p(ps, ')')) break;
        }
        parse_expr(ps);
    }
    if (!ps->fail) next(ps);
    ps->p->tree_used = tree_mark;
}

node_t js_parse(sp_part *p, const char *src, uint32_t len, sp_error *err)
{
    ps_t ps = {0};
    node_t root = 0;
    ps.p = p;
    ps.err = err;
    ps.src = src;
    ps.len = len;
    ps.x.line = 1;
    ps.x.col = 1;
    next(&ps);
    while (!ps.fail && ps.x.t.kind != T_EOF) {
        tok_t st = ps.x.t, a = st;
        if (is_p(&ps, ';')) { next(&ps); continue; }
        if (st.kind == T_NAME) peek(&ps, &a, 1);
        if ((name_is(&ps, &st, "setcps") || name_is(&ps, &st, "setcpm")) && a.kind == T_PUNCT && a.ch == '(') {
            tempo_call(&ps);
        } else {
            if (st.kind == T_NAME && a.kind == T_PUNCT && a.ch == ':') {
                if (!name_is(&ps, &st, "$")) { fail(&ps, &st, "only the $: label is supported"); break; }
                next(&ps);
                next(&ps);
                st = ps.x.t;
            }
            ex_t e = parse_expr(&ps);
            if (ps.fail) break;
            if (root) { fail(&ps, &st, "only one pattern per part"); break; }
            root = to_pat(&ps, e, &st);
            if (!root) break;
            /* deeper than a query may nest: fail now rather than at every query */
            if (node_too_deep(p, root)) { fail(&ps, &st, MSG_DEPTH); break; }
        }
        if (ps.fail) break;
        if (is_p(&ps, ';')) next(&ps);
        else if (ps.x.t.kind != T_EOF && !ps.x.t.nl_before) fail(&ps, &ps.x.t, "expected ';' or a new line");
    }
    if (!ps.fail && !root) {
        root = n_silence(p);   /* nothing to play, as Strudel's empty program */
        if (!root) tree_full(&ps, &ps.x.t);
    }
    return ps.fail ? 0 : root;
}

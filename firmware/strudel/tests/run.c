/*
 * Runs tests/cases.txt through the engine and compares with tests/golden/<name>.json
 * (written by tests/oracle.mjs from real Strudel). Also compiles every prefix of every
 * case, and every case with one character deleted: each must compile or fail cleanly.
 * Prints each case's memory use and the peaks (README.md quotes them).
 * Usage: build/run [-m] [tests-dir]   (default: tests). -m, measure: print the memory use
 * only (no robustness pass, no FAIL lines, exit 0), for a build with bigger pools.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/sp_int.h"

#define MAX_EVENTS 4096
#define MAX_SPANS  4096

typedef struct { int64_t bn, bd, en, ed; int note, vel; } ev_t;
typedef struct { ev_t *e; uint32_t n; } evlist_t;

static sp_part part;
static const char *dir = "tests";
static int npass, nfail, nloose;
static uint32_t visit_peak;
static char visit_case[64] = "-";
static uint32_t depth_peak[2];   /* deepest query nesting: real patterns, tunes */
static char depth_case[2][64] = {"-", "-"};
static int measure;
#define say(...) do { if (!measure) printf(__VA_ARGS__); } while (0)

/* Memory, in bytes, of the current case: the tree after compiling and its high-water mark
 * while compiling (a compile can roll back), and the scratch peak of the compile, of the
 * worst one-cycle query [k, k+1) (what the device does) and of the whole-range query. */
typedef struct { uint32_t tree, tree_hw, sc_compile, sc_cycle, sc_whole; } mem_t;
static mem_t mem;
/* Peaks per kind of case: real patterns, tunes ("tune_"), capacity and stress tests ("cap_"
 * and the error cases, which include the pool-exhaustion tests) */
enum { K_REAL, K_TUNE, K_STRESS, K_N };
static const char *kind_name[K_N] = {"real patterns", "tunes", "capacity, stress and error cases"};
typedef struct { uint32_t max[5]; char who[5][64]; int n; } peaks_t;   /* max: mem_t's fields in order */
static peaks_t peaks[K_N];
static int nwhole_oom;
static char whole_oom_names[512];

/* ---- small helpers ---- */

static char *read_file(const char *path, long *len)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *s = malloc((size_t)n + 1);
    if (!s || fread(s, 1, (size_t)n, f) != (size_t)n) { fclose(f); free(s); return NULL; }
    fclose(f);
    s[n] = 0;
    if (len) *len = n;
    return s;
}

static char *trim(char *s)
{
    while (*s == ' ' || *s == '\t') s++;
    char *e = s + strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r')) *--e = 0;
    return s;
}

/* (a/b) vs (c/d), b, d > 0, without overflow for the sizes in the tests */
static int cmp_frac(int64_t a, int64_t b, int64_t c, int64_t d)
{
    __int128 x = (__int128)a * d, y = (__int128)c * b;
    return x < y ? -1 : x > y;
}

static int cmp_ev(const void *pa, const void *pb)
{
    const ev_t *a = pa, *b = pb;
    int c = cmp_frac(a->bn, a->bd, b->bn, b->bd);
    if (c) return c;
    if (a->note != b->note) return a->note - b->note;
    c = cmp_frac(a->en, a->ed, b->en, b->ed);
    if (c) return c;
    return a->vel - b->vel;
}

static int same_ev(const ev_t *a, const ev_t *b)
{
    return a->bn == b->bn && a->bd == b->bd && a->en == b->en && a->ed == b->ed &&
           a->note == b->note && a->vel == b->vel;
}

/* loose: begin, note and velocity exactly as Strudel's, only the end may differ, by at most
 * 1/LOOSE_END_DEN of a cycle (a clip or legato from a signal: the engine's signals are 65536ths,
 * Strudel's doubles) */
#define LOOSE_END_DEN 65536
static double loose_end_max;   /* the largest end difference seen in a loose case, in cycles */
static int loose_ev(const ev_t *a, const ev_t *b)
{
    if (a->bn != b->bn || a->bd != b->bd || a->note != b->note || a->vel != b->vel) return 0;
    __int128 d = (__int128)a->en * b->ed - (__int128)b->en * a->ed, den = (__int128)a->ed * b->ed;
    if (d < 0) d = -d;
    double x = (double)d / (double)den;
    if (x > loose_end_max) loose_end_max = x;
    return d <= den / LOOSE_END_DEN;   /* d x LOOSE_END_DEN <= den, without overflow */
}

static void print_ev(const char *tag, const ev_t *e)
{
    printf("      %s [%lld/%lld, %lld/%lld) note %d vel %d\n", tag, (long long)e->bn, (long long)e->bd,
           (long long)e->en, (long long)e->ed, e->note, e->vel);
}

/* ---- golden: {"spans":[[[bn,bd,en,ed,note,vel],...],...]} or {"error":"..."} ---- */

typedef struct { int is_error; char error[256]; evlist_t span[MAX_SPANS]; uint32_t nspans; } golden_t;
static golden_t gold;
static ev_t gold_ev[MAX_EVENTS * 8];

static int load_golden(const char *name)
{
    char path[512];
    snprintf(path, sizeof path, "%s/golden/%s.json", dir, name);
    char *s = read_file(path, NULL);
    if (!s) return -1;
    memset(&gold, 0, sizeof gold);
    char *er = strstr(s, "\"error\"");
    if (er) {
        char *q = strchr(er + 7, '"');
        gold.is_error = 1;
        if (q) {
            snprintf(gold.error, sizeof gold.error, "%s", q + 1);
            char *end = strrchr(gold.error, '"');
            if (end) *end = 0;
        }
        free(s);
        return 0;
    }
    char *p = strstr(s, "\"spans\"");
    if (!p) { free(s); return -1; }
    p += 7;
    int depth = 0;
    uint32_t nev = 0;
    for (; *p; p++) {
        if (*p == '[') {
            depth++;
            if (depth == 2) {
                if (gold.nspans == MAX_SPANS) { free(s); return -1; }
                gold.span[gold.nspans].e = gold_ev + nev;
                gold.span[gold.nspans].n = 0;
                gold.nspans++;
            } else if (depth == 3) {
                int64_t v[6];
                char *q = p + 1;
                for (int i = 0; i < 6; i++) {
                    v[i] = strtoll(q, &q, 10);
                    while (*q == ',' || *q == ' ') q++;
                }
                if (*q != ']' || nev == sizeof gold_ev / sizeof gold_ev[0]) { free(s); return -1; }
                gold_ev[nev++] = (ev_t){v[0], v[1], v[2], v[3], (int)v[4], (int)v[5]};
                gold.span[gold.nspans - 1].n++;
                p = q;
                depth--;
            }
        } else if (*p == ']') {
            depth--;
        }
    }
    free(s);
    return 0;
}

/* ---- the engine side ---- */

static sp_event out[MAX_EVENTS];
static ev_t mine[MAX_EVENTS];

/* query [b, e); 0 ok (events in mine[], sorted like the golden files), -1 error */
static int query_span(int64_t b, int64_t e, uint32_t *n, sp_error *err, uint32_t *scratch)
{
    sp__scratch_peak_reset();
    int r = sp_query(&part, (sp_time){b, 1}, (sp_time){e, 1}, out, MAX_EVENTS, err);
    if (sp__scratch_peak() > *scratch) *scratch = sp__scratch_peak();
    if (r < 0) return -1;   /* more than MAX_EVENTS: "more events than max" */
    for (int i = 0; i < r; i++)
        mine[i] = (ev_t){out[i].begin.num, out[i].begin.den, out[i].end.num, out[i].end.den,
                         out[i].note, out[i].velocity};
    qsort(mine, (size_t)r, sizeof mine[0], cmp_ev);
    *n = (uint32_t)r;
    return 0;
}

typedef struct { char *name, *partscale, *expect, *code; int64_t a, b; int lineno; char *sliders; } case_t;

/* the case's "i=v,i=v" (decimals): set those sliders, after compiling */
static void set_sliders(const case_t *c)
{
    for (const char *s = c->sliders; s && *s;) {
        char *end;
        long i = strtol(s, &end, 10);
        if (*end != '=') break;
        double v = strtod(end + 1, &end);
        sp_set_slider(&part, (uint32_t)i, (int32_t)(v * 65536 + (v < 0 ? -0.5 : 0.5)));
        s = *end == ',' ? end + 1 : end;
    }
}

static int compile_case(const case_t *c, sp_error *err)
{
    memset(err, 0, sizeof *err);
    sp__tree_peak_reset();
    sp__scratch_peak_reset();
    int r = sp_compile(&part, c->code, (uint32_t)strlen(c->code), err);
    mem.tree = r == 0 ? sp__tree_used(&part) : 0;
    mem.tree_hw = sp__tree_peak();
    mem.sc_compile = sp__scratch_peak();
    return r;
}

static void run_case(const case_t *c)
{
    sp_error err;
    unsigned root = 0, scale = 0;
    if (strcmp(c->partscale, "-") != 0 && sscanf(c->partscale, "%u:%u", &root, &scale) != 2) {
        say("FAIL %s: bad partscale '%s'\n", c->name, c->partscale);
        nfail++;
        return;
    }

    if (strncmp(c->expect, "error:", 6) == 0) {
        const char *want = c->expect + 6;
        int failed = compile_case(c, &err) != 0;
        if (!failed) {
            sp_set_part_scale(&part, root, scale);
            set_sliders(c);
            uint32_t n;
            for (int64_t k = c->a; k < c->b && !failed; k++) failed = query_span(k, k + 1, &n, &err, &mem.sc_cycle) != 0;
        }
        if (failed && strstr(err.msg, want)) {
            npass++;
        } else {
            say("FAIL %s: expected an error containing '%s', got %s'%s'\n", c->name, want,
                   failed ? "" : "success ", err.msg);
            nfail++;
        }
        return;
    }

    int loose = strcmp(c->expect, "loose") == 0;
    if (!loose && strcmp(c->expect, "oracle") != 0) {
        say("FAIL %s: bad expect '%s'\n", c->name, c->expect);
        nfail++;
        return;
    }
    if (load_golden(c->name) != 0) {
        say("FAIL %s: no golden file (run make golden)\n", c->name);
        nfail++;
        return;
    }
    /* oracle.mjs only writes {"error"} for a case it failed on (and then exits nonzero):
     * a case that should fail says so with expect error:<text> */
    if (gold.is_error) {
        say("FAIL %s: the golden file is a Strudel error (%s); a broken make golden?\n", c->name, gold.error);
        nfail++;
        return;
    }
    if (compile_case(c, &err) != 0) {
        say("FAIL %s: compile error at %u:%u: %s\n", c->name, err.line, err.col, err.msg);
        nfail++;
        return;
    }
    sp_set_part_scale(&part, root, scale);
    set_sliders(c);

    uint32_t nspans = (uint32_t)(c->b - c->a) + 1, mismatches = 0;
    int engine_failed = 0;
    if (gold.nspans != nspans) {
        say("FAIL %s: golden has %u spans, the case %u (run make golden)\n", c->name, gold.nspans, nspans);
        nfail++;
        return;
    }
    for (uint32_t s = 0; s < nspans; s++) {
        int whole = s + 1 == nspans;
        int64_t b = whole ? c->a : c->a + s, e = whole ? c->b : b + 1;
        uint32_t n;
        if (query_span(b, e, &n, &err, whole ? &mem.sc_whole : &mem.sc_cycle) != 0) {
            /* the device queries a cycle at a time: a whole-range query that outgrows scratch
             * is reported (with its size from make measure), not a failure */
            if (whole && strstr(err.msg, "scratch pool")) {
                printf("  WHOLE %s: the whole-range query [%lld, %lld) ran out of scratch\n", c->name,
                       (long long)b, (long long)e);
                nwhole_oom++;
                size_t l = strlen(whole_oom_names);
                snprintf(whole_oom_names + l, sizeof whole_oom_names - l, "%s%s", l ? ", " : "", c->name);
                mem.sc_whole = 0;
                break;
            }
            engine_failed = 1;
            break;
        }
        const evlist_t *g = &gold.span[s];
        uint32_t m = n > g->n ? n : g->n, bad = 0, near = 0;
        for (uint32_t i = 0; i < m; i++) {
            if (i < n && i < g->n && same_ev(&mine[i], &g->e[i])) continue;
            if (loose && i < n && i < g->n && loose_ev(&mine[i], &g->e[i])) near++;
            else bad++;
        }
        if (bad) {
            if (!mismatches)
                say("  FAIL %s: span [%lld, %lld): engine %u events, Strudel %u\n", c->name, (long long)b,
                    (long long)e, n, g->n);
            if (!mismatches) {
                for (uint32_t i = 0; i < m && i < 8; i++) {
                    if (i < n && i < g->n && same_ev(&mine[i], &g->e[i])) continue;
                    if (i < n) print_ev("engine ", &mine[i]);
                    if (i < g->n) print_ev("Strudel", &g->e[i]);
                }
            }
            mismatches += bad;
        }
        nloose += (int)near;
    }
    if (engine_failed) {
        say("FAIL %s: query error: %s\n", c->name, err.msg);
        nfail++;
    } else if (mismatches) {
        say("FAIL %s (%.*s%s)\n", c->name, 200, c->code, strlen(c->code) > 200 ? " ..." : "");
        nfail++;
    } else {
        npass++;
    }
}

/* Every prefix and every one-character deletion compiles or fails with a message;
 * the source is copied to a buffer of exactly its length so ASan sees any overread. */
static int robust_one(const char *src, uint32_t len)
{
    sp_error err;
    char *buf = malloc(len ? len : 1);
    memcpy(buf, src, len);
    memset(&err, 0, sizeof err);
    int r = sp_compile(&part, buf, len, &err);
    int ok = r == 0 ? err.msg[0] == 0
                    : err.msg[0] != 0 && strlen(err.msg) < sizeof err.msg && err.line >= 1 && err.col >= 1;
    if (r == 0) {
        sp_event ev[64];
        (void)sp_query(&part, (sp_time){0, 1}, (sp_time){1, 1}, ev, 64, &err);
    }
    free(buf);
    return ok;
}

static void robustness(const case_t *c)
{
    uint32_t len = (uint32_t)strlen(c->code);
    char *del = malloc(len + 1);
    for (uint32_t i = 0; i <= len; i++) {
        if (!robust_one(c->code, i)) {
            printf("FAIL %s: prefix of length %u: compile result or message wrong\n", c->name, i);
            nfail++;
            break;
        }
    }
    for (uint32_t i = 0; i < len; i++) {
        memcpy(del, c->code, i);
        memcpy(del + i, c->code + i + 1, len - i - 1);
        if (!robust_one(del, len - 1)) {
            printf("FAIL %s: deleting character %u: compile result or message wrong\n", c->name, i);
            nfail++;
            break;
        }
    }
    free(del);
}

static void note_peaks(const case_t *c)
{
    int k = strncmp(c->expect, "error:", 6) == 0 || strncmp(c->name, "cap_", 4) == 0 ? K_STRESS
          : strncmp(c->name, "tune_", 5) == 0 ? K_TUNE : K_REAL;
    peaks_t *p = &peaks[k];
    const uint32_t now[5] = {mem.tree, mem.tree_hw, mem.sc_compile, mem.sc_cycle, mem.sc_whole};
    for (int i = 0; i < 5; i++)
        if (now[i] > p->max[i]) {
            p->max[i] = now[i];
            snprintf(p->who[i], sizeof p->who[i], "%s", c->name);
        }
    p->n++;
    printf("mem %-30s tree %5u high %5u | scratch compile %5u cycle %5u whole %5u%s\n", c->name, mem.tree,
           mem.tree_hw, mem.sc_compile, mem.sc_cycle, mem.sc_whole, k == K_STRESS ? "  (stress/error)" : "");
}

int main(int argc, char **argv)
{
    int ai = 1;
    if (argc > ai && strcmp(argv[ai], "-m") == 0) { measure = 1; ai++; }
    if (argc > ai) dir = argv[ai];
    char path[512];
    snprintf(path, sizeof path, "%s/cases.txt", dir);
    char *text = read_file(path, NULL);
    if (!text) { printf("run: cannot read %s\n", path); return 2; }

    int lineno = 0, ncases = 0;
    for (char *line = text, *next; line; line = next) {
        next = strchr(line, '\n');
        if (next) *next++ = 0;
        lineno++;
        char *t = trim(line);
        if (!*t || *t == '#') continue;
        char *f[4];
        int k = 0;
        for (; k < 4; k++) {
            char *bar = strchr(t, '|');
            if (!bar) break;
            *bar = 0;
            f[k] = trim(t);
            t = bar + 1;
        }
        long long a, b;
        if (k < 4 || sscanf(f[1], "%lld..%lld", &a, &b) != 2 || b <= a) {
            printf("FAIL cases.txt:%d: bad case line\n", lineno);
            nfail++;
            continue;
        }
        case_t c = {f[0], f[2], f[3], trim(t), a, b, lineno, NULL};
        /* a trailing "| sliders i=v,i=v" (the code itself may hold a '|') */
        char *sl = strstr(c.code, "| sliders ");
        for (char *x = sl; x; x = strstr(x + 1, "| sliders ")) sl = x;
        if (sl && strspn(sl + 10, "0123456789=.,-") == strlen(sl + 10)) {
            c.sliders = sl + 10;
            *sl = 0;
            c.code = trim(c.code);
        }
        /* code "@tunes/<file>.js": the file's text, relative to the tests directory */
        char *file_code = NULL;
        if (c.code[0] == '@') {
            char fp[512];
            snprintf(fp, sizeof fp, "%s/%s", dir, c.code + 1);
            if (!(file_code = read_file(fp, NULL))) {
                printf("FAIL %s: cannot read %s\n", c.name, fp);
                nfail++;
                continue;
            }
            c.code = file_code;
        }
        sp__visit_peak_reset();
        memset(&mem, 0, sizeof mem);
        run_case(&c);
        note_peaks(&c);
        if (strncmp(c.expect, "error:", 6) != 0 && sp__visit_peak() > visit_peak) {   /* cases that play */
            visit_peak = sp__visit_peak();
            snprintf(visit_case, sizeof visit_case, "%s", c.name);
        }
        int dk = strncmp(c.name, "tune_", 5) == 0;
        if (strncmp(c.expect, "error:", 6) != 0 && strncmp(c.name, "cap_", 4) != 0 && sp__depth_peak() > depth_peak[dk]) {
            depth_peak[dk] = sp__depth_peak();
            snprintf(depth_case[dk], sizeof depth_case[dk], "%s", c.name);
        }
        if (!measure) robustness(&c);
        free(file_code);
        ncases++;
    }
    free(text);
    if (!measure)
        printf("run: %d cases: PASS %d / FAIL %d / loose: %d events whose end differs, by at most %.2g cycles (of 1/%d)\n",
               ncases, npass, nfail, nloose, loose_end_max, LOOSE_END_DEN);
    printf("run: memory peaks in bytes (pools: tree %u per part, scratch %u shared):\n", SP_TREE_BYTES, SP_SCRATCH_BYTES);
    for (int k = 0; k < K_N; k++) {
        const peaks_t *p = &peaks[k];
        printf("run:   %s (%d cases): tree %u (%s), high-water %u (%s)\n", kind_name[k], p->n, p->max[0], p->who[0],
               p->max[1], p->who[1]);
        printf("run:     scratch: compile %u (%s), one cycle %u (%s), whole range %u (%s)\n", p->max[2],
               p->who[2], p->max[3], p->who[3], p->max[4], p->who[4]);
    }
    printf("run: whole-range queries out of scratch: %d%s%s\n", nwhole_oom, nwhole_oom ? ": " : "", whole_oom_names);
    printf("run: node visits in one query: at most %u (%s), of %u\n", visit_peak, visit_case, SP_MAX_VISITS);
    printf("run: query nesting: at most %u (%s) in real patterns, %u (%s) in tunes, of %u\n", depth_peak[0],
           depth_case[0], depth_peak[1], depth_case[1], SP_MAX_NEST);
    return nfail && !measure ? 1 : 0;
}

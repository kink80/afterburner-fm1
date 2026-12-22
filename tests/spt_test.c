/* SPDX-License-Identifier: GPL-3.0-only */
/* Pattern tracks (firmware/src/spt.c): loading and clearing a track's Strudel code, the checks on the code
 * (length, bytes), a failed load keeping the old pattern, the part's scale from ROOT / SCALE, the sliders
 * (kept across a re-upload inside the new range, turned by detents); playing: every note on and off as the audio
 * path fires it (SPT_TRACE), against the engine's own events at their times; the editor requests (SPT_BEGIN / DATA /
 * END / CLEAR / GET, cmds 82..86) as the uploader sends them. Built on editor_test.c (hostsim.c, editor.c, stubs). */
#include <stdint.h>
static void trace_note(uint32_t t, uint32_t note, uint32_t vel, int on);
#define SPT_TRACE(t, note, vel, on) trace_note((t), (note), (vel), (on))
#define EDITOR_TEST_NO_MAIN 1
#include "editor_test.c"                                  /* hostsim.c, editor.c and its stubs: request() */

static int fails;
#define CHECK(c, what) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, what); fails++; } } while (0)

static uint32_t text_len(const char *s) { uint32_t n = 0; while (s[n]) n++; return n; }
static int load(uint32_t t, const char *s, sp_error *e) { return spt_load(t, s, text_len(s), e); }
static int code_is(uint32_t t, const char *s)
{
    uint32_t n = 99999;
    const char *c = spt_code(t, &n);
    return n == text_len(s) && (n == 0 || memcmp(c, s, n) == 0);
}
static int has(const char *msg, const char *word) { return strstr(msg, word) != NULL; }

/* the first note of cycle 0 of track t's pattern, -1 none */
static int first_note(uint32_t t)
{
    sp_event ev[8];
    sp_error e;
    int n = sp_query(&spt_part[t], (sp_time){0, 1}, (sp_time){1, 1}, ev, 8, &e);
    return n > 0 ? ev[0].note : -1;
}

static void load_test(void)
{
    sp_error e, want;
    static uint64_t ref_tree[SP_TREE_BYTES/8];
    static sp_part ref = {.tree=(uint8_t *)ref_tree};
    static char big[2101];
    uint32_t i;

    CHECK(!spt_active(0) && code_is(0, ""), "no code at power-on");
    CHECK(load(0, "n(\"0 2 4\")", &e) == 0 && spt_active(0), "a pattern loads");
    CHECK(code_is(0, "n(\"0 2 4\")"), "spt_code is the code loaded");

    /* a compile error: the engine's message and position; the old pattern stays */
    CHECK(sp_compile(&ref, "n(\"0 2", 6, &want) == -1, "(the engine refuses it)");
    memset(&e, 0, sizeof e);
    CHECK(load(0, "n(\"0 2", &e) == -1, "a compile error fails");
    CHECK(strcmp(e.msg, want.msg) == 0 && e.msg[0] && e.line == want.line && e.col == want.col && e.line > 0,
          "the engine's message, line and column");
    CHECK(spt_active(0) && code_is(0, "n(\"0 2 4\")"), "a failed load keeps the old code");
    CHECK(first_note(0) == 48, "and the old pattern plays (n 0: C3)");

    /* length: 2,000 bytes at most */
    memcpy(big, "n(\"0\")", 6);
    for (i = 6; i < sizeof big; i++)
        big[i] = ' ';
    memset(&e, 0, sizeof e);
    CHECK(spt_load(0, big, 2001, &e) == -1 && has(e.msg, "2001") && has(e.msg, "2000"), "2,001 bytes: refused");
    CHECK(text_len(e.msg) <= 63, "an error message fits sp_error");
    CHECK(code_is(0, "n(\"0 2 4\")"), "the old code kept");
    CHECK(spt_load(0, big, 2000, &e) == 0 && spt_active(0), "2,000 bytes load");
    CHECK(spt_load(0, "n(\"0\")\n\t.fast(2) // \x20\x7e", 22, &e) == 0, "newline, tab, 0x20..0x7E load");

    /* bytes: 0x20..0x7E, \n, \t; others refused, naming the offset */
    memset(&e, 0, sizeof e);
    CHECK(load(0, "n(\"\x80\")", &e) == -1 && has(e.msg, "0x80") && has(e.msg, "offset 3"), "0x80: refused, at offset 3");
    CHECK(e.line == 1 && e.col == 4, "its line and column");
    CHECK(load(0, "n(\"0\")\n  \x7f", &e) == -1 && has(e.msg, "0x7F") && has(e.msg, "offset 9") && e.line == 2 &&
              e.col == 3, "0x7F on line 2: refused");
    CHECK(load(0, "n(\"0\")\r\n", &e) == -1 && has(e.msg, "0x0D") && has(e.msg, "offset 6"), "a CR: refused");
    CHECK(spt_load(0, "n(\"0\0\")", 7, &e) == -1 && has(e.msg, "0x00") && has(e.msg, "offset 4"), "a NUL: refused");
    CHECK(code_is(0, "n(\"0\")\n\t.fast(2) // \x20\x7e"), "refused code keeps the old");

    /* clear */
    spt_clear(0);
    CHECK(!spt_active(0) && code_is(0, ""), "spt_clear: no code");
    CHECK(load(0, "", &e) == 0 && !spt_active(0), "empty code: no pattern track");

    /* tracks are separate */
    CHECK(load(1, "n(\"1\")", &e) == 0 && load(3, "note(\"c4\")", &e) == 0, "two tracks load");
    CHECK(load(1, "n(\"1\"", &e) == -1 && code_is(1, "n(\"1\")") && code_is(3, "note(\"c4\")"),
          "a failed load leaves both");
    CHECK(first_note(1) == 49 && first_note(3) == 60, "both play their own");
    CHECK(!spt_active(0) && !spt_active(2), "the others none");
    CHECK(spt_load(NTRK, "n(\"0\")", 6, &e) == -1 && !spt_active(NTRK), "no such track");
    spt_clear(1);
    spt_clear(3);
}

static void scale_test(void)
{
    sp_error e;
    trk[2].p[P_ROOT] = 2;                                 /* D */
    trk[2].p[P_SCALE] = 2;                                /* minor */
    CHECK(load(2, "n(\"0 2\")", &e) == 0, "loads");
    CHECK(spt_part[2].part_root == 2 && spt_part[2].part_scale == 2, "the part's scale is the track's ROOT, SCALE");
    sp_event ev[4];
    CHECK(sp_query(&spt_part[2], (sp_time){0, 1}, (sp_time){1, 1}, ev, 4, &e) == 2 && ev[0].note == 50 &&
              ev[1].note == 53, "n 0 2 in D minor: D3 F3");
    trk[2].p[P_ROOT] = 0;
    trk[2].p[P_SCALE] = 0;
    spt_clear(2);
}

static void slider_test(void)
{
    sp_error e;
    sp_slider s;
    CHECK(spt_slider(0, 0, &s) == -1, "no pattern: no slider");
    CHECK(load(0, "n(\"0\".add(slider(2, 0, 10, 1))).gain(slider(0.5))", &e) == 0, "two sliders");
    CHECK(spt_slider(0, 0, &s) == 0 && s.value == 2 * 65536 && s.min == 0 && s.max == 10 * 65536 &&
              s.step == 65536, "slider 1 as written");
    CHECK(spt_slider(0, 1, &s) == 0 && s.value == 32768 && s.max == 65536 && s.step == 0, "slider 2 as written");
    CHECK(spt_slider(0, 2, &s) == -1, "no slider 3");

    spt_slider_turn(0, 0, 3);                              /* its step */
    CHECK(spt_slider(0, 0, &s) == 0 && s.value == 5 * 65536, "3 detents of step 1");
    spt_slider_turn(0, 0, 100);
    CHECK(spt_slider(0, 0, &s) == 0 && s.value == 10 * 65536, "clamped to its max");
    spt_slider_turn(0, 0, -4);
    CHECK(spt_slider(0, 0, &s) == 0 && s.value == 6 * 65536, "down");
    spt_slider_turn(0, 1, -2);                             /* no step: (max - min) / 128 */
    CHECK(spt_slider(0, 1, &s) == 0 && s.value == 32768 - 1024, "2 detents of 1/128");
    spt_slider_turn(0, 1, -1000);
    CHECK(spt_slider(0, 1, &s) == 0 && s.value == 0, "clamped to its min");
    spt_slider_turn(0, 1, 64);
    spt_slider_turn(0, 2, 5);                              /* none: nothing */
    CHECK(first_note(0) == 48 + 6, "the pattern plays slider 1 (n 0 + 6: F#3)");

    /* a re-upload: a value inside the new range is kept, else the new default */
    CHECK(load(0, "n(\"0\".add(slider(1, 0, 7, 1))).gain(slider(0.25, 0.75, 1)).add(n(slider(3, 0, 1)))", &e) == 0,
          "re-upload");
    CHECK(spt_slider(0, 0, &s) == 0 && s.value == 6 * 65536 && s.max == 7 * 65536, "6 is inside 0..7: kept");
    CHECK(spt_slider(0, 1, &s) == 0 && s.value == 16384 && s.min == 49152,
          "0.5 is outside 0.75..1: the new default, as written");
    CHECK(spt_slider(0, 2, &s) == 0 && s.value == 3 * 65536, "a new slider: its default");
    CHECK(load(0, "n(\"0\".add(slider(1, 0, 7, 1))", &e) == -1, "a failed re-upload");
    CHECK(spt_slider(0, 0, &s) == 0 && s.value == 6 * 65536, "keeps the sliders");
    CHECK(load(0, "n(\"0\".add(slider(1, 6, 9, 1)))", &e) == 0 && spt_slider(0, 0, &s) == 0 && s.value == 6 * 65536,
          "6 is inside 6..9 (its ends count): kept");
    CHECK(load(0, "n(\"0\".add(slider(1, 0, 5, 1)))", &e) == 0 && spt_slider(0, 0, &s) == 0 && s.value == 65536,
          "6 is above 0..5: the new default");
    spt_clear(0);
    CHECK(load(0, "n(\"0\".add(slider(1, 0, 7, 1)))", &e) == 0 && spt_slider(0, 0, &s) == 0 && s.value == 65536,
          "after a clear: the code's value");
    spt_clear(0);

    /* a degenerate slider (min >= max): a turn leaves it as it is (no range to move in) */
    CHECK(load(0, "n(\"0\".add(slider(2, 3, 3)))", &e) == 0, "slider(2, 3, 3) loads");
    spt_slider_turn(0, 0, 5);
    spt_slider_turn(0, 0, -9);
    CHECK(spt_slider(0, 0, &s) == 0 && s.value == 2 * 65536, "min = max: turns leave it at 2");
    for (int i = 0; i < 1000; i++)
        spt_slider_turn(0, 0, 1000);
    CHECK(spt_slider(0, 0, &s) == 0 && s.value == 2 * 65536, "  no drift over 1,000 turns of 1,000 detents");
    CHECK(load(0, "n(\"0\".add(slider(2, 5, 1, 1)))", &e) == 0, "slider(2, 5, 1, 1) loads");
    spt_slider_turn(0, 0, 3);
    spt_slider_turn(0, 0, -1);
    CHECK(spt_slider(0, 0, &s) == 0 && s.value == 2 * 65536, "min > max: turns leave it at 2");
    spt_clear(0);
}

/* ------------------------------------------------------------ playing --- */
/* The audio path renders block by block (mix_block -> events_block); the main loop (spt_service) runs before every
 * PASS_BLOCKS-th block (16 ms), as main.c's pass. trc: every pattern note on / off with the block it fired in (now:
 * samples rendered before it); want: what the pattern's events give, each in the block its time falls in. */
typedef struct { uint32_t at; uint8_t t, note, vel, on; } tr_t;
#define NTR 20000u
#define PASS_BLOCKS 22u
#define T(n, d) ((sp_time){(n), (d)})
static tr_t trc[NTR], want[NTR], got[NTR];
static uint32_t ntrc, nwant, now, p0;
static int stall;                                  /* the main loop stalled */
static int64_t energy;                             /* |left| summed over the blocks rendered */
static void trace_note(uint32_t t, uint32_t note, uint32_t vel, int on)
{
    if (ntrc < NTR)
        trc[ntrc++] = (tr_t){now, (uint8_t)t, (uint8_t)note, (uint8_t)vel, (uint8_t)on};
}
static void run(uint32_t blocks)
{
    int32_t o[2 * CTL];
    uint32_t i;
    while (blocks--) {
        if (!stall && (now / CTL) % PASS_BLOCKS == 0u)
            spt_service();
        fm1_ms = (uint32_t)((uint64_t)now * 1000u / FS);
        mix_block(o, CTL);
        for (i = 0; i < CTL; i++)
            energy += o[2 * i] < 0 ? -o[2 * i] : o[2 * i];
        now += CTL;
    }
}
static uint32_t blocks_of(uint64_t samples) { return (uint32_t)((samples + CTL - 1u) / CTL); }

/* the time map: from cycle x0 on, sample s0 (since PLAY) + (x - x0) x L; seg[0] from PLAY */
typedef struct { sp_time x0; uint32_t s0, L; } seg_t;
static seg_t seg[2];
static uint32_t nseg;
static uint32_t at_of(sp_time x)
{
    const seg_t *g = &seg[0];
    uint32_t k;
    for (k = 1; k < nseg; k++)
        if (x.num * seg[k].x0.den >= seg[k].x0.num * x.den)
            g = &seg[k];
    return p0 + (uint32_t)((g->s0 + (x.num * g->x0.den - g->x0.num * x.den) * g->L / (x.den * g->x0.den)) / CTL * CTL);
}
static void play(void)                             /* PLAY in the next block */
{
    transport_req = 1;
    p0 = now;
    nseg = 1;
    seg[0] = (seg_t){T(0, 1), 0, 16u * div_samples(2)};   /* Felucca's bar (spt.c Time) */
}
static int before(sp_time a, sp_time b) { return a.num * b.den < b.num * a.den; }

/* want += pattern p's events beginning in [from, to) as track t, ons before upto; an off after cut (a stop, a
 * restart, a re-upload releasing it) at cut */
static void want_events(uint32_t t, sp_part *p, sp_time from, sp_time to, uint32_t cut, uint32_t upto)
{
    static sp_event ev[512];
    sp_error e;
    int64_t c;
    int n, i;
    for (c = from.num / from.den; c * to.den < to.num; c++) {
        n = sp_query(p, T(c, 1), T(c + 1, 1), ev, 512, &e);
        if (n < 0) {
            printf("FAIL expect: query: %s\n", e.msg);
            fails++;
            return;
        }
        for (i = 0; i < n; i++) {
            uint32_t on = at_of(ev[i].begin), off = at_of(ev[i].end);
            if (before(ev[i].begin, from) || !before(ev[i].begin, to) || on >= upto)
                continue;
            want[nwant++] = (tr_t){on, (uint8_t)t, ev[i].note, ev[i].velocity, 1};
            off = off > cut ? cut : off;
            if (off < upto)
                want[nwant++] = (tr_t){off, (uint8_t)t, ev[i].note, 0, 0};
        }
    }
}
static int tr_cmp(const void *a, const void *b)
{
    const tr_t *x = a, *y = b;
    if (x->at != y->at) return x->at < y->at ? -1 : 1;
    if (x->t != y->t) return x->t - y->t;
    if (x->on != y->on) return x->on - y->on;
    if (x->note != y->note) return x->note - y->note;
    return x->vel - y->vel;
}
/* got: the trace of track t in [from, upto), sorted; want sorted */
static uint32_t traced(uint32_t t, uint32_t from, uint32_t upto)
{
    uint32_t i, n = 0;
    for (i = 0; i < ntrc; i++)
        if (trc[i].t == t && trc[i].at >= from && trc[i].at < upto)
            got[n++] = trc[i];
    qsort(got, n, sizeof got[0], tr_cmp);
    qsort(want, nwant, sizeof want[0], tr_cmp);
    return n;
}
static void show(const char *what, const tr_t *x) { printf("  %s: at %u (%+d from PLAY) track %u note %u vel %u %s\n", what, x->at, (int)(x->at - p0), x->t, x->note, x->vel, x->on ? "on" : "off"); }
/* the trace of track t in [from, upto) is want, exactly */
static int same(uint32_t t, uint32_t from, uint32_t upto)
{
    uint32_t n = traced(t, from, upto), i;
    for (i = 0; i < n && i < nwant; i++)
        if (tr_cmp(&got[i], &want[i])) {
            printf("  first difference, entry %u of %u (want %u):\n", i, n, nwant);
            show("got ", &got[i]);
            show("want", &want[i]);
            return 0;
        }
    if (n != nwant) {
        printf("  got %u entries, want %u\n", n, nwant);
        if (i < n) show("got more", &got[i]);
        if (i < nwant) show("want more", &want[i]);
    }
    return n == nwant;
}
static uint32_t count(uint32_t t, uint32_t on)
{
    uint32_t i, n = 0;
    for (i = 0; i < ntrc; i++)
        n += trc[i].t == t && trc[i].on == on;
    return n;
}
static int has_on(uint32_t t, uint32_t note, uint32_t at)
{
    uint32_t i;
    for (i = 0; i < ntrc; i++)
        if (trc[i].t == t && trc[i].on && trc[i].note == note && trc[i].at == at)
            return 1;
    return 0;
}
static void compile_ref(sp_part *p, const char *code, uint32_t t)   /* the pattern as track t plays it */
{
    sp_error e;
    if (sp_compile(p, code, text_len(code), &e)) {
        printf("FAIL compile_ref: %s\n", e.msg);
        fails++;
    }
    sp_set_part_scale(p, (uint32_t)trk[t].p[P_ROOT], (uint32_t)trk[t].p[P_SCALE]);
}
/* stopped, no pattern track, the defaults (each track ANALOG's POLY pad), 120 BPM; the trace empty */
static void fresh(void)
{
    uint32_t t;
    transport_req = 2;
    run(1);
    for (t = 0; t < NTRK; t++)
        spt_clear(t);
    chain.armed = 0;
    run(2);
    host_tracks_init();
    for (t = 0; t < NTRK; t++) {
        host_preset(&trk[t], 0, 1);
        trk[t].p[P_VOICE] = V_POLY;
    }
    song.g[G_BPM] = 120;
    perf_solo = 0;
    song.rec = 0;
    song.sel = 0;
    fm1_in.notes = 0;
    stall = 0;
    run(2u * PASS_BLOCKS);
    ntrc = nwant = 0;
}
#define BAR120 88200u                              /* 4 beats at 120 BPM, the tests' bar for how long to run (a cycle
                                                    * on the internal clock is 88192, Felucca's 1/16 bar: play()) */

static void timing_test(void)
{
    sp_error e;
    fresh();
    CHECK(load(0, "n(\"0 2 4 7\")", &e) == 0, "n(\"0 2 4 7\") loads");
    run(PASS_BLOCKS);
    play();
    run(blocks_of(8u * BAR120) + 2u);
    want_events(0, &spt_part[0], T(0, 1), T(9, 1), SPT_NONE, now);
    CHECK(nwant == 65u && same(0, p0, now), "8 bars at 120 BPM: every on and off in the block its time falls in");
    CHECK(has_on(0, 48, p0) && has_on(0, 55, at_of(T(31, 4))), "(n 0 on PLAY's block, "
          "n 7 of bar 8)");
    CHECK(count(1, 1) + count(2, 1) + count(3, 1) == 0, "the other tracks: none");
}

/* ANGLE through the device's 1/16 queries. Compare the trace with the
 * unlooped generator at its original time, including after a live turn. */
static void ribbon_beat_test(void)
{
    static uint64_t tree[SP_TREE_BYTES / 8];
    static sp_part ref = {.tree = (uint8_t *)tree};
    sp_event cycle[2][16] = {0}, four_bars[64];
    sp_error e;
    fresh();
    const char *source = "n(irand(10).sub(7).seg(16)).scale(\"c:minor\")";
    compile_ref(&ref, source, 0);
    for (int i = 0; i < 2; i++)
        CHECK(sp_query(&ref, T(46 + i, 1), T(47 + i, 1), cycle[i], 16, &e) == 16, "source cycle has 16 notes");
    CHECK(cycle[0][0].note == 39 && cycle[1][0].note == 43, "distinct cycle starts match Strudel");
    CHECK(load(0, "n(irand(10).sub(7).seg(16)).scale(\"c:minor\").rib(46,1)", &e) == 0, "ANGLE ribbon loads");
    CHECK(sp_query(&spt_part[0], T(0, 1), T(4, 1), four_bars, 64, &e) == 64,
          "four complete ANGLE bars fit in the scratch pool");
    CHECK(load(1, "note(36).beat(2,32).slow(2)", &e) == 0, "ANGLE beat loads");
    CHECK(load(2, "n(irand(10).sub(7).seg(16)).scale(\"c:minor\").ribbon(slider(46,0,99,1),1)", &e) == 0,
          "live ribbon offset loads");
    run(PASS_BLOCKS);
    play();
    run(blocks_of(BAR120 + BAR120 / 2) + PASS_BLOCKS);
    CHECK(spt_win == 24, "turn the offset during step 24");
    spt_slider_turn(2, 0, 1);
    run(blocks_of(BAR120));
    CHECK(spt_win == 40, "restore the offset during step 40");
    spt_slider_turn(2, 0, -1);
    run(blocks_of(BAR120 + BAR120 / 2) - 2 * PASS_BLOCKS);
    CHECK(count(0, 1) == 64 && count(2, 1) == 64, "four bars without duplicates or missing steps");
    for (int i = 0; i < 64; i++) {
        uint32_t at = at_of(T(i, 16));
        CHECK(has_on(0, cycle[0][i % 16].note, at), "cycle 46 repeats at the original rate");
        int shifted = i > 24 && i <= 40;
        CHECK(has_on(2, cycle[shifted][i % 16].note, at), "live offset takes effect in the next window");
    }
    CHECK(count(1, 1) == 2 && count(1, 0) == 2, "one hit per two bars");
    for (int i = 2; i < 64; i += 32) {
        want[nwant++] = (tr_t){at_of(T(i, 16)), 1, 36, 114, 1};
        want[nwant++] = (tr_t){at_of(T(i + 1, 16)), 1, 36, 0, 0};
    }
    CHECK(same(1, p0, now), "beat starts at step 2 and lasts one sixteenth");
}

/* Compare the sixteenth-at-a-time scheduler with whole-cycle queries.
 * All six parts share the query workspace, including the live count. */
static void pattern_effects_test(void)
{
    static const char *const code[] = {
        "n(irand(10).seg(16)).scale(\"c:minor\").rib(46,1).bite(4,\"0 0 2 1\")",
        "note(\"60 61 62 63\").inside(2,rev).press().palindrome()",
        "note(\"48 49 50 51\").zoom(.25,.75).linger(.5)",
        "note(60).plyWith(slider(2,1,8,1),x=>x.add(note(2)))",
        "note(36).beat(0,4).clip(.25).echo(3,1/8,.5)",
        "note(\"70*8\").clip(.5).swing(4)"
    };
    sp_error e;
    uint32_t tree = 0;
    fresh();
    for (uint32_t t = 0; t < NTRK; t++) {
        if (load(t, code[t], &e)) {
            printf("FAIL effects T%u: %s\n", t + 1, e.msg);
            fails++;
            return;
        }
        tree += sp__tree_used(&spt_part[t]);
    }
    spt_slider_turn(3, 0, 2);
    sp__scratch_peak_reset();
    sp__visit_peak_reset();
    run(PASS_BLOCKS);
    play();
    run(blocks_of(2 * BAR120) + 2);
    printf("effects: tree %u, playback scratch %u, visits %u, depth %u\n",
           tree, sp__scratch_peak(), sp__visit_peak(), sp__depth_peak());
    CHECK(has_on(0, 51, p0) && has_on(0, 51, at_of(T(1, 4))), "bite repeats the first ANGLE slice");
    CHECK(has_on(1, 61, at_of(T(1, 8))), "press follows the inside reversal");
    CHECK(has_on(2, 49, p0) && has_on(2, 49, at_of(T(1, 2))), "linger repeats the zoomed fragment");
    CHECK(has_on(3, 66, at_of(T(3, 4))), "the live plyWith count selects four notes");
    CHECK(has_on(4, 36, at_of(T(1, 8))), "echo adds a delayed note");
    CHECK(has_on(5, 70, at_of(T(1, 6))), "swing delays alternate eighths");
    for (uint32_t t = 0; t < NTRK; t++) {
        nwant = 0;
        want_events(t, &spt_part[t], T(0, 1), T(3, 1), SPT_NONE, now);
        CHECK(same(t, p0, now), "effects play the whole-cycle events in small windows");
    }
#ifdef STRUDEL_DEVICE
    /* The panel preflights one cycle with the real event and scratch caps. */
    const char *edge = "note(60).echo(16,0,1)";
    const char *dense = "note(\"60,64,67\").echo(6,0,1)";
    const char *burst = "note(\"60*64\").echo(16,0,1).echo(16,0,1)";
    CHECK(spt_try_load(0, edge, text_len(edge), &e, 1) == 0, "sixteen hits fit in one playback window");
    CHECK(spt_try_load(0, dense, text_len(dense), &e, 1) < 0 && has(e.msg, "more events than max"),
          "eighteen hits exceed the event limit");
    CHECK(spt_try_load(0, burst, text_len(burst), &e, 1) < 0 && has(e.msg, "scratch pool"),
          "an oversized echo stack reports scratch exhaustion");
    CHECK(code_is(0, edge), "failed preflight keeps the previous pattern");
#endif
}

/* 120 -> 90 BPM in bar 3, 64 samples after its start (a block start, 176448 samples from PLAY): 32 samples into
 * Felucca's step 1 (its step 0 counts from the end of PLAY's block), as its steps and the click keep them; the bar
 * at 90 BPM, 117600 samples, from 176384 (tempo_follow_test: many more) */
static void tempo_test(void)
{
    sp_error e;
    fresh();
    CHECK(load(0, "n(\"0 2 4 7\")", &e) == 0, "loads");
    run(PASS_BLOCKS);
    play();
    run(176448u / CTL);
    CHECK(now - p0 == 176448u, "(at the change)");
    song.g[G_BPM] = 90;
    seg[1] = (seg_t){T(2, 1), 176384u, 117600u};
    nseg = 2;
    run(blocks_of(3u * 117600u) + 2u);
    want_events(0, &spt_part[0], T(0, 1), T(6, 1), SPT_NONE, now);
    CHECK(nwant == 2u * 20u + 1u && same(0, p0, now), "120 -> 90 BPM at bar 3: the old tempo before, the new after, "
          "none lost or doubled");
}

/* the external clock: Start, blocks with no pulse yet (n 0: nothing moves), then 24 pulses a beat at 120 BPM as
 * midi_clock.c takes them (USB, its arrival ms); every note, in order, 1 to 3 blocks after its time: its pulse goes in
 * at the first block start at or after its time (under a block late), and the note plays 1 or 2 blocks after that
 * block (ext_late_test). (Before the fix of a bar-length change under the external clock, 2 pulses and a note
 * missing were allowed.) */
static void clock_test(void)
{
    static sp_event ev[64];
    sp_error e;
    uint32_t k = 0, q0, i, j, n_on = 0, bad = 0, nexp;
    const uint32_t pulses = 4u * 96u;
    fresh();
    CHECK(load(0, "n(\"0 2 4 7\")", &e) == 0, "loads");
    song.g[G_CLOCK] = 1;                           /* USB */
    run(PASS_BLOCKS);
    midi_enqueue(0x0Fu | 0xFAu << 8, 1);           /* Start */
    run(1);
    CHECK(song.playing, "MIDI Start: playing");
    run(40);                                       /* no pulse yet: midi_clock_advance gives 0 */
    CHECK(ntrc == 0 && spt_c == 0 && spt_s == 0 && spt_win == 0, "blocks with n 0: no note, the cycle stays at 0");
    q0 = now;
    while (k < pulses) {
        while (k < pulses && q0 + (uint64_t)k * 3675u / 4u <= now) {   /* 918.75 samples a pulse */
            fm1_ms = (uint32_t)((uint64_t)now * 1000u / FS);
            midi_enqueue(0x0Fu | 0xF8u << 8, 1);
            k++;
        }
        run(1);
    }
    midi_enqueue(0x0Fu | 0xFCu << 8, 1);           /* Stop */
    run(2);
    CHECK(!song.playing, "MIDI Stop");
    nexp = (uint32_t)sp_query(&spt_part[0], T(0, 1), T(4, 1), ev, 64, &e);
    for (i = j = 0; i < ntrc; i++) {
        if (trc[i].t || !trc[i].on)
            continue;
        n_on++;
        if (j < nexp) {
            uint32_t ideal = q0 + (uint32_t)(ev[j].begin.num * BAR120 / ev[j].begin.den);   /* (external: 4 beats) */
            int32_t d = (int32_t)(trc[i].at - ideal);
            if (trc[i].note != ev[j].note || d < (int32_t)CTL || d >= 3 * (int32_t)CTL) {
                if (!bad)
                    printf("  note %u at %d from its time (want note %u)\n", trc[i].note, d, ev[j].note);
                bad++;
            }
        }
        j++;
    }
    CHECK(!bad && n_on == nexp, "external clock: every note, in order, 1 to 3 blocks after its time");
    CHECK(count(0, 0) == n_on, "every note-off (MIDI Stop releases the last)");
}

/* the external clock from a fresh clock state (G_CLOCK off then on: midi_clock and the measured tempo reset; then
 * MIDI Start), pulses fed at their exact times with their whole-ms arrival as midi_clock.c takes them, the main loop's
 * pass at each of its PASS_BLOCKS phases against the pulses (skip: blocks run first). n("0 2 4 7"): a note on every
 * beat, pulse 24 b. The measured tempo (beat_samples()) changes every few beats, and with it the bar under the
 * external clock: no note may be dropped as late (36121a2: the block before such a change kept its position in
 * samples of the old bar and was compared in the new one, so a note due there was counted late and lost), each in
 * order, in the block after the one its pulse arrives in or the block after that: the pulse's block brings the
 * position to the pulse's place, exactly the note's time (due once the position is past it), and midi_clock moves no
 * samples in a block whose whole-ms time has not changed since the pulse. Returns the notes checked. */
static uint32_t ext_late_run(uint32_t bpm, uint32_t bars, uint32_t skip, int32_t *dmin, int32_t *dmax, uint32_t *bad)
{
    static uint32_t arrive[300 * 4 + 1];
    static const uint8_t NOTE[4] = {48, 50, 52, 55};
    sp_error e;
    uint32_t k = 0, i, b = 0, q0, late0;
    const uint32_t pulses = bars * 96u + 12u;     /* (half a beat on: the last bar's last note too) */
    fresh();
    song.g[G_CLOCK] = 0;
    run(1);
    song.g[G_BPM] = (int16_t)bpm;
    song.g[G_CLOCK] = 1;                           /* USB */
    run(1);
    CHECK(load(0, "n(\"0 2 4 7\")", &e) == 0, "loads");
    late0 = spt_late[0];                           /* (the interrupt's count: since the start of the tests) */
    run(PASS_BLOCKS + skip);
    midi_enqueue(0x0Fu | 0xFAu << 8, 1);           /* Start */
    run(1);
    q0 = now;
    while (k < pulses) {
        uint32_t at = now;
        while (k < pulses && q0 + (uint64_t)k * FS * 60u / (bpm * 24u) <= now) {
            fm1_ms = (uint32_t)((uint64_t)now * 1000u / FS);
            midi_enqueue(0x0Fu | 0xF8u << 8, 1);
            if (k % 24u == 0u && k / 24u <= 4u * bars)
                arrive[k / 24u] = at;
            k++;
        }
        run(1);
    }
    midi_enqueue(0x0Fu | 0xFCu << 8, 1);           /* Stop */
    run(2);
    song.g[G_CLOCK] = 0;
    run(1);
    for (i = 0; i < ntrc; i++) {
        int32_t d;
        if (trc[i].t || !trc[i].on)
            continue;
        if (b > 4u * bars) {
            (*bad)++;
            break;
        }
        d = (int32_t)(trc[i].at - arrive[b]);
        if (trc[i].note != NOTE[b % 4u] || d < (int32_t)CTL || d > 2 * (int32_t)CTL) {
            if (!*bad)
                printf("  %u BPM, skip %u: beat %u: note %u (want %u), %+d samples from its pulse's block\n", bpm, skip,
                       b, trc[i].note, NOTE[b % 4u], d);
            (*bad)++;
        }
        *dmin = d < *dmin ? d : *dmin;
        *dmax = d > *dmax ? d : *dmax;
        b++;
    }
    if (b != 4u * bars + 1u || spt_late[0] != late0 || spt_status(0).dropped) {
        if (!*bad)
            printf("  %u BPM, skip %u: %u notes of %u, %u dropped as late (status %u, \"%s\")\n", bpm, skip, b,
                   4u * bars + 1u, spt_late[0] - late0, spt_status(0).dropped, spt_status(0).msg);
        (*bad)++;
    }
    return b;
}
static void ext_late_test(uint32_t bpm, uint32_t bars, uint32_t phases)
{
    uint32_t skip, bad = 0, n = 0;
    int32_t dmin = 1 << 30, dmax = -(1 << 30);
    char what[200];
    for (skip = 0; skip < phases; skip++)
        n += ext_late_run(bpm, bars, skip, &dmin, &dmax, &bad);
    printf("  external clock %u BPM, %u bars x %u phases: %u notes, %u wrong, %+d..%+d samples from their pulse's "
           "block\n", bpm, bars, phases, n, bad, dmin, dmax);
    snprintf(what, sizeof what, "external clock %u BPM, %u bars, %u phases of the main loop: no note dropped, each in "
             "order 1 or 2 blocks after its pulse's", bpm, bars, phases);
    CHECK(!bad, what);
}

/* the external clock over many bars, pulses fed at their exact times with their ms (whole ms: the measured tempo,
 * beat_samples(), changes every few beats; at 128 and 133 BPM the 6-pulse gap is no whole ms at all): the pattern's
 * downbeat of bar k stays within 2 blocks of the arrival of pulse 96 k, with no drift (9194bf7: 640 samples late after
 * 64 bars at 120 BPM, 1344 after 256 at 133). At 120 BPM also within 3 blocks of a step track's step 1 on the same
 * clock: the step itself sits 0 to 2 blocks ahead of the pulse there, and a downbeat falling on a block's end plays in
 * the next block (9194bf7: 736 samples apart). (At 128 / 133 BPM Felucca's steps drift from the pulses themselves:
 * their 1/16 is a whole number of samples.) */
static void clock_drift_test(uint32_t bpm, uint32_t bars)
{
    static uint32_t arrive[300], down[300], step0[300];
    sp_error e;
    uint32_t k = 0, i, nd = 0, ns = 0, worst = 0, worst_step = 0, prev_idx = 0, bad = 0;
    const uint32_t pulses = bars * 96u + 12u;     /* (half a beat on: the last bar's downbeat too) */
    char what[160];
    fresh();
    song.g[G_BPM] = (int16_t)bpm;
    CHECK(load(0, "n(\"0\")", &e) == 0, "loads");
    trk[2].p[P_SLEN] = 16;
    trk[2].p[P_SDIV] = 2;                          /* 1/16: step 1 on every bar */
    song.g[G_CLOCK] = 1;
    run(PASS_BLOCKS);
    midi_enqueue(0x0Fu | 0xFAu << 8, 1);
    run(1);
    {
        uint32_t q0 = now;
        while (k < pulses) {
            while (k < pulses && q0 + (uint64_t)k * FS * 60u / (bpm * 24u) <= now) {
                fm1_ms = (uint32_t)((uint64_t)now * 1000u / FS);
                midi_enqueue(0x0Fu | 0xF8u << 8, 1);
                if (k % 96u == 0u && k / 96u < 300u)
                    arrive[k / 96u] = now;
                k++;
            }
            run(1);
            if (clk_step == 0 && prev_idx != 0 && ns < 300u)
                step0[ns++] = now - CTL;
            prev_idx = clk_step;
        }
    }
    midi_enqueue(0x0Fu | 0xFCu << 8, 1);
    run(2);
    for (i = 0; i < ntrc; i++)
        if (trc[i].t == 0 && trc[i].on && nd < 300u)
            down[nd++] = trc[i].at;
    for (i = 1; i <= bars && i < nd; i++) {
        uint32_t d = down[i] > arrive[i] ? down[i] - arrive[i] : arrive[i] - down[i];
        worst = d > worst ? d : worst;
        bad += d > 2u * CTL;
        if (bpm == 120u && i < ns + 1u) {
            uint32_t ds = down[i] > step0[i - 1u] ? down[i] - step0[i - 1u] : step0[i - 1u] - down[i];
            worst_step = ds > worst_step ? ds : worst_step;
        }
    }
    if (bad || nd < bars + 1u || worst_step > 3u * CTL)
        printf("  external clock %u BPM, %u bars: %u downbeats, worst %u samples from pulse 96 k (%d at the end), worst "
               "%u from step 1\n", bpm, bars, nd, worst, nd > bars ? (int)(down[bars] - arrive[bars]) : 0, worst_step);
    snprintf(what, sizeof what, "external clock %u BPM, %u bars: every downbeat within 2 blocks of its pulse", bpm, bars);
    CHECK(!bad && nd >= bars + 1u, what);
    if (bpm == 120u)
        CHECK(ns >= bars && worst_step <= 3u * CTL, "external clock 120 BPM: the downbeats within 3 blocks of step 1's");
}

/* the internal clock over many bars: the pattern's downbeat of bar k plays in the block of a 1/16 step track's step 1
 * of bar k, for every k, with no drift. A cycle is Felucca's own bar, 16 x div_samples(1/16) (seq_tick's grid, and
 * the click's), not 4 x beat_samples(): at 120 BPM 88192 samples, not 88200 (7bf3efa: a block behind every 4 bars),
 * at 130 BPM 81408 not 81412, at 133 BPM 79568 not 79576. Exactly: the downbeat at k bars from PLAY's block start
 * plays in the block its time falls in (floor), and seq_tick starts step 1 in the block its time ends (ceil: it adds
 * the block's samples, then steps when they reach the step's length). At 120 and 130 BPM a bar is a whole number of
 * blocks, so every downbeat is in step 1's block; at 133 BPM it is 2486.5 blocks, so on odd bars the downbeat is
 * in the block before step 1's (half a block early on Felucca's own rounding), never further. */
static void internal_drift_test(uint32_t bpm, uint32_t bars)
{
    static uint32_t down[300], step0[300];
    sp_error e;
    uint32_t i, nd = 0, ns = 0, prev_idx = 0, bad = 0, first = 0, same_block = 0;
    const uint32_t bar = 16u * (FS * 60u / bpm / 4u);
    int32_t worst = 0;
    char what[200];
    fresh();
    song.g[G_BPM] = (int16_t)bpm;
    CHECK(load(0, "n(\"0\")", &e) == 0, "loads");
    trk[2].p[P_SLEN] = 16;
    trk[2].p[P_SDIV] = 2;                          /* 1/16: step 1 on every bar */
    run(PASS_BLOCKS);
    play();
    run(1);
    step0[ns++] = p0;                              /* (bar 0's step 1: PLAY's block) */
    prev_idx = clk_step;
    while (ns <= bars && now - p0 < (bars + 1u) * bar) {
        run(1);
        if (clk_step == 0 && prev_idx != 0 && ns < 300u)
            step0[ns++] = now - CTL;
        prev_idx = clk_step;
    }
    run(2);
    for (i = 0; i < ntrc; i++)
        if (trc[i].t == 0 && trc[i].on && nd < 300u)
            down[nd++] = trc[i].at;
    for (i = 0; i <= bars && i < nd; i++) {
        uint64_t at = (uint64_t)i * bar;
        uint32_t want_down = p0 + (uint32_t)(at / CTL * CTL), want_step = p0 + (uint32_t)((at + CTL - 1u) / CTL * CTL);
        int32_t d = (int32_t)(down[i] - step0[i]);
        if ((down[i] != want_down || step0[i] != want_step) && !bad)
            first = i;
        bad += down[i] != want_down || step0[i] != want_step;
        same_block += d == 0;
        worst = (d < 0 ? -d : d) > (worst < 0 ? -worst : worst) ? d : worst;
    }
    if (bad || nd < bars + 1u || (bar % CTL == 0u && same_block != bars + 1u))
        printf("  internal clock %u BPM, %u bars: %u downbeats, %u off their block (first: bar %u), %u in step 1's "
               "block, worst %+d samples from it\n", bpm, bars, nd, bad, first, same_block, worst);
    snprintf(what, sizeof what, "internal clock %u BPM, %u bars: every downbeat in its block, %s", bpm, bars,
             bar % CTL ? "in step 1's or the one before (a bar is 2486.5 blocks)" : "step 1's");
    CHECK(!bad && nd >= bars + 1u && (bar % CTL || same_block == bars + 1u) && worst >= -(int32_t)CTL && worst <= 0, what);
}

/* A tempo change on the internal clock while playing (the tempo encoder, tap tempo, the editor's parameter set, a GLO
 * layer put back: all write song.g[G_BPM], which spt_advance reads each block through spt_bar()): the pattern goes on
 * from Felucca's own step position, as the step tracks and the click do (seq_tick and click_tick keep the samples into
 * the 1/16 step and compare them with the new step's length), not from its fraction of the bar (4f096fa: a fixed
 * offset from the steps and the click until the next PLAY, -1216 samples after an encoder sweep 120 -> 90). Three
 * pattern tracks (n("0"); thirds, off the 1/16 grid; n("0 2 4 7").late(0.1)) next to a 1/16 step track (track 3) and
 * the click; the tempo changes before block `at` of PLAY's (PLAY's is 0), with TF_RESTART a restart (GLO + PLAY) in
 * the same block. Checked: the position spt_lag behind spt_s + spt_owe is the click's, every block; every bar's
 * downbeat in the block of step 1 and of the click's first beat, from PLAY on through every change (a bar of no
 * whole number of blocks: that block or the one before, Ruling Y; while the position catches up after a big jump,
 * spt_owe > 0: after step 1, never dropped); a catch-up over at most 4 main-loop passes; from the first bar line after
 * the last change's block and its catch-up, each note on and off in the block its time falls in, its time step 1's
 * block + its fraction of the new bar (a whole-block bar); every note of every cycle once and in order, none
 * dropped as late or skipped (ea5cee2: a jump of 2.8 x or more late in a step dropped notes, past 5 windows with no
 * count); at most one note sounding a track (none left hanging); the window (spt_win) never back. */
typedef struct { uint32_t at, bpm; } tchg_t;
#define TF_RESTART 0x10000u
#define TF_BARS 40u
static const char *const TF_CODE[3] = {"n(\"0\")", "n(\"0 1 2\")", "n(\"0 2 4 7\").late(0.1)"};
static const uint8_t TF_TRK[3] = {0, 1, 3};
static uint32_t tf_runs, tf_bad, tf_catch;         /* tf_catch: the longest catch-up, in blocks */
static int32_t tf_lo = 1 << 30, tf_hi = -(1 << 30);   /* downbeat - step 1 over the bars after the last change */
static int has_off(uint32_t t, uint32_t note, uint32_t at)
{
    uint32_t i;
    for (i = 0; i < ntrc; i++)
        if (trc[i].t == t && !trc[i].on && trc[i].note == note && trc[i].at == at)
            return 1;
    return 0;
}
static void tf_run(const char *name, uint32_t bpm0, const tchg_t *chg, uint32_t nchg)
{
    static uint32_t step1[TF_BARS], click1[TF_BARS], down[TF_BARS];
    static uint8_t owing[TF_BARS], half[TF_BARS];
    static sp_event ev[32];
    sp_error e;
    uint32_t ns = 0, nc = 0, nd = 0, i, j, k, b, end, win = 0, back = 0, prev_idx, prev_clk, late0[3], s0;
    uint32_t bad_down = 0, bad_note = 0, bad_order = 0, bad_hang = 0, bad_pos = 0, first_down = 0, stop_at, settled = 0;
    uint32_t caught, run_owe = 0, most_owe = 0, r0 = 0, rs_at = 0, Lbar;
    const uint32_t bpm = chg[nchg - 1u].bpm & 0xFFFFu, Lf = 16u * (FS * 60u / bpm / 4u), whole = Lf % CTL == 0u;
    int32_t lo = 1 << 30, hi = -(1 << 30);
    char what[240];
    fresh();
    song.g[G_BPM] = (int16_t)bpm0;
    for (j = 0; j < 3u; j++) {
        CHECK(load(TF_TRK[j], TF_CODE[j], &e) == 0, "loads");
        late0[j] = spt_late[TF_TRK[j]];
    }
    trk[2].p[P_SLEN] = 16;
    trk[2].p[P_SDIV] = 2;                          /* 1/16: step 1 on every bar */
    run(PASS_BLOCKS);
    play();
    run(1);
    owing[ns] = half[ns] = 0;
    step1[ns++] = click1[nc++] = p0;               /* (bar 0: PLAY's block) */
    Lbar = spt_L;
    prev_idx = clk_step;
    prev_clk = clk_step;
    caught = p0 + chg[nchg - 1u].at * CTL;          /* (then: past the last block owing) */
    end = chg[nchg - 1u].at + 6u * Lf / CTL + 8u;  /* 6 bars at the last tempo */
    for (b = 1, i = 0; b < end; b++) {
        uint32_t rs = 0;
        while (i < nchg && chg[i].at == b) {
            song.g[G_BPM] = (int16_t)(chg[i].bpm & 0xFFFFu);
            if (chg[i++].bpm & TF_RESTART) {
                transport_req = 3;                 /* (a restart: GLO + PLAY) */
                rs = 1;
            }
        }
        run(1);
        back += spt_win < win && !rs;
        win = spt_win;
        {                                          /* the position: spt_lag behind spt_s + spt_owe is the click's */
            int64_t at = (int64_t)spt_s + spt_owe - spt_lag;
            at = at < 0 ? at + spt_L : at >= (int64_t)spt_L ? at - spt_L : at;
            bad_pos += (uint32_t)at != clk_step * (spt_L / 16u) + clk_pos;
        }
        run_owe = spt_owe > 0 ? run_owe + 1u : 0u;
        most_owe = run_owe > most_owe ? run_owe : most_owe;
        if (spt_owe && now > caught)
            caught = now;
        if (rs) {                                  /* (step 1 and the click's first beat again, in this block) */
            r0 = ns;
            rs_at = now - CTL;
        }
        /* (a new bar: the step back to a lower one, also past step 1 in a block, as a faster tempo bursts steps) */
        if (ns < TF_BARS && (clk_step < prev_idx || rs)) {
            owing[ns] = spt_owe > 0;
            half[ns] = (Lbar | spt_L) % CTL != 0u;   /* (a bar of no whole number of blocks: Ruling Y) */
            Lbar = spt_L;
            step1[ns++] = now - CTL;
        }
        if (nc < TF_BARS && (clk_step < prev_clk || rs))
            click1[nc++] = now - CTL;
        prev_idx = clk_step;
        prev_clk = clk_step;
    }
    for (j = 0; j < 3u; j++) {                     /* nothing left sounding but the note playing */
        uint32_t t = TF_TRK[j];
        bad_hang += count(t, 1) - count(t, 0) > 1u || spt_nq[t] > 1u;
    }
    stop_at = now;
    transport_req = 2;
    run(2);
    for (i = 0; i < ntrc; i++)
        if (trc[i].t == 0 && trc[i].on && nd < TF_BARS)
            down[nd++] = trc[i].at;
    /* every downbeat: in step 1's block and the click's (Ruling Y: or the block before; catching up: after) */
    for (i = 0; i < ns; i++) {
        int32_t d = i < nd ? (int32_t)(down[i] - step1[i]) : 1 << 30;
        int ok = i < nd && i < nc && click1[i] == step1[i] &&
                 (d == 0 || (half[i] && d == -(int32_t)CTL) ||
                  (owing[i] && d > 0 && d <= (int32_t)(4u * PASS_BLOCKS * CTL)));
        if (!ok && !bad_down)
            first_down = i;
        bad_down += !ok;
        if (step1[i] > caught && i < nd) {
            settled++;
            lo = d < lo ? d : lo;
            hi = d > hi ? d : hi;
        }
    }
    bad_down += nd != ns || nc != ns;
    /* from the first bar line after the last change and its catch-up: each note on and off in its block of the new
     * bar (whole-block bars) */
    for (s0 = 0; s0 < ns && step1[s0] <= caught; s0++)   /* (a bar line the change passed: its step 1, and the */
        ;                                                 /* downbeat, fire in the change's block, the rest before) */
    for (j = 0; whole && j < 3u; j++) {
        uint32_t t = TF_TRK[j], c, n_on = 0, want_on = 0;
        int n;
        for (c = s0; c < ns && step1[c] + Lf <= stop_at; c++) {
            uint32_t cy = c - r0;                  /* (the pattern's cycle: from the restart, if any) */
            n = sp_query(&spt_part[t], T(cy, 1), T(cy + 1, 1), ev, 32, &e);
            for (k = 0; n > 0 && k < (uint32_t)n; k++) {
                const sp_time *x = &ev[k].begin, *y = &ev[k].end;   /* (from the cycle's start, at Lf) */
                uint64_t on = (uint64_t)(x->num - (int64_t)cy * x->den) * Lf / (uint64_t)x->den;
                uint64_t off = (uint64_t)(y->num - (int64_t)cy * y->den) * Lf / (uint64_t)y->den;
                if (before(ev[k].begin, T(cy, 1)))
                    continue;
                want_on++;
                if (!has_on(t, ev[k].note, step1[c] + (uint32_t)(on / CTL * CTL)) ||
                    (step1[c] + off < stop_at && !has_off(t, ev[k].note, step1[c] + (uint32_t)(off / CTL * CTL)))) {
                    if (!bad_note)
                        printf("  %s: track %u cycle %u note %u: not at %u (on) / %u (off) blocks after step 1's\n",
                               name, t + 1u, cy, ev[k].note, (uint32_t)(on / CTL), (uint32_t)(off / CTL));
                    bad_note++;
                }
            }
        }
        for (i = 0; i < ntrc; i++)
            n_on += trc[i].t == t && trc[i].on && s0 < ns && trc[i].at >= step1[s0] && c < ns && trc[i].at < step1[c];
        bad_note += c < ns && n_on != want_on;     /* (none more: none doubled) */
    }
    /* every note of every cycle once, in order (from the restart again); none dropped or skipped; every off */
    for (j = 0; j < 3u; j++) {
        uint32_t t = TF_TRK[j], m = 0, q = 0, again = r0 == 0;
        int n = sp_query(&spt_part[t], T(0, 1), T(1, 1), ev, 32, &e);
        uint8_t pat[8];
        for (k = 0; n > 0 && k < (uint32_t)n; k++)
            if (!before(ev[k].begin, T(0, 1)) && m < 8u)
                pat[m++] = ev[k].note;
        for (i = 0; i < ntrc; i++)
            if (trc[i].t == t && trc[i].on) {
                if (!again && trc[i].at >= rs_at) {
                    again = 1;
                    q = 0;
                }
                bad_order += !m || trc[i].note != pat[q++ % m];
            }
        bad_order += q < m * (ns - r0 - 1u) || spt_late[t] != late0[j] || spt_status(t).dropped;
        bad_hang += count(t, 1) != count(t, 0);
    }
    tf_runs++;
    tf_catch = most_owe > tf_catch ? most_owe : tf_catch;
    bad_down += most_owe > 4u * PASS_BLOCKS;
    tf_bad += bad_down || bad_note || bad_order || bad_hang || bad_pos || back || settled < 4u;
    tf_lo = lo < tf_lo ? lo : tf_lo;
    tf_hi = hi > tf_hi ? hi : tf_hi;
    if (bad_down || bad_note || bad_order || bad_hang || bad_pos || back || settled < 4u)
        printf("  %s: %u bars, %u downbeats, %u clicks; %u off step 1's block (first: bar %u, %+d), after the change "
               "%+d..%+d samples over %u bars; notes %u wrong, order %u, hanging %u, off the click's position %u, "
               "window back %u, catch-up %u blocks; dropped %u %u %u\n", name, ns, nd, nc, bad_down, first_down,
               first_down < nd ? (int)(down[first_down] - step1[first_down]) : 0, lo, hi, settled, bad_note, bad_order,
               bad_hang, bad_pos, back, most_owe, spt_status(0).dropped, spt_status(1).dropped, spt_status(3).dropped);
    snprintf(what, sizeof what, "%s: every downbeat in step 1's and the click's block, %u bars after it; each note "
             "in its block of the new bar, once, in order; no off lost", name, settled);
    CHECK(!bad_down && !bad_note && !bad_order && !bad_hang && !bad_pos && !back && settled >= 4u, what);
}
/* one change at `at` blocks into bar 3 (cycle 2) */
static void tf_jump(const char *name, uint32_t bpm0, uint32_t bpm, uint32_t at)
{
    const uint32_t L0 = 16u * (FS * 60u / bpm0 / 4u);
    tchg_t c = {(2u * L0 + CTL - 1u) / CTL + at, bpm};
    char what[120];
    snprintf(what, sizeof what, "%u -> %u BPM %s", bpm0, bpm, name);
    tf_run(what, bpm0, &c, 1);
}
/* .. pct % into step `step` (1..16) of bar 3 */
static void tf_jump_in(uint32_t bpm0, uint32_t bpm, uint32_t step, uint32_t pct)
{
    const uint32_t p = FS * 60u / bpm0 / 4u;
    char what[60];
    snprintf(what, sizeof what, "%u%% into step %u", pct, step);
    tf_jump(what, bpm0, bpm, ((step - 1u) * p + pct * p / 100u) / CTL);
}
/* the tempo encoder: 1 BPM a detent, one every `every` blocks from 2000 blocks after PLAY */
static void tf_sweep(uint32_t bpm0, uint32_t bpm, uint32_t every)
{
    static tchg_t c[256];
    uint32_t n = 0, v = bpm0;
    char what[120];
    while (v != bpm && n < 256u) {
        v = bpm > v ? v + 1u : v - 1u;
        c[n] = (tchg_t){2000u + n * every, v};
        n++;
    }
    snprintf(what, sizeof what, "%u -> %u BPM, a detent every %u blocks", bpm0, bpm, every);
    tf_run(what, bpm0, c, n);
}
static void tempo_follow_test(void)
{
    const uint32_t p120 = FS * 60u / 120u / 4u;    /* 5512: a 1/16 step at 120 BPM */
    static const uint32_t to[2] = {90, 150};
    static const uint32_t at50[4] = {3, 6, 10, 14};
    uint32_t k;
    for (k = 0; k < 2u; k++) {
        tf_jump("on the bar line", 120, to[k], 0);   /* (the pattern's cycle begun, Felucca's step 16 not ended) */
        tf_jump("on a step edge (step 9)", 120, to[k], 8u * p120 / CTL + 1u);
        tf_jump("mid-step (step 6)", 120, to[k], 11u * p120 / 2u / CTL);
        tf_jump("in the last step", 120, to[k], 63u * p120 / 4u / CTL);
        tf_jump("in the bar's last block", 120, to[k], 16u * p120 / CTL - 1u);
    }
    tf_jump("mid-step (step 6)", 120, 240, 11u * p120 / 2u / CTL);
    tf_jump("on the bar line", 120, 45, 0);
    tf_jump("in the last step", 120, 45, 63u * p120 / 4u / CTL);
    /* big jumps late in a step (tap tempo, a GLO layer put back, the editor): up to 5 windows at once */
    tf_jump_in(45, 240, 5, 95);
    tf_jump_in(80, 240, 16, 99);
    tf_jump_in(80, 240, 14, 99);
    for (k = 0; k < 4u; k++)
        tf_jump_in(50, 240, at50[k], 99);
    tf_jump_in(61, 240, 3, 99);
    tf_jump_in(70, 240, 14, 99);
    tf_jump_in(40, 240, 16, 99);
    tf_jump_in(40, 240, 8, 99);
    /* into a tempo whose bar is no whole number of blocks (Ruling Y) */
    tf_jump("mid-step (step 6)", 120, 133, 11u * p120 / 2u / CTL);
    tf_jump("in the last step", 120, 131, 63u * p120 / 4u / CTL);
    tf_sweep(150, 133, 97);
    tf_sweep(120, 90, 97);
    tf_sweep(120, 90, 331);
    tf_sweep(120, 150, 97);
    tf_sweep(90, 120, 53);
    {                                              /* a restart in the change's block */
        tchg_t c = {2u * 2756u + 900u, 90u | TF_RESTART};
        tf_run("120 -> 90 BPM with a restart in the same block", 120, &c, 1);
    }
    {                                              /* a new tempo every block for 300 blocks, 40..240, then 90 */
        static tchg_t c[301];
        uint32_t i, x = 12345u;
        for (i = 0; i < 300u; i++) {
            x = x * 1103515245u + 12345u;
            c[i] = (tchg_t){5000u + i, 40u + (x >> 16) % 201u};
        }
        c[300] = (tchg_t){5300u, 90u};
        tf_run("40..240 BPM every block, then 90", 120, c, 301);
    }
    printf("  internal tempo changes: %u runs, %u wrong; downbeat - step 1 after the last change %+d..%+d samples; "
           "the longest catch-up %u blocks\n", tf_runs, tf_bad, tf_lo, tf_hi, tf_catch);
}

/* STOP mid-note releases it; PLAY again is cycle 0; a restart (GLO + PLAY) releases and plays cycle 0's downbeat
 * in its own block */
static void transport_test(void)
{
    static uint64_t ref_tree[SP_TREE_BYTES/8];
    static sp_part ref = {.tree=(uint8_t *)ref_tree};
    sp_error e;
    uint32_t stop_at, p1, r, ons;
    fresh();
    CHECK(load(0, "n(\"0 2 4 7\")", &e) == 0, "loads");
    compile_ref(&ref, "n(\"0 2 4 7\")", 0);
    run(PASS_BLOCKS);
    play();
    run(blocks_of(BAR120 * 11u / 10u));            /* 1.1 cycles: n 0 of bar 2 sounding */
    stop_at = now;
    transport_req = 2;
    run(1);
    want_events(0, &ref, T(0, 1), T(3, 1), stop_at, now);
    CHECK(same(0, p0, now), "STOP: the sounding note's off in the stop's block, nothing after");
    CHECK(count(0, 1) == count(0, 0), "every on has its off");
    ons = count(0, 1);
    run(5u * PASS_BLOCKS);
    CHECK(ons == 5u && count(0, 1) == ons, "stopped: nothing");
    p1 = now;
    play();
    nwant = 0;
    run(blocks_of(BAR120 * 3u / 5u));              /* 0.6 cycles */
    r = now;
    transport_req = 3;                             /* restart */
    run(1);
    want_events(0, &ref, T(0, 1), T(2, 1), r, now);
    p0 = r;
    run(blocks_of(BAR120) + 1u);
    want_events(0, &ref, T(0, 1), T(2, 1), SPT_NONE, now);
    p0 = p1;
    CHECK(same(0, p1, now), "PLAY again: cycle 0; a restart releases and plays from cycle 0");
    CHECK(has_on(0, 48, p1) && has_on(0, 48, r), "both downbeats in their own block");
}

/* a re-upload in bar 2 (1.3 cycles, window 20): the old code to the next window (21: 1.3125), its sounding note
 * released there; the new code from there on in the same cycle count ("<0 5>": 5 in odd cycles) */
static void reupload_test(void)
{
    static uint64_t old_p_tree[SP_TREE_BYTES/8];
    static sp_part old_p = {.tree=(uint8_t *)old_p_tree};
    static uint64_t new_p_tree[SP_TREE_BYTES/8];
    static sp_part new_p = {.tree=(uint8_t *)new_p_tree};
    sp_error e;
    uint32_t cut;
    fresh();
    CHECK(load(0, "n(\"0 2 4 7\")", &e) == 0, "loads");
    compile_ref(&old_p, "n(\"0 2 4 7\")", 0);
    compile_ref(&new_p, "n(\"<0 5> 7\")", 0);
    run(PASS_BLOCKS);
    play();
    run(BAR120 * 13u / 10u / CTL);
    CHECK(spt_win == 20u, "(in window 20)");
    CHECK(load(0, "n(\"<0 5> 7\")", &e) == 0, "re-upload while playing");
    run(blocks_of(4u * BAR120 - (now - p0)) + 1u);
    cut = at_of(T(21, 16));
    want_events(0, &old_p, T(0, 1), T(21, 16), cut, now);
    want_events(0, &new_p, T(21, 16), T(5, 1), SPT_NONE, now);
    CHECK(same(0, p0, now), "re-upload: old notes to the next window (released there), the new code after it");
    CHECK(has_on(0, 53, at_of(T(3, 1))) && !has_on(0, 48, at_of(T(3, 1))), "the cycle count goes on (not from 0)");
    CHECK(spt_status(0).msg[0] == 0 && spt_status(0).dropped == 0, "nothing dropped");
}

/* overlapping notes: every off arrives (clip(2): two at a time; clip(8): eight) */
static void overlap_test(void)
{
    static const char *const CODE[2] = {"note(\"c3 e3 g3 b3 d4 f4\").clip(2)", "note(\"c3 e3 g3 b3 d4 f4\").clip(8)"};
    static uint64_t ref_tree[SP_TREE_BYTES/8];
    static sp_part ref = {.tree=(uint8_t *)ref_tree};
    sp_error e;
    uint32_t k, i, stop_at;
    for (k = 0; k < 2u; k++) {
        int sounding = 0, most = 0;
        fresh();
        CHECK(load(0, CODE[k], &e) == 0, "loads");
        compile_ref(&ref, CODE[k], 0);
        run(PASS_BLOCKS);
        play();
        run(blocks_of(3u * BAR120));
        stop_at = now;
        transport_req = 2;
        run(2);
        want_events(0, &ref, T(0, 1), T(4, 1), stop_at, now);
        CHECK(same(0, p0, now), k ? "clip(8): every on and off" : "clip(2): every on and off");
        for (i = 0; i < ntrc; i++) {
            sounding += trc[i].on ? 1 : -1;
            most = sounding > most ? sounding : most;
        }
        CHECK(sounding == 0 && most >= (k ? 6 : 2), k ? "clip(8): 6+ sounding at once, all released" :
              "clip(2): overlapping, all released");
    }
}

/* the main loop stalled for 200 ms at 240 BPM (more than its lookahead): no note late, the lost ones counted */
static void stall_test(void)
{
    static uint64_t ref_tree[SP_TREE_BYTES/8];
    static sp_part ref = {.tree=(uint8_t *)ref_tree};
    const char *code = "n(\"0 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15\")";
    sp_error e;
    spt_stat st;
    uint32_t i, j, n, ons = 0, stop_at;
    int extra = 0;
    fresh();
    song.g[G_BPM] = 240;
    CHECK(load(0, code, &e) == 0, "loads");
    compile_ref(&ref, code, 0);
    run(PASS_BLOCKS);
    play();
    run(blocks_of(44100u) + 5u);
    stall = 1;
    run(blocks_of(FS / 5u));                       /* 200 ms */
    stall = 0;
    run(blocks_of(44100u));
    stop_at = now;
    transport_req = 2;
    run(1);
    st = spt_status(0);
    want_events(0, &ref, T(0, 1), T(4, 1), stop_at, now);
    n = traced(0, p0, now);
    for (i = 0, j = 0; i < n; i++) {               /* got is a part of want (sorted): nothing late or extra */
        while (j < nwant && tr_cmp(&want[j], &got[i]) < 0)
            j++;
        if (j == nwant || tr_cmp(&want[j], &got[i])) {
            if (!extra)
                show("not wanted (late?)", &got[i]);
            extra++;
        } else
            j++;
        ons += got[i].on;
    }
    for (i = 0, j = 0; i < nwant; i++)
        j += want[i].on;
    printf("  stalled 200 ms at 240 BPM: %u of %u notes played, dropped %u, \"%s\"\n", ons, j, st.dropped, st.msg);
    CHECK(!extra, "no note late (each in its own block), no burst");
    CHECK(st.dropped > 0 && st.dropped == j - ons && st.msg[0], "the notes not played are the dropped count; message set");
    CHECK(count(0, 1) == count(0, 0), "every played note has its off");
}

/* a query error (300 events in a window): that cycle silent, the track goes on, the message set */
static void query_error_test(void)
{
    sp_error e;
    spt_stat st;
    fresh();
    CHECK(load(0, "n(\"<0 0*4800>\")", &e) == 0, "loads");
    run(PASS_BLOCKS);
    play();
    run(blocks_of(3u * BAR120) + 1u);
    st = spt_status(0);
    printf("  query error: \"%s\"\n", st.msg);
    nwant = 0;
    want[nwant++] = (tr_t){at_of(T(0, 1)), 0, 48, 114, 1};
    want[nwant++] = (tr_t){at_of(T(1, 1)), 0, 48, 0, 0};
    want[nwant++] = (tr_t){at_of(T(2, 1)), 0, 48, 114, 1};
    want[nwant++] = (tr_t){at_of(T(3, 1)), 0, 48, 0, 0};
    CHECK(same(0, p0, now), "cycle 1 (4800 notes) silent, cycles 0 and 2 play");
    CHECK(st.msg[0] != 0, "the query's message");
#ifdef STRUDEL_DEVICE
    /* A 300-event window fits the device scratch space. Playback still
     * rejects it at the output limit, before publishing any partial list. */
    sp_event events[300];
    CHECK(has(st.msg, "more events than max"), "dense window reaches the playback event limit");
    CHECK(sp_query(&spt_part[0], T(1, 1), T(17, 16), events, 300, &e) == 300,
          "the 32 KiB workspace can evaluate all 300 events in one window");
#endif
}

/* n("0 1 2") on SCALE MAJ, SCALE MIN in bar 2: bar 3 plays C D Eb */
static void scale_play_test(void)
{
    sp_error e;
    fresh();
    trk[0].p[P_SCALE] = 1;                         /* MAJ */
    CHECK(load(0, "n(\"0 1 2\")", &e) == 0, "loads");
    run(PASS_BLOCKS);
    play();
    run(blocks_of(BAR120 * 5u / 4u));
    trk[0].p[P_SCALE] = 2;                         /* MIN */
    run(blocks_of(BAR120 * 7u / 4u) + 1u);
    CHECK(has_on(0, 48, at_of(T(0, 1))) && has_on(0, 50, at_of(T(1, 3))) && has_on(0, 52, at_of(T(2, 3))),
          "bar 1 in C major: C D E");
    CHECK(has_on(0, 48, at_of(T(2, 1))) && has_on(0, 50, at_of(T(7, 3))) && has_on(0, 51, at_of(T(8, 3))),
          "bar 3 after SCALE MIN: C D Eb");
}

/* mute: none; another track soloed: silent (as steps: the perform layer mutes it); DRUM: the notes as keys */
static void mix_test(void)
{
    sp_error e;
    int64_t alone, soloed;
    uint32_t i, drum_on = 0;
    fresh();
    trk[0].p[P_CHOR] = trk[0].p[P_DLY] = trk[0].p[P_REV] = 0;   /* (no send tails) */
    trk[0].p[P_MUTE] = 1;
    CHECK(load(0, "n(\"0 2 4 7\")", &e) == 0, "loads");
    run(PASS_BLOCKS);
    play();
    run(blocks_of(BAR120));
    CHECK(count(0, 1) == 0 && count(0, 0) == 0, "a muted pattern track: no note");
    trk[0].p[P_MUTE] = 0;
    run(blocks_of(BAR120));
    CHECK(count(0, 1) > 0, "unmuted: its notes");
    energy = 0;
    run(blocks_of(BAR120));
    alone = energy;
    perf_solo = 1u << 1;                           /* track 2 soloed (GLO: F#3 .. held) */
    run(blocks_of(BAR120 / 4u));
    energy = 0;
    run(blocks_of(BAR120));
    soloed = energy;
    printf("  level of a bar: alone %lld, track 2 soloed %lld\n", (long long)alone, (long long)soloed);
    CHECK(alone > 0 && soloed * 1000 < alone, "another track soloed: the pattern track silent");

    fresh();
    host_drums(&trk[0]);
    run(4);
    CHECK(load(0, "note(\"c2 d2 c2 d2\")", &e) == 0, "loads");
    run(PASS_BLOCKS);
    play();
    energy = 0;
    for (i = 0; i < blocks_of(BAR120); i++) {
        uint32_t v;
        run(1);
        for (v = 0; v < NVOICE; v++)
            drum_on |= trk[0].v[v].active && (trk[0].v[v].note == 36 || trk[0].v[v].note == 38);
    }
    printf("  DRUM: %u notes, a voice on C2 / D2 %u, level %lld\n", count(0, 1), drum_on, (long long)energy);
    CHECK(count(0, 1) >= 4u && drum_on && energy > 0, "a DRUM track: the notes as keys (C2 kick, D2 snare) sound");
}

/* keys on a pattern track sound over it; REC armed on it records nothing (on a step track the same keys do) */
static void keys_test(void)
{
    sp_error e;
    uint32_t i, steps = 0;
    fresh();
    CHECK(load(0, "n(\"0\")", &e) == 0, "loads");
    song.sel = 0;
    song.rec = 1u;                                 /* track 1 armed */
    run(PASS_BLOCKS);
    play();
    run(blocks_of(BAR120 / 4u));
    fm1_in.notes = 1u << 7;                        /* C4 */
    run(blocks_of(BAR120 / 4u));
    CHECK(trs_held(&trk[0], 60) && trs_held(&trk[0], 48), "a key (C4) sounds over the pattern (C3)");
    fm1_in.notes = 0;
    run(blocks_of(BAR120));
    for (i = 0; i < NSTEP; i++)
        steps += trk[0].step[i].n;
    CHECK(steps == 0, "REC armed on a pattern track: no step recorded");
    spt_clear(0);
    run(blocks_of(BAR120 / 4u));
    fm1_in.notes = 1u << 7;
    run(blocks_of(BAR120 / 8u));
    fm1_in.notes = 0;
    run(4);
    for (i = 0; i < NSTEP; i++)
        steps += trk[0].step[i].n;
    CHECK(steps == 1, "(cleared: the same key records a step)");
}

/* a pattern track's steps stay underneath, silent (STEP PREVIEW too); clearing the pattern keeps the steps silent */
static void steps_test(void)
{
    sp_error e;
    uint32_t i, step_heard = 0, pat_heard = 0;
    const uint8_t c5 = 72;
    fresh();
    for (i = 0; i < 16u; i++)
        put_step(&trk[0], i, 1, &c5, ST_NOTE, 0);
    CHECK(load(0, "n(\"0\")", &e) == 0, "loads");
    run(PASS_BLOCKS);
    aud_req = (uint16_t)(3u << 8 | 1u);           /* STEP PREVIEW of step 4, stopped */
    run(blocks_of(BAR120 / 8u));
    step_heard |= trs_held(&trk[0], 72);
    play();
    for (i = 0; i < blocks_of(BAR120); i++) {
        run(1);
        step_heard |= trs_held(&trk[0], 72);
        pat_heard |= trs_held(&trk[0], 48);
    }
    CHECK(pat_heard && !step_heard, "a pattern track: its pattern sounds, its steps (and their preview) do not");
    spt_clear(0);
    run(blocks_of(BAR120 / 2u));
    CHECK(!trs_held(&trk[0], 72) && trk[0].step[0].n == 1u, "cleared: the stored steps remain silent");
}

/* Stored song sections A and B cannot interrupt Strudel playback */
static void chain_test(void)
{
    static uint64_t ref_tree[SP_TREE_BYTES/8];
    static sp_part ref = {.tree=(uint8_t *)ref_tree};
#ifndef STRUDEL_DEVICE
    static const int16_t TIMING[4] = {16, 2, 0, 64};   /* LEN 16, DIV 1/16, SWING 0, GATE: a bar */
#endif
    sp_error e;
    uint32_t i, stop_at;
    fresh();
    CHECK(load(0, "n(\"<0 5> 7\")", &e) == 0, "loads");
    compile_ref(&ref, "n(\"<0 5> 7\")", 0);
    memset(&chain.config, 0, sizeof chain.config);
    chain.config.count = 2;
    for (i = 0; i < NTRK; i++) {
        chain.config.row[0].slot[i] = 0;
        chain.config.row[1].slot[i] = 1;
    }
    chain.config.row[0].repeat = chain.config.row[1].repeat = 1;
#ifndef STRUDEL_DEVICE
    for (uint32_t s = 0; s < 2u; s++)
        for (i = 0; i < NTRK; i++) {
            memcpy(chain.source[s].timing[i], TIMING, sizeof TIMING);
            chain.source[s].qnt[i] = 1;
        }
    chain.armed = 1;
#endif
    run(PASS_BLOCKS);
    play();
    run(2);
    CHECK(!chain.running && song.playing, "the stored song cannot take over Strudel playback");
    run((2u * BAR120 / CTL) - 2u);
    stop_at = now;
    CHECK(song.playing, "the stored song cannot stop the pattern");
    transport_req = 2;
    run(1);
    want_events(0, &ref, T(0, 1), T(2, 1), stop_at, now);
    CHECK(same(0, p0, now), "the pattern keeps its cycle from PLAY");
    CHECK(has_on(0, 53, at_of(T(1, 1))), "cycle 1, n 5");
}

/* ----------------------------------------------------------- editor requests --- */
/* The requests as the uploader sends them (docs/STRUDEL.md "Editor protocol"); the wire ids are the contract. Every
 * reply: F0 7D 46 4C cmd, track, rc, then (rc 0) the request's fields or (rc 1) line, col (14 bit), message, 0. */
#define RQ_INFO 1u
#define RQ_BEGIN 82u
#define RQ_DATA 83u
#define RQ_END 84u
#define RQ_CLEAR 85u
#define RQ_GET 86u
static const uint8_t *r;                               /* the reply after its cmd: track, rc, ... */
static uint32_t rn;                                    /* its bytes on the wire, F0 .. F7 */
static uint32_t ask(uint32_t cmd, const uint8_t *a, uint32_t n)   /* the reply's bytes after the cmd, 0: none */
{
    rn = request(cmd, a, n);
    r = host_wire + 5;
    if (rn < 8u || host_wire[0] != 0xF0 || host_wire[1] != 0x7D || host_wire[4] != cmd || host_wire[rn - 1u] != 0xF7)
        return 0;
    return rn - 6u;
}
static uint32_t u14(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 7; }
static int32_t q32(const uint8_t *p)
{
    return (int32_t)((uint32_t)p[0] | (uint32_t)p[1] << 7 | (uint32_t)p[2] << 14 | (uint32_t)p[3] << 21 | (uint32_t)p[4] << 28);
}
static int ok_reply(uint32_t t) { return rn >= 8u && r[0] == t && r[1] == 0; }
/* an error reply for track t: rc 1, line, col, a message of at most 63 characters with word, its 0, F7 */
static int err_reply(uint32_t t, const char *word)
{
    const char *m = (const char *)r + 6;
    uint32_t n;
    if (rn < 14u || r[0] != t || r[1] != 1)
        return 0;
    n = text_len(m);
    return n >= 1u && n <= 63u && 5u + 6u + n + 1u + 1u == rn && has(m, word);
}
static uint32_t begin(uint32_t t, uint32_t len)
{
    uint8_t a[3] = {(uint8_t)t, (uint8_t)(len & 127u), (uint8_t)(len >> 7)};
    return ask(RQ_BEGIN, a, 3);
}
static uint32_t data(uint32_t t, uint32_t off, const char *s, uint32_t n)
{
    static uint8_t a[640];
    a[0] = (uint8_t)t;
    a[1] = (uint8_t)(off & 127u);
    a[2] = (uint8_t)(off >> 7);
    memcpy(a + 3, s, n);
    return ask(RQ_DATA, a, 3u + n);
}
static uint32_t one(uint32_t cmd, uint32_t t)
{
    uint8_t a[1] = {(uint8_t)t};
    return ask(cmd, a, 1);
}
static uint32_t get(uint32_t t, uint32_t off)
{
    uint8_t a[3] = {(uint8_t)t, (uint8_t)(off & 127u), (uint8_t)(off >> 7)};
    return ask(RQ_GET, a, 3);
}
/* src (len bytes) to track t in chunks of at most chunk bytes: every reply ok (DATA's: the bytes in so far); END's
 * reply left in r */
static int upload(uint32_t t, const char *src, uint32_t len, uint32_t chunk)
{
    uint32_t off = 0, k;
    if (!begin(t, len) || !ok_reply(t))
        return 0;
    while (off < len) {
        k = len - off < chunk ? len - off : chunk;
        if (!data(t, off, src + off, k) || !ok_reply(t) || u14(r + 2) != off + k)
            return 0;
        off += k;
    }
    return one(RQ_END, t) && ok_reply(t);
}
/* GET of track t in chunks: the code (*len), sliders (count), dropped, message; every reply within 640 bytes */
static int get_all(uint32_t t, char *code, uint32_t *len, uint32_t *ns, sp_slider *sl, uint32_t *dropped, char *msg)
{
    uint32_t off = 0, total, n, k;
    const uint8_t *p;
    for (;;) {
        if (!get(t, off) || !ok_reply(t) || rn - 2u > 640u || u14(r + 4) != off)
            return 0;
        total = u14(r + 2);
        n = u14(r + 6);
        if (off + n > total || (!n && off != total))
            return 0;
        memcpy(code + off, r + 8, n);
        p = r + 8 + n;
        *ns = *p++;
        for (k = 0; k < *ns && k < 4u; k++, p += 20)
            sl[k] = (sp_slider){q32(p), q32(p + 5), q32(p + 10), q32(p + 15)};
        *dropped = (uint32_t)q32(p);
        p += 5;
        memcpy(msg, p, text_len((const char *)p) + 1u);
        if (p + text_len((const char *)p) + 2u != host_wire + rn)
            return 0;
        off += n;
        if (off == total)
            break;
    }
    *len = off;
    return 1;
}

static void requests_test(void)
{
    static const char code[] = "n(\"0 2\")";
    static char big[2001], back[2001], msg[80];
    static uint64_t ref_tree[SP_TREE_BYTES/8];
    static sp_part ref = {.tree=(uint8_t *)ref_tree};
    const uint32_t len = sizeof code - 1u;
    sp_error want;
    sp_slider sl[4], s;
    uint32_t i, n, ns, dropped;

    fresh();
    usb.config = 1;                                      /* (a host: replies over 64 packets wait for the queue) */
    /* INFO: the fork's name and SPT 1 (tag 58 01, the code's 2,000 bytes) after Felucca's own tags */
    n = request(RQ_INFO, 0, 0);
    CHECK(n > 10u && !strcmp((const char *)host_wire + 5, "AFTERBURNER " FELUCCA_VERSION SPT_REVISION),
          "INFO: AFTERBURNER vX with Strudel revision");
    CHECK(host_wire[n - 5u] == 0x58 && host_wire[n - 4u] == 1 && u14(host_wire + n - 3u) == 2000u,
          "INFO: SPT 1 last: 58 01, 2000");
    CHECK(host_wire[n - 8u] == 0x45 && host_wire[n - 7u] == 1 && host_wire[n - 6u] == 5,
          "INFO: Felucca's tags as before (CUSTOM's 45 01 5 their last)");

    /* uploads: one chunk, five chunks; both play */
    CHECK(upload(0, code, len, 512) && r[2] == 0 && rn == 9u, "n(\"0 2\") in one chunk: END ok, 0 sliders");
    CHECK(code_is(0, code) && spt_active(0), "track 1 holds it");
    CHECK(upload(1, code, len, 2) && r[2] == 0, "in five chunks (2 2 2 1 1): ok");
    CHECK(code_is(1, code) && spt_active(1), "track 2 holds it");
    run(PASS_BLOCKS);
    play();
    run(blocks_of(BAR120) + 2u);
    CHECK(has_on(0, 48, p0) && has_on(0, 50, at_of(T(1, 2))) && has_on(1, 48, p0) && has_on(1, 50, at_of(T(1, 2))),
          "both play n 0 2 (C3 D3)");

    /* bad code: END replies the engine's error; the old pattern plays on */
    CHECK(sp_compile(&ref, "n(\"0 2", 6, &want) == -1, "(the engine refuses n(\"0 2)");
    CHECK(begin(0, 6) && ok_reply(0) && data(0, 0, "n(\"0 2", 6) && ok_reply(0), "(its upload)");
    CHECK(one(RQ_END, 0) && err_reply(0, want.msg) && u14(r + 2) == want.line && u14(r + 4) == want.col &&
              want.line > 0, "bad code: END says the engine's message, line, column");
    CHECK(code_is(0, code), "the old code stays");
    {   /* the message line: "T1 line:col message" (ui.c ui_spt_say; ui.msg holds what fits, ui_msg_shown all of it) */
        char line[80];
        snprintf(line, sizeof line, "T1 %u:%u %s", (unsigned)want.line, (unsigned)want.col, want.msg);
        CHECK(ui.msg_t && !strcmp(ui_msg_shown(), line), "bad code: the message line says it (T1, line:col, the engine's message)");
        ui.msg_t = 0;
        CHECK(data(0, 0, "n", 1) && err_reply(0, "wrong order") && ui.msg_t &&
                  !strcmp(ui_msg_shown(), "T1 wrong order: no upload begun for track 1"), "  a failed DATA too");
        ui.msg_t = 0;
        CHECK(get(0, 999) && err_reply(0, "offset") && !ui.msg_t, "  a failed GET (a read) says nothing");
        CHECK(one(RQ_CLEAR, 127) && err_reply(127, "no such track") && ui.msg_t && !strcmp(ui_msg_shown(), "no such track"),
              "  no such track: the message alone");
        ui.msg_t = 0;
        CHECK(begin(0, 0) && ok_reply(0) && !ui.msg_t, "  a request that succeeds says nothing");
        spt_up_tk = 0;
    }
    run(blocks_of(BAR120));
    CHECK(has_on(0, 50, at_of(T(3, 2))) && has_on(0, 48, at_of(T(2, 1))), "and plays on");

    /* each malformed request: an error reply with a message, the old pattern kept */
    CHECK(data(0, 0, "n", 1) && err_reply(0, "wrong order"), "DATA without BEGIN: wrong order");
    CHECK(one(RQ_END, 0) && err_reply(0, "wrong order"), "END without BEGIN: wrong order");
    CHECK(begin(0, 8) && ok_reply(0) && data(1, 0, "n", 1) && err_reply(1, "wrong order"),
          "DATA for another track than BEGIN's: wrong order");
    CHECK(one(RQ_END, 0) && err_reply(0, "wrong order"), "a failed DATA ends the upload: END then wrong order");
    CHECK(begin(0, 8) && one(RQ_END, 1) && err_reply(1, "wrong order"), "END for another track: wrong order");
    CHECK(begin(0, 8) && data(0, 0, "n(\"1", 4) && ok_reply(0) && u14(r + 2) == 4u, "(4 bytes in)");
    CHECK(data(0, 5, " 3\")", 3) && err_reply(0, "offset gap") && has((const char *)r + 6, "4"),
          "DATA at offset 5 after 4 bytes: offset gap (expected 4)");
    CHECK(begin(0, 8) && data(0, 0, "n(\"1", 4) && data(0, 0, "n(\"1", 4) && err_reply(0, "offset gap"),
          "the same chunk twice: offset gap");
    CHECK(begin(0, 2001) && err_reply(0, "2001") && has((const char *)r + 6, "2000"), "BEGIN of 2,001 bytes: too long");
    CHECK(begin(0, 16383) && err_reply(0, "too long"), "BEGIN of 16,383 bytes: too long");
    CHECK(begin(0, 4) && data(0, 0, "n(\"1\")", 6) && err_reply(0, "length"), "DATA past BEGIN's length");
    memset(big, ' ', sizeof big);
    CHECK(begin(0, 2000) && data(0, 0, big, 513) && err_reply(0, "512"), "DATA of 513 bytes: at most 512");
    CHECK(begin(0, 10) && data(0, 0, "n(\"0\")\n", 7) && ok_reply(0), "(a first line)");
    CHECK(data(0, 7, "a\x7f", 2) && err_reply(0, "0x7F") && has((const char *)r + 6, "offset 8") && u14(r + 2) == 2u &&
              u14(r + 4) == 2u, "0x7F in the second chunk: bad byte, its offset in the code, line 2 col 2");
    CHECK(begin(0, 3) && data(0, 0, "\r", 1) && err_reply(0, "0x0D") && has((const char *)r + 6, "offset 0"),
          "a CR: bad byte");
    CHECK(one(RQ_END, 0) && err_reply(0, "wrong order"), "a bad byte ends the upload");
    CHECK(begin(0, 8) && data(0, 0, "n(\"1", 4) && one(RQ_END, 0) && err_reply(0, "incomplete") &&
              has((const char *)r + 6, "4"), "END after 4 of 8 bytes: incomplete");
    CHECK(begin(NTRK, 8) && err_reply(NTRK, "no such track"), "BEGIN of track 5: no such track");
    CHECK(data(NTRK, 0, "n", 1) && err_reply(NTRK, "no such track"), "DATA of track 5: no such track");
    CHECK(one(RQ_END, NTRK) && err_reply(NTRK, "no such track"), "END of track 5: no such track");
    CHECK(one(RQ_CLEAR, 127) && err_reply(127, "no such track"), "CLEAR of track 128: no such track");
    CHECK(get(NTRK, 0) && err_reply(NTRK, "no such track"), "GET of track 5: no such track");
    {
        uint8_t a[3] = {0, 0, 0};
        CHECK(ask(RQ_BEGIN, a, 1) && err_reply(0, "malformed"), "BEGIN without its length: malformed");
        CHECK(ask(RQ_END, a, 0) && err_reply(127, "malformed"), "END without a track: malformed, track 127");
        CHECK(ask(RQ_CLEAR, a, 2) && err_reply(0, "malformed"), "CLEAR with 2 bytes: malformed");
        CHECK(ask(RQ_GET, a, 1) && err_reply(0, "malformed"), "GET without its offset: malformed");
        CHECK(ask(RQ_DATA, a, 2) && err_reply(0, "malformed"), "DATA without its offset: malformed");
    }
    CHECK(begin(0, 8) && ok_reply(0) && data(0, 0, "n(\"1", 4) && begin(1, 3) && ok_reply(1) &&
              one(RQ_END, 0) && err_reply(0, "wrong order"), "a BEGIN drops the upload in progress (another track's)");
    CHECK(code_is(0, code) && spt_active(0) && code_is(1, code), "every failed request kept the old code");
    ntrc = 0;
    run(blocks_of(BAR120));
    CHECK(has_on(0, 48, at_of(T(3, 1))) && has_on(0, 50, at_of(T(5, 2))), "which plays on");

    /* GET: exactly the bytes uploaded */
    CHECK(get_all(0, back, &n, &ns, sl, &dropped, msg) && n == len && !memcmp(back, code, len) && ns == 0 &&
              !msg[0], "GET: the code uploaded, 0 sliders, no message");
    CHECK(get(0, len + 1u) && err_reply(0, "offset"), "GET past the code's end: refused");
    CHECK(get_all(3, back, &n, &ns, sl, &dropped, msg) && n == 0 && ns == 0 && dropped == 0, "GET of no code: 0 bytes");
    /* 2,000 bytes, four sliders (a negative minimum), uploaded in chunks of 512 and read back */
    {
        static const char head[] = "n(\"0\".add(slider(2, 0, 7, 1))).gain(slider(0.5)).add(n(slider(-1.5, -3, 3, 0.5)))"
                                   ".add(n(slider(0, 0, 1)))";
        memcpy(big, head, sizeof head - 1u);
        for (i = sizeof head - 1u; i < 2000u; i++)
            big[i] = (i - (sizeof head - 1u)) % 60u == 0u ? '\n' : (i - (sizeof head - 1u)) % 60u == 1u ? '/' :
                     (i - (sizeof head - 1u)) % 60u == 2u ? '/' : (char)('a' + i % 26u);
    }
    CHECK(upload(2, big, 2000, 512) && r[2] == 4, "2,000 bytes in chunks of 512: END ok, 4 sliders");
    spt_slider_turn(2, 0, 3);
    spt_late[2] += 3;                                    /* (as the interrupt counts notes dropped late) */
    CHECK(get_all(2, back, &n, &ns, sl, &dropped, msg) && n == 2000u && !memcmp(back, big, 2000), "GET: the 2,000 bytes");
    for (i = 0; i < 4u; i++)
        CHECK(ns == 4u && spt_slider(2, i, &s) == 0 && sl[i].value == s.value && sl[i].min == s.min &&
                  sl[i].max == s.max && sl[i].step == s.step, "GET: each slider's value, min, max, step");
    CHECK(sl[0].value == 5 * 65536 && sl[2].min == -3 * 65536 && sl[2].value == -98304 && sl[2].step == 32768,
          "(slider 1 turned to 5; slider 3 -1.5, -3..3 step 0.5)");
    CHECK(dropped == 3u && !strcmp(msg, "notes dropped: computed too late"), "GET: the status (3 dropped, why)");
    spt_say(2, "a message of sixty-three characters, the longest sp_error holds");
    CHECK(get_all(2, back, &n, &ns, sl, &dropped, msg) && text_len(msg) == 63u, "the longest status: every reply within 640 bytes");

    /* clear: CLEAR, or an upload of 0 bytes */
    CHECK(one(RQ_CLEAR, 1) && ok_reply(1) && rn == 8u && !spt_active(1), "CLEAR leaves track 2 without a pattern");
    CHECK(begin(0, 0) && ok_reply(0) && one(RQ_END, 0) && ok_reply(0) && r[2] == 0 && !spt_active(0),
          "BEGIN 0 bytes, END: track 1 cleared");
    CHECK(get_all(0, back, &n, &ns, sl, &dropped, msg) && n == 0, "GET then: no code");
    transport_req = 2;
    run(1);
}

int main(int argc, char **argv)
{
    host_tracks_init();
    if (argc > 1 && strcmp(argv[1], "clock") == 0) {   /* the external clock alone, from a fresh start */
        clock_test();
        ext_late_test(120, 4, PASS_BLOCKS);
        ext_late_test(133, 64, 2);
        printf(fails ? "spt_test clock: %d failed\n" : "spt_test clock: ok\n", fails);
        return fails ? 1 : 0;
    }
    if (argc > 1 && strcmp(argv[1], "tempo") == 0) {   /* internal tempo changes alone */
        tempo_test();
        tempo_follow_test();
        printf(fails ? "spt_test tempo: %d failed\n" : "spt_test tempo: ok\n", fails);
        return fails ? 1 : 0;
    }
    load_test();
    scale_test();
    slider_test();
    timing_test();
    tempo_test();
    clock_test();
    clock_drift_test(120, 64);
    clock_drift_test(128, 128);
    clock_drift_test(133, 256);
    transport_test();
    reupload_test();
    overlap_test();
    stall_test();
    query_error_test();
    scale_play_test();
    mix_test();
    keys_test();
    steps_test();
    chain_test();
    requests_test();
    internal_drift_test(120, 128);
    internal_drift_test(130, 128);
    internal_drift_test(133, 128);
    tempo_follow_test();
    ext_late_test(120, 4, PASS_BLOCKS);           /* (clock_test's scenario, on its own, at every phase) */
    ext_late_test(133, 64, 2);                    /* (a pulse 828.9 samples: no whole number) */
    ribbon_beat_test();
    pattern_effects_test();
    if (fails) {
        printf("spt_test: %d failed\n", fails);
        return 1;
    }
    printf("spt_test: pattern tracks: load, clear, code checks, scale, sliders; playing: timing, tempo, external "
           "clock, transport, re-upload, overlaps, a stalled main loop, query errors, scale, mute / solo / DRUM, keys "
           "and REC, steps silent, a song; the editor requests: ok\n");
    return 0;
}

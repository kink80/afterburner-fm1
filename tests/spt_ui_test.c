/* SPDX-License-Identifier: GPL-3.0-only */
/* Pattern tracks on the panel (the fork, firmware/src/spt.c with ui.c, ui_input.c, ui_draw.c), on the real UI sources
 * with the stubs of tests/ui_test.c (the knobs through fm1_enc_take):
 *   knobs      HOME on a pattern track: KNOB k is the code's slider k (slider() in source order): one detent its step,
 *              or (max - min) / 128 without one, clamped at its ends, KNOB ACCEL as on any knob; the notes change
 *              from the next window; a knob past the code's sliders keeps the engine parameter it has on a step
 *              track; HOME LEVELS keeps the tracks' levels; the sound edit pages edit the sound; LFO held (MOMENTARY)
 *              does not take a slider; a degenerate slider (min >= max) stays as it is
 *   cards      S1.. with the slider's value: whole numbers as integers, else a fixed point by the slider's step
 *   panel      an unsupported engine fixture leaves a clean editor
 *   messages   a runtime error and dropped notes on the message line, "T1 ..." (the upload's errors: spt_test.c)
 * Built and run by tests/run_tests.sh. */
#include <stdint.h>
static void trace_note(uint32_t t, uint32_t note, uint32_t vel, int on);
#define SPT_TRACE(t, note, vel, on) trace_note((t), (note), (vel), (on))
#define UI_TEST_NO_MAIN 1
#include "ui_test.c"

typedef struct { uint32_t at; uint8_t note, on; } tn_t;
static tn_t tn[4096];
static uint32_t ntn, now, played;
static void trace_note(uint32_t t, uint32_t note, uint32_t vel, int on)
{
    (void)vel;
    if (on) played |= 1u << t;
    if (t == 0u && ntn < 4096u)
        tn[ntn++] = (tn_t){now, (uint8_t)note, (uint8_t)on};
}

static uint32_t text_len(const char *s) { uint32_t n = 0; while (s[n]) n++; return n; }
static int load(uint32_t t, const char *s) { sp_error e; return spt_load(t, s, text_len(s), &e); }
static int32_t value(uint32_t t, uint32_t k) { sp_slider s; return spt_slider(t, k, &s) ? -999999 : s.value; }
static int has(const char *s, const char *w) { return strstr(s, w) != NULL; }
static void clear_all(void) { uint32_t t; for (t = 0; t < NTRK; t++) spt_clear(t); }
/* card c as drawn last: "LABEL|value|unit" at the head of its cache key (ui_draw.c draw_column) */
static int card_is(uint32_t c, const char *lv)
{
    uint32_t n = text_len(lv);
    return !strncmp(ui.col[c], lv, n) && ui.col[c][n] == '|';
}
/* HOME on track 1 holding code (stopped, KNOB ACCEL off) */
static void home_with(const char *code)
{
    ui_power_on();
    clear_all();
    go_home();
    if (code) load(0, code);
    frames(64);
}

static int knobs(void)
{
    int bad = 0, ok;
    uint32_t id2, k;
    int16_t v_step, v0;
    const char *code = "n(\"0\".add(slider(3, 0, 7, 1))).gain(slider(0.5))";

    home_with(code);
    turn(EN_K1, 1);
    bad += check("pattern track: KNOB 1 one detent turns slider(3, 0, 7, 1) to 4", value(0, 0) == 4 * 65536);
    turn(EN_K1, -2);
    bad += check("  two detents back: 2", value(0, 0) == 2 * 65536);
    for (k = 0; k < 12u; k++) turn(EN_K1, 1);
    ok = value(0, 0) == 7 * 65536;
    for (k = 0; k < 12u; k++) turn(EN_K1, -1);
    bad += check("  clamped at its max (7) and its min (0)", ok && value(0, 0) == 0);
    turn(EN_K2, 1);
    bad += check("KNOB 2: slider(0.5) without a step moves (1 - 0) / 128 a detent", value(0, 1) == 32768 + 512);
    turn(EN_K2, -3);
    bad += check("  three back: 0.5 - 2/128", value(0, 1) == 32768 - 1024);

    /* Blank and unused Home knobs must leave the sound untouched. */
    id2 = ENGINES[TSEL->eng_req % NENGINES]->knob[2];
    home_with(0);
    v0 = TSEL->p[id2];
    turn(EN_K3, 3);
    v_step = TSEL->p[id2];
    home_with(code);
    TSEL->p[id2] = v0;
    turn(EN_K3, 3);
    bad += check("unused Home knob leaves sound alone on empty and uploaded parts",
                 v_step == v0 && TSEL->p[id2] == v_step && value(0, 0) == 3 * 65536 && value(0, 1) == 32768);
    {   /* KNOB 1 does not touch the engine's first parameter */
        uint32_t id0 = ENGINES[TSEL->eng_req % NENGINES]->knob[0];
        int16_t w = TSEL->p[id0];
        turn(EN_K1, 2);
        bad += check("  KNOB 1 turns the slider, not the engine's first parameter", TSEL->p[id0] == w && value(0, 0) == 5 * 65536);
    }

    /* the sound edit pages: the sound, never a slider */
    home_with(code);
    ui.page = (uint8_t)page_first(FAM_EDIT);
    ui.home = 0;
    page_entered();
    frames(32);
    {
        int16_t *vp = 0;
        const param_desc_t *d = page_desc(cur_page(), 0, &vp);
        int16_t w = vp ? *vp : 0;
        turn(EN_K1, 2);
        bad += check("EDIT page on a pattern track: KNOB 1 edits the sound, the slider stays",
                     d && vp && *vp != w && value(0, 0) == 3 * 65536);
    }

    /* HOME LEVELS: the tracks' levels */
    home_with(code);
    ui_home_view = HV_LEVELS;
    v0 = trk[0].p[P_LEVEL];
    turn(EN_K1, -2);
    bad += check("HOME LEVELS on a pattern track: KNOB 1 is T1's LEVEL, the slider stays",
                 trk[0].p[P_LEVEL] == v0 - 2 && value(0, 0) == 3 * 65536);
    ui_home_view = HV_SCOPE;

    /* LFO held (MOMENTARY): a slider is no momentary value, the knob turns it */
    home_with(code);
    {
        uint32_t id0 = ENGINES[TSEL->eng_req % NENGINES]->knob[0];
        int16_t w = TSEL->p[id0];
        btn_down(B_LFO);
        frame();
        turn(EN_K1, 1);
        btn_up(B_LFO);
        frames(64);
        bad += check("LFO held + KNOB 1: the slider turns (for good), no momentary engine value",
                     value(0, 0) == 4 * 65536 && TSEL->p[id0] == w && mom.n == 0u);
    }

    /* a degenerate slider: unchanged */
    home_with("n(\"0\".add(slider(2, 3, 3)))");
    turn(EN_K1, 4);
    turn(EN_K1, -9);
    bad += check("slider(2, 3, 3) (min = max): KNOB 1 leaves it at 2", value(0, 0) == 2 * 65536);

    /* KNOB ACCEL ON: a fast turn of 8 detents, one a frame, on 128 detents (no step) moves 20, as MIXER's LEVEL */
    home_with(code);
    ui_prefs = PREF_ACCEL;
    fm1_ms += 1000;
    for (k = 0; k < 8u; k++) turn(EN_K2, 1);
    ok = value(0, 1) == 32768 + 20 * 512;
    fm1_ms += 1000;
    for (k = 0; k < 8u; k++) turn(EN_K1, -1);                 /* 0..7 step 1: 7 detents, never accelerated */
    ok &= value(0, 0) == 0;
    ui_prefs = 0;
    bad += check("KNOB ACCEL ON: 8 fast detents on a 128-detent slider move 20; on 0..7 one each", ok);
    clear_all();
    return bad;
}

/* the notes from the next window: n("0*16" + slider) plays one note a window; KNOB 1 turned mid-cycle: every note
 * before the turn the old one, every note after it the new, the first within one window */
static int next_window(void)
{
    int32_t o[2 * CTL];
    uint32_t b, i, turn_at = 0, win, first_new = 0;
    int ok = 1, olds = 0, news = 0;
    home_with("n(\"0*16\".add(slider(3, 0, 7, 1)))");
    stop_transport();
    win = 4u * beat_samples() / 16u;
    ntn = 0;
    now = 0;
    transport_req = 1;
    for (b = 0; b < 3u * 4u * beat_samples() / CTL; b++) {
        if (b % 22u == 0u) {                               /* the main loop: ui_input, then spt_service (main.c) */
            if (!turn_at && now >= 4u * beat_samples() + 3u * win + win / 3u) {
                host_enc[panel.enc[EN_K1]] += panel.dir[EN_K1];
                turn_at = now;
            }
            fm1_ms += 16u;
            host_ticks += 16000u;
            ui_input();
            spt_service();
        }
        mix_block(o, CTL);
        now += CTL;
    }
    stop_transport();
    for (i = 0; i < ntn; i++) {
        if (!tn[i].on) continue;
        if (tn[i].at < turn_at) { ok &= tn[i].note == 48 + 3; olds++; }
        else { ok &= tn[i].note == 48 + 4; if (!news++) first_new = tn[i].at; }
    }
    printf("  next window: %d notes before the turn, %d after, the first new one %u samples after it (a window: %u)\n",
           olds, news, first_new - turn_at, win);
    clear_all();
    return check("KNOB 1 mid-cycle while playing: the notes change from the next window",
                 ok && olds > 16 && news > 16 && turn_at && first_new - turn_at <= win);
}

static int cards(void)
{
    int bad = 0;
    char b[16];
    sp_slider s;

    home_with("n(\"0\".add(slider(3, 0, 7, 1))).gain(slider(0.5)).add(n(slider(-1.5, -3, 3, 0.5)))");
    ui.force = 1;
    frame();
    bad += check("cards: S1 3, S2 0.500, S3 -1.5", card_is(0, "S1|3") && card_is(1, "S2|0.500") && card_is(2, "S3|-1.5"));
    bad += check("card 4 shows an unused slot",card_is(3,"K4|-"));
    turn(EN_K1, 1);
    frame();
    bad += check("  KNOB 1 turned: S1 4", card_is(0, "S1|4"));
    turn(EN_K3, -1);
    frame();
    bad += check("  KNOB 3 turned: S3 -2.0", card_is(2, "S3|-2.0"));

    /* the formats */
    s = (sp_slider){5 * 65536, 0, 10 * 65536, 65536};          slider_fmt(&s, b);
    bad += check("format: 5 of 0..10 step 1: \"5\"", !strcmp(b, "5"));
    s = (sp_slider){-98304, -196608, 196608, 32768};           slider_fmt(&s, b);
    bad += check("format: -1.5 of -3..3 step 0.5: \"-1.5\"", !strcmp(b, "-1.5"));
    s = (sp_slider){16384, 0, 65536, 16384};                   slider_fmt(&s, b);
    bad += check("format: 0.25 of 0..1 step 0.25: \"0.25\"", !strcmp(b, "0.25"));
    s = (sp_slider){6554 * 3, 0, 65536, 6554};                 slider_fmt(&s, b);
    bad += check("format: 0.3 of 0..1 step 0.1: \"0.3\"", !strcmp(b, "0.3"));
    s = (sp_slider){32768 + 512, 0, 65536, 0};                 slider_fmt(&s, b);
    bad += check("format: no step, 0..1: three places (\"0.508\")", !strcmp(b, "0.508"));
    s = (sp_slider){100 * 65536 + 512000, 0, 1000 * 65536, 0}; slider_fmt(&s, b);
    bad += check("format: no step, 0..1000 (7.8125 a detent): whole numbers (\"108\")", !strcmp(b, "108"));
    s = (sp_slider){1000 * 65536, 100 * 65536, 8000 * 65536, 0}; slider_fmt(&s, b);
    bad += check("format: no step, 100..8000: \"1000\"", !strcmp(b, "1000"));
    s = (sp_slider){65536, 0, 10 * 65536, 0};                  slider_fmt(&s, b);
    bad += check("format: no step, 0..10 (0.078 a detent): two places (\"1.00\")", !strcmp(b, "1.00"));
    s = (sp_slider){32768, 0, 10 * 65536, 65536};              slider_fmt(&s, b);
    bad += check("format: 0.5 written on a whole step: \"0.5\"", !strcmp(b, "0.5"));
    s = (sp_slider){0, 0, 7 * 65536, 65536};                  slider_fmt(&s, b);
    bad += check("format: 0 of 0..7 step 1: \"0\"", !strcmp(b, "0"));
    s = (sp_slider){-32768, -65536, 65536, 0};                 slider_fmt(&s, b);
    bad += check("format: -0.5 of -1..1, no step (1/64 a detent): \"-0.50\"", !strcmp(b, "-0.50"));
    s = (sp_slider){2 * 65536, 3 * 65536, 3 * 65536, 0};      slider_fmt(&s, b);
    bad += check("format: slider(2, 3, 3) (no range): \"2\"", !strcmp(b, "2"));
    s = (sp_slider){-32767 * 65536, -32768 * 65536, 32767 * 65536, 0};   slider_fmt(&s, b);
    bad += check("format: the widest: at most 11 characters", text_len(b) <= 11u);
    clear_all();
    return bad;
}

static int panel_decode(void)
{
    int bad = 0;
    home_with("note(60)");
    cp_track *p = cp_get(0);
    bad += check("unsupported source leaves a clean editable row",
                 !p->used && !p->row[0].len && p->row[0].steps == 16 && !p->pins.key[0]);
    clear_all();
    return bad;
}

static int messages(void)
{
    int bad = 0;
    home_with("n(\"0 2\")");
    ui.msg_t = 0;
    spt_late[0] += 3;                                          /* (as the interrupt counts notes dropped late) */
    frame();
    bad += check("dropped notes: the message line says so, with the track and the count",
                 ui.msg_t && has(ui_msg_shown(), "T1 3 notes dropped: computed too late"));
    ui.msg_t = 0;
    frames(64);
    bad += check("  said once: nothing new, no message", !ui.msg_t);
    spt_late[0] += 2;
    frame();
    bad += check("  more dropped: said again (5)", ui.msg_t && has(ui_msg_shown(), "T1 5 notes dropped"));
    ui.msg_t = 0;
    load(0, "n(\"0 2\")");
    frame();
    bad += check("  a new upload: a fresh status, nothing to say", !ui.msg_t);
    spt_say(0, "sp_query: more events than max");
    frame();
    bad += check("a runtime error: on the message line", ui.msg_t && !strcmp(ui_msg_shown(), "T1 sp_query: more events than max"));
    bad += check("  ui.msg holds what fits", text_len(ui.msg) == sizeof ui.msg - 1u && !strncmp(ui.msg, ui_msg_shown(), sizeof ui.msg - 1u));
    ui.msg_t = 0;
    load(0, "n(\"0 2\")");
    spt_say(0, "sp_query: more events than max");
    frame();
    bad += check("  the same error after a new upload: said again", ui.msg_t && has(ui_msg_shown(), "T1 sp_query"));
    ui_message("SAVED");
    bad += check("  another message replaces it", !strcmp(ui_msg_shown(), "SAVED"));
    clear_all();
    return bad;
}

static int composer(void)
{
    int bad = 0;
    int32_t out[2 * CTL];
    home_with(NULL);
    stop_transport();
    press(B_ARP);
    tap_key(0);
    uint8_t first = kb_map(TSEL, 0) + 1, second = kb_map(TSEL, 1) + 1;
    tap_key(1);
    sp_event pair[4];
    sp_error err;
    int count = sp_query(&spt_part[0], (sp_time){0,1}, (sp_time){1,1}, pair, 4, &err);
    bad += check("ARP then two keys compile both pitches in order", count == 2 &&
                 pair[0].note + 1 == first && pair[1].note + 1 == second &&
                 pair[1].begin.num == 1 && pair[1].begin.den == 2);
    for (int i = 2; i < 96; i++) tap_key(i % 12);
    bad += check("ARP opens Notes and accepts 96 steps", cp.page == CP_NOTES &&
                 cp_get(0)->row[0].len == 96 && cp_get(0)->cells[0].note == kb_map(TSEL, 0) + 1 &&
                 cp_get(0)->cells[95].note == kb_map(TSEL, 11) + 1);
    turn(EN_SELECT, -1);
    events_block(CTL);
    bad += check("SELECT auditions the highlighted cell", cp.cursor == 94 &&
                 preview_on && preview_on == cp_get(0)->cells[94].note);
    for (int t = 1; t <= 2; t++) {
        turn(EN_ALGO, 1);
        tap_key(t);
        bad += check("ALGO selects a separate part", song.sel == t && spt_active(t));
    }
    turn(EN_ALGO, 1);
    tap_key(1);
    tap_key(0);
    tap_key(3);
    tap_key(2);
    cp_track *kit = cp_get(3);
    bad += check("two independent drum rows", kit->drum && kit->row[0].len && kit->row[1].len &&
                 kit->cells[kit->row[0].start].note && !kit->cells[kit->row[1].start].note &&
                 kit->cells[kit->row[1].start+1].note);
    bad += check("switching parts preserves the long row", cp_get(0)->row[0].len == 96);
    played = 0;
    press(B_PLAY);
    for (uint32_t i = 0; i < 8u * beat_samples() / CTL; i++) {
        if (i % 22 == 0) { frame(); spt_service(); }
        mix_block(out, CTL);
    }
    bad += check("all four parts play", played == 15u);
    stop_transport();
    clear_all();
    return bad;
}

static void move_fx(int delta)
{
    btn_down(B_EDIT); frame(); turn(EN_PRESET,delta); btn_up(B_EDIT); frame();
}
static int pattern_fx(void)
{
    int bad = 0;
    home_with(NULL);
    stop_transport();
    if (cp.page) press(B_HOME);
    press(B_ARP);
    turn(EN_ALGO,-3);
    tap_key(0);
    uint8_t root = kb_map(TSEL, 0);
    press(B_FX);
    tap_key(white(0));
    turn(EN_K3, 3);
    bad += check("legacy REV row still editable", !cp_get(0)->locked &&
        has(spt_source(0), ".every(4,x=>x.rev())") && !has(spt_source(0), " fx="));
    tap_key(white(8));
    tap_key(white(10));
    turn(EN_K3, 3);
    turn(EN_K4, 1);
    bad += check("octave on first two of four cycles", has(spt_source(0), ".everyFor(4,2,x=>x.transpose(12))"));
    for (int i = 0; i < 5; i++) {
        sp_event ev[4];
        sp_error err;
        int n = sp_query(&spt_part[0], (sp_time){i,1}, (sp_time){i+1,1}, ev, 4, &err);
        bad += check("scheduled MIDI pitch", n == 1 && ev[0].note == root + (i % 4 < 2 ? 12 : 0));
    }
    tap_key(white(13));
    tap_key(white(14));
    turn(EN_K2, 1);
    press(B_REC);
    move_fx(-2);
    cp_row *r = &cp_get(0)->row[0];
    bad += check("five FX, bypass and reorder", !cp_get(0)->locked && cp_count(r) == 5 &&
        r->ops[2].type == CP_ROOM && r->ops[2].bypass && r->ops[2].amount == 5);
    char saved[SPT_CODE_MAX+1];
    strcpy(saved,spt_source(0));
    spt_clear(0);
    bad += check("load chain with timing and bypass", !load(0,saved) && !cp_get(0)->locked &&
        cp_get(0)->row[0].ops[2].bypass && cp_get(0)->row[0].ops[3].length == 2);
    press(B_EDIT);
    bad += check("EDIT removes and compacts", cp_count(&cp_get(0)->row[0]) == 4 && cp_get(0)->row[0].ops[2].type == CP_UP);
    turn(EN_ALGO,3);
    press(B_ARP); tap_key(black(0)); tap_key(white(0)); tap_key(black(1)); tap_key(white(0));
    press(B_FX); tap_key(white(9)); tap_key(white(14));
    turn(EN_K3,1);
    tap_key(white(10));
    bad += check("drum transposition cannot remap a pad", cp_count(&cp_get(3)->row[1]) == 2);
    int32_t out[2*CTL], in[CTL] = {16000}, dst[CTL] = {0};
    press(B_PLAY);
    mix_block(out, CTL);
    bad += check("audio plan isolated by part and drum lane", pfx[0].mask[0] == 3 && !pfx[1].mask[0] &&
        !pfx[3].mask[0] && pfx[3].mask[1] == 3);
    memset(pfx[0].low, 0, sizeof pfx[0].low);
    memset(pfx[0].send, 0, sizeof pfx[0].send);
    pfx_voice(0,0,0,in,dst,CTL);
    bad += check("filtered signal into echo only", dst[0] > 0 && dst[0] < 16000 && dst[1] > 0 &&
        pfx[0].send[0][0] > 0 && !pfx[0].send[1][0]);
    spt_c = 1;
    pfx_sync();
    bad += check("scheduled snare reverb bypass, HPF stays", pfx[3].mask[1] == 1);
    stop_transport();
    clear_all();
    press(B_HOME);
    press(B_ARP);
    turn(EN_ALGO,-3);
    tap_key(0);
    press(B_FX);
    tap_key(white(15));
    press(B_PLAY);
    for (int j = 0; j < 80; j++) mix_block(out, CTL);
    bad += check("freeze captured a grain", pfx[0].freeze == 10 && pfx[0].filled == 256);
    stop_transport();
    mix_block(out, CTL);
    bad += check("stop releases the grain", !pfx[0].freeze && !pfx[0].filled);
    press(B_EDIT);
    for (int j = 0; j < 33; j++) tap_key(white(8));
    bad += check("scrolling and cap on 32 filters", cp.slot == 31 && cp_count(&cp_get(0)->row[0]) == 32 &&
        !cp_get(0)->locked && has(cp.notice,"FULL"));
    turn(EN_K2, 56);
    turn(EN_K3, 15);
    turn(EN_K4, 15);
    strcpy(saved,spt_source(0));
    spt_clear(0);
    bad += check("32 FX round trip including maximum amount and duration", !load(0,saved) &&
        !cp_get(0)->locked && cp_get(0)->row[0].ops[31].amount == PFX_CUTOFF &&
        cp_get(0)->row[0].ops[31].length == 16);
    press(B_PLAY);
    mix_block(out, CTL);
    bad += check("all 32 audio taps active including high bit", pfx[0].mask[0] == 0xffffffffu &&
        pfx_amount(pfx_active[0].op[0][31]) == PFX_CUTOFF && pfx_active[0].op[0][31].phase == 255);
    stop_transport();
    press(B_OCTDN);
    bad += check("page up the stack", cp.slot == 24);
    press(B_OCTUP);
    bad += check("page down to last effect", cp.slot == 31);
    uint16_t version = spt_sw_ver[0];
    turn(EN_PRESET,1);
    press(B_OCTDN);
    bad += check("overview jumps by rows", cp.overview && cp.slot == 27);
    turn(EN_SELECT,-1);
    turn(EN_PRESET,-1);
    bad += check("detail retains selected effect without rewriting the pattern",
        !cp.overview && cp.slot == 26 && version == spt_sw_ver[0]);
    turn(EN_PRESET,1);
    turn(EN_SELECT,5);
    turn(EN_K2,-1);
    bad += check("turning a knob opens the selected inspector", !cp.overview && cp.slot == 31 &&
        cp_get(0)->row[0].ops[31].amount == PFX_CUTOFF-1);
    turn(EN_K2,1);
    move_fx(-8);
    bad += check("move from bottom across a page", cp.slot == 23 && cp_get(0)->row[0].ops[23].amount == PFX_CUTOFF);
    press(B_REC);
    bad += check("bypass keeps all 32 positions", cp_get(0)->row[0].ops[23].bypass &&
        cp_count(&cp_get(0)->row[0]) == 32);
    turn(EN_SELECT,8);
    press(B_EDIT);
    turn(EN_SELECT,1);
    bad += check("the add row follows the shortened chain", cp.slot == 31 &&
        cp_count(&cp_get(0)->row[0]) == 31);
    tap_key(white(13));
    bad += check("add effect after removal", cp_get(0)->row[0].ops[31].type == CP_ECHO);
    clear_all();
    /* Dm7 G7 CM7, root plus guide tones. Verify three notes at the
     * downbeat of each cycle, including the loop back to D minor. */
    bad += check("shell chord source accepted", !load(0,"note(\"<[50,65,72] [43,65,71] [48,64,71]>\")"));
    static const int tones[3][3] = {{50,65,72},{43,65,71},{48,64,71}};
    for (int i = 0; i < 4; i++) {
        sp_event ev[4];
        sp_error err;
        int n = sp_query(&spt_part[0], (sp_time){i,1}, (sp_time){i+1,1}, ev, 4, &err);
        int mask = 0;
        for (int j = 0; j < n; j++)
            for (int k = 0; k < 3; k++)
                if (ev[j].note == tones[i%3][k] && ev[j].begin.num == i * ev[j].begin.den)
                    mask |= 1 << k;
        bad += check("three simultaneous shell tones", n == 3 && mask == 7);
    }
    clear_all();
    return bad;
}

static int cutoff_sweep(void)
{
    int bad = 0, ok = 1;
    int32_t out[2*CTL];
    char saved[SPT_CODE_MAX+1];
    home_with(NULL);
    stop_transport();
    if (cp.page) press(B_HOME);
    press(B_ARP);
    turn(EN_ALGO,-3);
    turn(EN_SELECT,-1);   /* start at the downbeat after the previous test cleared the code */
    tap_key(0);
    press(B_FX);
    for (int type = CP_LPF; type <= CP_HPF; type++) {
        tap_key(white(type-1));
        const int base = cp_default[type];
        bad += check("old filter default retains its frequency", pfx_value(pfx_hz,base) == (type==CP_LPF ? 700 : 250) &&
            has(spt_source(0), type == CP_LPF ? " fx=1 9 8 1 1" : " fx=1 10 5 1 1"));
        int hz = 0, a = 0;
        for (int k = 1; k <= PFX_CUTOFF; k++) {
            cp_op o = {type,k,1,1,0,0};
            pfx_tap t = {pfx_code(o),0};
            int next = pfx_value(pfx_hz,k), coeff = pfx_value(pfx_alpha,k);
            ok &= next > hz && coeff > a && pfx_type(t)==type && pfx_amount(t)==k;
            if (hz) ok &= next*100 <= hz*109;
            if ((k-1)%PFX_STEPS == 0) ok &= cp_stored_amount(o) == 1+(k-1)/PFX_STEPS;
            hz = next;
            a = coeff;
        }
        press(B_PLAY);
        for (int j=0;j<20;j++) mix_block(out,CTL);
        uint16_t ver = spt_sw_ver[0];
        uint32_t events = ntn;
        turn(EN_K2,1);
        pfx[0].low[0][0]=345;
        pfx_sync();
        bad += check("cutoff takes effect within a block and retains the filter state",
            pfx[0].low[0][0]==345 && pfx[0].ramp==23 && pfx[0].from==pfx_value(pfx_alpha,base) &&
            pfx[0].goal==pfx_value(pfx_alpha,base+1) && pfx[0].alpha < pfx[0].goal);
        for(int j=0;j<5;j++) mix_block(out,CTL);
        int prior = pfx[0].alpha;
        turn(EN_K2,1);
        mix_block(out,CTL);
        bad += check("a second turn slews from current coefficient",pfx[0].from==prior && pfx[0].ramp==23);
        for (int j=0;j<250;j++) {
            spt_service();
            mix_block(out,CTL);
        }
        bad += check("sweep crosses a scheduling window without ending a held note",
            spt_sw_ver[0]==ver && ntn==events && spt_nq[0]>0 && !pfx[0].ramp &&
            pfx[0].alpha == pfx_value(pfx_alpha,base+2));
        stop_transport();
        mix_block(out,CTL);
        strcpy(saved,spt_source(0));
        spt_clear(0);
        bad += check("fine cutoff reloads and remains editable", !load(0,saved) &&
            !cp_get(0)->locked && cp_get(0)->row[0].ops[0].amount==base+2);
        btn_down(B_LFO); frame(); turn(EN_K1,-1); btn_up(B_LFO); frame();
        strcpy(saved,spt_source(0));
        spt_clear(0);
        bad += check("LFO sweep survives reload separately from bypass", !load(0,saved) &&
            !cp_get(0)->locked && cp_get(0)->row[0].ops[0].sweep &&
            !cp_get(0)->row[0].ops[0].bypass);
        press(B_PLAY);
        for (int j=0;j<320;j++) { spt_service(); mix_block(out,CTL); }
        int32_t in[CTL] = {4096}, dst[CTL] = {0};
        int coeff = pfx_modulated(pfx_alpha,base+2,pfx_curve(pfx_phase));
        pfx[0].low[0][0]=0;
        pfx_voice(0,0,0,in,dst,CTL);
        bad += check("sounding filter follows LCD curve", pfx_active[0].op[0][0].motion==1 &&
            coeff>pfx_value(pfx_alpha,base+2) && dst[0]==(type==CP_LPF ? coeff : 4096-coeff));
        ver = spt_sw_ver[0];
        turn(EN_K2,1);
        mix_block(out,CTL);
        bad += check("a swept cutoff ramps without a version change", cp.touch==2 &&
            spt_sw_ver[0]==ver && pfx[0].ramp==23 && pfx[0].goal==(base+3)*16);
        stop_transport();
        mix_block(out,CTL);
        press(B_REC);
        bad += check("bypass keeps LFO setting", cp_get(0)->row[0].ops[0].sweep &&
            cp_get(0)->row[0].ops[0].bypass);
        press(B_REC);
        press(B_LFO);
        bad += check("tap LFO again for a static base", !cp_get(0)->row[0].ops[0].sweep);
        press(B_EDIT);
    }
    bad += check("sweep clips cleanly at filter limits",
        pfx_modulated(pfx_hz,1,pfx_curve(13*224)) == 60 &&
        pfx_modulated(pfx_hz,PFX_CUTOFF,pfx_curve(3*224)) == 14000);
    bad += check("all cutoff positions monotonic, under 9 percent per detent and legacy anchors intact",ok);
    turn(EN_ALGO,3);
    press(B_ARP);
    for (int j=0;j<8;j++) {
        tap_key(black(j));
        bad += check("numbered drum keys preview without writing a hit", cp.lane==j && !spt_active(3) &&
            (preview_req & 255)==DRUM_LANE_NOTE[j]+1);
    }
    clear_all();
    return bad;
}

/* Inspect pixels on the real stub LCD. No timing or GUI code is mocked. */
static int display_views(void)
{
    int bad = 0;
    stop_transport();
    if (cp.page) press(B_HOME);
    home_with(NULL);
    turn(EN_ALGO,-3);
    press(B_ARP);
    tap_key(7);
    turn(EN_K2,1);
    bad += check("Notes highlights K2 in the readout, preserving the saved palette",
        cp_hot()==1 && host_screen[140*240+86]==swap16(UI_PALETTES[3].theme) &&
        ux.mono && settings.palette==UI_GREY_INDEX);
    frames(800);
    bad += check("Notes lets the highlight expire while the cursor stays put",
        cp_hot()<0 && host_screen[140*240+86]==swap16(UI_PALETTES[3].bg));
    press(B_SEQ);
    turn(EN_K1,5);
    turn(EN_K2,1);
    bad += check("Rhythm uses the same K2 target as Notes",
        cp_hot()==1 && host_screen[194*240+86]==swap16(UI_PALETTES[3].theme));
    turn(EN_K2,255);
    bad += check("the dense rhythm grid still supports the full step range",
        cp_get(song.sel)->row[0].steps==CP_EUCLID_MAX);
    press(B_HOME);
    press(B_ENV);
    turn(EN_K2,1);
    bad += check("sound controls fit below the graph and follow the active knob",
        graph_y()+graph_h()<=Y_LABEL && Y_LABEL+CARD_H==240 &&
        ui.hot_col==1 && ui.hot_t && focus_value[0] &&
        host_screen[Y_LABEL*240+CARD_X(1)+10]==swap16(T_ACCENT));
    press(B_HOME);
    clear_all();
    return bad;
}

static int more_effects(void)
{
    int bad = 0, ok = 1;
    char saved[SPT_CODE_MAX+1];
    sp_event ev[8];
    sp_error err;
    home_with(NULL);
    press(B_ARP);
    tap_key(7);
    press(B_FX);
    press(B_ENV); press(B_ENV);
    bad += check("ENV opens and cancels the extended picker without an edit",
                 !cp.more && !cp_count(&cp_get(0)->row[0]));
    for (int type = CP_CRUSH; type < CP_NOPS; type++) {
        press(B_ENV);
        tap_key(type>=CP_ADD ? black(type-CP_ADD) : white(type-CP_CRUSH));
        cp_row *r = cp_get(0)->row;
        bad += check(cp_op_name[type],!cp.more && cp_count(r)==1 && r->ops[0].type==type);
        int n = sp_query(&spt_part[0],(sp_time){0,1},(sp_time){1,1},ev,8,&err);
        for (int j=0;j<n;j++) ok &= ev[j].cell==1;
        if (type == CP_GAIN) bad += check("gain scales velocity", n==1 && ev[0].velocity==80);
        if (type == CP_GATE) bad += check("legato shortens the event",n==1 && ev[0].end.num==1 && ev[0].end.den==2);
        if (type == CP_HARM) bad += check("a fifth stacked on the same step",n==2 &&
                abs((int)ev[0].note-ev[1].note)==7 && ev[0].cell==ev[1].cell);
        if (type == CP_GHOST) bad += check("ghost follows by one eighth with lower velocity",
                n==2 && ev[1].begin.num==1 && ev[1].begin.den==8 && ev[1].velocity<ev[0].velocity);
        if (type == CP_STUTTER) {
            unsigned both = 0;
            for (int j=0;j<64;j++) {
                int count = sp_query(&spt_part[0],(sp_time){j,1},(sp_time){j+1,1},ev,8,&err);
                if (count==1 || count==2) both |= 1u<<count;
            }
            bad += check("sometimesBy alternates singles and doubles",both==6);
        }
        turn(EN_K3,1);
        press(B_REC);
        strcpy(saved,spt_source(0));
        spt_clear(0);
        ok &= !load(0,saved);
        r = cp_get(0)->row;
        ok &= !cp_get(0)->locked && r->ops[0].type==type && r->ops[0].bypass && r->ops[0].every==2;
        press(B_EDIT);
    }
    bad += check("every new FX type restores with bypass and period",ok);
    for (int type=CP_CRUSH;type<=CP_TREM;type++) {
        press(B_ENV); tap_key(white(type-CP_CRUSH));
        for (int k=cp_min[type];k<=cp_max[type];k++) {
            cp_op op = {type,k,1,1,0,0};
            pfx_tap tap = {pfx_code(op),0};
            ok &= pfx_type(tap)==type && pfx_amount(tap)==k;
        }
        int32_t out[2*CTL], in[CTL] = {3210,-1234}, dst[CTL]={0};
        press(B_PLAY); mix_block(out,CTL); pfx_voice(0,0,0,in,dst,CTL);
        ok &= !pfx[0].sends && dst[2]==0 && pfx_active[0].total==1;
        if (type==CP_CRUSH) ok &= dst[0]==3072 && dst[1]==-1024;
        if (type==CP_DRIVE) ok &= dst[0]==12840 && dst[1]==-4936;
        if (type==CP_TREM) ok &= dst[0]==mulq15(3210,pfx_trem(pfx_phase,3)) &&
            pfx_trem(448,3)==4096 && pfx_trem(896,3)==32768;
        press(B_PLAY); mix_block(out,CTL); press(B_EDIT);
    }
    bad += check("new audio codes, processing and clean silence",ok);
    tap_key(white(0));
    bad += check("original shortcuts restored after a pick",cp_get(0)->row[0].ops[0].type==CP_REV);
    press(B_HOME);
    clear_all();
    return bad;
}

/* Let real gates pass through the scheduler while the cursor is parked.
 * Exclude the transport bar, which is intentionally still live. */
static int stable_pattern_display(void)
{
    static uint16_t before[240*240];
    int32_t out[2*CTL];
    int bad = 0;
    stop_transport();
    home_with(NULL);
    turn(EN_ALGO,-3);
    press(B_ARP);
    tap_key(7);
    tap_key(10);
    press(B_REC);
    turn(EN_SELECT,-2);
    press(B_PLAY);
    for (int home=0; home<2; home++) {
        if (home) press(B_HOME);
        frames(900);
        int start = home ? Y_FOOT : 136;
        int end = home ? Y_GRAPH+H_GRAPH : 240;
        size_t bytes = (end-start)*240*sizeof(uint16_t);
        uint16_t *view = host_screen+start*240;
        memcpy(before,view,bytes);
        int stable = 1, seen = 0;
        for (uint32_t i=0; i<5u*beat_samples()/CTL; i++) {
            mix_block(out,CTL);
            if (i%22) continue;
            spt_service();
            frame();
            int cell = cp_sounding(cp_get(0)).cell;
            if (cell==1 || cell==2) seen |= 1<<cell;
            stable &= !memcmp(before,view,bytes);
        }
        bad += check(home ? "HOME map and step count stay fixed through notes and rests" :
            "Notes stays on the selected cell as other pitches play", stable && seen==6);
        if (!home) {
            turn(EN_SELECT,1);
            bad += check("SELECT still moves the displayed pitch",memcmp(before,view,bytes)!=0);
        }
    }
    stop_transport();
    clear_all();
    return bad;
}

static int harmony_panel(void)
{
    int bad=0, ok=1;
    stop_transport();
    home_with(NULL);
    turn(EN_ALGO,-3);
    press(B_SCL);
    bad += check("SCL opens Harmony without changing the song", cp.page==CP_HARMONY && !harmony.n);
    turn(EN_PRESET,1);
    tap_key(11);
    bad += check("E techno links new rows and leaves the kit alone", harmony.tonic==4 &&
        harmony.n==4 && harmony.style==1 && hm_mode(0)==HM_ROOT && hm_mode(3)==HM_ABS);
    for (int j=1; j<HM_STYLES; j++) {
        if (j>1) turn(EN_PRESET,1);
        for (int k=0; k<12; k++) {
            tap_key(7+k);
            ok &= hm_valid(&harmony) && harmony.style==j && harmony.tonic==k &&
                  !memcmp(harmony.chord,hm_styles[j].chord,4*sizeof(hm_chord));
        }
    }
    bad += check("every preset transposes to all twelve keys",ok);
    tap_key(11);
    uint8_t pitch[5];
    turn(EN_PRESET,-1); /* MACABRA */
    const hm_chord *c=&harmony.chord[0];
    bad += check("base-note offsets retain semitones above and below E",hm_render(c,HM_ROOT,0,-2,0,pitch)==1 &&
        pitch[0]==62 && hm_render(c,HM_ROOT,0,7,0,pitch)==1 && pitch[0]==71);
    bad += check("scale degrees use the minor and major thirds",hm_render(c,HM_SCALE,0,2,0,pitch)==1 &&
        pitch[0]==67 && hm_render(c+1,HM_SCALE,0,2,0,pitch)==1 && pitch[0]==66);
    turn(EN_SELECT,1);
    turn(EN_K4,1);
    bad += check("custom lengths loop on bar boundaries", !harmony.style && hm_bars()==5 &&
             hm_at(1)==1 && hm_at(2)==1 && hm_at(3)==2 && hm_at(5)==0);
    tap_key(7);
    bad += check("transpose preserves the edited second chord",harmony.tonic==0 && harmony.chord[1].bars==2);
    hold(B_SAVE);
    bad += check("undo restores the prior key",harmony.tonic==4);
    for(int i=4; i<HM_CAP; i++) press(B_REC);
    press(B_REC);
    bad += check("48 slots fit and the last chord remains editable",harmony.n==48 && hm_pos==47);
    press(B_EDIT);
    bad += check("remove last chord", harmony.n==47 && hm_pos==46);
    turn(EN_PRESET,HM_STYLES-2);
    press(B_ARP);
    tap_key(7);
    char original[SPT_CODE_MAX+1];
    strcpy(original,spt_source(0));
    int roots[]={64,62,60,62,64};
    for (int j=0; j<5; j++) {
        spt_fill(0,16*j,spt_ep);
        const spt_slot *s=spt_published(0,16*j);
        ok &= s->n==1 && s->ev[0].note==roots[j];
    }
    bad += check("a relative zero follows Em9 D6 CM7 D6 and loops",ok);
    press(B_HOME); press(B_SCL);
    tap_key(9);
    spt_service();
    const spt_slot *p=spt_published(0,0);
    bad += check("new tonic refreshes the scheduler without rewriting source",p->n==1 && p->ev[0].note==62 &&
                 !strcmp(original,spt_source(0)));
    tap_key(11);
    press(B_ARP); hold(B_ARP);
    turn(EN_K2,3);
    turn(EN_K3,-1);
    turn(EN_K4,-3);
    spt_service();
    p=spt_published(0,0);
    bad += check("full E minor ninth in octave 3",hm_mode(0)==HM_FULL && p->n==5 &&
        p->ev[0].note==52 && p->ev[1].note==55 && p->ev[2].note==59 && p->ev[3].note==62 && p->ev[4].note==66);
    turn(EN_K2,1);
    spt_service();
    p=spt_published(0,0);
    bad += check("shell keeps root third and seventh", p->n==3 && p->ev[2].note==62);
    turn(EN_K2,-2);
    press(B_ARP);
    turn(EN_K1,-1);
    spt_service();
    bad += check("negative tone wraps below root",spt_published(0,0)->ev[0].note==50);
    press(B_FX); tap_key(white(10));
    spt_service();
    bad += check("OCT+ is twelve semitones after chord mapping",spt_published(0,0)->ev[0].note==62);
    press(B_HOME);
    load(0,"note(42)");
    spt_service();
    bad += check("custom upload plays as written",hm_mode(0)==HM_ABS && spt_published(0,0)->ev[0].note==42);
    clear_all();
    harmony=(hm_song){0};
    return bad;
}

static int harmony_midbar(void)
{
    int bad=0, ok=1;
    home_with(NULL); stop_transport(); turn(EN_ALGO,-6);
    press(B_SCL); turn(EN_PRESET,1);
    press(B_OCTUP);
    bad += check("Harmony OCT+ makes a one-beat chord",harmony.chord[0].bars==17);
    turn(EN_K4,1);
    bad += check("Harmony K4 extends beat duration",harmony.chord[0].bars==18);
    press(B_OCTDN);
    bad += check("Harmony OCT- returns to one bar",harmony.chord[0].bars==1);

    home_with(NULL); stop_transport(); turn(EN_ALGO,-6);
    press(B_ARP);
    for (int i=0;i<4;i++) tap_key(7);
    bad += check("four panel triggers occupy four beats",spt_active(0) && has(spt_source(0),"60 60 60 60"));
    harmony=(hm_song){.n=4,.tonic=2,.style=0};
    harmony.chord[0]=(hm_chord){.delta=0,.quality=HQ_MAJ,.bars=17};
    harmony.chord[1]=(hm_chord){.delta=7,.quality=HQ_MAJ,.bars=17};
    harmony.chord[2]=(hm_chord){.delta=0,.quality=HQ_MAJ,.ext=HX_7,.bars=17};
    harmony.chord[3]=(hm_chord){.delta=5,.quality=HQ_MAJ,.bars=17};
    harmony.link[0]=(hm_link){HM_FULL,0};
    trk[0].p[P_VOICE]=V_POLY;
    hm_changed();
    const int roots[]={62,69,62,67}, counts[]={3,3,4,3};
    for (int beat=0;beat<4;beat++) {
        spt_fill(0,beat*4,spt_ep);
        const spt_slot *s=spt_published(0,beat*4);
        ok &= s->n==counts[beat] && s->ev[0].note==roots[beat];
    }
    bad += check("a FULL pattern trigger follows each mid-bar chord onset",ok);
    clear_all(); harmony=(hm_song){0};
    return bad;
}

static int scales_panel(void)
{
    int bad=0,ok=1;
    home_with(NULL);
    stop_transport();
    turn(EN_ALGO,-3);
    press(B_SCL);
    turn(EN_PRESET,HM_STYLES);
    tap_key(14);
    btn_down(B_SCL); frame(); turn(EN_K2,1); btn_up(B_SCL); frame();
    press(B_SCL);
    turn(EN_K3,-1);
    bad+=check("Modal Arp in G links SCALE and spans eight bars",hm_scales && hm_mode(0)==HM_SCALE &&
        harmony.tonic==7 && harmony.link[0].oct==-1 && hm_bars()==8);
    uint8_t note[5];
    int expect[]={75,75,75,76,72,72,70,70};
    for (int i=0;i<8;i++)
        ok &= hm_render(&harmony.chord[hm_at(i)],HM_SCALE,-1,12,0,note)==1 && note[0]==expect[i];
    bad+=check("degree twelve follows the four modal changes",ok);
    turn(EN_SELECT,2);
    turn(EN_K2,-10);
    for (int i=0;i<HM_SCALES;i++) {
        turn(EN_K2,1);
        const scale_def *s=&SCALES[i];
        const hm_chord *c=&harmony.chord[2];
        ok &= hm_scale(c)==i+1 && hm_valid(&harmony) && hm_scale(&harmony.chord[0])==3 &&
              c->bars==2 && c->quality==HQ_MAJ && c->ext==HX_NONE;
        ok &= hm_render(c,HM_SCALE,-1,-1,0,note)==1 && note[0]==39+s->semitones[s->nsteps-1];
    }
    bad+=check("all scales handle negative degrees and preserve adjacent slots",ok);
    press(B_HOME);
    harmony=(hm_song){0};
    return bad;
}

static int grouped_notes(void)
{
    static uint64_t ref_tree[SP_TREE_BYTES/8];
    static sp_part ref = {.tree=(uint8_t *)ref_tree};
    int bad=0;
    home_with(NULL);
    stop_transport();
    turn(EN_ALGO,-3);
    press(B_SCL);
    turn(EN_PRESET,HM_STYLES);
    tap_key(14);
    btn_down(B_SCL); frame(); turn(EN_K2,1); btn_up(B_SCL); frame(); press(B_SCL); turn(EN_K3,-1);
    press(B_ARP);
    tap_key(7); press(B_REC); tap_key(11); press(B_REC);
    tap_key(14); press(B_REC); tap_key(19);
    int v=spt_sw_ver[0];
    press(B_ARP); press(B_HOME);
    bad+=check("inspect and close leaves the step intact",!zoom.depth && spt_sw_ver[0]==v);
    btn_down(B_SCL); frame(); press(B_OCTUP); press(B_OCTDN); btn_up(B_SCL); frame();
    bad+=check("SCL with octave keys stays in Notes",!zoom.depth && !song.octave && cp.cursor==6);
    press(B_ARP); tap_key(14); press(B_HOME); press(B_REC);
    bad+=check("bracketed pair stays inside step seven",cp_get(0)->row[0].len==8 &&
        has(spt_source(0),"60 ~ 64 ~ 67 ~ [72 67] ~"));
    turn(EN_SELECT,-1); press(B_ARP);
    const char *groups[]={"[12 7]","<12 7>","[12|7]","[12,7]","[12 7]"};
    const int moves[]={0,2,1,-2,-1}; /* split -> alt -> random -> stack -> split */
    for (int i=0;i<5;i++) {
        if (i) turn(EN_PRESET,moves[i]);
        if (i==4) {
            press(B_HOME); press(B_FX); tap_key(white(0));
            press(B_ARP); press(B_ARP);
        }
        char src[256];
        snprintf(src,sizeof src,"n(\"0 ~ 4 ~ 7 ~ %s ~\").scale(\"[G:minor G:minor G:minor G:major Eb:lydian Eb:lydian D:phrygian D:phrygian]/8\")%s",groups[i],i==4 ? ".rev()" : "");
        sp_error err;
        int ok=!sp_compile(&ref,src,strlen(src),&err) && !cp_get(0)->locked &&
            zoom.depth==1 && zoom.mode==i%4;
        for (int w=0;ok && w<128;w++) {
            sp_event ev[8];
            int n=sp_query(&ref,(sp_time){w,16},(sp_time){w+1,16},ev,8,&err);
            spt_fill(0,w,spt_ep);
            const spt_slot *s=spt_published(0,w);
            ok=s && n==s->n;
            for (int j=0;ok && j<n;j++) ok=ev[j].note==s->ev[j].note;
            if (!ok) printf("%s window %d: wanted %d (%d), got %d (%d)\n",groups[i],w,n,n?ev[0].note:0,s?s->n:-1,s&&s->n?s->ev[0].note:0);
        }
        if (!ok) puts(spt_source(0));
        bad+=check(i==4 ? "arp.js with REV" : groups[i],ok);
    }
    turn(EN_SELECT,1); press(B_ARP); tap_key(11);
    bad+=check("nested split preserves both neighbours",has(spt_source(0),"67 ~ [72 [67 64]] ~"));
    press(B_ARP); press(B_REC); press(B_ARP);
    bad+=check("third level and rest, depth guard",zoom.depth==3 && has(spt_source(0),"[72 [67 [64 ~]]]"));
    hold(B_SAVE);
    bad+=check("undo nested edit restores its parent",!zoom.depth && has(spt_source(0),"[72 [67 64]]"));
    press(B_ARP); turn(EN_SELECT,1); press(B_EDIT);
    bad+=check("delete collapses pair into a single step",has(spt_source(0),"67 ~ 72 ~"));
    press(B_HOME); turn(EN_ALGO,3); tap_key(white(0));
    press(B_ARP); tap_key(white(1)); press(B_REC);
    cp_track *kit=cp_get(3);
    bad+=check("drum roll with a rest fits the original pad",kit->drum && !kit->locked &&
        kit->row[cp.lane].len==16 && kit->groups.used==1 && kit->groups.data[0].len==3);
    turn(EN_PRESET,3);
    int lane=cp.lane;
    tap_key(black(lane ? 0 : 1));
    tap_key(white(1));
    kit=cp_get(3);
    bad+=check("switching kit lanes preserves random roll",!zoom.depth && kit->groups.used==1 &&
        kit->groups.data[0].mode==CG_RANDOM && kit->row[lane].len==16 && kit->row[cp.lane].len==16);
    turn(EN_ALGO,-2);
    press(B_ARP); press(B_REC); tap_key(7);
    turn(EN_K2,1); turn(EN_K3,1); turn(EN_K4,-1);
    bad+=check("rest first, then repeat, weight and probability",has(spt_source(1),"[~ 60*2@2?0.1]"));
    for (int i=2;i<CP_PAGE;i++) tap_key(7);
    v=spt_sw_ver[1]; tap_key(7);
    bad+=check("seventeenth child is refused without touching the group",v==spt_sw_ver[1] &&
        cp_get(1)->groups.data[0].len==CP_PAGE);
    press(B_HOME);
    for (int i=1;i<CP_GROUPS;i++) {
        tap_key(7); press(B_ARP); tap_key(11); press(B_HOME);
    }
    tap_key(7); press(B_ARP);
    v=spt_sw_ver[1]; tap_key(11);
    bad+=check("full group pool keeps all existing groups",v==spt_sw_ver[1] && !cp_get(1)->locked &&
        cp_get(1)->groups.used==CP_GROUPS);
    hold(B_HOME); clear_all(); harmony=(hm_song){0};
    return bad;
}

static void map_home(int index,int select)
{
    btn_down(B_EDIT); frame();
    if (select) turn(cp.page==CP_RHYTHM ? EN_PRESET : EN_SELECT,select);
    turn(EN_K1+index,1);
    btn_up(B_EDIT); frame();
}
static int home_controls(void)
{
    home_with(NULL); stop_transport();
    press(B_ARP); turn(EN_ALGO,-3);
    tap_key(7); press(B_FX);
    tap_key(white(8));
    int bad=0,ver=spt_sw_ver[0];
    map_home(0,0);
    bad+=check("EDIT and K1 assigns LPF without deleting, changing type or reloading",
        cp_get(0)->pins.key[0]==pin_id(0,0,PIN_AMOUNT) && cp_get(0)->row[0].ops[0].type==CP_LPF &&
        ver==spt_sw_ver[0] && has(spt_source(0)," home="));
    int fader=TSEL->p[P_LEVEL];
    press(B_GLO); turn(EN_K1,1);
    int cutoff=cp_get(0)->row->ops[0].amount;
    turn(EN_ALGO,1); turn(EN_K1,1); turn(EN_ALGO,-1);
    bad+=check("mixer knobs address the selected track's pins independently of level",
        cutoff==cp_default[CP_LPF]+1 && cp_get(0)->row->ops[0].amount==cutoff && TSEL->p[P_LEVEL]==fader);
    turn(EN_K1,-1); press(B_GLO);
    press(B_ENV); tap_key(white(8)); map_home(1,0);
    press(B_LFO);
    bad+=check("PAN starts centred with sine modulation",cp_get(0)->row[0].ops[1].type==CP_PAN &&
        cp_get(0)->row[0].ops[1].amount==50 && cp_get(0)->row[0].ops[1].sweep==26);
    btn_down(B_LFO); frame(); turn(EN_K1,1); turn(EN_K2,-25); turn(EN_K3,25); btn_up(B_LFO); frame();
    bad+=check("cosine and full depth saved for this tap",cp_get(0)->row[0].ops[1].sweep==MX_FIRST &&
        cp_get(0)->motion.src[0].shape==MX_COS && cp_get(0)->motion.src[0].hi==100 && !cp_get(0)->motion.src[0].lo &&
        cp_get(0)->row[0].ops[0].sweep==0 && pfx_wave(91,0)>795 && pfx_wave(91,1792)<-795 &&
        pfx_wave(31,896)>795 && pfx_wave(31,2688)<-795);
    map_home(2,4);
    press(B_SEQ); map_home(3,0);
    press(B_HOME); frame();
    bad+=check("Home displays assignments, units and true values",card_is(0,"LPF|700") &&
        card_is(1,"PAN|0") && card_is(2,"PAN DEP|100") && card_is(3,"HITS|OFF"));
    int id=ENGINES[TSEL->eng_req]->knob[0],value=TSEL->p[id];
    ver=spt_sw_ver[0];
    turn(EN_K1,2); turn(EN_K2,-10);
    bad+=check("Home updates the actual pan and cutoff without cutting notes",spt_sw_ver[0]==ver &&
        cp_get(0)->row[0].ops[0].amount==cp_default[CP_LPF]+2 &&
        cp_get(0)->row[0].ops[1].amount==40 && TSEL->p[id]==value);
    turn(EN_K3,-3); turn(EN_K4,3);
    bad+=check("Home depth and rhythm update the pattern",cp_get(0)->motion.src[0].lo==15 && cp_get(0)->motion.src[0].hi==75 &&
        cp_get(0)->row[0].hits==3 && has(spt_source(0),"euclidRot(3,16,0)"));
    press(B_FX); turn(EN_SELECT,-10); move_fx(1);
    bad+=check("moving an effect carries its assignments",pin_slot(cp_get(0)->pins.key[0])==1 &&
        pin_slot(cp_get(0)->pins.key[1])==0 && pin_slot(cp_get(0)->pins.key[2])==0);
    hold(B_EDIT);
    bad+=check("holding EDIT alone leaves the stack intact",cp_count(&cp_get(0)->row[0])==2);
    press(B_EDIT);
    bad+=check("short EDIT clears only the deleted slot's assignments",!cp_get(0)->pins.key[0] && cp_get(0)->pins.key[1]);
    hold(B_SAVE);
    bad+=check("undo restores the effect and its pins",cp_get(0)->pins.key[0] && cp_count(&cp_get(0)->row[0])==2);
    turn(EN_SELECT,-10); map_home(1,-1);
    bad+=check("clear assignment without deleting effect",!cp_get(0)->pins.key[1] && cp_count(&cp_get(0)->row[0])==2);
    press(B_ENV); tap_key(white(9)); press(B_LFO);
    map_home(1,0);
    int32_t out[2*CTL];
    press(B_PLAY); mix_block(out,CTL); pfx_sync();
    int slot=cp.slot;
    bad+=check("volume stays in chain and drives a real audio tap",cp_get(0)->row[0].ops[slot].type==CP_VOL &&
        pfx_active[0].total==3 && pfx[0].pan>0);
    stop_transport(); mix_block(out,CTL);
    bad+=check("stopped transport releases pan",!pfx[0].pan);
    turn(EN_ALGO,3); press(B_ARP); tap_key(black(0)); tap_key(white(0));
    press(B_SEQ); map_home(0,0);
    tap_key(black(1)); press(B_ARP); tap_key(white(1)); press(B_SEQ); map_home(1,3);
    press(B_HOME);
    turn(EN_K1,3); turn(EN_K2,1);
    bad+=check("one kit handles multiple lanes and keeps melodic assignments separate",
        cp_get(3)->row[0].hits==3 && cp_get(3)->row[1].rate==3 &&
        cp_get(0)->row[0].hits==3 && cp_get(0)->pins.key[0]==pin_id(0,1,PIN_AMOUNT));
    clear_all();
    return bad;
}

static int automatic_motion(void)
{
    home_with(NULL);
    stop_transport();
    press(B_ARP); turn(EN_ALGO,-3); tap_key(7);
    press(B_FX); press(B_ENV); tap_key(white(9));
    int32_t out[2*CTL];
    int bad=0,ok=1;
    int ver=spt_sw_ver[0];
    press(B_PLAY); mix_block(out,CTL);
    for (int shape=0;shape<3;shape++) {
        press(B_LFO);
        if (!shape) {
            btn_down(B_LFO); frame(); turn(EN_K2,-25); turn(EN_K3,25); btn_up(B_LFO); frame();
        }
        mix_block(out,CTL);
        int expected[][4]={{5000,10000,5000,0},{10000,5000,0,5000},{5000,5000,5000,5000}};
        for(int i=0;i<4;i++) {
            int32_t in[CTL]={10000},dst[CTL]={0};
            pfx_tick=i*896;
            pfx_voice(0,0,0,in,dst,CTL);
            ok &= abs(dst[0]-expected[shape][i])<20;
        }
    }
    bad+=check("VOL renders SIN, COS and OFF after releasing LFO without reloading notes",ok && spt_sw_ver[0]==ver);
    press(B_EDIT);
    for (int type=CP_LPF;type<=CP_HPF;type++) {
        tap_key(white(type-1)); press(B_LFO); press(B_LFO);
        /* Changing the effect type schedules a fresh pattern at the next window. */
        for(int i=0;i<320;i++) { spt_service(); mix_block(out,CTL); }
        bad+=check("the new filter reached the active plan",pfx_active[0].ver==spt_sw_ver[0] &&
            pfx_type(pfx_active[0].op[0][0])==type && pfx_active[0].op[0][0].motion==86);
        int32_t in[CTL]={4096},dst[CTL]={0};
        pfx_tick=0; pfx[0].low[0][0]=0;
        pfx_voice(0,0,0,in,dst,CTL);
        int alpha=pfx_modulated(pfx_alpha,cp_default[type],pfx_wave(86,0));
        bad+=check("cosine changes the actual filter coefficient",dst[0]==(type==CP_LPF ? alpha : 4096-alpha));
        press(B_EDIT); mix_block(out,CTL);
    }
    stop_transport(); press(B_HOME); clear_all();
    return bad;
}

static int value_patterns(void)
{
    home_with(NULL); stop_transport();
    press(B_ARP); turn(EN_ALGO,-3); tap_key(7);
    press(B_FX); press(B_ENV); tap_key(white(9));
    int bad=0,ver=spt_sw_ver[0];
    btn_down(B_LFO); frame(); turn(EN_K1,8); btn_up(B_LFO); frame();
    bad+=check("PAT opens at the current amount",mx_ui.on && cp_get(0)->motion.used==1);
    tap_key(0); tap_key(26); turn(EN_SELECT,-1); hold(B_LFO); tap_key(13);
    const mx_src *s=&cp_get(0)->motion.src[0];
    bad+=check("two levels of values fit inside one sustained note",s->size==5 &&
        mx_value(s,0,0)==0 && mx_value(s,0,1792)==1600 && mx_value(s,0,2688)==800);
    press(B_ENV);
    s=&cp_get(0)->motion.src[0];
    bad+=check("alternate advances once per pattern loop",mx_value(s,0,2688)==1600 &&
        mx_value(s,0,3584+2688)==800);
    press(B_ENV);
    s=&cp_get(0)->motion.src[0];
    int ok=1;
    for (int j=0;j<20;j++)
        ok &= mx_value(s,0,j*3584+1792)==mx_value(s,0,j*3584+3583);
    bad+=check("random choice stays fixed inside a group",ok && s->data[2]==MX_PICK+1);
    press(B_ENV);
    turn(EN_SELECT,-1); press(B_LFO); press(B_REC);
    press(B_FX); press(B_FX); press(B_FX);
    bad+=check("nested group and base preserve the source note and version",!mx_ui.on &&
        !cp_get(0)->locked && cp_get(0)->row[0].len==1 && spt_sw_ver[0]==ver &&
        mx_value(&cp_get(0)->motion.src[0],320,3583)==320);
    int32_t out[2*CTL];
    press(B_PLAY); mix_block(out,CTL); pfx_sync();
    for (int i=0;i<4;i++) {
        int32_t in[CTL]={10000},dst[CTL]={0};
        pfx_tick=i*896;
        pfx_voice(0,0,0,in,dst,CTL);
        bad+=check("VOL changes between note attacks",abs(dst[0]-(i<2 ? 0 : i==2 ? 10000 : 5000))<2);
    }
    stop_transport(); press(B_LFO); turn(EN_K4,6); press(B_FX);
    char saved[SPT_CODE_MAX+1];
    strcpy(saved,spt_source(0)); spt_clear(0);
    bad+=check("seven-bar nested control survives reload",!load(0,saved) && !cp_get(0)->locked &&
        mx_ticks(&cp_get(0)->motion.src[0])==7*3584 && has(saved," m="));
    press(B_LFO); press(B_EDIT); hold(B_SAVE);
    bad+=check("undo restores the value tree",!strcmp(saved,spt_source(0)));
    press(B_HOME); clear_all();

    /* Saturate the shared bank, then delete a tap and reuse its space. */
    home_with(NULL); stop_transport();
    press(B_ARP); turn(EN_ALGO,-3); tap_key(7); press(B_FX);
    for (int j=0;j<=MX_SLOTS;j++) {
        if (j==0) press(B_ENV);
        tap_key(white(8+(j&1)));
        btn_down(B_LFO); frame(); turn(EN_K1,8); btn_up(B_LFO); frame();
        if (j==MX_SLOTS) break;
        tap_key(j==0 ? 26 : j); press(B_FX);
    }
    bad+=check("seventh detailed control leaves existing assignments and notes intact",
        !mx_ui.on && !cp_get(0)->locked && cp_get(0)->motion.used==MX_SLOTS &&
        !cp_get(0)->row[0].ops[MX_SLOTS].sweep && cp_get(0)->row[0].len==1);
    turn(EN_SELECT,-1); press(B_EDIT);
    btn_down(B_LFO); frame(); turn(EN_K1,8); btn_up(B_LFO); frame();
    bad+=check("deleting an effect frees its modulation slot",mx_ui.on && cp_get(0)->motion.used==MX_SLOTS);
    tap_key(13); press(B_FX);
    press(B_PLAY); mix_block(out,CTL); pfx_sync();
    bad+=check("PAN and both filters read separate pattern values in the active bank",
        pfx[0].pan==64 && pfx_active[0].bank.used==MX_SLOTS &&
        mx_amount(&pfx_active[0].bank,pfx_active[0].op[0][1].motion,0,0)==5*16 &&
        mx_amount(&pfx_active[0].bank,pfx_active[0].op[0][2].motion,0,0)==9*16);
    stop_transport(); press(B_HOME); clear_all();

    mx_src wave={.lo=7,.hi=93};
    ok=1;
    for (int shape=MX_SIN;shape<=MX_PERLIN;shape++) for (int t=0;t<=66;t++) {
        wave.time=t; wave.shape=shape;
        unsigned span=mx_ticks(&wave);
        for (unsigned j=0;j<200;j++) {
            int v=mx_value(&wave,0,j*span/100);
            ok &= v>=7*16 && v<=93*16;
            if (shape<MX_RAND) ok &= v==mx_value(&wave,0,j*span/100+span);
        }
    }
    bad+=check("all waveforms and divisions respect their bounds",ok && mx_ticks(&wave)==64*3584);
    const char *invalid[]={" m=9 0 100 3 2 129 1"," m=9 0 100 3 3 128 1 1",
        " m=9 0 100 3 6 128 128 128 128 128 0"," m=9 0 100 3 2 128 105",
        " m=1 50 10 3 0"," m=1 0 100 67 0"};
    ok=1;
    for (int i=0;i<6;i++) {
        mx_bank b={0}; cp_op o={.type=CP_VOL};
        const char *src=invalid[i];
        ok &= !mx_read(&src,&o,&b);
    }
    bad+=check("invalid motion metadata rejected before playback",ok);
    return bad;
}

static int direct_controls(void)
{
    home_with(NULL); stop_transport();
    if (cp.page) press(B_HOME);
    turn(EN_ALGO,-3);
    int bad=0;
    press(B_FX);
    bad+=check("FX from Home opens the chain with its own LED",cp.page==CP_CHAIN &&
        cp_button()==B_FX && !ui.ly && !ui.lock);
    press(B_ARP); tap_key(7); press(B_SEQ); press(B_SEQ);
    bad+=check("SEQ stays in Rhythm on a second tap",cp.page==CP_RHYTHM && cp_button()==B_SEQ);
    int before=spt_sw_ver[0];
    turn(EN_SELECT,4); press(B_LFO); press(B_ENV);
    bad+=check("retired SEQ controls leave source alone",before==spt_sw_ver[0] && !cp.timing);
    press(B_FX); tap_key(white(8));
    int version=spt_sw_ver[0];
    press(B_FX);
    bad+=check("pressing FX stays in detail",!cp.overview);
    turn(EN_PRESET,1);
    bad+=check("PRESETS right opens the overview",cp.overview && !ui.lock && !ui.layer);
    turn(EN_PRESET,-1);
    bad+=check("PRESETS left shows detail at the selected tap",!cp.overview && cp.slot==0 && cp.page==CP_CHAIN);
    btn_down(B_FX); frame();
    bad+=check("a short FX press does not mute other parts",!perf_solo);
    frames(720);
    bad+=check("holding FX in detail leaves the mix alone",!perf_solo && !cp.overview);
    btn_up(B_FX); frame();
    bad+=check("release clears solo without triggering tap",!perf_solo && !drum_solo_mask && !cp.overview);
    press(B_SCL);
    bad+=check("SCL opens Chords directly from FX",cp.page==CP_HARMONY && !hm_scales && cp_button()==B_SCL);
    press(B_SCL);
    bad+=check("SCL again opens Scales",hm_scales && cp.page==CP_HARMONY);
    press(B_ARP); press(B_ARP);
    int cursor=cp.cursor;
    btn_down(B_SCL); frames(720);
    turn(EN_K2,2);
    bad+=check("holding SCL edits follow over a note group",nav.held && hm_mode(0)==HM_SCALE && zoom.depth==1);
    btn_up(B_SCL); frame();
    bad+=check("follow preserves note cursor, group and pattern",cp.page==CP_NOTES && cp.cursor==cursor &&
        zoom.depth==1 && version==spt_sw_ver[0] && !nav.held);
    press(B_HOME);
    int bpm=song.g[G_BPM];
    btn_down(B_GLO); frame(); turn(EN_SELECT,1); btn_up(B_GLO); frame();
    bad+=check("GLO plus SELECT sets tempo in Notes",song.g[G_BPM]>bpm && cp.page==CP_NOTES && cp.cursor==cursor);
    song.g[G_BPM]=bpm;
    btn_down(B_GLO); frame(); press(B_REC); btn_up(B_GLO); frame();
    bad+=check("GLO plus REC mutes without adding a rest",TSEL->p[P_MUTE] && version==spt_sw_ver[0]);
    btn_down(B_GLO); frame(); press(B_REC); btn_up(B_GLO); frame();
    press(B_GLO);
    bad+=check("GLO opens one mixer with its own LED",cp.page==CP_MIX && cp_button()==B_GLO && kb_lock && !ui.lock);
    int ok=1;
    for (int j=0;j<NTRK;j++) {
        if (j) turn(EN_ALGO,1);
        int before[NTRK];
        for (int t=0;t<NTRK;t++) before[t]=trk[t].p[P_LEVEL];
        for (int k=0;k<4;k++) turn(EN_K1+k,1);
        for (int t=0;t<NTRK;t++) ok&=before[t]==trk[t].p[P_LEVEL];
        turn(EN_PRESET,before[j] ? -1 : 1);
        for (int t=0;t<NTRK;t++) ok&=(before[t]!=trk[t].p[P_LEVEL])==(j==t);
        ok&=song.sel==j;
    }
    bad+=check("ALGO selects one of six faders, only PRESETS moves it",ok && song.sel==5);
    turn(EN_ALGO,-4);
    int first=trk[0].p[P_LEVEL],second=trk[1].p[P_LEVEL];
    press(B_REC);
    turn(EN_PRESET,second ? -1 : 1);
    bad+=check("returning to muted T2, PRESETS changes T2 without unmuting or touching T1",
               song.sel==1 && trk[1].p[P_MUTE] && second!=trk[1].p[P_LEVEL] && first==trk[0].p[P_LEVEL]);
    press(B_REC);
    turn(EN_ALGO,-1);
    int mute=trk[1].p[P_MUTE];
    tap_key(black(1));
    bad+=check("black key 2 toggles the pad without changing focus",trk[1].p[P_MUTE]!=mute && !song.sel);
    tap_key(black(1));
    turn(EN_SELECT,1);
    bad+=check("SELECT sets mixer tempo",song.g[G_BPM]>bpm);
    song.g[G_BPM]=bpm;
    press(B_OCTUP); turn(EN_SELECT,1);
    ok=song.g[G_CLOCK]==1 && song.g[G_BPM]==bpm;
    press(B_OCTUP); press(B_OCTUP);
    ok&=song.g[G_CLOCK]==2;
    press(B_OCTDN); press(B_OCTDN);
    bad+=check("OCT selects INT USB TRS, external clock ignores SELECT",ok && !song.g[G_CLOCK]);
    press(B_GLO);
    bad+=check("GLO returns to the untouched note position",cp.page==CP_NOTES && cp.cursor==cursor && version==spt_sw_ver[0]);
    press(B_ARP); press(B_GLO); press(B_GLO);
    bad+=check("a mixer visit preserves the note group",cp.page==CP_NOTES && zoom.depth==1);
    hold(B_HOME); press(B_GLO);
    bad+=check("GLO from Home is the same mixer",cp.page==CP_MIX && !ui.ly && !ui.lock && kb_lock);
    turn(EN_ALGO,3);
    int lanes=drum_mute[3], kit=trk[3].p[P_MUTE];
    press(B_REC);
    bad+=check("mixer mute operates on the whole kit",song.sel==3 && trk[3].p[P_MUTE]!=kit && drum_mute[3]==lanes);
    press(B_REC);
    btn_down(B_FX); frames(720);
    bad+=check("mixer solo operates on the whole kit",perf_solo==8 && !drum_solo_mask);
    btn_up(B_FX); frame();
    turn(EN_ALGO,-3);
    press(B_GLO);
    bad+=check("GLO returns to Home without leaving a solo or keyboard lock",ui.home && !cp.page && !perf_solo && !kb_lock);
    ok=1;
    for (int j=0;j<NPAGES;j++) if (PAGES[j].fam==FAM_TRK) ok&=!page_visible(j);
    bad+=check("page select cannot reach the obsolete mixer or effects pages",ok);
    press(B_HOME);
    btn_down(B_FX); frames(720);
    bad+=check("solo works on Home",perf_solo==1 && ui.home && !cp.page);
    btn_up(B_FX); frame();
    bad+=check("release on Home leaves the keyboard free",!perf_solo && !kb_lock && !ui.ly && !cp.page);
    hold(B_SCL);
    bad+=check("holding SCL on Home does not open a second page",ui.home && !cp.page && !nav.held && !ui.lock);
    ok=1;
    for (uint32_t j=0;j<menu_count(MTAB_CONTROL);j++) ok &= menu_id(MTAB_CONTROL,j)!=MI_LATCH;
    bad+=check("the obsolete FX latch menu entry is hidden",ok);
    clear_all(); harmony=(hm_song){0};
    song.playing=0; cin_left=0; ok=1;
    for (uint32_t t=4;t<NTRK;t++) {
        trk[t].p[P_MUTE]=0;
        preview_req=(t<<8)|61u;
        preview_block(32,0);
        int sounding=0;
        for (uint32_t j=0;j<NVOICE;j++) sounding|=trk[t].v[j].gate && trk[t].v[j].note==60;
        ok&=preview_on==((t<<8)|61u) && sounding;
        preview_req=0; preview_block(32,0);
    }
    bad+=check("auditions on T5 and T6 reach their own voices",ok);
    song.g[G_ROUTE]=4; ok=1;
    for (uint32_t t=0;t<NTRK;t++) ok&=midi_slot(trk_midi_ch(t))==(int)t;
    bad+=check("six MIDI channels round-trip across channel 16",ok && midi_slot(2)<0);
    int prior=trk[1].p[P_LEVEL];
    trk[5].p[P_LEVEL]=80;
    bad+=check("learn distinguishes parts 2 and 6 on the same parameter",
        ml_learn(19,1,P_LEVEL)==1 && ml_learn(20,5,P_LEVEL)==1 &&
        ml_cc_of(1,P_LEVEL)==20 && ml_cc_of(5,P_LEVEL)==21 &&
        midi_learned(20,0) && !trk[5].p[P_LEVEL] && trk[1].p[P_LEVEL]==prior &&
        ml_learn(20,0,P_LEVEL)==1 && ml_cc_of(0,P_LEVEL)==21);
    return bad;
}

static int native_tools(void)
{
    int bad=0;
    home_with(NULL);stop_transport();
    turn(EN_ALGO,-6);press(B_ARP);
    tap_key(0);tap_key(4);tap_key(0);tap_key(9);tap_key(7);
    cp_track *p=cp_get(0);
    int notes[5];
    for (int i=0;i<5;i++) notes[i]=p->cells[i].note-1;
    bad+=check("generator starts with the five source cells",p->row[0].len==5);
    press(B_SEQ);
    char copy[SPT_CODE_MAX+1];
    for (int g=GEN_GATE;g<GEN_COUNT;g++) {
        press(B_OCTUP);
        p=cp_get(0);
        bad+=check(gen_names[g],!p->locked && p->row[0].gen==g && p->row[0].len==5);
        strcpy(copy,spt_source(0));
        spt_clear(0);
        int failed=load(0,copy);
        cp_cache.valid=0;
        p=cp_get(0);
        bad+=check("generated rhythm reloads with its source and controls",!failed && !p->locked &&
                   p->row[0].gen==g && p->row[0].len==5 && p->cells[3].note==notes[3]+1);
        if (g==GEN_ARP) break;
        turn(EN_K2,1);turn(EN_K1,-100);
        sp_error err;
        sp_event ev[64];
        int n=sp_query(&spt_part[0],(sp_time){0,1},(sp_time){1,1},ev,64,&err);
        turn(EN_K1,100);
        int full=sp_query(&spt_part[0],(sp_time){0,1},(sp_time){1,1},ev,64,&err);
        bad+=check("density sweeps from silent to all 16 hits",!n && full==16);
        if (g==GEN_GATE) {
            press(B_REC);
            p=cp_get(0);
            bad+=check("print yields editable cells and the gate",!p->locked && !p->row[0].gen &&
                p->row[0].len==16 && p->row[0].ops[0].type==CP_GATE);
            hold(B_SAVE);
            p=cp_get(0);
            bad+=check("undo recovers source and generator",!p->locked && p->row[0].gen==g && p->row[0].len==5);
        }
    }
    int ok=1;
    for (int printed=0;printed<2;printed++) {
        if (printed) press(B_REC);
        for (int w=0;w<80;w++) {
            sp_event e[4];sp_error err;
            int n=sp_query(&spt_part[0],spt_at(w),spt_at(w+1),e,4,&err);
            ok &= n==1 && e[0].note==notes[w%5];
        }
        p=cp_get(0);
        bad+=check(printed ? "printing a free arp preserves all five bars" : "free arp wraps across bar lines",
            ok && !p->locked && (!printed || (p->row[0].len==80 && p->row[0].cycles==5)));
    }
    press(B_HOME);home_with(NULL);
    turn(EN_ALGO,-6);press(B_ARP);tap_key(0); press(B_FX);
    press(B_ENV); tap_key(white(CP_DUCK-CP_CRUSH));
    btn_down(B_LFO);frame();turn(EN_K1,6);turn(EN_K3,-10);turn(EN_K4,1);btn_up(B_LFO);frame();
    p=cp_get(0);
    cp_op o=p->row[0].ops[0];
    bad+=check("duck source, depth and recovery survive editing",!p->locked &&
        o.type==CP_DUCK && o.source/(NLANE+1)==5 && o.release==5 && o.amount==70);
    press(B_ENV);tap_key(white(CP_DETUNE-CP_CRUSH));
    btn_down(B_LFO);frame();turn(EN_K1,15);btn_up(B_LFO);frame();
    p=cp_get(0);
    bad+=check("NOTE selects fresh detune per hit",!p->locked && p->motion.used &&
        p->motion.src[0].shape==MX_NOTE);
    press(B_HOME);home_with(NULL);stop_transport();
    return bad;
}


/* ANGLE's Acid row, on the trace channel. The two expected cycles come
 * from the original four-slider ribbon, before conversion to steps. */
static int native_rib(void)
{
    static const char acid[]="// FM1 NOTES 1\n"
        "// 0 16 0 16 0 2 fx=4 28 39 1 1 18 1 1 1 30 80 1 1 d=1 5 26 66 1 1 home= 256 257 258 259 bars=1\n"
        "note(\"55 62 53 56 53 53 56 57 55 60 57 53 58 62 61 53\")";
    static const uint8_t expected[][16]={
        {55,62,53,56,53,53,56,57,55,60,57,53,58,62,61,53},
        {57,61,58,55,59,59,58,62,62,60,61,53,59,56,56,56}
    };
    int bad=0;
    home_with(NULL); stop_transport(); harmony=(hm_song){0};
    turn(EN_ALGO,-6); press(B_ARP); press(B_REC); press(B_REC); tap_key(7);
    press(B_SEQ); turn(EN_PRESET,1); turn(EN_K1,29);
    const cp_track *phrase=cp_get(0);
    int aligned=phrase->row->len==32 && cp_cycles(phrase->row)==2;
    for (int i=0;i<32;i++) aligned &= arp_rest(&phrase->cells[i])==(i!=2);
    turn(EN_K2,1);
    bad+=check("3 written positions plus 29 rests give 32, BARS changes duration only",
        aligned && cp_get(0)->row->len==32 && cp_cycles(cp_get(0)->row)==1);
    turn(EN_K2,1); turn(EN_PRESET,-1); press(B_OCTDN); turn(EN_K3,13); press(B_HOME);
    phrase=cp_get(0);
    bad+=check("RIB 29 keeps 32 written positions across two bars",
        phrase->row->gen==GEN_RIB && gen_steps(phrase->row)==29 && phrase->row->len==32 && cp_cycles(phrase->row)==2);
    clear_all();
    home_with(acid); stop_transport(); harmony=(hm_song){0};
    cp_pins pins=cp_get(0)->pins;
    press(B_SEQ); press(B_OCTDN);
    cp_track *p=cp_get(0);
    bad+=check("SEQ OCT- selects live RIB with the Acid source and four FX",
        !p->locked && p->row->gen==GEN_RIB && p->row->len==16 && cp_count(p->row)==4 &&
        !spt_part[0].slider_count && has(spt_source(0),"note(irand(10).add(-7).seg(16).add(60)).rib(46,1)"));
    press(B_REC); press(B_HOME); frames(64);
    bad+=check("RIB leaves the four existing Home assignments playable",
        card_is(0,"ACID ENV|39") && card_is(1,"DRIVE|1") && card_is(2,"DUCK|80") &&
        card_is(3,"VOL|66") && !memcmp(&cp_get(0)->pins,&pins,sizeof pins) &&
        !memcmp(gen_rib_preview(cp_get(0)->row),expected[0],16));

    press(B_SEQ);
    int32_t audio[2*CTL];
    uint32_t win=spt_bar()/16, change=19*win+win/2;
    ntn=now=0;
    transport_req=1;
    while (now<48*win) {
        if (now>=change && now-CTL<change) turn(EN_K4,1);
        if (!(now/CTL%22)) spt_service();
        mix_block(audio,CTL);
        now+=CTL;
    }
    transport_req=2; mix_block(audio,CTL);
    int ok=1, count=0;
    for (unsigned i=0;i<ntn;i++) if (tn[i].on) {
        ok &= tn[i].note==expected[count>=20][count%16];
        count++;
    }
    spt_stat st=spt_status(0);
    bad+=check("K4 switches 46 to 47 next window and repeats the new cycle",
        ok && count==48 && !st.dropped && !*st.msg && cp_get(0)->row->knob[3]==47 &&
        !memcmp(gen_rib_preview(cp_get(0)->row),expected[1],16));

    for (int i=0;i<4;i++) turn(EN_K1+i,-128);
    bad+=check("SEQ clamps all RIB minima including signed SHIFT and cycle zero",
        has(spt_source(0),"note(irand(1).add(-9).seg(1).add(60)).rib(0,1)"));
    press(B_SEQ);
    for (int i=0;i<4;i++) turn(EN_K1+i,128);
    sp_event ev[32];
    int n=sp_query(&spt_part[0],spt_at(16),spt_at(32),ev,32,NULL);
    const uint8_t *preview=gen_rib_preview(cp_get(0)->row);
    ok=n==32;
    for (int i=0;i<n;i++) ok &= ev[i].note==preview[i];
    bad+=check("SEQ maxima play 32 steps of cycle 127 with a matching preview",
        ok && has(spt_source(0),"note(irand(15).add(0).seg(32).add(60)).rib(127,1)"));

    press(B_ARP); turn(EN_SELECT,-32); turn(EN_K1,1);
    press(B_FX); turn(EN_SELECT,-32); turn(EN_K2,1);
    char saved[SPT_CODE_MAX+1];
    strcpy(saved,spt_source(0)); spt_clear(0);
    int failed=load(0,saved);
    p=cp_get(0);
    bad+=check("RIB reload keeps edited ARP notes, FX, controls and saved pins",
        !failed && !p->locked && p->cells[0].note==57 && p->row->ops[0].amount==40 &&
        p->row->gen==GEN_RIB && p->row->knob[3]==127 && !memcmp(&p->pins,&pins,sizeof pins));
    char *suffix=strstr(saved,".rib(127,1)");
    if (suffix) suffix[7]='6';
    bad+=check("panel decoder rejects a mismatched RIB expression",suffix && !cp_accept(0,saved,strlen(saved)));
    press(B_SEQ); press(B_OCTUP); press(B_HOME); frames(64);
    bad+=check("leaving RIB restores edited notes and all original Home controls",
        has(spt_source(0),"note(\"56 62 53") && card_is(0,"ACID ENV|40") && card_is(1,"DRIVE|1") &&
        card_is(2,"DUCK|80") && card_is(3,"VOL|66"));
    turn(EN_K1,1);
    bad+=check("restored K1 changes the Acid envelope",cp_get(0)->row->ops[0].amount==41);
    press(B_SEQ); turn(EN_ALGO,3); tap_key(black(0)); press(B_OCTDN);
    bad+=check("last drum generator is STRUCT",cp_get(3)->row->gen==GEN_STRUCT);
    press(B_OCTUP);
    bad+=check("drum lanes skip RIB after STRUCT",cp_get(3)->drum && !cp_get(3)->row->gen);
    press(B_HOME); home_with(NULL); stop_transport();
    return bad;
}

static int continuous_pitch(void)
{
    int bad=0;
    int32_t audio[2*CTL];
    home_with(NULL);stop_transport();
    turn(EN_ALGO,-6); harmony=(hm_song){0};song.octave=0;
    track_t *t=&trk[0];
    t->p[P_VOICE]=V_POLY;
    t->p[P_ED_PIT]=t->p[P_LD_PIT]=t->p[P_GLIDE]=0;
    t->p[P_E0]=0;t->p[P_MUTE]=0;
    press(B_ARP);tap_key(7);
    press(B_SEQ);turn(EN_PRESET,1);turn(EN_K2,32);
    press(B_FX);tap_key(black(1));
    press(B_ENV);tap_key(white(CP_DETUNE-CP_CRUSH));turn(EN_K2,8);
    tap_key(black(2));turn(EN_K2,-15);
    tap_key(white(CP_LPF-1));
    press(B_PLAY);
    for (int j=0;j<20;j++) mix_block(audio,CTL);
    uint16_t ver=spt_sw_ver[0];
    uint32_t events=ntn;
    voice_t *v=t->v;
    for (int i=0;i<NVOICE;i++) if (t->v[i].gate && t->v[i].hit_fx.pattern) v=t->v+i;
    uint32_t age=v->age;
    bad+=check("held pattern starts with UNISON, DETUNE and VIBRATO",
        v->gate && v->hit_fx.pattern && v->hit_fx.detune==23 && v->hit_fx.unison==3 &&
        v->hit_fx.vibrato==5 && spt_published(0,0)->ev[0].ec==32);
    tap_key(black(3));pfx_sync();
    cp_op o=cp_get(0)->row->ops[cp.slot];
    bad+=check("fourth black key inserts neutral PITCH without cutting the note",
        o.type==CP_PITCH && !cp_display_amount(&o) && !pfx[0].pitch_ct16 && spt_sw_ver[0]==ver);
    turn(EN_K2,-60);pfx_sync();
    bad+=check("static bend reaches -250 cents",pfx[0].pitch_ct16==-250*16 &&
        cp_display_amount(&cp_get(0)->row->ops[cp.slot])==-250);
    turn(EN_K2,100);pfx_sync();
    bad+=check("static bend reaches +250 cents",pfx[0].pitch_ct16==250*16);
    midi_bend_target[0]=midi_bend_q8[0]=-17;
    duck_clock=0;
    uint32_t before=v->ph[2], inc=pitch_inc(v->pitch16+40-2);
    track_render(t,audio,CTL);
    bad+=check("fractional negative MIDI bend adds to static PITCH",
        v->ph[2]-before==CTL*(inc+(inc>>12)*13));
    midi_bend_target[0]=midi_bend_q8[0]=0;
    for (int j=0;j<4;j++) { tap_key(black(3));turn(EN_K2,50); }
    pfx_sync();
    bad+=check("stacked PITCH is limited to one octave",pfx[0].pitch_ct16==1200*16);
    for (int j=0;j<4;j++) press(B_EDIT);
    turn(EN_K2,-50);
    btn_down(B_LFO);frame();turn(EN_K2,-15);turn(EN_K3,15);turn(EN_K4,31);btn_up(B_LFO);frame();
    pfx_sync();
    cp_track *p=cp_get(0);
    const mx_src *s=mx_get(p,&p->row->ops[cp.slot]);
    bad+=check("PITCH signed endpoints and 32-bar independent time",
        s && s->shape==MX_SIN && mx_display(CP_PITCH,s->lo)==-200 &&
        mx_display(CP_PITCH,s->hi)==200 && mx_ticks(s)==32*3584);
    int ok=1;
    for (int j=0;j<4;j++) {
        pfx_tick=j*8*3584;
        pfx_motion(&pfx[0],&pfx_active[0]);
        int ct=j==1 ? 200 : j==3 ? -200 : 0;
        ok &= pfx[0].pitch_ct16==16*ct;
        uint32_t phase=v->ph[2];
        duck_clock=0;
        track_render(t,audio,CTL);
        ok &= v->ph[2]-phase==CTL*pitch_inc(v->pitch16+ct*16/100);
    }
    bad+=check("sine moves the centre oscillator both ways, retaining the voice and width",
        ok && v->hit_fx.detune==23 && v->age==age && v->gate);
    tap_key(black(3));turn(EN_K2,7);pfx_sync();
    bad+=check("two PITCH effects sum on the held voice",pfx[0].pitch_ct16==35*16);
    press(B_REC);pfx_sync();
    bad+=check("bypassing a bend restores centre without clearing the filter",
        !pfx[0].pitch_ct16 && pfx[0].taps && spt_sw_ver[0]==ver);
    press(B_REC);pfx_sync();
    turn(EN_K3,1);pfx_sync();
    uint32_t cycle=spt_c;
    spt_c=1;spt_s=0;pfx_sync();
    bad+=check("period excludes the second bend during bar two",pfx[0].pitch_ct16>0 &&
        pfx[0].pitch_ct16<45*16);
    spt_c=cycle;pfx_sync();
    press(B_EDIT);pfx_sync();
    bad+=check("deleting PITCH keeps the sustained note and source version",
        spt_sw_ver[0]==ver && pfx[0].pitch_ct16==0 && ntn==events && spt_nq[0] && v->age==age);
    btn_down(B_EDIT);frame();turn(EN_K1,1);btn_up(B_EDIT);frame();
    press(B_HOME);turn(EN_K1,-1);pfx_sync();
    bad+=check("Home shifts a live pitch range without a retrigger",
        spt_sw_ver[0]==ver && pfx[0].pitch_ct16==-5*16 && cp_get(0)->pins.key[0]);
    trk_note_on(t,72,100);
    voice_t *live=0;
    for (int i=0;i<NVOICE;i++) if (t->v[i].gate && t->v[i].note==72) live=t->v+i;
    if (live) {
        uint32_t ph=live->ph[0];
        track_render(t,audio,CTL);
        bad+=check("a simultaneous live key stays in tune",!live->hit_fx.pattern &&
            live->ph[0]-ph==CTL*pitch_inc(72*16));
    } else bad+=check("live voice allocated",0);
    trk_note_off(t,72);
    stop_transport();mix_block(audio,CTL);
    bad+=check("stop clears the bend",!pfx[0].pitch_ct16);
    char saved[SPT_CODE_MAX+1];
    strcpy(saved,spt_source(0));spt_clear(0);
    ok=!load(0,saved);
    p=cp_get(0);
    s=mx_get(p,&p->row->ops[4]);
    bad+=check("signed PITCH and Home assignment survive a source round trip",
        ok && !p->locked && p->pins.key[0] && s && mx_display(CP_PITCH,s->lo)==-205 &&
        mx_display(CP_PITCH,s->hi)==195 && mx_ticks(s)==32*3584 && !cp_allowed(CP_PITCH,1));
    press(B_HOME);home_with(NULL);stop_transport();
    return bad;
}

static int oscillator_effects(void)
{
    int bad=0,ok=1;
    home_with(NULL);stop_transport();
    turn(EN_ALGO,-6);
    harmony=(hm_song){0};
    song.octave=0;
    press(B_ARP);tap_key(7);turn(EN_K2,7);
    press(B_FX);press(B_ENV);tap_key(white(CP_DETUNE-CP_CRUSH));
    btn_down(B_LFO);frame();turn(EN_K2,-100);turn(EN_K3,11);btn_up(B_LFO);frame();
    const int widths[]={25,43,50,43,25,7,0,7};
    for (int cos=0;cos<2;cos++) {
        if (cos) press(B_LFO);
        for (int j=0;j<8;j++) {
            spt_fill(0,2*j,spt_ep);
            const spt_slot *s=spt_published(0,2*j);
            ok &= s->n==1 && s->ev[0].detune==1+widths[(j+2*cos)%8];
        }
    }
    bad+=check("one note x8 samples SIN and COS at each repeat including zero width",ok);
    press(B_REC);
    bad+=check("bypass removes the oscillator override",!spt_published(0,0)->ev[0].detune);
    press(B_REC);
    tap_key(black(1));tap_key(black(2));
    btn_down(B_LFO);frame();turn(EN_K2,10);turn(EN_K4,2);btn_up(B_LFO);frame();
    char saved[SPT_CODE_MAX+1];
    strcpy(saved,spt_source(0));
    spt_clear(0);
    ok=!load(0,saved) && !cp_get(0)->locked;
    spt_ev e=spt_published(0,0)->ev[0];
    hit_fx_t fx=spt_published(0,0)->fx;
    bad+=check("UNISON and VIBRATO depth and rate reload alongside per-hit width",
        ok && e.detune==51 && fx.unison==3 && fx.vibrato==30 && fx.rate==7);
    track_t *t=&trk[0];
    t->p[P_VOICE]=V_MONO;
    t->p[P_PRIO]=0;
    t->p[P_MUTE]=0;
    t->p[P_E0]=1;t->p[P_E1]=12;t->p[P_E2]=0;
    spt_note(t,0,&e,fx);
    voice_t *v=t->v;
    bad+=check("mono pattern preserves the musical pitch",v->pitch16==e.note*16 && v->hit_fx.detune==51);
    trk_note_on(t,e.note+4,100);
    bad+=check("live keys do not inherit pattern oscillators or vibrato",
        !v->hit_fx.detune && !v->hit_fx.unison && !v->hit_fx.vibrato);
    trk_note_off(t,e.note+4);
    bad+=check("mono fallback recovers the held note's effects",v->hit_fx.detune==51 && v->hit_fx.rate==7);
    int32_t buf[CTL]={0};
    vmod_t m={.pitch16=60*16,.inc=pitch_inc(60*16),.amp0=32767,.amp1=32767};
    v->ph[0]=v->ph[1]=v->ph[2]=0;
    analog_render(t,v,buf,CTL,&m);
    bad+=check("MIX zero still renders two wings around the root plus a centre",
        v->ph[0]==CTL*cents_inc(960,-25,0) && v->ph[1]==CTL*cents_inc(960,25,0) &&
        v->ph[2]==CTL*m.inc && t->p[P_E1]==12 && !t->p[P_E2]);
    /* ANGLE T3 uses SUPER and 100 ct DETUNE. Compare actual PCM from
     * identical oscillator and filter state, including bypass of UNISON. */
    int32_t pcm[4][CTL]={{0}};
    t->p[P_E0]=AW_SUPER;
    for (int n=0;n<4;n++) {
        voice_t copy=*v;
        copy.hit_fx=(hit_fx_t){.unison=n,.detune=101};
        analog_render(t,&copy,pcm[n],CTL,&m);
    }
    bad+=check("SUPER compares equal for DETUNE alone and UNISON 3, distinct for 1 and 2",
        !memcmp(pcm[0],pcm[3],sizeof buf) && memcmp(pcm[1],pcm[2],sizeof buf) &&
        memcmp(pcm[1],pcm[3],sizeof buf) && memcmp(pcm[2],pcm[3],sizeof buf));
    t->p[P_E0]=1;
    /* Follow the centre oscillator through one held note. Its phase
     * increment changes with vibrato while the detune width stays latched. */
    uint32_t step[3];
    t->p[P_LD_PIT]=t->p[P_ED_PIT]=t->p[P_GLIDE]=0;
    v->pitch_cur=v->pitch16;
    for (int j=0;j<3;j++) {
        duck_clock=(j==0 ? 0 : j==1 ? 1 : 3)*FS/(4*fx.rate);
        uint32_t start=v->ph[2];
        track_render(t,buf,CTL);
        step[j]=v->ph[2]-start;
    }
    bad+=check("held VIBRATO crosses the root without retriggering or sweeping width",
        step[1]>step[0] && step[2]<step[0] && v->hit_fx.detune==51);
    spt_release(t);
    t->p[P_VOICE]=V_POLY;
    trk_note_on_fx(t,60,98,(hit_fx_t){.detune=51,.unison=2});
    trk_note_on_fx(t,64,98,(hit_fx_t){.detune=25,.unison=1});
    trk_note_on(t,67,98);
    int seen=0;
    for (int j=0;j<NVOICE;j++) {
        voice_t *voice=&t->v[j];
        if (!voice->gate) continue;
        voice->ph[0]=voice->ph[1]=0;
        analog_render(t,voice,buf,CTL,&m);
        if (voice->note==60 && voice->ph[0]==CTL*cents_inc(960,-25,0) &&
            voice->ph[1]==CTL*cents_inc(960,25,0)) seen|=1;
        if (voice->note==64 && voice->ph[0]==CTL*m.inc && voice->hit_fx.unison==1) seen|=2;
        if (voice->note==67 && !voice->hit_fx.detune && !voice->hit_fx.unison) seen|=4;
    }
    bad+=check("polyphonic stack keeps distinct unison settings and an independent live key",seen==7);
    trk_note_off(t,60);trk_note_off(t,64);trk_note_off(t,67);

    /* Reuse the same eight onsets for a nested value pattern, a random
     * per-hit source and an LFO with one full period between triggers. */
    mx_src *src=pfx_pending[0].bank.src;
    *src=(mx_src){.shape=MX_PAT,.time=3,.hi=100,.size=5,
                  .data={MX_SPLIT+1,12,MX_SPLIT+1,40,80}};
    ok=1;
    for (int j=0;j<8;j++) {
        spt_fill(0,2*j,spt_ep);
        ok &= spt_published(0,2*j)->ev[0].detune==1+(j<4 ? 12 : j<6 ? 40 : 80);
    }
    bad+=check("nested DETUNE PAT samples its subdivisions at note onsets",ok);
    src->shape=MX_NOTE;src->lo=10;src->hi=60;
    int first=-1,varied=0;
    for (int j=0;j<8;j++) {
        spt_fill(0,2*j,spt_ep);
        int width=spt_published(0,2*j)->ev[0].detune-1;
        if (!j) first=width;
        varied |= width!=first;
        ok &= width>=10 && width<=60;
    }
    bad+=check("NOTE draws a width inside the chosen range per trigger",ok && varied);
    src->shape=MX_SIN;src->time=0;
    for (int j=0;j<8;j++) {
        spt_fill(0,2*j,spt_ep);
        ok &= spt_published(0,2*j)->ev[0].detune==36;
    }
    bad+=check("eight hits at SIN x8 sample the same phase",ok);
    press(B_HOME);home_with(NULL);stop_transport();
    return bad;
}

static int native_fx_audio(void)
{
    int bad=0;
    home_with(NULL);stop_transport();
    turn(EN_ALGO,-6);press(B_ARP);tap_key(0);
    press(B_FX);press(B_ENV);tap_key(white(CP_ACCENT-CP_CRUSH));
    btn_down(B_LFO);frame();tap_key(white(0));tap_key(white(4));btn_up(B_LFO);frame();
    cp_track *p=cp_get(0);
    bad+=check("LFO plus keys accents only selected sixteenths",!mx_ui.on && !p->locked &&
        p->motion.used==1 && mx_value(p->motion.src,640,0)==640 &&
        mx_value(p->motion.src,640,224)==0 && mx_value(p->motion.src,640,896)==640 &&
        spt_published(0,0)->n==1 && spt_published(0,0)->ev[0].vel>114);
    press(B_EDIT);
    press(B_ENV);tap_key(white(CP_HARM-CP_CRUSH));
    press(B_ENV);tap_key(white(CP_STRUM-CP_CRUSH));
    const spt_slot *s=spt_published(0,0);
    bad+=check("STRUM spaces both pitches with a common note-off",s->n==2 && !s->ev[0].bnum &&
        s->ev[1].bnum==12*FS/1000 && s->ev[1].bden==spt_bar() && s->ev[1].ec==s->ev[0].ec);
    press(B_REC);
    s=spt_published(0,0);
    bad+=check("bypass restores simultaneous onsets",s->n==2 && !s->ev[1].bnum);
    press(B_ENV);tap_key(white(CP_HUMAN-CP_CRUSH));
    int time=0,vel=0,ok=1;
    for (int j=0;j<20;j++) {
        unsigned w=j*16;
        spt_ev e={0,1,j+1,0,1,55,98,1,0};
        spt_feel(0,w,&e,1,&(hit_fx_t){0});
        time+=e.bnum>0;vel+=e.vel!=98;
        ok &= e.vel>=88 && e.vel<=108 && e.bnum<=10*FS/1000 && e.ec==j+1;
    }
    bad+=check("HUMANIZE varies timing and velocity inside the original gate",ok && time && vel);
    press(B_HOME);home_with(NULL);stop_transport();
    turn(EN_ALGO,-6);press(B_ARP);tap_key(0);press(B_FX);
    press(B_ENV);tap_key(white(CP_DUCK-CP_CRUSH));
    btn_down(B_LFO);frame();turn(EN_K1,-6);turn(EN_K1,3);turn(EN_K2,-10);turn(EN_K2,1);turn(EN_K4,1);btn_up(B_LFO);frame();
    int32_t audio[2*CTL], in[CTL], dst[CTL]={0};
    press(B_PLAY);mix_block(audio,CTL);
    ok=pfx_type(pfx_active[0].op[0][0])==CP_DUCK && pfx_active[0].op[0][0].motion==28;
    for (int j=0;j<5;j++) {
        if (j==0) duck_hit(&trk[3],42);
        if (j==1) { drum_mute[3]|=1;duck_hit(&trk[3],36);drum_mute[3]&=~1; }
        if (j==2) duck_hit(&trk[3],36);
        if (j>=3) duck_clock+=FS*120/1000;
        for (int i=0;i<CTL;i++) { in[i]=10000;dst[i]=0; }
        pfx_voice(0,0,0,in,dst,CTL);
        ok &= j==2 ? dst[CTL-1]>=1990 && dst[CTL-1]<2050 :
              j==3 ? dst[CTL-1]>=5990 && dst[CTL-1]<6050 : dst[CTL-1]==10000;
    }
    bad+=check("DUCK ignores hat and muted kick, 80% dip on kick, 60% gain at 120 ms, full gain at 240 ms",ok);
    press(B_PLAY);mix_block(audio,CTL);
    press(B_EDIT);press(B_ENV);tap_key(white(CP_ACID-CP_CRUSH));
    press(B_PLAY);mix_block(audio,CTL);
    int peak=acid_env[0][0].decay;
    for (int i=0;i<210;i++) {spt_service();mix_block(audio,CTL);}
    bad+=check("ACID ENV opens at onset and decays independently of note duration",
        peak==32767 && acid_env[0][0].decay<1700 && pfx[0].low[0][0]);
    press(B_PLAY);mix_block(audio,CTL);press(B_HOME);clear_all();
    return bad;
}


static int direct_step_edit(void)
{
    int bad=0;
    home_with(NULL); stop_transport(); turn(EN_ALGO,-6);
    harmony=(hm_song){0}; song.octave=0;
    press(B_ARP);
    tap_key(7); press(B_LFO);
    bad+=check("LFO leaves note grouping alone",!zoom.depth && !wrap.count);
    tap_key(9); tap_key(11); tap_key(12);
    char saved[SPT_CODE_MAX+1];
    strcpy(saved,spt_source(0));
    int version=spt_sw_ver[0];
    turn(EN_SELECT,-2); press(B_ARP); turn(EN_PRESET,1);
    bad+=check("tap ARP opens just the selected step and mode alone allocates nothing",
        zoom.depth==1 && zoom.mode==CG_STACK && cp.cursor==1 && !wrap.count &&
        spt_sw_ver[0]==version && !strcmp(saved,spt_source(0)));
    press(B_HOME);
    bad+=check("HOME returns to the same step without changing the source",
        !zoom.depth && cp.page==CP_NOTES && cp.cursor==1 && spt_sw_ver[0]==version);
    turn(EN_K3,1); press(B_ARP); tap_key(14); tap_key(16);
    bad+=check("new members share the original step weight and preserve neighbours",
        has(spt_source(0),"60 [62 67 69]@2 64 65") && cp_get(0)->row->len==4);
    turn(EN_PRESET,-1);
    bad+=check("PRESETS changes an existing group immediately",
        zoom.mode==CG_RANDOM && has(spt_source(0),"60 [62|67|69]@2 64 65"));
    turn(EN_SELECT,-1); press(B_ARP); turn(EN_PRESET,1); tap_key(19);
    bad+=check("tap ARP nests a stack inside a random step",
        zoom.depth==2 && has(spt_source(0),"60 [62|[67,72]|69]@2 64 65"));
    press(B_HOME);
    bad+=check("HOME restores the parent mode and exact member",zoom.depth==1 &&
        zoom.at[0]==1 && zoom.mode==CG_RANDOM);
    turn(EN_SELECT,1); tap_key(7); press(B_EDIT); press(B_EDIT);
    bad+=check("a single remaining member inherits its step's duration",
        !cp_get(0)->groups.used && has(spt_source(0),"60 62@2 64 65"));
    tap_key(14); press(B_ARP); hold(B_HOME);
    bad+=check("holding HOME exits all levels without opening a second page",
        !cp.page && !zoom.depth && ui.home && has(spt_source(0),"60 [62 67]@2 64 65"));
    press(B_ARP); turn(EN_ALGO,3);
    tap_key(white(8)); tap_key(white(3)); tap_key(white(2));
    press(B_ARP); tap_key(white(7)); press(B_HOME);
    cp_track *kit=cp_get(3);
    const cp_row *row=&kit->row[cp.lane];
    const cp_cell *c=kit->cells+row->start;
    bad+=check("a drum roll occupies only the selected pad",kit->drum && row->len==16 &&
        c[2].group && c[3].note && c[8].note && cp.cursor==2);
    press(B_ARP); turn(EN_ALGO,-2);
    bad+=check("changing track leaves step detail",!zoom.depth && song.sel==1);
    tap_key(7); press(B_FX); press(B_ENV); tap_key(white(9));
    btn_down(B_LFO); frame(); turn(EN_K1,8); btn_up(B_LFO); frame();
    tap_key(0); tap_key(26); tap_key(13);
    press(B_ENV); turn(EN_K1,3); press(B_LFO);
    const mx_src *s=&cp_get(1)->motion.src[0];
    bad+=check("PAT wraps last two values with scalar modes only",s->size==5 &&
        s->data[0]==MX_SPLIT+1 && s->data[2]==MX_PICK+1 && !mx_ui.depth);
    press(B_LFO); tap_key(0);
    s=&cp_get(1)->motion.src[0];
    bad+=check("PAT can nest then continue on the next key",s->size==7 &&
        s->data[1]==MX_SPLIT+1 && s->data[3]==MX_PICK+1 && !s->data[6]);
    press(B_LFO); press(B_REC);
    s=&cp_get(1)->motion.src[0];
    bad+=check("PAT accepts the group and writes BASE",s->size==9 && s->data[8]==MX_BASE);
    strcpy(saved,spt_source(1));
    press(B_LFO); press(B_LFO);
    bad+=check("fourth value group refused before changing the pattern",wrap.count==2 &&
        !strcmp(saved,spt_source(1)));
    press(B_EDIT); press(B_FX); turn(EN_ALGO,1); press(B_ARP);
    tap_key(7); tap_key(9); press(B_ARP); tap_key(11); press(B_HOME); press(B_REC);
    bad+=check("back then REC continues after the edited step",
        !zoom.depth && has(spt_source(2),"60 [62 64] ~"));
    press(B_HOME);
    return bad;
}

/* A short panel score against the original eight-bar transcription.
 * Compare the voiced scheduler events as well as the raw degrees. */
static int structured_lead(void)
{
    int bad=0,ok=1,count=0;
    home_with(NULL); stop_transport();
    turn(EN_ALGO,-6);
    harmony=(hm_song){.tonic=7,.n=1,.chord={{.quality=HQ_MIN,.bars=1}}};
    harmony.link[0]=(hm_link){HM_SCALE,-1};
    song.octave=0;
    press(B_ARP);
    tap_key(7); turn(EN_K3,1);                           /* 0@2 */
    tap_key(0); press(B_ARP); turn(EN_PRESET,2); tap_key(2);
    press(B_ARP); tap_key(5); press(B_HOME); press(B_HOME); turn(EN_K3,2);
    tap_key(7); press(B_ARP); turn(EN_PRESET,2);
    tap_key(4); tap_key(9); tap_key(8); press(B_HOME); turn(EN_K3,2);
    bad+=check("three weighted steps keep nested alternatives",cp_get(0)->row[0].len==3 &&
        has(spt_source(0),"60@2 < 53 [55 58]>@3 < 60 57 62 61>@3"));
    press(B_SEQ); press(B_OCTDN); press(B_OCTDN);
    bad+=check("STRUCT samples the original melody and holds between hits",
        has(spt_source(0),".struct(\"1 1@2 1 1@2 1 1@3 1@2 1 1 1 1\").legato(.7)"));
    press(B_FX); tap_key(black(0)); turn(EN_K2,7);
    press(B_LFO); tap_key(12); tap_key(11); tap_key(7); tap_key(7);
    tap_key(9); press(B_ENV); press(B_LFO);
    press(B_FX);
    char saved[SPT_CODE_MAX+1];
    strcpy(saved,spt_source(0));
    spt_clear(0);
    bad+=check("ADD reloads with its own base, pattern and nested ALT",!load(0,saved) &&
        !cp_get(0)->locked && cp_get(0)->row[0].ops[0].amount==CP_ZERO+7 &&
        has(saved,".add(note(\"<12 11 7 <7 9>>\"))"));
    static const int degrees[][4]={{12,5,5,12},{11,6,9,8},{7,0,0,9},{7,2,5,8},
                                   {12,5,5,12},{11,6,9,8},{7,0,0,9},{9,4,7,10}};
    static const int weight[]={1,2,0,1,2,0,1,3,0,0,2,0,1,1,1,1};
    static const int minor[]={0,2,3,5,7,8,10};
    for (int w=0;w<40*16;w++) {
        int step=w%16,bar=w/16;
        int d=degrees[bar%8][step<4 ? 0 : step<7 ? 1 : step<10 ? 2 : 3];
        spt_fill(0,w,spt_ep);
        const spt_slot *s=spt_published(0,w);
        if (!s || s->n!=!!weight[step]) { ok=0; continue; }
        if (!s->n) continue;
        count++;
        const spt_ev *e=s->ev;
        ok &= e->note==55+12*(d/7)+minor[d%7] && e->bnum*16==step*e->bden &&
              e->ec==bar && e->enm*160==(step*10+7*weight[step])*e->eden;
    }
    bad+=check("SWITCH G minor matches 440 pitches, starts and ends over 40 bars",ok && count==440);
    turn(EN_K2,-10);
    bad+=check("negative ADD base preserves relative offsets",has(spt_source(0),"<2 1 -3 <-3 -1>>"));
    hold(B_SAVE);
    bad+=check("undo restores the base without rewriting the offsets",!strcmp(saved,spt_source(0)));
    press(B_REC);
    bad+=check("ADD bypass leaves the rhythm intact",!has(spt_source(0),".add(") && has(spt_source(0),".struct("));
    press(B_REC); press(B_LFO); turn(EN_K4,1); press(B_FX);
    bad+=check("ADD has its own duration",has(spt_source(0),".slow(2)") && !cp_get(0)->locked);
    turn(EN_K3,1);
    bad+=check("ADD respects periodic FX windows",has(spt_source(0),".every(2,x=>x.add("));
    press(B_SEQ); tap_key(white(0));
    bad+=check("custom gate allows a leading rest",has(spt_source(0),".struct(\"~ 1@2"));
    press(B_LFO);
    bad+=check("bypass keeps custom gate and three editable steps",!has(spt_source(0),".struct(") &&
        cp_get(0)->row[0].len==3 && cp_get(0)->row[0].gate_off);
    press(B_LFO); press(B_REC); turn(EN_PRESET,1); turn(EN_K2,2); turn(EN_PRESET,-1);
    bad+=check("reset restores SWITCH and gate clock stays independent",has(spt_source(0),".slow(2).struct(\"1 1@2"));
    turn(EN_K1,5);
    sp_event ev[8]; sp_error err;
    bad+=check("empty grid produces silence",!cp_get(0)->locked &&
        sp_query(&spt_part[0],spt_at(0),spt_at(16),ev,8,&err)==0);
    tap_key(white(15)); turn(EN_K2,1);
    bad+=check("rotation wraps the last hit to beat one",has(spt_source(0),".struct(\"1@16\")"));
    turn(EN_K3,-15); turn(EN_K2,-1); tap_key(white(0));
    bad+=check("one-step grid keeps source editable",!cp_get(0)->locked && cp_get(0)->row[0].len==3);
    press(B_HOME); home_with(NULL); stop_transport();
    turn(EN_ALGO,-6); harmony=(hm_song){0}; song.octave=0;
    press(B_ARP); tap_key(7);
    press(B_FX); tap_key(black(0)); turn(EN_K2,-5);
    int n=sp_query(&spt_part[0],spt_at(0),spt_at(16),ev,8,&err);
    bad+=check("negative static ADD works without Harmony",n==1 && ev[0].note==55);
    press(B_LFO); tap_key(7); tap_key(9); turn(EN_K4,-1); press(B_FX);
    press(B_SEQ); press(B_OCTDN); press(B_OCTDN); turn(EN_K1,1); turn(EN_K3,-12);
    n=sp_query(&spt_part[0],spt_at(0),spt_at(16),ev,8,&err);
    bad+=check("two offset steps per bar are sampled by four gates",n==4 &&
        ev[0].note==55 && ev[1].note==55 && ev[2].note==57 && ev[3].note==57);
    press(B_FX); tap_key(white(10)); tap_key(black(0)); turn(EN_K2,2);
    n=sp_query(&spt_part[0],spt_at(0),spt_at(16),ev,8,&err);
    bad+=check("stacked ADD precedes chromatic octave shift",n==4 &&
        ev[0].source_note==58 && ev[0].note==69 && ev[3].note==71);
    press(B_HOME); clear_all(); harmony=(hm_song){0};
    return bad;
}

static int clear_patterns(void)
{
    int bad=0;
    char saved[SPT_CODE_MAX+1];
    home_with(NULL); stop_transport();
    set_engine_of(&trk[1],ENGI_DRUM);
    trk[1].engine=trk[1].eng_req;
    press(B_ARP); turn(EN_ALGO,-6); tap_key(white(0));
    turn(EN_ALGO,1);
    /* SWITCH T2 has only a clap, while the initial selection is kick. */
    tap_key(black(2)); tap_key(white(4)); tap_key(white(12));
    press(B_SEQ); map_home(0,0); press(B_ARP);
    tap_key(black(0)); hold(B_ARP);
    strcpy(saved,spt_source(1));
    press(B_EDIT);
    bad+=check("T2 offers kit clear from an empty kick lane",cp.page==CP_LIST && cp.clear &&
        !cp_get(1)->row[0].len && cp_get(1)->row[2].len && cp_get(1)->pins.key[0]);
    turn(EN_ALGO,1); turn(EN_SELECT,-1); tap_key(black(2)); press(B_OCTDN);
    bad+=check("cancel keeps the original lane and kit",!cp.clear && song.sel==1 && !cp.lane &&
        !strcmp(saved,spt_source(1)));
    press(B_EDIT); press(B_OCTUP);
    bad+=check("kit clear leaves T1 and drum engine intact",!spt_len[1] && spt_len[0] &&
        cp_get(1)->drum && !cp_get(1)->pins.key[0]);
    hold(B_SAVE);
    bad+=check("one undo restores the clap and Home assignment",!strcmp(saved,spt_source(1)));
    press(B_ARP); hold(B_EDIT);
    bad+=check("empty lane hold gives feedback",!cp.clear && !strcmp(cp.notice,"LANE EMPTY"));
    tap_key(white(0)); tap_key(white(4)); press(B_EDIT); turn(EN_PRESET,1);
    bad+=check("short EDIT and PRESETS leave the drum grid intact",cp_get(1)->row[0].len==16 &&
        cp_get(1)->cells[cp_get(1)->row[0].start+4].note);
    press(B_REC);
    cp_track *p=cp_get(1);
    bad+=check("REC clears one hit",!cp.clear && p->cells[p->row[0].start].note &&
        !p->cells[p->row[0].start+4].note);
    tap_key(black(2)); strcpy(saved,spt_source(1));
    hold(B_EDIT);
    bad+=check("lane prompt leaves the selected hit intact",cp.clear && !strcmp(saved,spt_source(1)));
    press(B_OCTDN);
    bad+=check("cancel lane clear preserves both patterns",!cp.clear && !strcmp(saved,spt_source(1)));
    hold(B_EDIT); press(B_OCTUP);
    p=cp_get(1);
    bad+=check("confirmed lane clear removes just clap and its assignment",
        p->row[0].len && !p->row[2].len && !p->pins.key[0]);
    hold(B_SAVE);
    bad+=check("undo lane clear restores both patterns",!strcmp(saved,spt_source(1)));
    hold(B_ARP); press(B_EDIT); press(B_OCTUP);
    bad+=check("one confirmation clears multiple lanes",!spt_len[1] && !cp_get(1)->used);
    press(B_EDIT);
    bad+=check("empty kit gives feedback",!cp.clear && !strcmp(cp.notice,"KIT EMPTY"));
    turn(EN_ALGO,-1); press(B_EDIT); press(B_OCTUP);
    bad+=check("melodic clear still works",!spt_len[0]);
    hold(B_SAVE); press(B_EDIT);
    load(0,"note(60)"); press(B_OCTUP); press(B_EDIT);
    bad+=check("stale confirmation leaves a clean editor",!cp.clear &&
        !cp_get(0)->used && !cp_get(0)->pins.key[0]);
    press(B_HOME); clear_all();
    return bad;
}

static int weighted_source(void)
{
    int bad=0;
    home_with(NULL); stop_transport(); turn(EN_ALGO,-6);
    harmony=(hm_song){0}; song.octave=0;
    press(B_ARP);
    tap_key(7); tap_key(9); tap_key(11);
    int version=spt_sw_ver[0];
    turn(EN_PRESET,1); press(B_LFO); press(B_ENV);
    bad+=check("old note shortcuts cannot add alternates or groups",!wrap.count &&
        !zoom.depth && version==spt_sw_ver[0]);
    turn(EN_SELECT,-2); turn(EN_K3,1);
    sp_event e[8];
    sp_error err;
    int n=sp_query(&spt_part[0],spt_at(0),spt_at(16),e,8,&err);
    bad+=check("weight two holds one onset for half the phrase",
        has(spt_source(0),"60@2 62 64") && n==3 && !e[0].begin.num &&
        2*e[0].end.num==e[0].end.den && 2*e[1].begin.num==e[1].begin.den &&
        4*e[2].begin.num==3*e[2].begin.den);
    turn(EN_K2,1);
    n=sp_query(&spt_part[0],spt_at(0),spt_at(16),e,8,&err);
    bad+=check("repeat two retriggers within the weighted span",n==4 &&
        4*e[1].begin.num==e[1].begin.den && 2*e[2].begin.num==e[2].begin.den);
    turn(EN_K2,-1); press(B_REC);
    n=sp_query(&spt_part[0],spt_at(0),spt_at(16),e,8,&err);
    bad+=check("replacing a note with a rest preserves its span",
        has(spt_source(0),"~@2 62 64") && n==2 && 2*e[0].begin.num==e[0].begin.den);
    turn(EN_K3,1);
    char saved[SPT_CODE_MAX+1];
    strcpy(saved,spt_source(0)); spt_clear(0);
    int failed=load(0,saved);
    n=sp_query(&spt_part[0],spt_at(0),spt_at(16),e,8,&err);
    bad+=check("edited rest weight survives panel reload",!failed && !cp_get(0)->locked &&
        cp_get(0)->cells[0].weight==2 && n==2 && 5*e[0].begin.num==3*e[0].begin.den);
    press(B_SEQ); turn(EN_PRESET,1); turn(EN_K2,2);
    press(B_ARP); turn(EN_SELECT,-4); turn(EN_SELECT,1);
    bad+=check("audition locates the second bar after a weighted rest",
        cp.cursor==1 && cp_work.row.cycles==2 && cp_source_beat(&cp_work.row)==4);
    hold(B_ARP); turn(EN_SELECT,1);
    bad+=check("SELECT no longer duplicates ALGO in Instruments",cp.page==CP_LIST && !song.sel);
    press(B_HOME);
    return bad;
}

static int compressed_rests(void)
{
    int bad=0;
    home_with(NULL); stop_transport(); turn(EN_ALGO,-6);
    harmony=(hm_song){0}; song.octave=0;
    press(B_ARP);
    /* Each block has 22 pixels of usable width inside the cursor. */
    int fit=1;
    for (int n=2;n<CP_CAP;n++) {
        int32_t ink[4];
        char count[8];
        fmt_int(count,n);
        text_ink(n<100 ? &AF_M : &AF_S,count,ink);
        if (ink[2]-ink[0]>22 || ink[2]<=ink[0]) fit=0;
    }
    bad+=check("all folded counts fit inside the selection border",fit);
    tap_key(7);
    for (int i=0;i<6;i++) press(B_REC);
    /* The second block is a trailing plus, then a numbered gap.
     * The diagonal starts at x+4 in the upper and lower bands. */
    frames(64);
    uint16_t stripe=host_screen[88*240+41];
    bad+=check("a folded tail has stripes around its plus",
        stripe!=host_screen[88*240+42] && stripe==host_screen[113*240+41] &&
        host_screen[98*240+50]!=host_screen[98*240+43]);
    tap_key(14);
    int before=spt_sw_ver[0];
    turn(EN_SELECT,-1);
    frames(64);
    bad+=check("the rest count keeps both stripes and the plain append slot stays clear",
        host_screen[88*240+41]==stripe && host_screen[113*240+41]==stripe &&
        host_screen[88*240+97]==host_screen[88*240+98]);
    bad+=check("six rests form one block starting after the first note",cp.cursor==1);
    turn(EN_SELECT,-1); turn(EN_SELECT,2);
    bad+=check("two turns cross one note and a whole gap",cp.cursor==7);
    turn(EN_SELECT,-1); press(B_ARP);
    turn(EN_SELECT,2);
    frames(64);
    bad+=check("expanded single rests have no stripes",
        host_screen[88*240+41]==host_screen[88*240+42] &&
        host_screen[113*240+41]==host_screen[113*240+42]);
    bad+=check("gap drill-down addresses original positions without rewriting the pattern",
        zoom.lo==1 && zoom.end==7 && cp.cursor==3 && before==spt_sw_ver[0]);
    tap_key(11);
    sp_event e[8]; sp_error err;
    int n=sp_query(&spt_part[0],spt_at(0),spt_at(16),e,8,&err);
    bad+=check("inserting E splits the gap into two and three rests, G stays at 7/8",
        has(spt_source(0),"60 ~ ~ 64 ~ ~ ~ 67") && n==3 &&
        8*e[1].begin.num==3*e[1].begin.den && 8*e[2].begin.num==7*e[2].begin.den);
    press(B_ARP); tap_key(12); press(B_HOME);
    bad+=check("step detail within a gap returns to the fixed interval",
        !zoom.depth && zoom.end==7 && cp.cursor==3 && has(spt_source(0),"60 ~ ~ [64 65] ~ ~ ~ 67"));
    turn(EN_SELECT,99); tap_key(9); tap_key(10);
    bad+=check("writing at the edge cannot run into the next note",
        cp.cursor==6 && has(spt_source(0),"[64 65] ~ ~ 62 67"));
    press(B_EDIT); press(B_HOME);
    bad+=check("deleting inside the gap restores silence and HOME selects its start",
        !zoom.end && cp.cursor==4 && has(spt_source(0),"[64 65] ~ ~ ~ 67"));
    tap_key(7);
    bad+=check("direct entry on a compressed gap fills only its first position",
        has(spt_source(0),"[64 65] 60 ~ ~ 67"));
    turn(EN_SELECT,1); press(B_REC);
    bad+=check("REC on a selected gap extends the gap",has(spt_source(0),"[64 65] 60 ~ ~ ~ 67"));
    press(B_EDIT);
    bad+=check("EDIT on a closed gap removes one position",has(spt_source(0),"[64 65] 60 ~ ~ 67"));
    press(B_HOME);
    home_with(NULL); stop_transport(); turn(EN_ALGO,-6);
    press(B_ARP); press(B_REC); press(B_REC); press(B_REC);
    turn(EN_SELECT,-1); press(B_ARP);
    bad+=check("an all-rest row has one editable plus",cp.cursor==0 && zoom.end==3);
    turn(EN_SELECT,2); tap_key(7); hold(B_HOME);
    bad+=check("holding HOME closes a gap and preserves the written length",
        !cp.page && !zoom.end && has(spt_source(0),"~ ~ 60"));
    return bad;
}

int main(void)
{
    int bad;
    setvbuf(stdout, NULL, _IONBF, 0);
    bad = knobs() + next_window() + cards() + panel_decode() + messages();
    bad += composer();
    bad += pattern_fx();
    bad += cutoff_sweep();
    bad += display_views();
    bad += more_effects();
    bad += stable_pattern_display();
    bad += harmony_panel();
    bad += harmony_midbar();
    bad += scales_panel();
    bad += grouped_notes();
    bad += home_controls();
    bad += automatic_motion();
    bad += value_patterns();
    bad += direct_controls();
    bad += native_tools();
    bad += native_rib();
    bad += oscillator_effects();
    bad += continuous_pitch();
    bad += native_fx_audio();
    bad += clear_patterns();
    bad += direct_step_edit();
    bad += structured_lead();
    bad += weighted_source();
    bad += compressed_rests();
    printf("%s\n", bad ? "SPT UI TEST FAILED" : "spt ui tests passed");
    return bad != 0;
}

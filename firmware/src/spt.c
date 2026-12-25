/* SPDX-License-Identifier: GPL-3.0-only */
/* Pattern tracks (the fork): a track's Strudel code, compiled by the strudel-fm1 engine (firmware/strudel, AGPL-3.0;
 * its README.md and include/sp.h). A track is a pattern track while it holds code. Main loop only: no two sp_* calls
 * may overlap (sp.h), so none of these runs from the audio interrupt or a USB callback.
 *
 * The engine's sources are part of this compilation unit (felucca.c and tests/hostsim.c include this file before
 * seq.c), so its statics are Felucca's like any other. Each of its files was a unit of its own; they are included
 * here unchanged, with these names renamed around them (spt_<file>_<name>):
 *   - a static defined again by a later file of the engine: signal.c ONE; structure.c ONE, two; tonal.c floor_div,
 *     has_colon, is_digit, slen, two; parse.c clamp16, fail_at, is_digit, peek, tree_full; funcs.c arith, fail,
 *     has_colon, list, slen; sp.c ONE, ZERO;
 *   - a static of the engine that Felucca's code after it defines too (the host tests): pattern.c list, load;
 *     parse.c at, call, name_is, slot.
 * Nothing else clashes: no file-scope variable of the engine shares a name with Felucca's (two would merge
 * silently as tentative definitions), and no macro of Felucca's (nor of the C library the host tests use) is a word
 * of the engine's code, but for tests/hostsim.c's empty __attribute__, which only drops the engine's SP_NOINLINE in
 * the host tests. The engine's own macros are undefined after it (sp.h's SP_ limits stay), so none reaches
 * Felucca's code. A new clash is a compile error ("redefinition of"): rename it here. */

/* ------------------------------------------------------------ the engine --- */
#define SP_EXTERNAL_TREE 1
#include "../strudel/include/sp.h"
#ifdef STRUDEL_DEVICE
#include "wide.c"
#define SP_MUL_OVERFLOW wide_mul_overflow
#endif
#include "../strudel/src/rat.c"
#include "../strudel/src/pool.c"
#define list spt_pattern_list
#define load spt_pattern_load
#include "../strudel/src/pattern.c"
#undef list
#undef load
#define ONE spt_signal_ONE
#include "../strudel/src/signal.c"
#undef ONE
#define ONE spt_structure_ONE
#define two spt_structure_two
#include "../strudel/src/structure.c"
#undef ONE
#undef two
#define floor_div spt_tonal_floor_div
#define has_colon spt_tonal_has_colon
#define is_digit spt_tonal_is_digit
#define slen spt_tonal_slen
#define two spt_tonal_two
#include "../strudel/src/tonal.c"
#undef floor_div
#undef has_colon
#undef is_digit
#undef slen
#undef two
#include "../strudel/src/mini.c"
#define at spt_parse_at
#define call spt_parse_call
#define clamp16 spt_parse_clamp16
#define fail_at spt_parse_fail_at
#define is_digit spt_parse_is_digit
#define name_is spt_parse_name_is
#define peek spt_parse_peek
#define slot spt_parse_slot
#define tree_full spt_parse_tree_full
#include "../strudel/src/parse.c"
#undef at
#undef call
#undef clamp16
#undef fail_at
#undef is_digit
#undef name_is
#undef peek
#undef slot
#undef tree_full
#define arith spt_funcs_arith
#define fail spt_funcs_fail
#define has_colon spt_funcs_has_colon
#define list spt_funcs_list
#define slen spt_funcs_slen
#include "../strudel/src/funcs.c"
#undef arith
#undef fail
#undef has_colon
#undef list
#undef slen
#define ONE spt_sp_ONE
#define ZERO spt_sp_ZERO
#include "../strudel/src/sp.c"
#undef ONE
#undef ZERO
/* the engine's own macros (src/), but for its include guards */
#undef ARG_SLOT
#undef DIGIT
#undef FAR
#undef F_VARARGS
#undef MSG_CODE_DEPTH
#undef MSG_CYCLES
#undef MSG_DEPTH
#undef MSG_LAMBDA_DEPTH
#undef MSG_MINI_DEPTH
#undef MSG_OVERFLOW
#undef MSG_SCRATCH
#undef MSG_VISITS
#undef NAME_OCT
#undef NAME_TONAL
#undef NOFX
#undef NSCALES
#undef NSCALES_FELUCCA
#undef NSCALE_ALIASES
#undef PF_MARK
#undef PF_UNKNOWN
#undef SH_OTHER
#undef SH_PLAYED
#undef SH_SEEN
#undef SIGNAL
#undef SIG_ONE
#undef SOMETIMES
#undef SP_MSG_TREE_FULL
#undef SP_NOINLINE
#undef VAR
#undef V_ALL
#undef V_CONTROLS

/* ------------------------------------------------------- pattern tracks --- */
#define SPT_CODE_MAX 2000u               /* a track's code: bytes 0x20..0x7E, \n and \t */

#ifndef SPT_TRACE
#define SPT_TRACE(t, note, vel, on)      /* every pattern note on (on 1) and off (on 0) of track t (the tests) */
#endif

/* Only the main loop touches trees. Each part keeps its own root and
 * sliders. Nodes use relative byte offsets, so moving a tree only changes
 * its base. Four previous full-size patterns still fit, even on restore. */
#define SPT_ARENA_BYTES (4u * SP_TREE_BYTES)
static uint64_t spt_arena[SPT_ARENA_BYTES/8u] __attribute__((section(".pool")));
static sp_part spt_part[NTRK] __attribute__((section(".pool")));
#ifdef SP_SHARED_CANVAS
#define spt_spare cv_workspace.pattern.spare
#define spt_compile_tree cv_workspace.pattern.compile_tree
#define SPT_SYNC() lcd_sync()
#else
#define SPT_SYNC() ((void)0)
static uint64_t spt_compile_tree[SP_TREE_BYTES/8];
static sp_part spt_spare;                /* a load compiles here and is copied over the track's on success, so the
                                          * old pattern plays until then and through a typo (sp.h) */
#endif
#define SPT_SOURCE_TOTAL 8000u
#define SPT_STORE_PAY_MAX 8160u       /* storage.c's two-sector long payload */
static char spt_text[SPT_SOURCE_TOTAL+NTRK] __attribute__((section(".pool")));
static volatile uint16_t spt_len[NTRK];  /* published lengths, read by audio */

/* One terminator per track, even for empty parts. Never retain a source
 * pointer across an edit. The ISR reads lengths, never this byte array. */
static char *spt_source(uint32_t t)
{
    uint32_t at=t;
    for (uint32_t j=0;j<t;j++) at+=spt_len[j];
    return spt_text+at;
}
static void spt_replace_source(uint32_t t,const char *src,uint32_t len)
{
    char *dst=spt_source(t);
    uint32_t old=spt_len[t], tail=NTRK-1-t;
    for (uint32_t j=t+1;j<NTRK;j++) tail+=spt_len[j];
    if (len>old) for (uint32_t j=tail;j;j--) dst[len+j]=dst[old+j];
    if (len<old) for (uint32_t j=1;j<=tail;j++) dst[len+j]=dst[old+j];
    if (len) memcpy(dst,src,len);
    dst[len]=0;
    spt_len[t]=(uint16_t)len;
}

/* ------------------------------------------------------------- playing --- */
/* The main loop (spt_service, spt_load, spt_clear) queries each pattern track's notes ahead, a window of 1/16 cycle
 * at a time, into that track's slots; the audio interrupt (spt_advance, spt_block, from events_block / seq_tick) only
 * reads the slots and fires trk_note_on / trk_note_off. One writer per variable: the main loop writes the slots and
 * the switch (spt_sw_*), the interrupt everything else; a slot's window tag is stored last (RING_PUBLISH, as the MIDI
 * rings). Prepare each window off-line, then exchange its pointer in a single aligned store. On the FM-1
 * the audio interrupt runs on the main core. When the main loop resumes, the interrupt has finished reading
 * the old slot, so a single scratch slot suffices across every window and track.
 *
 * Time: one cycle = one bar, cycle 0 from PLAY. On the internal clock a bar is Felucca's own (spt_bar): 16 1/16 steps
 * as seq_tick counts them, 16 x div_samples(1/16), a whole number of samples a step with no remainder carried (the
 * click counts the same, seq.c click_beat_len), so a pattern stays in step with the step tracks and the click; it is
 * 4 x (beat_samples() mod 4) samples (at most 12) shorter than 4 x beat_samples(). Under the external clock a bar is
 * 4 x beat_samples() at the measured tempo, as its pulses count it (96 a bar). spt_L is the bar in use. The position
 * is the cycle and the samples into it at spt_L: exact at a steady tempo (an integer count, nothing rounded per
 * block). On the internal clock it is Felucca's own step position (seq_tick's of a 1/16 track, the click's) plus
 * spt_lag samples: CTL from PLAY (their step 0 counts from the end of PLAY's block). A tempo change (the encoder, tap
 * tempo, the editor's parameter set, a GLO layer put back: whatever sets G_BPM, read here each block through
 * spt_bar) keeps it so (spt_retime): Felucca keeps the samples into its 1/16 step and compares them with the new
 * step's length, so the position becomes the same step and samples at the new length, plus 1..CTL samples that put
 * the next bar line on the start of the block Felucca's step 1 and the click fire in. What the position cannot take at
 * once is owed (spt_owe): a slower tempo just after a bar line waits at the cycle's start until Felucca's step 16 ends
 * (but a downbeat already played one block early, Ruling Y, stays played: in that one block of a bar of no whole
 * number of blocks, it is then up to the rest of step 16 before step 1); a faster tempo that moves the position past
 * windows the main loop has not fetched (a jump of more than about 2 windows: 2.8 x late in a step, up to 5 windows at
 * 40 -> 240 BPM) catches up as they are fetched, stopping a window short of the first one not fetched (spt_room): the
 * notes it passes play in the blocks they are reached, within 4 main-loop passes (88 blocks, 64 ms; 59 the most the
 * tests see) of Felucca's burst of steps, none dropped or skipped. From then on every downbeat plays in step 1's block
 * and each note at its fraction of the new bar (a bar of a whole number of blocks; else every other downbeat may play
 * a block early, as from PLAY), until the next change. The external clock's measured tempo (which changes up to 16
 * times a bar) rescales the samples into the cycle and carries the remainder (spt_rescale), so each change loses
 * under 1 / spt_L of a sample and none add up to a drift. Either is done before the block's due / late comparisons
 * (spt_c0, spt_s0), which are then all in the new bar; a note the change moved the position past fires in that block
 * or as it is caught up, never dropped as late (a main loop that stalls drops, counted, as at a steady tempo); nothing
 * played is played again. Under the external clock the position follows its pulses (spt_pulse): pulses since PLAY /
 * 96 cycles, plus the samples rendered since the last pulse's place at spt_L, computed whole each block and never going
 * back (a pulse interval is beat / 24 samples at the tempo measured on its pulse, so adding samples up would drift).
 * MIDI Continue goes on from the position's nearest pulse. An event's begin and end stay exact fractions of a cycle
 * (num / den); it fires in the block where it falls (begin < the block's end), offs before ons.
 *
 * Slots: windows 0 and 1 (cycle 0) have their own (spt_head), always ready, so PLAY and a restart play their
 * downbeat at once; the others go round SPT_RING slots, the window playing and the next SPT_AHEAD fetched (at least
 * 2 windows ahead: 125 ms at 240 BPM, more than 7 main-loop passes of 16 ms). A window holds at most SPT_WIN_MAX
 * events: more, or another query error, leaves it silent with the message (spt_status). A slot tagged with another
 * PLAY (spt_ep) or another code version than the one playing is not read.
 *
 * Late: an event that is due but begins before the block (its window arrived late, the main loop fell behind) is
 * dropped and counted, never played late; a window the main loop never fetched in time is counted when it skips it.
 * Note-offs: each track's own queue (SPT_OFFS, earliest last); full: the new note is dropped and counted, a sounding
 * note's off is never lost. Stop, PLAY, restart, a re-upload (at the next window) and a clear release every pattern
 * note. A muted track's notes are skipped, as trk_note_on skips them. */
#define SPT_WINS 16u                     /* query windows a cycle */
#define SPT_WIN_MAX 16u                  /* events a window holds */
#define SPT_RING 4u                      /* slots for windows 2..: the one playing and SPT_AHEAD more */
#define SPT_AHEAD 2u
#define SPT_OFFS 32u                     /* sounding pattern notes a track */
#define SPT_SKIP_MAX 16u                 /* windows the main loop missed: at most this many are counted */
#define SPT_NONE 0xFFFFFFFFu

typedef struct {
    uint32_t bnum, bden;                 /* begin: the window's cycle + bnum / bden */
    uint32_t ec, enm, eden;              /* end: cycle ec + enm / eden */
    /* MIDI data uses seven bits each. Cell numbers count source tokens. */
    uint32_t note:7, vel:7, cell:11, detune:7;
} spt_ev;
_Static_assert(SPT_CODE_MAX<2048 && sizeof(spt_ev)==24,"packed pattern event");
typedef struct {
    volatile uint32_t win;               /* the window held; SPT_NONE while the main loop writes the slot */
    uint16_t ver, ep;                    /* the code version (spt_sw_ver) and PLAY (spt_ep) it was fetched for */
    uint8_t n;
    hit_fx_t fx;                         /* UNISON and VIBRATO are constant within a window */
    spt_ev ev[SPT_WIN_MAX];              /* by begin */
} spt_slot;
_Static_assert(sizeof(spt_slot)==12+24*SPT_WIN_MAX,"packed pattern window");
typedef struct { uint32_t c, num, den; uint8_t note; uint16_t cell; } spt_off;
typedef struct { const char *msg; uint32_t dropped; } spt_stat;

/* the main loop's */
static spt_slot spt_pool[NTRK * (2 + SPT_RING) + 1] __attribute__((section(".pool")));
static spt_slot *volatile spt_ready[NTRK * (2 + SPT_RING)];
static spt_slot *spt_free = &spt_pool[NTRK * (2 + SPT_RING)];

static uint32_t spt_index(uint32_t t, uint32_t w)
{
    return t * (2 + SPT_RING) + (w < 2u ? w : 2u + w % SPT_RING);
}
static const spt_slot *spt_published(uint32_t t, uint32_t w)
{
    uint32_t i = spt_index(t, w);
    const spt_slot *p = spt_ready[i];
    return p ? p : &spt_pool[i];
}
static volatile uint16_t spt_sw_ver[NTRK];   /* the code version; the interrupt plays it from window spt_sw_win */
static volatile uint32_t spt_sw_win[NTRK];
static volatile uint8_t spt_live;        /* bit t: track t is a pattern track, or its switch is still to come (else the
                                          * interrupt skips it: Felucca's own tracks cost one test a block) */
static uint16_t spt_hver[NTRK][2], spt_hgen[NTRK][2];   /* what spt_head was fetched with */
static uint16_t spt_gen[NTRK], spt_fgen[NTRK];   /* +1 when the notes change (ROOT / SCALE, a slider) */
static uint16_t spt_mep[NTRK];           /* the PLAY spt_next counts in */
static uint32_t spt_next[NTRK];          /* the next window to fetch (2..) */
static char spt_msg[NTRK][64] __attribute__((section(".pool")));           /* the last runtime error */
static uint32_t spt_drop[NTRK], spt_seen_late[NTRK], spt_seen_full[NTRK];
/* the audio interrupt's */
static uint32_t spt_L;                   /* samples a cycle */
static uint32_t spt_c, spt_s, spt_k;     /* the position after this block: cycle, samples into it, its window */
static uint32_t spt_r;                   /* .. and spt_r / spt_L of a sample more (the external clock's tempo change) */
static uint32_t spt_lag;                 /* internal clock: the samples the position runs ahead of Felucca's step
                                          * position (1..CTL) .. */
static int32_t spt_owe;                  /* .. once spt_owe more are added: < 0 it waits at its cycle's start for
                                          * Felucca's bar line, > 0 it catches up over the windows fetched (spt_room) */
static uint32_t spt_ext, spt_pj;         /* external clock: on since its first pulse; pulses since PLAY at the last */
static int32_t spt_poff;                 /* .. and the samples rendered since that pulse's place (negative: before it) */
static uint32_t spt_c0, spt_s0;          /* .. before it */
static volatile uint32_t spt_win;        /* spt_c x 16 + spt_k */
static volatile uint16_t spt_ep;         /* +1 at every PLAY and restart */
static volatile uint16_t spt_pver[NTRK]; /* the code version playing */
static uint32_t spt_rwin[NTRK], spt_ri[NTRK];   /* the window being read, its next event */
/* Only published entries below spt_nq are read. The queue payload
 * needs no boot-time clearing, so keep it with the event pool. */
static spt_off spt_offq[NTRK][SPT_OFFS] __attribute__((section(".pool")));
static uint32_t spt_nq[NTRK];
static volatile uint32_t spt_late[NTRK], spt_full[NTRK];   /* notes dropped: late, the off queue full */

/* -- the interrupt -- */
/* a bar on the internal clock: 16 of Felucca's 1/16 steps (Time, above) */
static uint32_t spt_bar(void) { return 16u * div_samples(2); }   /* DIV 2: 1/16 */

/* cycle c + num / den is before position (pc, ps) */
static int spt_before(uint32_t c, uint32_t num, uint32_t den, uint32_t pc, uint32_t ps)
{
    return c != pc ? c < pc : (uint64_t)num * spt_L < (uint64_t)ps * den;
}

static void spt_release(track_t *tr)
{
    uint32_t t = (uint32_t)(tr - trk);
    while (spt_nq[t]) {
        const spt_off *o = &spt_offq[t][--spt_nq[t]];
        trk_note_off(tr, o->note);
        SPT_TRACE(t, o->note, 0u, 0);
    }
}

static void spt_note(track_t *tr, uint32_t t, const spt_ev *e, hit_fx_t fx)
{
    uint32_t i;
    if (tr->p[P_MUTE])
        return;
    if (spt_nq[t] >= SPT_OFFS) {
        spt_full[t]++;
        return;
    }
    for (i = spt_nq[t]; i > 0u; i--) {             /* (earliest end last) */
        const spt_off *o = &spt_offq[t][i - 1u];
        if (o->c != e->ec ? o->c > e->ec : (uint64_t)o->num * e->eden >= (uint64_t)e->enm * o->den)
            break;
        spt_offq[t][i] = *o;
    }
    spt_offq[t][i] = (spt_off){e->ec, e->enm, e->eden, e->note, e->cell};
    spt_nq[t]++;
    fx.pattern=1;
    fx.detune=e->detune;
    trk_note_on_fx(tr, e->note, e->vel, fx);
    SPT_TRACE(t, e->note, e->vel, 1);
}

/* window w's events due in this block */
static void spt_play(track_t *tr, uint32_t t, uint32_t w)
{
    const spt_slot *s = spt_published(t, w);
    uint32_t cw = w / SPT_WINS;
    if (s->win != w || s->ver != spt_pver[t] || (w >= 2u && s->ep != spt_ep))
        return;
    while (spt_ri[t] < s->n) {
        const spt_ev *e = &s->ev[spt_ri[t]];
        if (!spt_before(cw, e->bnum, e->bden, spt_c, spt_s))
            break;
        spt_ri[t]++;
        if (spt_before(cw, e->bnum, e->bden, spt_c0, spt_s0))
            spt_late[t]++;
        else
            spt_note(tr, t, e, s->fx);
    }
}

/* the external clock's new bar length L: the position's samples into the cycle at L, the rest carried (the window,
 * spt_k, never goes back); every comparison after it (due, late, "not back") is at the new length */
static void spt_rescale(uint32_t L)
{
    if (spt_L) {                                   /* (s + r / Lo) x L / Lo: s, r < Lo, L < 2^19, so X < 2^57 */
        uint64_t lo2 = (uint64_t)spt_L * spt_L, x = ((uint64_t)spt_s * spt_L + spt_r) * L;
        spt_s = (uint32_t)(x / lo2);
        spt_r = (uint32_t)(x % lo2 * L / lo2);
    } else {
        spt_s = spt_r = 0;
    }
    spt_L = L;
}

/* the internal clock's new bar L = 16 x the new 1/16 step: the position goes on from Felucca's own step position, as
 * seq_tick and click_tick do (they keep the samples into the 1/16 step and compare them with the new step's length).
 * Felucca's position is spt_lag behind spt_s + spt_owe: step k of a bar and j samples into it, at the old step length,
 * are k steps and j samples at the new. The position goes after it by 1..CTL samples, so that the next bar line is on
 * a block's start: the block Felucca's step 1 and the click fire in (they step in the block their time ends, a pattern
 * note fires in the block its time falls in). The position itself becomes the earlier of that and the old position at
 * its fraction of the new bar (the late mark, spt_c0 / spt_s0, of this block), the rest owed (spt_owe):
 *   - a slower tempo just after a bar line (Felucca still in its step 16, the cycle playing begun): negative, the
 *     position waits at the cycle's start until Felucca's bar line;
 *   - a faster tempo: positive; spt_advance adds it as far as every pattern track's windows are fetched (spt_room),
 *     in this block if they are (as Felucca fires at once each step whose new length has passed), else as the main
 *     loop fetches them (2 windows ahead each pass), so no note is dropped or skipped for a tempo jump (up to 6 x late
 *     in a step: 5 windows); none is played again, the window (spt_k) never goes back. */
static void spt_retime(uint32_t L)
{
    uint32_t po = spt_L / 16u, pn = L / 16u, v, g, f;
    int64_t at, d;
    if (!po || spt_L != 16u * po) {                /* (not an internal clock's bar: as the external clock's) */
        spt_rescale(L);
        return;
    }
    f = (uint32_t)((uint64_t)spt_s * L / spt_L);
    at = (int64_t)spt_s + spt_owe - spt_lag;       /* Felucca's: this cycle's bar, the one before or the next */
    d = at < 0 ? -1 : at >= (int64_t)spt_L ? 1 : 0;
    v = (uint32_t)(at - d * (int64_t)spt_L);
    g = v / po * pn + v % po;
    spt_lag = 1u + (L % CTL + CTL - (g + 1u) % CTL) % CTL;   /* (g + spt_lag: L mod CTL) */
    at = (int64_t)g + spt_lag + d * (int64_t)L;
    spt_L = L;
    spt_r = 0;
    spt_s = at < 0 ? 0u : at < (int64_t)f ? (uint32_t)at : f;
    spt_owe = (int32_t)(at - (int64_t)spt_s);
}

/* how many samples more than n the position may move in this block: up to the start of the window before the first
 * one, from the one playing on, that a pattern track has not fetched (looking at most SPT_RING windows: the ring's).
 * A window short of it: the position then takes a whole window (at least 86 blocks, at 240 BPM) to reach that one,
 * and the main loop (every 22 blocks, 16 ms) has fetched it by then, as at a steady tempo */
static uint32_t spt_room(uint32_t n, uint32_t L)
{
    uint32_t w, t, live = 0;
    uint64_t at = (uint64_t)spt_c * L + spt_s + n, end;
    for (w = spt_win; w < spt_win + SPT_RING; w++) {
        for (t = 0; t < NTRK; t++) {
            const spt_slot *s = spt_published(t, w);
            if (!((spt_live >> t) & 1u) || !spt_len[t])
                continue;
            live = 1;
            if (s->win != w || (w >= 2u && s->ep != spt_ep))
                break;
        }
        if (t < NTRK)
            break;
    }
    if (!live)
        return 0xFFFFFFFFu;                        /* (no pattern track: nothing to wait for) */
    end = w > spt_win ? (uint64_t)(w - 1u) * (L / SPT_WINS) : 0u;   /* (window w - 1's start: L is 16 steps) */
    return end > at ? (uint32_t)(end - at) : 0u;
}

/* events_block, before the tracks' seq_tick: the transport moved n samples (0 stopped, or no external clock yet) */
static __attribute__((noinline)) void spt_advance(uint32_t n)
{
    uint32_t L;
    if (!n) {
        spt_c0 = spt_c;
        spt_s0 = spt_s;
        return;
    }
    if (spt_ext && song.g[G_CLOCK]) {              /* the external clock: from its pulses, never back */
        int64_t tot, den, rem;
        uint32_t c, sm, k;
        L = 4u * beat_samples();
        tot = (int64_t)spt_pj * L + 96 * ((int64_t)spt_poff + n);
        den = 96 * (int64_t)L;
        spt_poff += (int32_t)n;
        if (L != spt_L)                            /* (the measured tempo moved: the last position in the new bar) */
            spt_rescale(L);
        spt_c0 = spt_c;
        spt_s0 = spt_s;
        tot = tot > 0 ? tot : 0;
        c = (uint32_t)(tot / den);
        rem = tot % den;
        sm = (uint32_t)(rem / 96);
        if (c > spt_c || (c == spt_c && sm >= spt_s)) {
            spt_c = c;
            spt_s = sm;
            spt_r = (uint32_t)(rem % 96 * L / 96);
            k = (uint32_t)((uint64_t)spt_s * SPT_WINS / L);
            spt_k = c == spt_c0 && k < spt_k ? spt_k : k;   /* (never back: a rescale may round below the window's edge) */
            spt_win = spt_c * SPT_WINS + spt_k;
        } else {                                   /* (behind where it is: it waits) */
            spt_c0 = spt_c;
            spt_s0 = spt_s;
        }
        return;
    }
    L = spt_bar();
    if (L != spt_L)
        spt_retime(L);
    spt_c0 = spt_c;
    spt_s0 = spt_s;
    if (spt_owe < 0) {                             /* (waiting for Felucca's bar line) */
        uint32_t m = (uint32_t)-spt_owe < n ? (uint32_t)-spt_owe : n;
        spt_owe += (int32_t)m;
        n -= m;
    } else if (spt_owe > 0) {                      /* (catching up, over the windows fetched) */
        uint32_t m = spt_room(n, L);
        m = m < (uint32_t)spt_owe ? m : (uint32_t)spt_owe;
        spt_owe -= (int32_t)m;
        n += m;
    }
    spt_s += n;
    while (spt_s >= L) {
        spt_s -= L;
        spt_c++;
        spt_k = 0;
    }
    while (spt_k + 1u < SPT_WINS && (uint64_t)spt_s * SPT_WINS >= (uint64_t)(spt_k + 1u) * L)
        spt_k++;
    spt_win = spt_c * SPT_WINS + spt_k;
}

/* seq_tick: track tr's pattern notes and note-offs due in this block (n samples) */
static __attribute__((noinline)) void spt_block(track_t *tr, uint32_t n)
{
    uint32_t t = (uint32_t)(tr - trk), w;
    if (!spt_live || !((spt_live >> t) & 1u))
        return;
    if (spt_rwin[t] + SPT_RING < spt_win) {        /* (just made a pattern track: from the window playing) */
        spt_rwin[t] = spt_win;
        spt_ri[t] = 0;
    }
    while (n && spt_nq[t]) {
        const spt_off *o = &spt_offq[t][spt_nq[t] - 1u];
        if (!spt_before(o->c, o->num, o->den, spt_c, spt_s))
            break;
        spt_nq[t]--;
        trk_note_off(tr, o->note);
        SPT_TRACE(t, o->note, 0u, 0);
    }
    for (w = spt_rwin[t];;) {
        uint16_t v = spt_sw_ver[t];
        if (v != spt_pver[t] && w >= spt_sw_win[t]) {   /* a new code (or none) from this window */
            spt_release(tr);
            spt_pver[t] = v;
            spt_ri[t] = 0;
        }
        if (n && spt_len[t])
            spt_play(tr, t, w);
        if (w >= spt_win)
            break;
        spt_rwin[t] = ++w;
        spt_ri[t] = 0;
    }
}

/* seq_start (PLAY, restart, MIDI Start, a count-in's end): cycle 0; every pattern note released, a new code now */
static void spt_start(void)
{
    uint32_t t;
    memset(duck_stamp,0,sizeof duck_stamp);
    duck_clock=1;
    spt_L = spt_bar();
    spt_c = spt_s = spt_r = spt_k = spt_c0 = spt_s0 = 0;
    spt_lag = CTL;                                 /* (seq_tick's step 0 and the click count from PLAY's block's end) */
    spt_owe = 0;
    spt_ext = spt_pj = 0;
    spt_poff = 0;
    spt_win = 0;
    spt_ep++;
    for (t = 0; t < NTRK; t++) {
        spt_release(&trk[t]);
        spt_pver[t] = spt_sw_ver[t];
        spt_rwin[t] = spt_ri[t] = 0;
    }
}

/* midi_clock_pulse, playing: a pulse; first: the first since Start / Continue (it does not advance: the position's
 * nearest pulse); off: the samples rendered past its place (midi_clock rendered - pos) */
static void spt_pulse(uint32_t first, int32_t off)
{
    if (first)
        spt_pj = spt_c * 96u + (spt_L ? (uint32_t)(((uint64_t)spt_s * 96u + spt_L / 2u) / spt_L) : 0u);
    else
        spt_pj++;
    spt_poff = off;
    spt_ext = 1;
}

/* seq_stop: every pattern note released (the position stays: MIDI Continue goes on from it) */
static void spt_stop(void)
{
    uint32_t t;
    for (t = 0; t < NTRK; t++)
        spt_release(&trk[t]);
}

/* -- the main loop -- */
static void spt_say(uint32_t t, const char *msg)
{
    uint32_t i;
    for (i = 0; msg[i] && i < sizeof spt_msg[t] - 1u; i++)
        spt_msg[t][i] = msg[i];
    spt_msg[t][i] = 0;
}

/* the interrupt's drops since the last look */
static void spt_count(uint32_t t)
{
    uint32_t late = spt_late[t], full = spt_full[t];
    if (late != spt_seen_late[t]) {
        spt_drop[t] += late - spt_seen_late[t];
        spt_seen_late[t] = late;
        spt_say(t, "notes dropped: computed too late");
    }
    if (full != spt_seen_full[t]) {
        spt_drop[t] += full - spt_seen_full[t];
        spt_seen_full[t] = full;
        spt_say(t, "notes dropped: more than 32 notes sounding");
    }
}

/* the start of window w, reduced */
static sp_time spt_at(uint32_t w)
{
    sp_time a = {(int64_t)w, (int64_t)SPT_WINS};
    while (a.den > 1 && !(a.num & 1))
        a.num >>= 1, a.den >>= 1;
    return a;
}

#include "harmony.c"

/* Sample note controls after repeats, subdivisions and voicing, before
 * timing jitter. Keep delayed notes inside the gate and query window
 * so an edit cannot orphan an off or drop a
 * delayed note at the next window. Keep clean events rational and exact. */
static void spt_feel(uint32_t t,uint32_t w,spt_ev *ev,unsigned count,hit_fx_t *fx)
{
    *fx=(hit_fx_t){0};
    const pfx_plan *p=&pfx_pending[t];
    if (!p->total || p->ver!=spt_sw_ver[t] || p->drum!=(trk[t].engine==ENGI_DRUM)) return;
    unsigned bar=w/SPT_WINS, grid=w%SPT_WINS, samples=0;
    unsigned rank=0, moved=0;
    uint32_t lastnum=0,lastden=0;
    for (unsigned i=0;i<count;i++) {
        spt_ev *x=&ev[i];
        int lane=p->drum ? drum_lane(x->note) : 0;
        rank=i && (uint64_t)x->bnum*lastden==(uint64_t)lastnum*x->bden ? rank+1 : 0;
        lastnum=x->bnum; lastden=x->bden;
        int ms=0, gap=0;
        for (int j=0;j<p->n[lane];j++) {
            pfx_tap o=p->op[lane][j];
            int type=pfx_type(o),amt=pfx_amount(o);
            if (bar%(1u+(o.phase>>4))>(o.phase&15u)) continue;
            if (type==CP_ACCENT || type==CP_DETUNE) {
                unsigned tick=bar*3584u+(uint64_t)x->bnum*3584u/x->bden;
                int a=clamp(mx_amount(&p->bank,o.motion,amt*16,tick),0,1600);
                if (type==CP_ACCENT) x->vel=clamp(x->vel+((127-x->vel)*a+800)/1600,1,127);
                else if (!p->drum) {
                    const mx_src *s=o.motion>=MX_FIRST ? &p->bank.src[o.motion-MX_FIRST] : 0;
                    int width=(a+8)/16;
                    if (s && s->shape==MX_NOTE)
                        width=s->lo+(mx_rand(w*2971u+t*563u+i*73u+j)*(s->hi-s->lo+1)>>12);
                    x->detune=width+1;
                }
            } else if (type==CP_UNISON && !p->drum) fx->unison=amt;
            else if (type==CP_VIB && !p->drum) {
                fx->vibrato=amt;
                fx->rate=1+(o.code>>13);
            } else if (type==CP_STRUM && !p->drum) gap+=amt;
            else if (type==CP_HUMAN) {
                unsigned seed=w*2971u+t*563u+i*73u+j;
                int delta=(mx_rand(seed+47)-2048)*amt/2048;
                x->vel=clamp(x->vel+delta,1,127);
                ms+=mx_rand(seed)*amt/4096;
            }
        }
        if (!ms && !(rank && gap)) continue;
        if (!samples) samples=spt_bar();
        unsigned stop=(grid+1)*samples/SPT_WINS;
        if (x->ec==bar) {
            unsigned off=(uint64_t)x->enm*samples/x->eden;
            if (off<stop) stop=off;
        }
        unsigned start=(uint64_t)x->bnum*samples/x->bden;
        if (stop<=start+1) continue;
        unsigned delay=(unsigned)ms*FS/1000;
        if (rank && gap) {
            unsigned last=rank;
            for (unsigned j=i+1;j<count && (uint64_t)ev[j].bnum*lastden==(uint64_t)lastnum*ev[j].bden;j++) last++;
            unsigned spacing=(unsigned)gap*FS/1000;
            if (spacing*last>=stop-start) spacing=(stop-start-1)/last;
            delay+=spacing*rank;
        }
        if (delay>=stop-start) delay=stop-start-1;
        x->bnum=start+delay;
        x->bden=samples;
        moved=1;
    }
    if (moved) for (unsigned i=1;i<count;i++) {
        spt_ev x=ev[i];
        unsigned j=i;
        for (;j && (uint64_t)ev[j-1].bnum*x.bden>(uint64_t)x.bnum*ev[j-1].bden;j--)
            ev[j]=ev[j-1];
        ev[j]=x;
    }
}

/* track t's events of window w into slot s (tagged ep); a failed query leaves the window silent, with its message;
 * an event whose times do not fit 32 bits is dropped and counted */
static void spt_fill(uint32_t t, uint32_t w, uint16_t ep)
{
    uint32_t index = spt_index(t, w);
    spt_slot *s = spt_free, *old = spt_ready[index];
    sp_event ev[SPT_WIN_MAX];
    sp_error err;
    int64_t cw = (int64_t)(w / SPT_WINS);
    SPT_SYNC();
    int n = sp_query(&spt_part[t], spt_at(w), spt_at(w + 1u), ev, SPT_WIN_MAX, &err), i;
    uint32_t m = 0, k;
    if (n < 0)
        spt_say(t, err.msg);
    int mode = hm_mode(t);
    for (i = 0; i < n; i++) {
        const sp_event *e = &ev[i];
        const hm_chord *ch = mode ? &harmony.chord[hm_at_time(e->begin.num,e->begin.den)] : 0;
        int64_t bn = e->begin.num - cw * e->begin.den, ec = e->end.num / e->end.den;
        spt_ev x;
        if (e->begin.den > 0xFFFFFFFF || e->end.den > 0xFFFFFFFF || ec > 0xFFFFFFFF) {
            spt_drop[t]++;
            spt_say(t, "notes dropped: a time too fine to play");
            continue;
        }
        x = (spt_ev){(uint32_t)bn, (uint32_t)e->begin.den, (uint32_t)ec, (uint32_t)(e->end.num - ec * e->end.den),
                     (uint32_t)e->end.den, e->note, e->velocity, e->cell, 0};
        /* Resolve only panel sources. A transpose (octave or HARM) is
         * chromatic and applies after the source degree is resolved. */
        int raw = e->source_note ? e->source_note-1 : e->note;
        uint8_t pitches[5] = {e->note};
        int voices = mode ? hm_render(ch, mode, harmony.link[t].oct, raw-60, e->note-raw, pitches) : 1;
        if (!voices || m + voices > SPT_WIN_MAX) {
            spt_drop[t]++;
            spt_say(t,voices ? "HARMONY: TOO MANY NOTES" : "HARMONY: OUT OF RANGE");
            continue;
        }
        for (int j=0; j<voices; j++) {
            x.note = pitches[j];
            for (k = m; k > 0u && (uint64_t)s->ev[k - 1u].bnum * x.bden > (uint64_t)x.bnum * s->ev[k - 1u].bden; k--)
                s->ev[k] = s->ev[k - 1u];
            s->ev[k] = x;
            m++;
        }
    }
    spt_feel(t,w,s->ev,m,&s->fx);
    s->n = m;
    s->ver = spt_sw_ver[t];
    s->ep = ep;
    s->win = w;
    RING_PUBLISH();
    spt_ready[index] = s;
    spt_free = old ? old : &spt_pool[index];
}

/* track t: follow ROOT / SCALE, count what the interrupt dropped or the main loop missed, fetch ahead */
static void spt_service_track(uint32_t t)
{
    uint16_t ep = spt_ep;
    uint32_t cur = spt_win, w, k;
    spt_count(t);
    if (!spt_len[t]) {
        if (spt_sw_ver[t] == spt_pver[t])          /* (cleared, and its notes released) */
            spt_live &= (uint8_t)~(1u << t);
        return;
    }
    if (spt_part[t].part_root != (uint32_t)trk[t].p[P_ROOT] || spt_part[t].part_scale != (uint32_t)trk[t].p[P_SCALE]) {
        sp_set_part_scale(&spt_part[t], (uint32_t)trk[t].p[P_ROOT], (uint32_t)trk[t].p[P_SCALE]);
        spt_gen[t]++;
    }
    if (ep != spt_mep[t]) {                        /* PLAY or a restart: from cycle 0 (windows 0, 1: spt_head) */
        spt_mep[t] = ep;
        spt_next[t] = 2u;
    }
    if (spt_gen[t] != spt_fgen[t]) {               /* the notes changed: again from the next window */
        spt_fgen[t] = spt_gen[t];
        if (spt_next[t] > cur + 1u)
            spt_next[t] = cur + 1u;
    }
    if (spt_next[t] < 2u)
        spt_next[t] = 2u;
    if (spt_next[t] < cur) {                       /* the main loop fell behind: those windows' notes are lost */
        for (w = spt_next[t]; w < cur && w < spt_next[t] + SPT_SKIP_MAX; w++) {
            sp_event ev[SPT_WIN_MAX];
            SPT_SYNC();
            int n = sp_query(&spt_part[t], spt_at(w), spt_at(w + 1u), ev, SPT_WIN_MAX, 0);
            spt_drop[t] += n > 0 ? (uint32_t)n : 0u;
        }
        spt_say(t, "notes dropped: computed too late");
        spt_next[t] = cur;
    }
    for (w = spt_next[t]; w <= cur + SPT_AHEAD; w++)
        spt_fill(t, w, ep);
    spt_next[t] = w;
    for (k = 0; k < 2u; k++)                       /* cycle 0's first windows, unless one is playing */
        if ((spt_hver[t][k] != spt_sw_ver[t] || spt_hgen[t][k] != spt_gen[t]) && !(song.playing && cur == k)) {
            spt_fill(t, k, ep);
            spt_hver[t][k] = spt_sw_ver[t];
            spt_hgen[t][k] = spt_gen[t];
        }
}

/* the main loop, every pass: every pattern track's notes ahead */
static void spt_service(void)
{
    uint32_t t;
    for (t = 0; t < NTRK; t++)
        spt_service_track(t);
}

/* track t plays code version +1 from window at (the interrupt releases the old notes there); a fresh status */
#include "pattern_fx_schedule.c"
static void spt_switch(uint32_t t, uint32_t at)
{
    spt_count(t);                                  /* (the old code's drops stay the old code's) */
    pfx_stage(t, spt_source(t), (uint16_t)(spt_sw_ver[t] + 1u));
    spt_sw_win[t] = at;
    RING_PUBLISH();
    spt_sw_ver[t] = (uint16_t)(spt_sw_ver[t] + 1u);
    spt_live |= (uint8_t)(1u << t);
    spt_msg[t][0] = 0;
    spt_drop[t] = 0;
}

/* track t's last runtime error ("" none) and the notes it dropped, since its code was loaded */
static spt_stat spt_status(uint32_t t)
{
    if (t >= NTRK)
        return (spt_stat){"", 0};
    spt_count(t);
    return (spt_stat){spt_msg[t], spt_drop[t]};
}

/* err: msg (a, then the number n if n >= 0, then b; at most 63 characters), line, col; returns -1 */
static int spt_fail(sp_error *err, uint32_t line, uint32_t col, const char *a, int32_t n, const char *b)
{
    char num[12];
    uint32_t i = 0;
    num[0] = 0;
    if (n >= 0)
        fmt_int(num, n);
    for (const char *s = a; *s && i < sizeof err->msg - 1u; s++)
        err->msg[i++] = *s;
    for (const char *s = num; *s && i < sizeof err->msg - 1u; s++)
        err->msg[i++] = *s;
    for (const char *s = b; *s && i < sizeof err->msg - 1u; s++)
        err->msg[i++] = *s;
    err->msg[i] = 0;
    err->line = (uint16_t)line;
    err->col = (uint16_t)col;
    return -1;
}

static int spt_active(uint32_t t) { return t < NTRK && spt_len[t] != 0u; }

/* track t's code (len bytes, NUL after them); len 0: none */
static const char *spt_code(uint32_t t, uint32_t *len)
{
    *len = t < NTRK ? spt_len[t] : 0u;
    return t < NTRK ? spt_source(t) : "";
}

/* the track is no pattern track any more: its steps play again; its pattern notes are released (the interrupt's
 * next block) */
/* Pack trees in track order. All lengths are multiples of eight. Check
 * capacity before moving anything so a rejected edit leaves all parts live.
 * The interrupt reads only the separate event queues. */
static int spt_replace_tree(uint32_t t, const sp_part *next)
{
    uint32_t first=0, tail=0, old=spt_part[t].tree_used, size=next ? next->tree_used : 0;
    for (uint32_t i=0;i<t;i++) first+=spt_part[i].tree_used;
    for (uint32_t i=t+1;i<NTRK;i++) tail+=spt_part[i].tree_used;
    if (first+size+tail>SPT_ARENA_BYTES) return 0;
    uint64_t *a=spt_arena+first/8, *from=a+old/8, *to=a+size/8;
    if (size>old) for (uint32_t j=tail/8;j;j--) to[j-1]=from[j-1];
    if (size<old) for (uint32_t j=0;j<tail/8;j++) to[j]=from[j];
    if (next) {
        memcpy(a,next->tree,size);
        spt_part[t]=*next;
    } else memset(&spt_part[t],0,sizeof spt_part[t]);
    for (uint32_t i=t;i<NTRK;i++) {
        spt_part[i].tree=(uint8_t *)a;
        a+=spt_part[i].tree_used/8;
    }
    return 1;
}

static int spt_source_fits(uint32_t t, uint32_t len, uint32_t sliders)
{
    uint32_t extra=0;
    for (uint32_t i=0;i<NTRK;i++) {
        if (i!=t) len+=spt_len[i];
        if (i>=4 && (i==t ? sliders : spt_part[i].slider_count)) extra=32;
    }
    uint32_t hm=harmony.n ? (hm_legacy(&harmony) ? sizeof(hm_song_v4) : sizeof(hm_song)) : 0u;
    return len+extra<=SPT_SOURCE_TOTAL && 96u+len+extra+hm<=SPT_STORE_PAY_MAX;
}
static void spt_clear(uint32_t t)
{
    if (t < NTRK) {
        spt_replace_tree(t,0);
        spt_replace_source(t,0,0);
        spt_switch(t, spt_win);
    }
}

/* src's len bytes are 0x20..0x7E, \n, \t: 0; else -1 with err (the first other byte, its offset, line, column) */
static int spt_bytes_ok(const char *src, uint32_t len, sp_error *err)
{
    static const char HEX[] = "0123456789ABCDEF";
    uint32_t i, line = 1, col = 1;
    for (i = 0; i < len; i++) {
        uint8_t c = (uint8_t)src[i];
        if (c > 0x7Eu || (c < 0x20u && c != '\n' && c != '\t')) {
            char head[] = "byte 0x00 at offset ";
            head[7] = HEX[c >> 4];
            head[8] = HEX[c & 15u];
            return spt_fail(err, line, col, head, (int32_t)i, ": only printable ASCII, newline, tab");
        }
        if (c == '\n') {
            line++;
            col = 1;
        } else {
            col++;
        }
    }
    return 0;
}

/* Track t plays src (len bytes; empty: spt_clear). 0 ok; -1 with err (msg, and line / col where it has a place):
 * no such track, longer than SPT_CODE_MAX, a byte other than 0x20..0x7E, \n, \t (its offset), or the engine's
 * compile error. On failure the track keeps what it had. A re-upload keeps slider N's value when it is inside the
 * new code's range (min .. max, both included), else slider N takes the new code's value. The part's scale (n()
 * without a scale) is the track's ROOT and SCALE. */
static int spt_try_load(uint32_t t, const char *src, uint32_t len, sp_error *err, int panel_edit)
{
    sp_error dummy;
    uint32_t i;
    if (!err)
        err = &dummy;
    if (t >= NTRK)
        return spt_fail(err, 0, 0, "no such track", -1, "");
    if (len > SPT_CODE_MAX)
        return spt_fail(err, 0, 0, "code too long: ", (int32_t)len, " bytes (at most 2000)");
    if (spt_bytes_ok(src, len, err))
        return -1;
    if (!len) {
        spt_clear(t);
        return 0;
    }
    SPT_SYNC();
    spt_spare.tree=(uint8_t *)spt_compile_tree;
    if (sp_compile(&spt_spare, src, len, err))
        return -1;
    if (spt_len[t]) {
        sp_slider was, now;
        for (i = 0; sp_slider_info(&spt_spare, i, &now) == 0; i++)
            if (sp_slider_info(&spt_part[t], i, &was) == 0 && was.value >= now.min && was.value <= now.max)
                sp_set_slider(&spt_spare, i, was.value);
    }
    sp_set_part_scale(&spt_spare, (uint32_t)trk[t].p[P_ROOT], (uint32_t)trk[t].p[P_SCALE]);
    if (panel_edit) {
        /* Catch dense operator chains before replacing audible music. Use the
         * same windows and event limit as playback. Later cycles can still
         * differ (every, slow, alternation), so keep runtime reporting too. */
        sp_event events[SPT_WIN_MAX];
        for (i = 0; i < SPT_WINS; i++)
            if (sp_query(&spt_spare, spt_at(i), spt_at(i + 1u), events, SPT_WIN_MAX, err) < 0)
                return -1;
    }
    if (!spt_source_fits(t,len,spt_spare.slider_count))
        return spt_fail(err,0,0,"PROJECT TEXT FULL",-1,"");
    if (!spt_replace_tree(t,&spt_spare))
        return spt_fail(err,0,0,"PATTERN MEMORY FULL",-1,"");
    spt_replace_source(t,src,len);
    {   /* the new code from the next window, in the cycle playing (the old one's notes released there); fetched now */
        uint32_t cur = spt_win;
        spt_switch(t, cur + 1u);
        spt_mep[t] = spt_ep;
        spt_fgen[t] = spt_gen[t];
        spt_next[t] = cur + 1u;
        spt_service_track(t);
    }
    return 0;
}

static int spt_load(uint32_t t, const char *src, uint32_t len, sp_error *err)
{
    return spt_try_load(t, src, len, err, 0);
}

/* slider k of track t's pattern (q16 value, min, max, step); 0 ok, -1 none */
static int spt_slider(uint32_t t, uint32_t k, sp_slider *out)
{
    return spt_active(t) ? sp_slider_info(&spt_part[t], k, out) : -1;
}

/* one detent of slider s (q16): its step, or (max - min) / 128 without one; at least 1 */
static int64_t spt_detent(const sp_slider *s)
{
    int64_t d = s->step > 0 ? s->step : ((int64_t)s->max - s->min) / 128;
    return d < 0 ? -d : d ? d : 1;
}

/* the detents from slider s's min to its max (the knob's range, for its acceleration: ui_input.c accel); 0: min >= max */
static int32_t spt_slider_span(const sp_slider *s)
{
    int64_t n = s->min < s->max ? ((int64_t)s->max - s->min) / spt_detent(s) : 0;
    return n > 16383 ? 16383 : (int32_t)n;
}

/* slider k turned by detents (the knob's, accelerated): each moves it by its step, or by (max - min) / 128 without
 * one; clamped to min .. max (sp_set_slider). A slider with no range (min >= max, which the engine does not clamp)
 * stays as it is */
static void spt_slider_turn(uint32_t t, uint32_t k, int32_t detents)
{
    sp_slider s, now;
    int64_t v;
    if (spt_slider(t, k, &s) || s.min >= s.max)
        return;
    v = s.value + spt_detent(&s) * detents;
    v = v > INT32_MAX ? INT32_MAX : v < INT32_MIN ? INT32_MIN : v;
    sp_set_slider(&spt_part[t], k, (int32_t)v);
    if (spt_slider(t, k, &now) == 0 && now.value != s.value)
        spt_gen[t]++;                              /* (its notes from the next window: spt_service) */
}

/* ----------------------------------------------------------- uploading --- */
/* The editor's upload (editor.c: SPT_BEGIN, SPT_DATA, SPT_END; docs/STRUDEL.md "Editor protocol"). The code comes in
 * chunks into one staging buffer, apart from the tracks' code, and loads at END (spt_load), so the track plays its
 * old pattern until then and through a failed END. One upload at a time: BEGIN starts one (any upload in progress,
 * of any track, is dropped); DATA and END must be for its track, DATA at the offset where the bytes so far end, END
 * once BEGIN's length is in. A failed DATA or END ends the upload (BEGIN again). Main loop only (spt_load). */
#define SPT_CHUNK_MAX 512u               /* bytes a DATA carries */
static char spt_up[SPT_CODE_MAX + 1] __attribute__((section(".pool")));
static uint32_t spt_up_tk;               /* the upload's track + 1; 0: none */
static uint32_t spt_up_len, spt_up_got;  /* BEGIN's length, the bytes in so far */

/* the upload of track t (0 ok) */
static int spt_up_mine(uint32_t t, sp_error *err)
{
    uint32_t tk = spt_up_tk;
    spt_up_tk = 0;                                 /* (a failure ends it; success puts it back) */
    if (t >= NTRK)
        return spt_fail(err, 0, 0, "no such track", -1, "");
    if (tk != t + 1u)
        return spt_fail(err, 0, 0, "wrong order: no upload begun for track ", (int32_t)t + 1, "");
    return 0;
}

/* BEGIN: an upload of len bytes to track t; 0 ok, -1 with err (no such track, longer than SPT_CODE_MAX) */
static int spt_up_begin(uint32_t t, uint32_t len, sp_error *err)
{
    spt_up_tk = 0;
    if (t >= NTRK)
        return spt_fail(err, 0, 0, "no such track", -1, "");
    if (len > SPT_CODE_MAX)
        return spt_fail(err, 0, 0, "code too long: ", (int32_t)len, " bytes (at most 2000)");
    spt_up_len = len;
    spt_up_got = 0;
    spt_up_tk = t + 1u;
    return 0;
}

/* DATA: n bytes at offset off of track t's upload; 0 ok (spt_up_got: the bytes in), -1 with err (wrong order, more than
 * SPT_CHUNK_MAX, an offset gap, past BEGIN's length, a bad byte: its offset in the code, line, column) */
static int spt_up_data(uint32_t t, uint32_t off, const uint8_t *b, uint32_t n, sp_error *err)
{
    if (spt_up_mine(t, err))
        return -1;
    if (n > SPT_CHUNK_MAX)
        return spt_fail(err, 0, 0, "chunk too long: ", (int32_t)n, " bytes (at most 512)");
    if (off != spt_up_got)
        return spt_fail(err, 0, 0, "offset gap: expected offset ", (int32_t)spt_up_got, "");
    if (n > spt_up_len - off)
        return spt_fail(err, 0, 0, "data past the length given at begin: ", (int32_t)spt_up_len, " bytes");
    memcpy(spt_up + off, b, n);
    if (spt_bytes_ok(spt_up, off + n, err))
        return -1;
    spt_up_got = off + n;
    spt_up_tk = t + 1u;
    return 0;
}

/* -------------------------------------------------------------- saving --- */
/* What a project keeps of its pattern tracks (project.c: the long objects OBJ_SPT0 + slot and OBJ_SPTAUTO, storage.c;
 * the backup's ids 10..14, editor_backup.c; docs/STRUDEL.md "Saved with the project"): spt_store_t, then each
 * track's code, tracks 1..4 one after the other, only the bytes used. The head names the project it goes with (the
 * binding: the CRC and length of that project's stored bytes, project.c); it plays with that project only. Byte
 * order: the machine's, as Felucca's project objects. */
/* v3/4 extend the original envelope without growing the two flash
 * sectors. T5/6 slider values follow the head only when needed. */
#define SPT_STORE_VER 3u
#define SPT_STORE_HARMONY 4u
#define SPT_STORE_BEATS 5u
typedef struct { uint32_t crc,len; } spt_bind_t;
typedef struct {
    uint8_t ver,rsv[3],nsl[4];
    uint16_t len[4];
    int32_t sl[4][SP_MAX_SLIDERS];
    spt_bind_t bind;
} spt_legacy_t;
typedef struct {
    uint8_t ver,rsv[3],nsl[NTRK];
    uint16_t len[NTRK];
    int32_t sl[4][SP_MAX_SLIDERS];
    spt_bind_t bind;
} spt_store_t;
typedef int32_t spt_more_t[2][SP_MAX_SLIDERS];
_Static_assert(sizeof(spt_legacy_t)==88 && sizeof(spt_store_t)==96 && sizeof(spt_more_t)==32,"pattern store head layout");
#define SPT_STORE_MAX SPT_STORE_PAY_MAX
static uint32_t spt_extra(const spt_store_t *h) { return h->nsl[4] || h->nsl[5] ? sizeof(spt_more_t) : 0; }
static uint32_t spt_head_size(uint32_t ver) { return ver<=2 ? sizeof(spt_legacy_t) : sizeof(spt_store_t); }
static uint32_t spt_hm_size(uint32_t ver)
{
    return ver==2 ? 59u : ver==SPT_STORE_HARMONY ? sizeof(hm_song_v4) : ver==SPT_STORE_BEATS ? sizeof(hm_song) : 0u;
}
static uint32_t spt_hm_ver(void)
{
    return !harmony.n ? SPT_STORE_VER : hm_legacy(&harmony) ? SPT_STORE_HARMONY : SPT_STORE_BEATS;
}

static uint32_t spt_pack_len(void)       /* the bytes of what is playing now (0: no pattern track, nothing to pack) */
{
    uint32_t t, n = 0;
    for (t = 0; t < NTRK; t++)
        n += spt_len[t];
    if (spt_part[4].slider_count || spt_part[5].slider_count) n+=sizeof(spt_more_t);
    if (harmony.n) n += spt_hm_size(spt_hm_ver());
    return n ? (uint32_t)sizeof(spt_store_t) + n : 0u;
}

/* the head of what is playing now, bound to project b (none: a head with no code, a store of no pattern track) */
static void spt_pack_head(spt_store_t *h, spt_more_t more, spt_bind_t b, int none)
{
    uint32_t t, k;
    sp_slider s;
    memset(h, 0, sizeof *h);
    h->ver = none ? SPT_STORE_VER : spt_hm_ver();
    h->bind = b;
    for (t = 0; !none && t < NTRK; t++) {
        h->len[t] = spt_len[t];
        for (k = 0; k < SP_MAX_SLIDERS && spt_slider(t, k, &s) == 0; k++)
            (t<4 ? h->sl[t] : more[t-4])[k] = s.value;
        h->nsl[t] = (uint8_t)k;
    }
}

/* n bytes of what is playing now (as spt_pack_len counts them; none: the head alone), bound to project b, from offset
 * off into dst */
static void spt_pack_read(uint32_t off, uint8_t *dst, uint32_t n, spt_bind_t b, int none)
{
    spt_store_t h;
    uint32_t t, at = sizeof h;
    spt_more_t more={{0}};
    spt_pack_head(&h, more, b, none);
    while (n && off < sizeof h) {
        *dst++ = ((const uint8_t *)&h)[off++];
        n--;
    }
    at+=spt_extra(&h);
    while (n && off<at) {
        *dst++=((const uint8_t *)more)[off++ - sizeof h];
        n--;
    }
    for (t = 0; n && t < NTRK; at += h.len[t], t++) {
        const char *code=spt_source(t);
        while (n && off >= at && off < at + h.len[t]) {
            *dst++ = (uint8_t)code[off - at];
            off++;
            n--;
        }
    }
    if (h.ver==SPT_STORE_HARMONY) {
        hm_song_v4 old={0};
        old.n=harmony.n; old.tonic=harmony.tonic; old.style=harmony.style;
        memcpy(old.chord,harmony.chord,sizeof old.chord);
        memcpy(old.link,harmony.link,sizeof old.link);
        while (n && off>=at && off-at<sizeof old) {
            *dst++=((const uint8_t *)&old)[off++ - at];
            n--;
        }
    } else while (n && h.ver==SPT_STORE_BEATS && off>=at && off-at<sizeof(harmony)) {
        *dst++=((const uint8_t *)&harmony)[off++ - at];
        n--;
    }
    if (n)
        memset(dst, 0, n);                         /* (past the end: never asked for) */
}

/* a stored head of len bytes in all is whole: its version, lengths and slider counts in range, the code bytes after
 * it exactly len (0 bytes: no pattern track, also whole) */
static int spt_store_ok(const spt_store_t *h, uint32_t len)
{
    uint32_t t,n=spt_head_size(h->ver)+spt_extra(h)+spt_hm_size(h->ver);
    if (!h->ver || h->ver>SPT_STORE_BEATS || len>SPT_STORE_MAX) return 0;
    for (t = 0; t < NTRK; t++) {
        if (h->len[t] > SPT_CODE_MAX || h->nsl[t] > SP_MAX_SLIDERS)
            return 0;
        n += h->len[t];
    }
    return n == len && n-spt_head_size(h->ver)-spt_hm_size(h->ver)<=SPT_SOURCE_TOTAL;
}

/* track t from what was stored: its code (len bytes; 0: a step track), its first nsl sliders at their stored values.
 * A fresh load, as at the upload (no slider carried over from the code playing before); a slider the code still
 * writes as stored is left as compiled (so a value written outside its range is kept, sp.h). 0 ok; -1: the code
 * did not load (the track then has none) */
static int spt_restore_track(uint32_t t, const char *src, uint32_t len, uint32_t nsl, const int32_t *sl)
{
    sp_slider s;
    uint32_t k;
    if (t >= NTRK)
        return -1;
    if (spt_len[t])
        spt_clear(t);
    if (!len)
        return 0;
    if (spt_load(t, src, len, 0))
        return -1;
    for (k = 0; k < nsl && spt_slider(t, k, &s) == 0; k++)
        if (s.value != sl[k]) {
            sp_set_slider(&spt_part[t], k, sl[k]);
            spt_gen[t]++;                          /* (its notes from the next window: spt_service) */
        }
    return 0;
}

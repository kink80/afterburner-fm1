/* SPDX-License-Identifier: GPL-3.0-only */
/* Pattern code saved with the project (the fork: firmware/src/spt.c "saving", project.c spt_obj_*, storage.c's long
 * objects, editor_backup.c ids 10..14; docs/STRUDEL.md "Saved with the project") against simulated NOR flash, as
 * tests/backup_test.c and tests/persistence_test.c simulate it: a slot's code and sliders saved and loaded, a stock
 * slot and a damaged object loading with no pattern track, the older copy when the newer is damaged, a power cut at
 * every flash step of a save (the old set or the new one, never tracks of both), PROJECT ERASE, the autosave, CLEAN
 * INIT, a song, the backup's LIST / GET / PUT of the pattern objects. */
#include <stdint.h>
static void trace_note(uint32_t t, uint32_t note, uint32_t vel, int on);
#define SPT_TRACE(t, note, vel, on) trace_note((t), (note), (vel), (on))
static unsigned char host_samples[3][0x14000];
#define SMP_USER_XIP(k) host_samples[k]
#define main hostsim_main
#include "hostsim.c"
#undef main

static int32_t fm1_enc_take(uint32_t e) { (void)e; return 0; }
static void fm1_irq_off(void) {}
static void fm1_irq_on(void) {}
static void lcd_sync(void) {}
static void lcd_power(uint32_t s) { (void)s; }
static void lcd_wake_now(void) {}
static void lcd_blit(uint32_t x, uint32_t y, uint32_t w, uint32_t h, const uint16_t *p)
{ (void)x; (void)y; (void)w; (void)h; (void)p; }
#define FELUCCA_FLASH 1
#include "../firmware/src/gfx.c"
#include "../firmware/src/panel.c"
#include "../firmware/src/ui.c"
static void panel_setup(void) {}

/* NOR: erase sets 0xFF, a program can only clear bits. A power cut at step `cut` (each erase and program a step):
 * that step is torn (an erase sets only the sector's first half, a program writes only its first half) and fails,
 * every later one fails without effect */
static uint8_t nor[0x100000], flash_ok = 1;
static int cut = -1;                                     /* steps left before the cut; -1 none */
static int long_refused;                                 /* simulate a storage write failure */
static uint32_t erases, long_erases, long_progs;         /* (long_*: in the long objects' range) */
#ifdef STRUDEL_DEVICE
static int st_write_allowed(uint32_t off, uint32_t n);
static int in_long(uint32_t off)
{
    return (off >= 0xAC000u && off < 0xB4000u) || (off >= 0xC0000u && off < 0xC8000u) ||
           (off >= 0xD4000u && off < 0xD8000u);
}
#else
static int in_long(uint32_t off) { return off >= 0xE8000u && off < 0xFC000u; }
#endif
static int st_read(uint32_t off, void *dst, uint32_t n) { memcpy(dst, nor + off, n); return 0; }
static int st_erase(uint32_t off)
{
#ifdef STRUDEL_DEVICE
    if (!st_write_allowed(off, 4096)) return -8;
#endif
    if (cut == 0 || (long_refused && in_long(off))) return -8;
    erases++;
    long_erases += in_long(off);
    if (cut > 0 && --cut == 0) { memset(nor + off, 0xFF, 2048); return -8; }
    memset(nor + off, 0xFF, 4096);
    return 0;
}
static int st_prog(uint32_t off, const void *src, uint32_t n)
{
    const uint8_t *s = src;
    uint32_t i, m = n;
#ifdef STRUDEL_DEVICE
    if (!st_write_allowed(off, n)) return -9;
#endif
    if (cut == 0 || (long_refused && in_long(off))) return -9;
    long_progs += in_long(off);
    if (cut > 0 && --cut == 0) m = n / 2u;
    for (i = 0; i < m; i++) nor[off + i] &= s[i];
    return m == n ? 0 : -9;
}
static uint32_t irq_save(void) { return 0; }
static void irq_restore(uint32_t f) { (void)f; }
static uint32_t simulated_jedec;
static uint32_t fl_jedec_ram(void) { return simulated_jedec; }
static void fl_plain_window_init(void) {}
#define FL_FAR(fn) (fn)
#include "../firmware/src/storage.c"
#include "../firmware/src/upreset.c"
#ifdef TEST_PANEL_RESTORE
#include "../firmware/src/ui_pattern.c"
#endif
#include "../firmware/src/project.c"

enum { ED_BACKUP_LIST = 65, ED_BACKUP_GET, ED_BACKUP_PUT };
static uint8_t rep[4096];
static uint32_t rep_n;
static void ed_b(uint32_t v) { if (rep_n < sizeof rep) rep[rep_n++] = (uint8_t)(v & 127u); }
static uint32_t ed_unpack7(const uint8_t *a, uint32_t na, uint8_t *out, uint32_t max)
{
    uint32_t n = 0;
    while (na && n < max) {
        uint32_t m = *a++, j;
        na--;
        uint32_t k = na > 7u ? 7u : na;
        if (!k || n + k > max || (m >> k))
            return 0;
        for (j = 0; j < k; j++, na--)
            out[n++] = (uint8_t)(*a++ | ((m >> j) & 1u) << 7);
    }
    return na ? 0u : n;
}
static uint8_t ed_smp_buf[512] __attribute__((aligned(4)));
static void fm1_wdt_feed(void) {}
static int ed_flash_stop(void) { return transport_busy(); }
#include "../firmware/src/editor_backup.c"

static int fails;
#define CHECK(c, what) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, what); fails++; } } while (0)

/* ---- the audio path: note-ons traced ---- */
static uint32_t ons[NTRK][128];                          /* note-ons per track and note since the last count_reset */
static void trace_note(uint32_t t, uint32_t note, uint32_t vel, int on)
{
    (void)vel;
    if (on && t < NTRK && note < 128u)
        ons[t][note]++;
}
static void run(uint32_t blocks)                         /* the main loop and the audio, a block at a time */
{
    int32_t o[2 * CTL];
    static uint32_t now;
    while (blocks--) {
        spt_service();
        fm1_ms = (uint32_t)((uint64_t)now * 1000u / FS);
        mix_block(o, CTL);
        now += CTL;
    }
}
#define BAR_BLOCKS (88200u / CTL + 2u)                   /* a bar at 120 BPM */
static void stop(void) { transport_req = 2; run(2); }
/* PLAY, a bar: track t's notes are those of its pattern now (its first cycle's first note sounded) */
static int plays_note(uint32_t t, uint32_t note)
{
    memset(ons, 0, sizeof ons);
    transport_req = 1;
    run(BAR_BLOCKS);
    stop();
    return ons[t][note] > 0u;
}

/* ---- code ---- */
static uint32_t text_len(const char *s) { uint32_t n = 0; while (s[n]) n++; return n; }
static int load(uint32_t t, const char *s) { return spt_load(t, s, text_len(s), 0); }
static int code_is(uint32_t t, const char *s)
{
    uint32_t n = 99999;
    const char *c = spt_code(t, &n);
    return n == text_len(s) && (n == 0 || memcmp(c, s, n) == 0);
}
static int32_t slider_value(uint32_t t, uint32_t k)
{
    sp_slider s;
    return spt_slider(t, k, &s) == 0 ? s.value : -999999;
}
static int none_active(void) { for (int i=0;i<NTRK;i++) if (spt_active(i)) return 0; return 1; }
static void clear_all(void) { for (uint32_t t = 0; t < NTRK; t++) spt_clear(t); }
/* code of n bytes: head, then comment lines to n */
static const char *padded(char *b, const char *head, uint32_t n)
{
    uint32_t i, h = text_len(head);
    memcpy(b, head, h);
    for (i = h; i < n; i++)
        b[i] = (i - h) % 50u == 0u ? '\n' : (i - h) % 50u <= 2u ? '/' : (char)('a' + i % 26u);
    b[n] = 0;
    return b;
}

static void power_on(void)                               /* RAM lost: the defaults, every slot from flash */
{
    uint32_t i;
    stop();
    clear_all();
    memset(proj_slot, 0, sizeof proj_slot);
    host_tracks_init();
    for (i = 0; i < 4u; i++)
        proj_fetch(i);
    run(2);
}
static void reset(void)
{
    stop();
    clear_all();
    memset(nor, 0xFF, sizeof nor);
    memset(&song, 0, sizeof song);
    memset(trk, 0, sizeof trk);
    memset(&chain, 0, sizeof chain);
    chain_defaults(&chain_config);
    memset(proj_slot, 0, sizeof proj_slot);
    memset(up_bank, 0, sizeof up_bank);
    memset(&persist_saved, 0, sizeof persist_saved);
    memset(&settings, 0, sizeof settings);
    memset(&ui, 0, sizeof ui);
    memset(&as, 0, sizeof as);
    panel = PANEL_DEFAULT;
    settings_init();
    host_tracks_init();
    for (uint32_t t = 0; t < NTRK; t++)
        host_preset(&trk[t], 0, 1);
    song.g[G_BPM] = 120;
    usb.resets = 0;
    cut = -1;
    long_refused = 0;
    erases = long_erases = long_progs = 0;
    ed_bk_valid = ed_bk_put = 0;
    run(2);
}
static int long_range_erased(void)
{
    for (uint32_t k = 0; k < sizeof nor; k++)
        if (in_long(k) && nor[k] != 0xFFu) return 0;
    return 1;
}

/* ---- backup requests (as tests/backup_test.c sends them) ---- */
static uint32_t call(uint32_t cmd, const uint8_t *a, uint32_t n)
{
    rep_n = 0;
    ed_backup_handle(cmd, a, n);
    return rep_n;
}
static void put32(uint8_t *a, uint32_t v) { for (uint32_t i = 0; i < 5u; i++) a[i] = (uint8_t)((v >> (7u * i)) & 127u); }
static uint32_t put_begin(uint32_t id, uint32_t len, uint32_t crc)
{
    uint8_t a[12] = {0, (uint8_t)id};
    put32(a + 2, len);
    put32(a + 7, crc);
    call(ED_BACKUP_PUT, a, sizeof a);
    return rep[2];
}
static uint32_t put_chunk(uint32_t id, uint32_t off, const uint8_t *p, uint32_t n)
{
    uint8_t a[16 + 300];
    uint32_t k = 7;
    a[0] = 1;
    a[1] = (uint8_t)id;
    put32(a + 2, off);
    while (n) {
        uint32_t g = n > 7u ? 7u : n, m = 0, i;
        for (i = 0; i < g; i++) m |= (uint32_t)(p[i] >> 7) << i;
        a[k++] = (uint8_t)m;
        for (i = 0; i < g; i++) a[k++] = p[i] & 127u;
        p += g;
        n -= g;
    }
    call(ED_BACKUP_PUT, a, k);
    return rep[2];
}
static uint32_t put_end(uint32_t id, uint32_t op)
{
    uint8_t a[2] = {(uint8_t)op, (uint8_t)id};
    call(ED_BACKUP_PUT, a, 2);
    return rep[2];
}
/* a whole object in 128-byte pieces (as the plugin sends them), commit: the first failing rc or the commit's */
static uint32_t put_all(uint32_t id, const void *v, uint32_t len, uint32_t crc)
{
    const uint8_t *p = v;
    uint32_t off, rc = put_begin(id, len, crc);
    for (off = 0; !rc && off < len; off += 128u)
        rc = put_chunk(id, off, p + off, len - off > 128u ? 128u : len - off);
    return rc ? rc : put_end(id, 2);
}
static uint32_t listed;                                  /* the objects LIST gave */
static uint32_t list(uint32_t id, uint32_t *len, uint32_t *crc)   /* LIST: rc; object id's length, CRC (none: 99999) */
{
    uint32_t i;
    *len = *crc = 99999u;
    call(ED_BACKUP_LIST, 0, 0);
    if (rep[1])
        return rep[1];
    listed = rep[2];
    for (i = 0; i < rep[2]; i++) {
        const uint8_t *o = rep + 3 + i * 11u;
        if (o[0] == id) {
            *len = ed_bk_r32(o + 1);
            *crc = ed_bk_r32(o + 6);
        }
    }
    return 0;
}
/* GET of the whole object id (len bytes) into b, 256 bytes a request: 1 ok */
static int get_all(uint32_t id, uint8_t *b, uint32_t len)
{
    uint32_t off, n;
    for (off = 0; off < len; off += n) {
        uint8_t a[8] = {(uint8_t)id};
        n = len - off > 256u ? 256u : len - off;
        put32(a + 1, off);
        a[6] = (uint8_t)(n & 127u);
        a[7] = (uint8_t)(n >> 7);
        call(ED_BACKUP_GET, a, sizeof a);
        if (rep[1] || ed_bk_r32(rep + 2) != off || (uint32_t)(rep[7] | rep[8] << 7) != n ||
            ed_unpack7(rep + 9, rep_n - 9u, b + off, n) != n)
            return 0;
    }
    return 1;
}

/* ---- the tests ---- */
#define SL_CODE "n(\"0\".add(slider(2, 0, 10, 1))).gain(slider(5))"   /* slider 2: 5, outside its 0..1 as written */
/* Compact s16 fixture from the old host firmware. A FUNA project
 * followed by its v2 (harmony) and v1 (plain) pattern records. */
static void import_four_test(void)
{
    static uint8_t raw[3840+218+159];
    FILE *f=fopen("tests/spt_s16.dat","rb");
    CHECK(f && fread(raw,1,sizeof raw,f)==sizeof raw,"s16 fixture");
    if (!f) return;
    fclose(f);
    reset();
    for (int with=0;with<2;with++) {
        uint32_t n=with ? 218 : 159;
        uint8_t *head=raw+3840+(with ? 0 : 218);
        CHECK(!st_save(OBJ_PROJECT0+1,raw,3840),"original project bytes");
        CHECK(!st_lbegin(OBJ_SPT0+1,n,-1) && !st_lput(0,head,n) && !st_lcommit(st_crc32(head,n)),"original pattern bytes");
        project_load(1);
        CHECK(song.sel==3 && song.g[G_BPM]==138 && trk[2].p[P_LEVEL]==49,"four-part sounds and selection");
        CHECK(code_is(0,SL_CODE) && code_is(3,"note(36)") && !spt_active(4) && !spt_active(5),"legacy patterns plus two empty parts");
        CHECK(with ? harmony.n && harmony.tonic==6 && harmony.link[1].oct==-2 : !harmony.n,"legacy harmony");
        CHECK(!load(5,"note(55)") && !project_save(2),"save migrated project");
        project_load(2);
        CHECK(code_is(0,SL_CODE) && code_is(5,"note(55)"),"reload migrated project");
    }
}
static void six_parts_test(void)
{
    reset();
    const char *notes[]={"note(60)","note(61)","note(62)","note(63)","note(64)","note(65)"};
    for (int i=5;i>=0;i--) CHECK(!load(i,notes[i]),"insert into packed tree and source");
    memset(ons,0,sizeof ons);
    transport_req=1; run(BAR_BLOCKS);
    for (int i=0;i<6;i++) CHECK(ons[i][60+i] && code_is(i,notes[i]),"all six instruments sound in one bar");
    CHECK(!load(0,"note(\"60 61 62 63 64 65\")"),"grow the first tree during playback");
    spt_clear(2);
    CHECK(!load(0,notes[0]) && !load(2,notes[2]),"shrink, clear and reinsert");
    run(BAR_BLOCKS); stop();
    for (int i=0;i<6;i++) CHECK(code_is(i,notes[i]) && plays_note(i,60+i),"moved patterns still sound");
    hm_preset(2); harmony.link[5]=(hm_link){HM_SCALE,-1};
    CHECK(!load(4,SL_CODE) && !load(5,SL_CODE),"sliders on extra parts");
    spt_slider_turn(4,0,2); spt_slider_turn(5,0,3);
    trk[4].p[P_LEVEL]=37; trk[5].p[P_MUTE]=1; song.sel=5;
    song.mch[4]=11; song.mch[5]=12;
    CHECK(!project_save(2),"save six sounds");
    clear_all(); project_load(2);
    CHECK(trk[4].p[P_LEVEL]==37 && trk[5].p[P_MUTE] && song.sel==5 && song.mch[4]==11 && song.mch[5]==12,"six-part mix, MIDI and selection restored");
    CHECK(harmony.link[5].oct==-1 && code_is(4,SL_CODE) && code_is(5,SL_CODE) &&
          slider_value(4,0)==4*65536 && slider_value(5,0)==5*65536,"six-part harmony and independent slider values");
    reset();
    char text[2001];
    for (int t=0;t<4;t++) CHECK(!load(t,padded(text,notes[t],2000)),"full source budget");
    CHECK(load(5,notes[5])!=0 && !spt_active(5) && spt_len[3]==2000,"refuse text overflow before publishing");
    spt_clear(1);
    CHECK(!load(5,notes[5]) && plays_note(5,65),"text reclaimed immediately");
    reset();
    /* Find a legal individual tree that fills more than 1/5 of the arena.
     * Each new part must fit its own 16K even though the pool is shared. */
    unsigned count=0;
    for (unsigned n=32;n<640;n+=4) {
        strcpy(text,"note(\"");
        for (unsigned i=0;i<n;i++) strcat(text,"60 ");
        strcat(text,"\")");
        if (load(0,text)) break;
        if (spt_part[0].tree_used>SPT_ARENA_BYTES/5) { count=n; break; }
    }
    CHECK(count,"fixture fills over a fifth of the tree arena");
    if (count) {
        CHECK(!load(5,notes[5]),"short last part");
        for (int t=1;t<4;t++) CHECK(!load(t,text),"four large trees");
        uint16_t ver=spt_sw_ver[5];
        sp_error err;
        CHECK(spt_load(5,text,text_len(text),&err) && !strcmp(err.msg,"PATTERN MEMORY FULL") &&
              code_is(5,notes[5]) && spt_sw_ver[5]==ver && plays_note(5,65),"tree overflow preserves old playback");
        spt_clear(1);
        CHECK(!load(5,text),"clearing a large part releases tree capacity");
        printf("six parts: %u nodes in test phrase, %u bytes per large tree\n",count,spt_part[5].tree_used);
    }
    reset();
}

static void harmony_save_test(void)
{
    reset();
    harmony=(hm_song){0};
    CHECK(project_save(0)==0, "legacy empty project");
    hm_preset(2);
    harmony.tonic=6;
    harmony.link[1]=(hm_link){HM_SHELL,-2};
    hm_set_scale(&harmony.chord[0],HM_SCALES);
    CHECK(project_save(1)==0, "save progression before entering notes");
    hm_song saved=harmony;
    project_load(0);
    CHECK(!harmony.n, "legacy project clears harmony");
    project_load(1);
    CHECK(!memcmp(&saved,&harmony,sizeof saved), "key, style and links restored without notes");
    char src[SPT_CODE_MAX+1];
    for(int t=0;t<4;t++) CHECK(!load(t,padded(src,"note(60)",2000)), "full length source");
    CHECK(spt_pack_len()==SPT_STORE_MAX-1u && project_save(2)==0, "legacy progression fits with 8000 bytes of code");
    project_load(0);
    project_load(2);
    CHECK(!memcmp(&saved,&harmony,sizeof saved) && spt_len[3]==2000, "restore maximum size project");
    saved.chord[0].bars=0;
    CHECK(!hm_valid(&saved), "refuse zero duration");
    harmony=(hm_song){0};
    reset();
}

static void harmony_beats_save_test(void)
{
    reset();
    harmony=(hm_song){.n=37,.tonic=2,.style=0};
    for (int i=0;i<37;i++) {
        harmony.chord[i]=(hm_chord){.delta=(int8_t)(i%3),.quality=HQ_MAJ,
                                    .ext=i%4==0 ? HX_7 : HX_NONE,.bars=i%3==0 ? 18 : 17};
    }
    harmony.link[0]=(hm_link){HM_FULL,0};
    CHECK(hm_valid(&harmony) && spt_hm_ver()==SPT_STORE_BEATS && hm_beat_units(&harmony),
          "extended beat progression is valid");
    CHECK(hm_at_beat(0)==0 && hm_at_beat(1)==0 && hm_at_beat(2)==1 && hm_at_beat(hm_beats())==0,
          "beat durations change and loop at their boundaries");
    hm_song saved=harmony;
    CHECK(!project_save(0),"save extended beat progression");
    project_load(0);
    CHECK(!memcmp(&saved,&harmony,sizeof saved) && spt_hm_ver()==SPT_STORE_BEATS,
          "extended beat progression restores");
    reset();
}

static void save_load_test(void)
{
    reset();
    CHECK(load(0, SL_CODE) == 0 && load(2, "note(\"e4 g4\")") == 0, "(tracks 1 and 3 load)");
    spt_slider_turn(0, 0, 3);                            /* slider 1: 2 -> 5 */
    CHECK(slider_value(0, 0) == 5 * 65536 && slider_value(0, 1) == 5 * 65536, "(slider 1 turned to 5; slider 2 5)");
    trk[0].p[P_LEVEL] = 77;
    CHECK(project_save(1) == 0, "save to slot B");
    CHECK(long_erases == 1u, "the slot's pattern object written (143 bytes: its first sector)");
    clear_all();
    CHECK(load(1, "n(\"9\")") == 0 && load(0, "n(\"0\".add(slider(9, 0, 10, 1)))") == 0, "(other code meanwhile)");
    trk[0].p[P_LEVEL] = 10;
    project_load(1);
    CHECK(code_is(0, SL_CODE) && code_is(2, "note(\"e4 g4\")"), "load slot B: the same code on tracks 1 and 3");
    CHECK(!spt_active(1) && !spt_active(3), "tracks 2 and 4: no pattern (none was saved there)");
    CHECK(slider_value(0, 0) == 5 * 65536, "slider 1 as turned (5), not the code's 2 nor the code before's 9");
    CHECK(slider_value(0, 1) == 5 * 65536, "slider 2 as written (5, outside its range): not clamped");
    CHECK(trk[0].p[P_LEVEL] == 77, "(the project's own values loaded)");
    CHECK(plays_note(0, 48 + 5) && plays_note(2, 64), "they play: track 1 n 0 + slider 5 (F3), track 3 E4");

    /* a power-on: the code from flash */
    power_on();
    CHECK(none_active(), "(a power-on: no pattern track until a load)");
    project_load(1);
    CHECK(code_is(0, SL_CODE) && code_is(2, "note(\"e4 g4\")") && slider_value(0, 0) == 5 * 65536,
          "after a power-on: slot B loads its code and sliders from flash");

    /* a slot saved with no pattern track: its object empty; loads none */
    clear_all();
    CHECK(project_save(1) == 0, "save slot B again with no pattern track");
    CHECK(load(3, "n(\"1\")") == 0, "(a pattern meanwhile)");
    project_load(1);
    CHECK(none_active(), "it loads with none");
}

static void stock_test(void)
{
    project_store_t raw;
    reset();
    CHECK(project_save(2) == 0 && project_save(3) == 0, "slots C, D saved with no pattern track ever");
    CHECK(long_range_erased() && !long_erases && !long_progs,
          "nothing written to the pattern objects' sectors (Felucca's own saves as before)");
    project_capture(&proj_scratch);
    CHECK(proj_pack(&raw, &proj_scratch) && st_save(OBJ_PROJECT0 + 0, &raw, sizeof raw) == 0,
          "(slot A written as stock Felucca writes it: its project object only)");
    power_on();
    CHECK(load(0, "n(\"0 3\")") == 0 && load(1, "n(\"5\")") == 0, "(pattern tracks playing)");
    project_load(0);
    CHECK(none_active(), "a stock project loads with no pattern track");
    CHECK(load(0, "n(\"0 3\")") == 0, "(again)");
    project_load(2);
    CHECK(none_active(), "so does one this firmware saved without pattern code");
    CHECK(long_range_erased(), "(loads write nothing)");
}

static void damage_test(void)
{
    st_hdr_t h;
    int c;
    reset();
    trk[2].p[P_LEVEL] = 66;
    CHECK(load(1, "n(\"0 2 4\")") == 0 && project_save(1) == 0, "(slot B saved with track 2's code)");
    c = st_lcurrent(OBJ_SPT0 + 1, &h);
    CHECK(c == 0 && h.len == sizeof(spt_store_t) + 10u, "(its object: copy A, the head and 10 code bytes)");
    nor[st_lsector(OBJ_SPT0 + 1, 0) + ST_LPAY_OFF + sizeof(spt_store_t) + 3u] ^= 0x01u;   /* a code byte: CRC fails */
    clear_all();
    trk[2].p[P_LEVEL] = 1;
    CHECK(load(0, "n(\"7\")") == 0, "(a pattern meanwhile)");
    project_load(1);
    CHECK(none_active(), "a damaged pattern object: the project loads with no pattern track");
    CHECK(trk[2].p[P_LEVEL] == 66 && !strcmp(proj_name, ""), "the project itself loads as saved");

    /* two copies: the newer damaged, the older one loads (whole) */
    reset();
    CHECK(load(1, "n(\"0 2 4\")") == 0 && project_save(1) == 0, "(slot B saved: copy A)");
    CHECK(load(1, "n(\"5 7\")") == 0 && load(3, "n(\"1\")") == 0 && project_save(1) == 0, "(saved again: copy B)");
    CHECK(st_lcurrent(OBJ_SPT0 + 1, &h) == 1, "(copy B current)");
    nor[st_lsector(OBJ_SPT0 + 1, 1) + ST_LPAY_OFF + 10u] ^= 0x40u;   /* in its head: CRC fails */
    clear_all();
    project_load(1);
    CHECK(code_is(1, "n(\"0 2 4\")") && !spt_active(3) && !spt_active(0) && !spt_active(2),
          "the newer copy damaged: the older one loads, whole");
    /* a commit record damaged too: none */
    nor[st_lsector(OBJ_SPT0 + 1, 0) + 12u] ^= 0x01u;
    project_load(1);
    CHECK(none_active(), "both damaged: none");
}

/* the four tracks' code is set s (0 X, 1 Y) exactly */
static char ybig[NTRK][2001];
static const char *set_code(uint32_t s, uint32_t t)
{
    static const char *X[NTRK] = {"n(\"0 2\")", "", "note(\"c4 e4\")", "", "note(71)", "note(73)"};
    return s ? ybig[t] : X[t];
}
static int is_set(uint32_t s)
{
    for (uint32_t t = 0; t < NTRK; t++)
        if (!code_is(t, set_code(s, t)))
            return 0;
    return 1;
}
static void powercut_test(void)
{
    uint32_t t, k, olds = 0, news = 0, steps = 0, mixed = 0, unpaired = 0;
    padded(ybig[0], "n(\"7\")", 2000);
    padded(ybig[1], "n(\"1 1\")", 1990);
    padded(ybig[2], "n(\"3\")", 1500);
    padded(ybig[3], "note(\"g3\")", 2000);
    strcpy(ybig[4],"note(55)"); strcpy(ybig[5],"note(57)");
    /* every step of the save of Y over X: a power cut there, then a power-on and the slot loaded */
    for (k = 1; k < 200u; k++) {
        reset();
        for (t = 0; t < NTRK; t++)
            if (*set_code(0, t)) load(t, set_code(0, t));
        trk[0].p[P_LEVEL] = 11;                          /* (project X's own mark) */
        CHECK(project_save(1) == 0, "(slot B saved with set X)");
        clear_all();
        for (t = 0; t < NTRK; t++)
            CHECK(load(t, set_code(1, t)) == 0, "(set Y: 7,490 bytes)");
        trk[0].p[P_LEVEL] = 99;                          /* (project Y's) */
        cut = (int)k;
        (void)project_save(1);
        if (cut > 0) {                                   /* the save finished before step k: every step was cut once */
            cut = -1;
            power_on();
            project_load(1);
            CHECK(is_set(1), "the save done: set Y");
            break;
        }
        steps++;
        cut = -1;
        power_on();
        project_load(1);
        if (is_set(0)) olds++;
        else if (is_set(1)) news++;
        else mixed++;
        if (!project_used(1) ? !none_active() : (trk[0].p[P_LEVEL] == 11 && !is_set(0)) ||
                                                (trk[0].p[P_LEVEL] == 99 && !is_set(1)))
            unpaired++;                                  /* code that is not the project's own */
    }
    printf("spt_store: a power cut at each of the save's %u flash steps: %u old set, %u new set, %u mixed, %u with "
           "another project\n", steps, olds, news, mixed, unpaired);
    CHECK(steps >= 34u && !mixed && olds, "a power cut anywhere in a save: the old set or the new, never mixed");
    CHECK(!unpaired, "and always the set saved with the project the slot holds (X with X, Y with Y)");
}

static void erase_test(void)
{
    st_hdr_t h;
    reset();
    CHECK(load(0, "n(\"0\")") == 0 && project_save(2) == 0, "(slot C saved with code)");
    CHECK(project_erase(2) == 0 && !project_used(2), "PROJECT ERASE of slot C");
    CHECK(st_lcurrent(OBJ_SPT0 + 2, &h) >= 0 && h.len <= sizeof(spt_store_t), "its pattern object: no code");
    clear_all();
    erases = 0;
    CHECK(project_save(2) == 0 && erases == 1u, "then a save with no code: the project's sector only (the object "
          "already empty)");
}

static void autosave_test(void)
{
    uint32_t w;
    reset();
    as.saved = as.seen = autosave_sig();
    CHECK(load(3, "n(\"0\".add(slider(1, 0, 4, 1)))") == 0, "(a pattern on track 4)");
    spt_slider_turn(3, 0, 2);
    w = as.writes;
    for (uint32_t i = 0; i < 300u; i++) { fm1_ms += 50u; autosave_poll(); }   /* 15 s, stopped and idle */
    CHECK(as.writes == w + 1u && !as.err, "the pattern code changed the music: one autosave");
    CHECK(long_erases == 1u, "(its pattern object written: one sector)");
    power_on();
    memset(&as, 0, sizeof as);                           /* (RAM lost) */
    CHECK(autosave_boot(1) == 1, "power-on: the autosave restored");
    CHECK(code_is(3, "n(\"0\".add(slider(1, 0, 4, 1)))") && slider_value(3, 0) == 3 * 65536,
          "with its pattern code and the slider as turned");
    for (uint32_t i = 0; i < 300u; i++) { fm1_ms += 50u; autosave_poll(); }
    CHECK(as.writes == 0u, "(nothing changed since: no write)");
    spt_slider_turn(3, 0, 1);
    for (uint32_t i = 0; i < 300u; i++) { fm1_ms += 50u; autosave_poll(); }
    CHECK(as.writes == 1u, "a slider turned alone: an autosave");
    clear_all();
    fm1_ms += 70000u;
    for (uint32_t i = 0; i < 300u; i++) { fm1_ms += 50u; autosave_poll(); }
    CHECK(as.writes == 2u, "the code cleared: an autosave");
    memset(&as, 0, sizeof as);
    power_on();
    CHECK(load(0, "n(\"5\")") == 0, "(a pattern before the restore)");
    CHECK(autosave_boot(1) == 1 && none_active(), "power-on: restored with no pattern track");
}

static void clean_init_test(void)
{
    reset();
    CHECK(load(0, "n(\"0\")") == 0 && load(1, "n(\"1\")") == 0, "(tracks 1, 2 pattern tracks)");
    clean_engine_of(&trk[0]);
    CHECK(!spt_active(0) && spt_active(1), "CLEAN INIT of track 1: its code cleared, track 2's kept");
    set_engine_of(&trk[1], trk[1].eng_req);
    apply_preset_to(&trk[1], 1);
    CHECK(code_is(1, "n(\"1\")"), "INIT / a sound load keeps the code");
}

static void song_test(void)
{
    reset();
    CHECK(load(0, "n(\"0\")") == 0 && project_save(1) == 0, "(slot B saved with n 0 on track 1)");
    clear_all();
    CHECK(load(0, "n(\"4\")") == 0, "(track 1 plays n 4)");
    chain_config.count = 1;
    for (uint32_t k = 0; k < NTRK; k++)
        chain_config.row[0].slot[k] = 1;
    chain_config.row[0].repeat = 1;
#ifdef STRUDEL_DEVICE
    CHECK(chain_prepare() != 0 && !chain.armed, "legacy song playback is unavailable");
    transport_req = 1;
#else
    CHECK(chain_prepare() == 0, "(a song of slot B)");
#endif
    memset(ons, 0, sizeof ons);
    run(BAR_BLOCKS);
    CHECK(song.playing && !chain.running, "Strudel runs independently of the stored chain");
    CHECK(code_is(0, "n(\"4\")") && ons[0][52] > 0u && !ons[0][48],
          "a song switching to slot B keeps the code playing (n 4), not slot B's stored code (n 0)");
    stop();
    chain.armed = 0;
}

static void backup_test(void)
{
    static uint8_t b[8192], c[8192];
    uint32_t len, crc, len2, crc2;
    static char big[2001];
    reset();
    CHECK(load(0, SL_CODE) == 0 && load(2, padded(big, "note(\"c4\")", 2000)) == 0, "(two pattern tracks, 2,000 bytes)");
    spt_slider_turn(0, 0, 3);
    CHECK(project_save(1) == 0, "(saved to slot B)");
    CHECK(list(11, &len, &crc) == 0 && listed == 18u, "LIST: 18 objects (Felucca's 13 and the pattern code's 10..14)");
    CHECK(len == sizeof(spt_store_t) + text_len(SL_CODE) + 2000u, "LIST: slot B's pattern code (id 11): its length");
    CHECK(list(10, &len2, &crc2) == 0 && len2 == 0 && crc2 == 0, "slot A's (id 10): empty");
    CHECK(list(14, &len2, &crc2) == 0 && len2 == len && crc2 == crc, "id 14, the code playing: the same bytes now");
    CHECK(list(11, &len, &crc) == 0 && get_all(11, b, len) && st_crc32(b, len) == crc, "GET id 11: the bytes listed");
    CHECK(get_all(14, c, len) && !memcmp(b, c, len), "GET id 14: the same");
    {
        const spt_store_t *h = (const spt_store_t *)b;
        CHECK(h->ver == SPT_STORE_VER && h->len[0] == text_len(SL_CODE) && h->len[2] == 2000u && !h->len[1] && !h->len[3] &&
                  h->nsl[0] == 2u && h->sl[0][0] == 5 * 65536 && h->sl[0][1] == 5 * 65536 &&
                  !memcmp(b + sizeof *h, SL_CODE, h->len[0]), "(its head: lengths, sliders; then the code)");
    }

    /* PUT: slot B's project and code into slot D (ids 5, 13); loads the same */
    {
        static uint8_t pj[4096];
        uint32_t plen, pcrc;
        CHECK(list(3, &plen, &pcrc) == 0 && get_all(3, pj, plen), "(GET slot B's project, id 3)");
        CHECK(put_all(5, pj, plen, pcrc) == 0 && put_all(13, b, len, crc) == 0, "PUT ids 5 then 13: rc 0");
    }
    CHECK(list(13, &len2, &crc2) == 0 && len2 == len && crc2 == crc, "LIST: id 13 as sent");
    clear_all();
    project_load(3);
    CHECK(code_is(0, SL_CODE) && code_is(2, big) && slider_value(0, 0) == 5 * 65536, "slot D loads that code and sliders");

    /* a wrong CRC: refused (2), nothing committed */
    CHECK(put_all(13, c, len, crc ^ 1u) == 2u, "PUT with a wrong CRC: rc 2");
    c[100] ^= 1u;
    CHECK(put_all(13, c, len, crc) == 2u, "PUT of bytes not as their CRC: rc 2");
    CHECK(list(13, &len2, &crc2) == 0 && len2 == len && crc2 == crc, "id 13 as it was");
    c[100] ^= 1u;
    {
        static uint8_t bad[200];
        memset(bad, 0, sizeof bad);
        bad[0] = 1;                                      /* (ver 1, no code: 88 bytes would be whole, 200 are not) */
        CHECK(put_all(13, bad, sizeof bad, st_crc32(bad, sizeof bad)) == 2u, "PUT of a store not whole: rc 2");
        CHECK(put_begin(13, 87, 0) == 1u && put_begin(13, SPT_STORE_MAX + 1u, 0) == 1u,
              "PUT begin of 87 bytes, of 8,089: refused (1)");
    }
    /* a stock backup's slot (id 5, no id 13 after it): the slot's code goes */
    {
        static uint8_t pj[4096];
        uint32_t plen, pcrc;
        CHECK(list(5, &plen, &pcrc) == 0 && get_all(5, pj, plen) && put_all(5, pj, plen, pcrc) == 0, "PUT id 5 alone");
        CHECK(list(13, &len2, &crc2) == 0 && len2 == 0, "slot D's pattern code: empty");
        CHECK(load(1, "n(\"1\")") == 0, "(a pattern)");
        project_load(3);
        CHECK(none_active(), "slot D loads with none");
    }
    /* the music's (id 14): PUT after id 0; empty clears */
    CHECK(load(3, "n(\"6\")") == 0, "(a pattern on track 4)");
    {   /* (the music now is slot D's project, slot B's as saved: id 11's binding) */
        static uint8_t mu[4096];
        CHECK(list(0, &len2, &crc2) == 0 && get_all(0, mu, len2) && put_all(0, mu, len2, crc2) == 0, "(PUT id 0)");
        CHECK(load(3, "n(\"6\")") == 0, "(a pattern on track 4)");
    }
    CHECK(put_all(14, b, len, crc) == 0, "PUT id 14 after its music (id 0): rc 0");
    CHECK(code_is(0, SL_CODE) && code_is(2, big) && !spt_active(3) && slider_value(0, 0) == 5 * 65536,
          "the music plays that code and sliders now");
    CHECK(st_lcurrent(OBJ_SPTAUTO, (st_hdr_t[1]){{0}}) < 0, "(the autosave's pattern object: nothing committed)");
    {
        static uint8_t mu[4096];
        CHECK(list(0, &len2, &crc2) == 0 && get_all(0, mu, len2) && put_all(0, mu, len2, crc2) == 0 && none_active(),
              "PUT id 0 (the music): no pattern track (id 14 goes after it)");
    }
    CHECK(put_all(14, b, len, crc) == 0 && spt_active(0) && put_all(14, b, 0, 0) == 0 && none_active(),
          "PUT id 14 empty: none");
    /* a session dropped by a save meanwhile */
    CHECK(put_begin(13, len, crc) == 0 && put_chunk(13, 0, b, 128) == 0, "(a PUT of id 13 begun)");
    CHECK(load(0, "n(\"0\")") == 0 && project_save(0) == 0, "(a save with code meanwhile)");
    CHECK(put_chunk(13, 128, b + 128, 128) == 5u, "the next piece: rc 5 (start again)");
    CHECK(list(13, &len2, &crc2) == 0 && len2 == 0, "(id 13 as it was: empty)");
}

/* a pattern object goes with the project it was saved with, and with no other */
static void binding_test(void)
{
    static project_store_t raw;
    uint32_t w;
    /* a project stock Felucca saved over a slot that held code */
    reset();
    trk[0].p[P_LEVEL] = 50;
    CHECK(load(0, "n(\"0 3\")") == 0 && project_save(1) == 0, "(slot B saved with code)");
    clear_all();
    trk[0].p[P_LEVEL] = 33;
    project_capture(&proj_scratch);
    CHECK(proj_pack(&raw, &proj_scratch) && st_save(OBJ_PROJECT0 + 1, &raw, sizeof raw) == 0,
          "(stock Felucca saves another project to slot B: its project object only)");
    power_on();
    project_load(1);
    CHECK(trk[0].p[P_LEVEL] == 33 && none_active(),
          "a project stock Felucca saved over a slot with code loads with no pattern track");
    /* the same project saved by stock Felucca byte for byte as the fork saved it: its code goes with it */
    reset();
    trk[0].p[P_LEVEL] = 50;
    CHECK(load(0, "n(\"0 3\")") == 0 && project_save(1) == 0, "(slot B saved with code)");
    power_on();
    project_load(1);
    CHECK(code_is(0, "n(\"0 3\")"), "(that project loads with its code)");

    /* a stock autosave over the fork's */
    reset();
    as.saved = as.seen = autosave_sig();
    trk[1].p[P_LEVEL] = 40;
    CHECK(load(1, "n(\"2\")") == 0, "(code on track 2)");
    for (uint32_t i = 0; i < 300u; i++) { fm1_ms += 50u; autosave_poll(); }
    CHECK(as.writes == 1u, "(autosaved with its code)");
    clear_all();
    trk[1].p[P_LEVEL] = 21;
    project_capture(&proj_scratch);
    CHECK(proj_pack(&raw, &proj_scratch) && st_save(OBJ_AUTOSAVE, &raw, sizeof raw) == 0,
          "(stock Felucca autosaves another music: its autosave object only)");
    power_on();
    memset(&as, 0, sizeof as);
    CHECK(autosave_boot(1) == 1 && trk[1].p[P_LEVEL] == 21 && none_active(),
          "power-on with a stock autosave: restored with no pattern track");

    /* An unavailable pattern area must leave the last complete autosave recoverable. */
    reset();
    as.saved = as.seen = autosave_sig();
    trk[2].p[P_LEVEL] = 45;
    CHECK(load(2, "n(\"1\")") == 0, "previous pattern");
    for (uint32_t i = 0; i < 300u; i++) { fm1_ms += 50u; autosave_poll(); }
    CHECK(as.writes == 1u, "previous autosave complete");
    fm1_ms += AS_GAP_MS;
    trk[2].p[P_LEVEL] = 70;
    CHECK(load(2, "n(\"4\")") == 0, "(code on track 3)");
    long_refused = 1;
    w = as.writes;
    for (uint32_t i = 0; i < 300u; i++) { fm1_ms += 50u; autosave_poll(); }
    CHECK(as.writes == w && as.err, "pattern write refused: keep the previous autosave");
    long_refused = 0;
    power_on();
    memset(&as, 0, sizeof as);
    CHECK(autosave_boot(1) == 1 && trk[2].p[P_LEVEL] == 45 && !strcmp(spt_source(2), "n(\"1\")"),
          "power-on: the previous music and pattern together");

    /* a rename keeps the slot's code */
    reset();
    CHECK(load(3, "n(\"5\")") == 0 && project_save(2) == 0, "(slot C saved with code)");
    CHECK(project_rename(2, "RENAMED") == 0, "rename slot C");
    power_on();
    project_load(2);
    CHECK(code_is(3, "n(\"5\")") && !strcmp(proj_name, "RENAMED"), "it loads renamed, with its code");
}

/* the backup: an object listed and restored only with its own project */
static void binding_backup_test(void)
{
    static uint8_t b[8192], mu[4096];
    static project_store_t raw;
    uint32_t len, crc, len2, crc2;
    reset();
    trk[0].p[P_LEVEL] = 50;
    CHECK(load(0, "n(\"0 3\")") == 0 && project_save(1) == 0, "(slot B saved with code)");
    CHECK(list(11, &len, &crc) == 0 && len > sizeof(spt_store_t) && get_all(11, b, len), "(GET id 11)");
    trk[0].p[P_LEVEL] = 33;
    project_capture(&proj_scratch);
    CHECK(proj_pack(&raw, &proj_scratch) && st_save(OBJ_PROJECT0 + 1, &raw, sizeof raw) == 0, "(stock save to slot B)");
    power_on();
    CHECK(list(11, &len2, &crc2) == 0 && len2 == 0, "LIST: slot B's object is another project's: listed empty");
    /* id 11 put back over that stock project: does not play with it */
    CHECK(put_all(11, b, len, crc) == 0, "(PUT id 11 alone)");
    project_load(1);
    CHECK(none_active(), "a pattern object restored over another project does not play with it");
    /* id 14 without its music (id 0) */
    CHECK(load(2, "n(\"1\")") == 0, "(code playing)");
    CHECK(list(14, &len2, &crc2) == 0 && get_all(14, b, len2), "(GET id 14)");
    CHECK(list(0, &len, &crc) == 0 && get_all(0, mu, len), "(GET id 0)");
    trk[1].p[P_LEVEL] = 1;                               /* (another music meanwhile) */
    clear_all();
    CHECK(put_all(14, b, len2, crc2) == 2u && none_active(), "PUT id 14 without its music first: refused (2)");
    CHECK(put_all(0, mu, len, crc) == 0 && put_all(14, b, len2, crc2) == 0 && code_is(2, "n(\"1\")"),
          "after its music (id 0): taken");
}

/* a code-only re-save leaves both copies bound to the same project: a drop (a restore of the slot alone, PROJECT
 * ERASE) leaves neither playing */
static int resaved(void)                             /* slot B: code X then code Y, the same project bytes */
{
    st_hdr_t a, b;
    reset();
    trk[0].p[P_LEVEL] = 44;
    if (load(0, "n(\"0 1\")") || project_save(1) || st_current(OBJ_PROJECT0 + 1, &a) < 0)
        return 0;
    if (load(0, "n(\"5 6\")") || project_save(1) || st_current(OBJ_PROJECT0 + 1, &b) < 0)
        return 0;
    return a.crc == b.crc && a.len == b.len;
}
static void drop_test(void)
{
    static uint8_t pj[4096];
    static project_store_t raw;
    uint32_t plen, pcrc, k, older = 0, steps = 0;
    /* the slot's project restored alone (id 3, no id 11 after it) */
    CHECK(resaved(), "(slot B saved with code X, then Y: the same project bytes)");
    CHECK(list(3, &plen, &pcrc) == 0 && get_all(3, pj, plen) && put_all(3, pj, plen, pcrc) == 0, "(PUT id 3 alone)");
    project_load(1);
    CHECK(none_active(), "a code-only re-saved slot restored alone (2..5): no pattern track, not the older code");
    /* PROJECT ERASE, then stock Felucca stores the same project bytes again */
    CHECK(resaved(), "(slot B saved with code X, then Y)");
    memcpy(&raw, &proj_slot[1], sizeof raw);
    CHECK(project_erase(1) == 0, "(PROJECT ERASE of slot B)");
    CHECK(st_save(OBJ_PROJECT0 + 1, &raw, sizeof raw) == 0, "(stock Felucca stores those project bytes again)");
    power_on();
    project_load(1);
    CHECK(none_active(), "after PROJECT ERASE the same project stored again: no pattern track, not the older code");
    /* a power cut at each step of that erase: the project there plays Y (its code) or none, never X */
    for (k = 1; k < 100u; k++) {
        if (!resaved())
            break;
        cut = (int)k;
        (void)project_erase(1);
        if (cut > 0) {
            cut = -1;
            break;
        }
        cut = -1;
        steps++;
        power_on();
        project_load(1);
        if (code_is(0, "n(\"0 1\")"))
            older++;
    }
    CHECK(steps >= 4u && !older, "a power cut anywhere in that erase: never the older code");
}

#ifndef SPT_STORE_NO_MAIN
int main(void)
{
    host_tracks_init();
#ifdef TEST_PANEL_RESTORE
    /* Put a raw track between two panel tracks, then load via flash. */
    static const char pattern[] = "// FM1 NOTES 1\n// 0 2 0 16 0 2 0 0 1 0 0 1 0 0 1 bars=1\nnote(\"48 50\")";
    reset();
    CHECK(!load(0,pattern) && !load(1,"note(62)") && !load(2,pattern), "seed mixed project");
    CHECK(!project_save(2), "save mixed project");
    clear_all();
    project_load(2);
    CHECK(cp_get(0)->used==2 && !spt_active(1) && !cp_get(1)->used &&
          cp_get(2)->used==2, "skip unsupported track and retain both editable neighbors");
    static const char rib[] = "// FM1 NOTES 1\n"
        "// 0 2 0 16 0 2 fx=1 28 39 1 1 home= 256 0 0 0 bars=1 gen=6 10 2 16 47 src=48 50\n"
        "note(irand(10).add(-7).seg(16).add(60)).rib(47,1)";
    CHECK(!load(1,rib) && !project_save(2), "save native RIB on T2");
    power_on();
    project_load(2);
    cp_track *p=cp_get(1);
    CHECK(code_is(1,rib) && !p->locked && p->row->gen==GEN_RIB && p->row->knob[3]==47 &&
          p->used==2 && p->cells[1].note==51 && p->pins.key[0]==256 && p->row->ops[0].type==CP_ACID &&
          !spt_part[1].slider_count && code_is(0,pattern) && code_is(2,pattern),
          "panel restore keeps RIB, source, FX, original pins and neighboring tracks");
    if (!fails) printf("panel-only project restore passed\n");
    return !!fails;
#endif
#ifdef STRUDEL_DEVICE
    reset();
    simulated_jedec = 0x856014u;
    persist_boot();
    CHECK(flash_ok, "original 1 MiB flash is recognized");
    simulated_jedec = 0xB36014u;
    persist_boot();
    CHECK(flash_ok, "UC25HQ80 flash is recognized");
    simulated_jedec = 0xFFFFFFu;
    persist_boot();
    CHECK(!flash_ok, "unknown chips stay read-only");
    flash_ok = 1;
    reset();
    static const uint32_t bases[] = {0xA0000, 0xB4000, 0xC8000, 0xE7000};
    static const uint32_t sizes[] = {33587, 20662, 42930, 43400};
    uint32_t crc[4], seen[256] = {0};
    for (uint32_t k = 0; k < 4; k++) {
        smp_user_hdr_t sample = {.magic=SMP_USER_MAGIC, .version=1, .nz=1, .data_len=sizes[k]-SMP_USER_DATA};
        memset(nor + bases[k], 0x5A, sizes[k]);
        memcpy(nor + bases[k], &sample, sizeof sample);
        crc[k] = st_crc32(nor + bases[k], sizes[k]);
    }
    for (uint32_t obj = 0; obj < OBJ_LCOUNT; obj++) {
        if (obj == OBJ_FM6BANK) continue;  /* retired, shares UPFM6 */
        for (uint32_t c = 0; c < 2; c++) {
            uint32_t addr = obj < OBJ_COUNT ? st_sector(obj,c) : st_lsector(obj,c);
            for (uint32_t j = 0; j < (obj < OBJ_COUNT ? 1u : 2u); j++, addr += 4096) {
                CHECK(!(addr & 4095) && addr < sizeof nor && !seen[addr/4096]++, "unique sector");
                CHECK(st_erase(addr) == 0 && st_prog(addr, "test", 4) == 0, "mapped storage writable");
            }
        }
    }
    CHECK(!seen[0xBE] && st_erase(0xBE000u) == 0, "FM6 voice bank distinct");
    for (uint32_t k = 0; k < 4; k++)
        CHECK(st_crc32(nor + bases[k], sizes[k]) == crc[k], "sample header and all audio bytes intact");
    CHECK(st_erase(0xE7000) && st_erase(0xE5000) && st_erase(0xFC000) && st_erase(0xFE000) &&
          st_erase(0x9F000) && st_erase(0xE0000), "SLOOP-specific regions and update area protected");
    reset();
    for (uint32_t k = 0; k < 3; k++) {
        smp_user_hdr_t h = {.magic=SMP_USER_MAGIC, .version=1, .nz=1, .data_len=SMP_USER_SIZE-SMP_USER_DATA};
        memcpy(nor + bases[k], &h, sizeof h);
    }
    for (uint32_t obj = OBJ_SPT0; obj < OBJ_LCOUNT; ++obj)
        CHECK(st_lbegin(obj, 128, -1) != 0, "a full sample protects its tail");
    CHECK(!erases && !long_progs, "no erase or program when slots are full");
    nor[0xC8000] = 0;
    CHECK(st_lbegin(OBJ_SPTAUTO, 128, -1) != 0, "unknown owner protected");
#endif
    import_four_test();
    six_parts_test();
    harmony_save_test();
    save_load_test();
    stock_test();
    damage_test();
    powercut_test();
    erase_test();
    autosave_test();
    clean_init_test();
    song_test();
    backup_test();
    binding_test();
    binding_backup_test();
    drop_test();
    harmony_beats_save_test();
    if (fails) {
        printf("spt_store_test: %d failed\n", fails);
        return 1;
    }
    printf("spt_store_test: saved with the project: save / load, stock and damaged objects, power cuts, erase, "
           "autosave, CLEAN INIT, a song, backup LIST / GET / PUT: ok\n");
    return 0;
}
#endif

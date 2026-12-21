/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* Complete musical archive: no raw addresses are accepted. Small objects are staged
 * in main-loop RAM and fully validated before the existing A/B commit path writes.
 * Sample restore uses SMP_BEGIN/WRITE/END and its existing CRC/header-last commit.
 * A disconnected sample restore can lose that sample; the exported file is retained.
 * Id 8 (the FM6 patch bank of 1.0..1.0.2) is listed empty since 1.0.3; a PUT of it from an older archive moves its
 * patches into the user presets restored before it (ids 6, 7), as the first boot after the update does (up_fm6.c).
 * Id 9 is the user presets' FM6 patches (up_fm6.c), appended in 1.0.3.
 * (The fork) Ids 10..13: the pattern code of project slots A..D (project.c, the long objects OBJ_SPT0 + slot); id 14:
 * the pattern code playing now, the music's (id 0's); each as spt.c packs it (spt_store_t and the code; empty: no
 * pattern track), bound to its project (10..13: the slot's project as stored; 14: id 0 as listed). Read from flash
 * (10..13: the copy that goes with the slot's project; none, listed empty) or packed live (14) at each GET: nothing
 * is copied at LIST. Restored into flash as it arrives, in the object's copy that does not go with the project there
 * (id 14: the autosave's pattern object's), and committed (its commit record written) only when the whole object
 * reads back with the CRC given and is a whole store; it plays only with the project it is bound to (project.c
 * spt_obj_find). Id 14 is then loaded into the tracks from there and never committed, and only when it is bound to
 * the music restored by the last PUT of id 0 (else 2). A restore of a project slot (2..5) clears the code bound to
 * the project restored, and one of the music (0) the music's (project_restore_runtime), so 10..13 are restored after
 * 2..5, and 14 after 0 (docs/STRUDEL.md "Saved with the project").
 */
#ifndef SPT_BACKUP
#define SPT_BACKUP FELUCCA_FLASH   /* (the fork) 0: Felucca 1.6.1's 13 objects (its tests/backup_test.c counts them) */
#endif
#if SPT_BACKUP
static const uint8_t ED_BK_IDS[18] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 32, 33, 34};
#else
static const uint8_t ED_BK_IDS[13] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 32, 33, 34};
#endif
#define ED_BK_SPT 10u                  /* ids 10..13: slots A..D's pattern code */
#define ED_BK_SPT_NOW 14u              /* the pattern code playing */
#define ED_BK_N ((uint32_t)sizeof ED_BK_IDS)
#define ED_BK_MAX ((uint32_t)sizeof proj_wire_u.raw)
#define ED_BK_RAW (proj_wire_u.raw)  /* reuse the existing serialized main-loop scratch */
_Static_assert(sizeof proj_wire_u.raw >= sizeof(upf_t) && sizeof proj_wire_u.raw >= sizeof(fm6_bank_t), "backup staging");
static persist_t ed_bk_settings __attribute__((section(".pool")));
static uint8_t ed_bk_valid, ed_bk_put, ed_bk_id, ed_bk_gen;
static uint32_t ed_bk_len, ed_bk_crc, ed_bk_pos, ed_bk_ms, ed_bk_usb;
static void ed_bk_u32(uint32_t n) { for (uint32_t i = 0; i < 5u; i++) ed_b((n >> (i * 7u)) & 127u); }
static uint32_t ed_bk_r32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 7 | (uint32_t)p[2] << 14 | (uint32_t)p[3] << 21 | (uint32_t)p[4] << 28;
}
static void ed_bk_pack(const uint8_t *p, uint32_t n)
{
    while (n) {
        uint32_t k = n > 7u ? 7u : n, mask = 0;
        for (uint32_t i = 0; i < k; i++) mask |= (uint32_t)(p[i] >> 7) << i;
        ed_b(mask);
        for (uint32_t i = 0; i < k; i++) ed_b(p[i]);
        p += k; n -= k;
    }
}
static const uint8_t *ed_bk_object(uint32_t id, uint32_t *len)
{
    *len = 0;
    if (id == 0u) { *len = sizeof(project_store_t); return ED_BK_RAW; }
    if (id == 1u) { *len = sizeof ed_bk_settings; return (const uint8_t *)&ed_bk_settings; }
    if (id >= 2u && id <= 5u) {
        if (project_used(id - 2u)) *len = sizeof proj_slot[0];
        return (const uint8_t *)&proj_slot[id - 2u];
    }
    if (id == 6u || id == 7u) {
        if (up_bank[id - 6u].magic == UP_BANK_MAGIC) *len = sizeof up_bank[0];
        return (const uint8_t *)&up_bank[id - 6u];
    }
    if (id == 8u)                                   /* the retired FM6 patch bank: always empty */
        return ED_BK_RAW;
    if (id == 9u) {                                 /* the user presets' FM6 patches */
        if (upf_valid(&upf)) *len = sizeof upf;
        return (const uint8_t *)&upf;
    }
    if (id >= 32u && id < 32u + SMP_USER_SLOTS) {
        uint32_t k = id - 32u;
        const smp_user_hdr_t *h = (const smp_user_hdr_t *)smp_user_xip(k);
        if (usr_nz[k] && h->magic == SMP_USER_MAGIC && h->data_len <= SMP_USER_SIZE - SMP_USER_DATA)
            *len = SMP_USER_DATA + h->data_len;
        return smp_user_xip(k);
    }
    return 0;
}
#if SPT_BACKUP
static spt_bind_t ed_bk_bind;                 /* id 0 as captured at LIST: id 14's binding */
static spt_bind_t ed_bk_put0;                 /* id 0 as sent by its last restore ({0, 0}: none) */
static int ed_bk_spt(uint32_t id) { return id >= ED_BK_SPT && id <= ED_BK_SPT_NOW; }
/* the copy of slot id - 10's pattern object that goes with its project (-1 none; *len its bytes) */
static int ed_bk_spt_copy(uint32_t id, uint32_t *len)
{
    return flash_ok ? spt_obj_find(OBJ_SPT0 + id - ED_BK_SPT, proj_bind(OBJ_PROJECT0 + id - ED_BK_SPT), len, -1) : -1;
}
/* a pattern object's length now (and *crc its CRC): 10..13 the copy in flash that goes with the slot's project, 14
 * the patterns playing */
static uint32_t ed_bk_spt_len(uint32_t id, uint32_t *crc)
{
    st_hdr_t h;
    uint32_t len = 0;
    int c;
    if (id == ED_BK_SPT_NOW) {
        uint32_t off, n, k = 0xFFFFFFFFu;
        len = spt_pack_len();
        for (off = 0; off < len; off += n) {
            n = len - off < 256u ? len - off : 256u;
            spt_pack_read(off, ed_smp_buf, n, ed_bk_bind, 0);
            k = st_crc32_add(k, ed_smp_buf, n);
        }
        *crc = ~k;
        return len;
    }
    c = ed_bk_spt_copy(id, &len);
    if (c < 0 || st_lhead(OBJ_SPT0 + id - ED_BK_SPT, (uint32_t)c, &h)) {
        *crc = 0;                                   /* (st_crc32 of nothing) */
        return 0;
    }
    *crc = h.crc;
    return h.len;
}
/* count bytes of pattern object id from off into dst (inside its length): 0 ok */
static int ed_bk_spt_read(uint32_t id, uint32_t off, uint8_t *dst, uint32_t count)
{
    uint32_t len;
    int c;
    if (id == ED_BK_SPT_NOW) {
        spt_pack_read(off, dst, count, ed_bk_bind, 0);
        return 0;
    }
    c = ed_bk_spt_copy(id, &len);
    return c < 0 ? -1 : st_lread(OBJ_SPT0 + id - ED_BK_SPT, (uint32_t)c, off, dst, count);
}
/* the restore of pattern object ed_bk_id, all its bytes in flash: 0 done; 2 not as sent, or not a whole store; 4 the
 * commit record's write failed */
static uint32_t ed_bk_spt_commit(void)
{
    spt_store_t h;
    if (ed_bk_pos != ed_bk_len || st_lcheck(ed_bk_crc))
        return 2;
    if (ed_bk_len) {
        hm_song check;
        if (!spt_read_header(st_lw.obj,st_lw.copy,ed_bk_len,&h) ||
            !spt_read_harmony(st_lw.obj,st_lw.copy,ed_bk_len,h.ver,&check)) return 2;
    }
    if (ed_bk_id == ED_BK_SPT_NOW) {                /* the music's: into the tracks (the autosave's own copies kept) */
        if (ed_bk_len && ed_bk_len > spt_head_size(h.ver) && (!ed_bk_put0.len || h.bind.crc != ed_bk_put0.crc || h.bind.len != ed_bk_put0.len))
            return 2;                               /* (code bound to another music than id 0's restored) */
        st_lw.on = 0;
        spt_obj_restore(st_lw.obj, st_lw.copy, ed_bk_len);
        sync_reload = 1; ui.force = 1;
        return 0;
    }
    return st_lcommit(ed_bk_crc) ? 4u : 0u;
}
#endif
static uint32_t ed_bk_capture(void)
{
    if (ed_flash_stop()) return 3;
    project_capture(&proj_scratch);
    if (!proj_pack((project_store_t *)ED_BK_RAW, &proj_scratch)) return 2;
    ed_bk_gen = ++proj_wire_gen;
#if SPT_BACKUP
    ed_bk_bind.crc = st_crc32(ED_BK_RAW, sizeof(project_store_t));
    ed_bk_bind.len = sizeof(project_store_t);
#endif
#if FELUCCA_FLASH
    ed_bk_settings = persist_saved;                 /* fields absent from this build survive */
#else
    memset(&ed_bk_settings, 0, sizeof ed_bk_settings);
#endif
    settings_export(&ed_bk_settings);
    ed_bk_put = 0; ed_bk_valid = 1; ed_bk_usb = usb.resets;
    return 0;
}
static int ed_bk_panel_valid(const panel_t *p)
{
    uint32_t b = 0, e = 0;
    if (p->magic != PANEL_MAGIC) return 0;
    for (uint32_t i = 0; i < NB; i++) {
        if (p->btn[i] >= NB || (b & (1u << p->btn[i]))) return 0;
        b |= 1u << p->btn[i];
    }
    for (uint32_t i = 0; i < NE; i++) {
        if (p->enc[i] >= NE || (e & (1u << p->enc[i])) || (p->dir[i] != 1 && p->dir[i] != -1)) return 0;
        e |= 1u << p->enc[i];
    }
    return 1;
}
static uint32_t ed_bk_commit(void)
{
    uint8_t *raw = ED_BK_RAW;
    uint32_t obj, sent = ed_bk_len;
#if SPT_BACKUP
    if (ed_bk_spt(ed_bk_id))
        return ed_bk_spt_commit();
#endif
    if (ed_bk_pos != ed_bk_len || st_crc32(raw, ed_bk_len) != ed_bk_crc) return 2;
    if (ed_bk_id == 0u || (ed_bk_id >= 2u && ed_bk_id <= 5u)) {
        if (ed_bk_len && !proj_import(&proj_scratch, raw, (int)ed_bk_len)) return 2;
        if (ed_bk_len) {                            /* an older format becomes FUN10 inside its ranges */
            proj_bound(&proj_scratch);
            if (!proj_pack((project_store_t *)raw, &proj_scratch)) return 2;
            ed_bk_len = sizeof(project_store_t);
        }
        if (ed_bk_id == 0u) {
            if (!ed_bk_len || project_restore_runtime(&proj_scratch)) return 2;
#if SPT_BACKUP
            ed_bk_put0.crc = ed_bk_crc;             /* (id 14 after it: bound to it as sent) */
            ed_bk_put0.len = sent;
#else
            (void)sent;
#endif
            return 0;
        }
        obj = OBJ_PROJECT0 + ed_bk_id - 2u;
    } else if (ed_bk_id == 1u) {
        const persist_t *p = (const persist_t *)raw;
        if (ed_bk_len != sizeof *p || p->magic != PERSIST_MAGIC || !palette_stored_ok(p->palette) ||
            p->lowcut > 2u || !leds_stored_ok(p->zoom) || !hold_stored_ok(p->bold) || p->favorites.filter > 1u || !ed_bk_panel_valid(&p->panel)) return 2;
        obj = OBJ_SETTINGS;
    } else if (ed_bk_id == 6u || ed_bk_id == 7u) {
        const up_bank_t *p = (const up_bank_t *)raw;
        if (ed_bk_len && (ed_bk_len != sizeof *p || p->magic != UP_BANK_MAGIC ||
            p->rsize != sizeof(up_rec_t) || p->nslot != UP_PER_BANK)) return 2;
        /* Unknown record versions remain inert bytes, preserving future/older bank data. */
        obj = OBJ_UPRESET0 + ed_bk_id - 6u;
    } else if (ed_bk_id == 8u) {                    /* an older archive's FM6 bank: into the restored user presets */
        if (!ed_bk_len) return 0;
        if (ed_bk_len != sizeof(fm6_bank_t) || !fm6_bank_valid((const fm6_bank_t *)raw)) return 2;
        upf_migrate((const fm6_bank_t *)raw);
        sync_reload = 1; ui.force = 1;
        return upf_save() == 2 ? 4u : 0u;
    } else if (ed_bk_id == 9u) {                    /* the user presets' FM6 patches (0: none) */
        const upf_t *u = (const upf_t *)raw;
        if (ed_bk_len && (ed_bk_len != sizeof *u || !upf_valid(u) || (u->used >> (UP_SLOTS - 1u) >> 1))) return 2;
        if (ed_bk_len) memcpy(&upf, raw, sizeof upf); else upf_empty();
        sync_reload = 1; ui.force = 1;
        return upf_save() == 2 ? 4u : 0u;           /* (a failed write keeps the restored RAM copy) */
    } else return 1;
#if FELUCCA_FLASH
    if (!flash_ok || (ed_bk_id >= 2u && ed_bk_id <= 5u &&      /* (the fork: no code goes with the project restored */
                      spt_obj_drop(OBJ_SPT0 + ed_bk_id - 2u, (spt_bind_t){st_crc32(raw, ed_bk_len), ed_bk_len})) ||
        st_save(obj, raw, ed_bk_len)) return 4;                /* until its id 10..13 does) */
#else
    (void)obj;
#endif
    if (ed_bk_id >= 2u && ed_bk_id <= 5u) {
        memset(&proj_slot[ed_bk_id - 2u], 0, sizeof proj_slot[0]);
        if (proj_cur == ed_bk_id - 2u)
            proj_cur = PROJ_NO_SLOT;                     /* (another project there now: the music keeps its name) */
        if (ed_bk_len) memcpy(&proj_slot[ed_bk_id - 2u], raw, ed_bk_len);
    } else if (ed_bk_id == 1u) {
        memcpy(&ed_bk_settings, raw, sizeof ed_bk_settings);
        settings_import(&ed_bk_settings, sizeof ed_bk_settings);
        panel_init(); settings_init(); palette_apply();
#if FELUCCA_FLASH
        persist_saved = ed_bk_settings; persist_pending = 0;
#endif
    } else {
        uint32_t b = ed_bk_id - 6u;
        memset(&up_bank[b], 0, sizeof up_bank[b]);
        if (ed_bk_len) memcpy(&up_bank[b], raw, ed_bk_len);
        up_bank_check(b, (int)ed_bk_len); up_gen++;
    }
    sync_reload = 1; ui.force = 1;
    return 0;
}
/* a project object's length: FUN10 (today's, 1.2), FUN9 (1.1), FUN8 (before the DRUM lane levels, 1.0.x), FUN7 */
static int proj_store_len(uint32_t len)
{
    return len == sizeof(project_store_t) || len == PROJ_STORE_V9 || len == PROJ_STORE_V8 || len == PROJ_STORE_V7;
}
static uint32_t ed_bk_write(const uint8_t *a, uint32_t n)
{
    /* the arguments first: a malformed request never stops the transport */
#if SPT_BACKUP
    int spt = n >= 2u && ed_bk_spt(a[1]);
#else
    int spt = 0;
#endif
    if (n < 2u || a[0] > 3u || (a[1] > 9u && !spt)) return 1;
    if (a[0] == 0u) {
        if (n != 12u || a[6] > 15u || a[11] > 15u) return 1;
        uint32_t len = ed_bk_r32(a + 2);
#if SPT_BACKUP
        if (spt && len && (len < sizeof(spt_legacy_t) || len > SPT_STORE_MAX)) return 1;
#endif
        if ((len > ED_BK_MAX && !spt) || (a[1] == 0u && !proj_store_len(len)) ||
            (a[1] == 1u && len != sizeof(persist_t)) ||
            (a[1] >= 2u && a[1] <= 5u && len && !proj_store_len(len)) ||
            ((a[1] == 6u || a[1] == 7u) && len && len != sizeof(up_bank_t)) ||
            (a[1] == 8u && len && len != sizeof(fm6_bank_t)) || (a[1] == 9u && len && len != sizeof(upf_t))) return 1;
        if (ed_flash_stop()) return 3;
        ed_bk_valid = 0; ed_bk_put = 1; ed_bk_id = a[1]; ed_bk_len = len; ed_bk_gen = ++proj_wire_gen;
        ed_bk_crc = ed_bk_r32(a + 7); ed_bk_pos = 0;
        ed_bk_usb = usb.resets; ed_bk_ms = fm1_ms;
#if SPT_BACKUP
        if (spt) {                                  /* (its copy erased for the bytes to come, the one that goes with */
            uint32_t o = a[1] == ED_BK_SPT_NOW ? OBJ_SPTAUTO : OBJ_SPT0 + a[1] - ED_BK_SPT, n;   /* the project kept) */
            if (!flash_ok || st_lbegin(o, len, spt_obj_find(o, proj_bind(a[1] == ED_BK_SPT_NOW ? OBJ_AUTOSAVE :
                                                                OBJ_PROJECT0 + a[1] - ED_BK_SPT), &n, -1))) {
                ed_bk_put = 0; return 4;            /* (flash refused) */
            }
        }
#endif
        return 0;
    }
    if (!ed_bk_put || ed_bk_id != a[1] || ed_bk_usb != usb.resets || fm1_ms - ed_bk_ms > 15000u ||
        ed_bk_gen != proj_wire_gen) {                 /* (a project save / load reused the staging RAM) */
        ed_bk_put = 0; return 5;
    }
    ed_bk_ms = fm1_ms;
    if (a[0] == 3u) { ed_bk_put = 0; return n == 2u ? 0u : 1u; }
    if (a[0] == 2u) {
        if (n != 2u) return 1;
        if (ed_flash_stop()) return 3;
        uint32_t rc = ed_bk_commit(); ed_bk_put = 0; return rc;
    }
    if (n < 9u || a[6] > 15u || ed_bk_r32(a + 2) != ed_bk_pos) return 1;
    uint32_t count = ed_unpack7(a + 7, n - 7u, ed_smp_buf, 256u);
    if (!count || count > ed_bk_len - ed_bk_pos) return 1;
    if (ed_flash_stop()) return 3;
#if SPT_BACKUP
    if (spt) {                                       /* (straight into the copy st_lbegin erased) */
        if (st_lput(ed_bk_pos, ed_smp_buf, count)) { ed_bk_put = 0; return 4; }
    } else
#endif
    memcpy(ED_BK_RAW + ed_bk_pos, ed_smp_buf, count);
    ed_bk_pos += count;
    return 0;
}
static int ed_backup_handle(uint32_t cmd, const uint8_t *a, uint32_t n)
{
    if (cmd == ED_BACKUP_LIST) {
        uint32_t rc = n ? 1u : ed_bk_capture();
        ed_b(1); ed_b(rc); ed_b(rc ? 0u : ED_BK_N);
        if (!rc) for (uint32_t i = 0; i < ED_BK_N; i++) {
            uint32_t len, crc;
#if SPT_BACKUP
            if (ed_bk_spt(ED_BK_IDS[i]))
                len = ed_bk_spt_len(ED_BK_IDS[i], &crc);
            else
#endif
            {
                const uint8_t *p = ed_bk_object(ED_BK_IDS[i], &len);
                crc = st_crc32(p, len);
            }
            ed_b(ED_BK_IDS[i]); ed_bk_u32(len); ed_bk_u32(crc);
            fm1_wdt_feed();
        }
        return 1;
    }
    if (cmd == ED_BACKUP_GET) {
        uint32_t len = 0, off = n >= 6u ? ed_bk_r32(a + 1) : 0u;
        uint32_t count = n == 8u ? (uint32_t)a[6] | (uint32_t)a[7] << 7 : 0u;
        const uint8_t *p = n ? ed_bk_object(a[0], &len) : 0;
        uint32_t at = off;                           /* where the bytes asked for are at p */
#if SPT_BACKUP
        uint32_t spt_crc;
        if (n && ed_bk_spt(a[0])) {
            len = ed_bk_spt_len(a[0], &spt_crc);
            p = ed_smp_buf;                          /* (the bytes asked for read there, below) */
            at = 0;
        }
#endif
        uint32_t rc = (!ed_bk_valid || ed_bk_usb != usb.resets || (n && !a[0] && ed_bk_gen != proj_wire_gen)) ? 5u : transport_busy() ? 3u :
            n != 8u || a[5] > 15u || !p || !count || count > 256u || off > len || count > len - off ? 1u : 0u;
#if SPT_BACKUP
        if (!rc && ed_bk_spt(a[0]) && ed_bk_spt_read(a[0], off, ed_smp_buf, count))
            rc = 1;
#endif
        ed_b(n ? a[0] : 127u); ed_b(rc); ed_bk_u32(off); ed_b(rc ? 0u : count & 127u); ed_b(rc ? 0u : count >> 7);
        if (!rc) ed_bk_pack(p + at, count);
        return 1;
    }
    if (cmd == ED_BACKUP_PUT) {
        uint32_t rc = ed_bk_write(a, n);
        ed_b(n ? a[0] : 127u); ed_b(n >= 2u ? a[1] : 127u); ed_b(rc);
        return 1;
    }
    return 0;
}

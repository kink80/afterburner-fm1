/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* Persistent storage on the SPI NOR.
 *
 * Every object has an A/B sector pair. A save goes to the copy that is not
 * the current one: erase the sector, program the payload pages (from offset
 * 256), then the 32-byte header at offset 0 LAST. The header is the commit
 * record (magic, seq, length, payload CRC, header CRC); on load the valid
 * copy with the newest seq wins (including wrap), so a write torn at any point leaves the
 * previous copy in charge.
 *
 * Flash access goes through three hooks (also used by the host test):
 *   st_read(off, dst, n)   st_erase(off)   st_prog(off, src, n)
 */
#define ST_MAGIC 0x554C4546u                   /* "FELU" */
#define ST_SECTOR 4096u
#define ST_PAYLOAD_OFF 256u
#define ST_PAYLOAD_MAX (ST_SECTOR - ST_PAYLOAD_OFF)

/* flash map (FL_DATA 0x97000..0xDFFFF, FL_GLOB 0xFC000.., FL_AUTO 0xE5000..0xE6FFF, FL_VBANK 0xE7000): settings 0xFC000, projects
 * 0x97000..0x9EFFF, user sample slots 0xA0000..0xDBFFF (eng_sample.c), user preset banks 0xDC000..0xDFFFF (upreset.c),
 * the user presets' FM6 patches (up_fm6.c, since 1.0.3): copy A 0x9F000, copy B 0xFE000; the autosave (project.c,
 * 1.2): A 0xE5000, B 0xE6000, above the OTA staging (0xE0000..0xE4FFF), in the margin the stock firmware's own update
 * stages into (only ever while the stock firmware runs: a later Felucca finds no valid copy and starts as without one).
 * Those two sectors held the FM6 patch bank of 1.0..1.0.2 (OBJ_FM6BANK, retired): both objects use the same pair,
 * told apart by the commit record's type. The bank is only read, once, to move its patches into the user presets
 * (up_fm6.c upf_boot); the first write of the new object goes to the sector that does not hold the bank's newest
 * copy (st_save_to), so a power cut never loses both.
 * The FM6 voice bank (1.4.1, fm6_vbank.c): 0xE7000, the sector above the autosave, with a commit record of the same
 * kind (type OBJ_FM6VB, not an st_load object); a new bank is first staged in the autosave's older copy (fm6_vbank.c).
 * The Strudel device overrides this map below. Its ordinary project slots
 * and user preset banks retain their locations. */
enum { OBJ_SETTINGS, OBJ_PROJECT0, OBJ_UPRESET0 = OBJ_PROJECT0 + 4, OBJ_FM6BANK = OBJ_UPRESET0 + 2, OBJ_UPFM6,
       OBJ_AUTOSAVE, OBJ_COUNT,
       /* (the fork) the long objects (st_l*, at the end), after Felucca's: st_load / st_save never take one */
       OBJ_SPT0 = OBJ_COUNT, OBJ_SPTAUTO = OBJ_SPT0 + 4, OBJ_LCOUNT };
#define OBJ_FM6VB 32u                          /* the voice bank's commit records (fm6_vbank.c; >= OBJ_COUNT: st_load
                                                * never takes one, no object here takes its sectors) */

typedef struct {
    uint32_t magic;
    uint16_t type, slot;
    uint32_t seq, len, crc, rsv[2];
    uint32_t hcrc;
} st_hdr_t;
_Static_assert(sizeof(st_hdr_t) == 32u, "storage commit record layout");

static int st_read(uint32_t off, void *dst, uint32_t n);
static int st_erase(uint32_t off);
static int st_prog(uint32_t off, const void *src, uint32_t n);

static uint32_t st_crc32_add(uint32_t c, const void *p, uint32_t n)   /* zlib CRC-32, 4 bits per step; running:
                                                                         * from 0xFFFFFFFF, the CRC is ~c */
{
    static const uint32_t T[16] = {
        0x00000000u, 0x1DB71064u, 0x3B6E20C8u, 0x26D930ACu, 0x76DC4190u, 0x6B6B51F4u, 0x4DB26158u, 0x5005713Cu,
        0xEDB88320u, 0xF00F9344u, 0xD6D6A3E8u, 0xCB61B38Cu, 0x9B64C2B0u, 0x86D3D2D4u, 0xA00AE278u, 0xBDBDF21Cu};
    const uint8_t *b = p;
    while (n--) {
        c ^= *b++;
        c = (c >> 4) ^ T[c & 15u];
        c = (c >> 4) ^ T[c & 15u];
    }
    return c;
}
static uint32_t st_crc32(const void *p, uint32_t n) { return ~st_crc32_add(0xFFFFFFFFu, p, n); }

#ifdef STRUDEL_DEVICE
/* SLOOP has samples at A0000, B4000, C8000 and E7000. The first three
 * slots have a physical stride of 80 KiB. Only use their upper sectors.
 *  AA000..ABFFF  preset FM6 patches     AC000..B3FFF  A, B patterns
 *  BE000..BEFFF  FM6 bank               C0000..C7FFF  C, D patterns
 *  D4000..D7FFF  autosave patterns      D8000..D9FFF  autosave
 *  DA000..DBFFF  settings
 * Check the live sample header on every storage write, even on restore.
 * Keep larger sets readable. Only explicit sample uploads through the
 * editor may replace them. The OTA driver has its own separate bounds. */
static int st_write_allowed(uint32_t off, uint32_t n)
{
    if (!n || n > ST_SECTOR - (off & (ST_SECTOR - 1u))) return 0;
    if ((off >= 0x97000u && off < 0x9F000u) || (off >= 0xDC000u && off < 0xE0000u))
        return 1;
    if (off < SMP_USER_BASE || off >= 0xDC000u) return 0;
    uint32_t k = (off - SMP_USER_BASE) / SMP_USER_SIZE;
    uint32_t base = SMP_USER_BASE + k * SMP_USER_SIZE;
    uint32_t sector = (off - base) & ~(ST_SECTOR - 1u);
    uint32_t cap = k == 2 ? 0xC000u : SMP_UPLOAD_BYTES;
    if (sector < cap && sector != SMP_UPLOAD_BYTES - ST_SECTOR) return 0;
    smp_user_hdr_t h;
    if (st_read(base, &h, 32u)) return 0;
    return h.magic == UINT32_MAX || (h.magic == SMP_USER_MAGIC && h.version == 1 &&
           h.nz && h.nz <= 16u && h.data_len <= sector - SMP_USER_DATA);
}
#endif

static uint32_t st_sector(uint32_t obj, uint32_t copy)  /* flash offset of copy A (0) / B (1) */
{
#ifdef STRUDEL_DEVICE
    if (obj == OBJ_SETTINGS) return 0xDA000u + copy * ST_SECTOR;
    if (obj == OBJ_FM6BANK || obj == OBJ_UPFM6) return 0xAA000u + copy * ST_SECTOR;
    if (obj == OBJ_AUTOSAVE) return 0xD8000u + copy * ST_SECTOR;
#else
    if (obj == OBJ_SETTINGS)
        return 0xFC000u + copy * ST_SECTOR;
    if (obj == OBJ_FM6BANK || obj == OBJ_UPFM6)          /* (the same pair: see the flash map) */
        return copy ? 0xFE000u : 0x9F000u;
    if (obj == OBJ_AUTOSAVE)
        return 0xE5000u + copy * ST_SECTOR;
#endif
    if (obj >= OBJ_UPRESET0)
        return 0xDC000u + (obj - OBJ_UPRESET0) * 2u * ST_SECTOR + copy * ST_SECTOR;
    return 0x97000u + (obj - OBJ_PROJECT0) * 2u * ST_SECTOR + copy * ST_SECTOR;
}

static uint8_t st_buf[ST_PAYLOAD_MAX] __attribute__((aligned(4), section(".pool")));   /* (main loop only) */

static int st_head(uint32_t obj, uint32_t copy, st_hdr_t *h)   /* commit record valid: 0 */
{
    if (obj >= OBJ_COUNT || copy > 1u)
        return -1;
    if (st_read(st_sector(obj, copy), h, sizeof *h))
        return -1;
    if (h->magic != ST_MAGIC || h->type != obj || h->slot != copy || h->len > ST_PAYLOAD_MAX ||
        h->hcrc != st_crc32(h, sizeof *h - 4u))
        return -1;
    return 0;
}

static int st_body(uint32_t obj, uint32_t copy, const st_hdr_t *h)   /* payload -> st_buf, CRC ok: 0 */
{
    if (st_read(st_sector(obj, copy) + ST_PAYLOAD_OFF, st_buf, h->len) || st_crc32(st_buf, h->len) != h->crc)
        return -1;
    return 0;
}

/* the current copy: the newest valid sequence (A on a tie), -1 when
 * neither is valid. Headers first, so only the winner's payload is read (it
 * is left in st_buf); *h gets its header. */
static int st_current(uint32_t obj, st_hdr_t *h)
{
    st_hdr_t a, b;
    int va = st_head(obj, 0, &a) == 0, vb = st_head(obj, 1, &b) == 0;
    if (vb && (!va || (b.seq != a.seq && b.seq - a.seq < 0x80000000u))) {
        if (st_body(obj, 1, &b) == 0) {
            *h = b;
            return 1;
        }
        vb = 0;
    }
    if (va && st_body(obj, 0, &a) == 0) {
        *h = a;
        return 0;
    }
    if (vb && st_body(obj, 1, &b) == 0) {
        *h = b;
        return 1;
    }
    return -1;
}

/* load the whole object into dst; returns its length, or -1 if it does not fit */
static int st_load(uint32_t obj, void *dst, uint32_t max)
{
    uint32_t i;
    st_hdr_t h;
    if (obj >= OBJ_COUNT || st_current(obj, &h) < 0 || h.len > max)
        return -1;
    for (i = 0; i < h.len; i++)
        ((uint8_t *)dst)[i] = st_buf[i];
    return (int)h.len;
}

/* save into copy `to` (0 A, 1 B; -1: the one that is not the current copy, as st_save) */
static int st_save_to(uint32_t obj, const void *src, uint32_t len, int to)
{
    uint32_t seq, base, off;
    int cur, rc;
    st_hdr_t h;
    if (obj >= OBJ_COUNT || len > ST_PAYLOAD_MAX || to > 1)
        return -1;
    cur = st_current(obj, &h);
    seq = cur < 0 ? 0u : h.seq;
    if (to < 0)
        to = cur == 0 ? 1 : 0;                        /* write the other copy */
    base = st_sector(obj, (uint32_t)to);
    for (off = 0; off < len; off++)
        st_buf[off] = ((const uint8_t *)src)[off];    /* the driver wants RAM sources */
    if ((rc = st_erase(base)) != 0)
        return rc;
    for (off = 0; off < len; off += 256u) {
        uint32_t n = len - off > 256u ? 256u : len - off;
        if ((rc = st_prog(base + ST_PAYLOAD_OFF + off, st_buf + off, n)) != 0)
            return rc;
    }
    h.magic = ST_MAGIC;
    h.type = (uint16_t)obj;
    h.slot = (uint16_t)to;
    h.seq = seq + 1u;
    h.len = len;
    h.crc = st_crc32(st_buf, len);
    h.rsv[0] = h.rsv[1] = 0xFFFFFFFFu;
    h.hcrc = st_crc32(&h, sizeof h - 4u);
    if ((rc = st_prog(base, &h, sizeof h)) != 0)       /* the commit record, last */
        return rc;
    {   /* read back: a write-protected or failing part must not report SAVED */
        st_hdr_t chk;
        uint32_t c = (uint32_t)to;
        if (st_head(obj, c, &chk) || memcmp(&chk, &h, sizeof h) || st_body(obj, c, &chk))
            return -7;
    }
    return 0;
}

static int st_save(uint32_t obj, const void *src, uint32_t len) { return st_save_to(obj, src, len, -1); }

/* ---------------------------------------------------------------- long objects (the fork) ---
 * A long object spans ST_LSECT sectors a copy, for what does not fit one sector: the pattern code of a project slot
 * (OBJ_SPT0 + slot) and of the autosave (OBJ_SPTAUTO), up to 8,000 bytes of shared text and the header + harmony (project.c,
 * docs/STRUDEL.md "Saved with the project"). Two copies, A and B, as every object: a write goes to the copy that is
 * not the current one (erase the sectors it needs, program the payload from ST_LPAY_OFF, the commit record st_hdr_t
 * at offset 0 last, read back); on load the valid copy with the newest seq wins (A on a tie, a seq that wraps
 * included). The commit record covers the whole payload (length, CRC), so a write torn anywhere, in any of its
 * sectors, leaves the previous copy in charge: the old object whole or the new one whole, never parts of both. The
 * payload starts at offset 32, right after the commit record (the first page is programmed twice, on disjoint bytes:
 * the payload's, then the record's), so 4 x 2,000 bytes and their sliders fit two sectors (ST_LPAY_MAX 8160 bytes).
 *
 * On the device each pair of projects occupies a sample slot's last
 * eight sectors. The autosave uses four sectors in the third slot.
 * Reads stay inside one sector, programs inside one page; every buffer given to st_prog is RAM. Main loop only. */
#define ST_LSECT 2u                            /* sectors a copy */
#define ST_LBYTES (ST_LSECT * ST_SECTOR)
#define ST_LPAY_OFF 32u                        /* (sizeof(st_hdr_t)) */
#define ST_LPAY_MAX (ST_LBYTES - ST_LPAY_OFF)
#define ST_LBASE 0xE8000u  /* virtual flash only */
_Static_assert(ST_LPAY_OFF == sizeof(st_hdr_t), "the long payload follows the commit record");
_Static_assert(ST_LBASE + (OBJ_LCOUNT - OBJ_SPT0) * 2u * ST_LBYTES <= 0xFC000u,
               "the long objects end below the settings");

static uint32_t st_lsector(uint32_t obj, uint32_t copy)   /* flash offset of copy A (0) / B (1) of a long object */
{
#ifdef STRUDEL_DEVICE
    uint32_t slot = obj - OBJ_SPT0;
    return SMP_USER_BASE + (slot / 2u) * SMP_USER_SIZE + 0xC000u +
           ((slot & 1u) * 2u + copy) * ST_LBYTES;
#else
    return ST_LBASE + (obj - OBJ_SPT0) * 2u * ST_LBYTES + copy * ST_LBYTES;
#endif
}

/* n payload bytes of copy `copy` from payload offset off into dst (in pieces inside one sector each): 0 ok */
static int st_lread(uint32_t obj, uint32_t copy, uint32_t off, void *dst, uint32_t n)
{
    uint8_t *d = dst;
    uint32_t at = st_lsector(obj, copy) + ST_LPAY_OFF + off;
    while (n) {
        uint32_t k = ST_SECTOR - (at & (ST_SECTOR - 1u));
        if (k > n)
            k = n;
        if (st_read(at, d, k))
            return -1;
        at += k;
        d += k;
        n -= k;
    }
    return 0;
}

/* the CRC of copy `copy`'s first len payload bytes (read through st_buf): 0 ok */
static int st_lcrc(uint32_t obj, uint32_t copy, uint32_t len, uint32_t *crc)
{
    uint32_t c = 0xFFFFFFFFu, off = 0;
    while (off < len) {
        uint32_t k = len - off < ST_PAYLOAD_MAX ? len - off : ST_PAYLOAD_MAX;
        if (st_lread(obj, copy, off, st_buf, k))
            return -1;
        c = st_crc32_add(c, st_buf, k);
        off += k;
    }
    *crc = ~c;
    return 0;
}

static int st_lhead(uint32_t obj, uint32_t copy, st_hdr_t *h)   /* commit record valid: 0 */
{
    if (obj < OBJ_SPT0 || obj >= OBJ_LCOUNT || copy > 1u || st_read(st_lsector(obj, copy), h, sizeof *h))
        return -1;
    if (h->magic != ST_MAGIC || h->type != obj || h->slot != copy || h->len > ST_LPAY_MAX ||
        h->hcrc != st_crc32(h, sizeof *h - 4u))
        return -1;
    return 0;
}

static int st_lbody(uint32_t obj, uint32_t copy, const st_hdr_t *h)   /* payload CRC ok: 0 */
{
    uint32_t c;
    return st_lcrc(obj, copy, h->len, &c) || c != h->crc ? -1 : 0;
}

/* the current copy of a long object: the newest valid seq (A on a tie), -1 when neither is valid; *h its record */
static int st_lcurrent(uint32_t obj, st_hdr_t *h)
{
    st_hdr_t a, b;
    int va = st_lhead(obj, 0, &a) == 0, vb = st_lhead(obj, 1, &b) == 0;
    if (vb && (!va || (b.seq != a.seq && b.seq - a.seq < 0x80000000u))) {
        if (st_lbody(obj, 1, &b) == 0) {
            *h = b;
            return 1;
        }
        vb = 0;
    }
    if (va && st_lbody(obj, 0, &a) == 0) {
        *h = a;
        return 0;
    }
    if (vb && st_lbody(obj, 1, &b) == 0) {
        *h = b;
        return 1;
    }
    return -1;
}

/* the write in progress (st_lbegin .. st_lcommit): one at a time */
static struct {
    uint32_t obj, copy, seq, len;
    uint8_t on;
} st_lw __attribute__((section(".pool")));

/* a write of len payload bytes to obj begins in the copy that is not `keep` (-1: not the current one), with a seq
 * newer than both: the sectors the commit record and len bytes take are erased. 0 ok (st_lw.copy: that copy) */
static int st_lbegin(uint32_t obj, uint32_t len, int keep)
{
    st_hdr_t h, a, b;
    uint32_t s, n;
    int va, vb;
    st_lw.on = 0;
    if (obj < OBJ_SPT0 || obj >= OBJ_LCOUNT || len > ST_LPAY_MAX)
        return -1;
    if (keep < 0)
        keep = st_lcurrent(obj, &h);
    va = st_lhead(obj, 0, &a) == 0;
    vb = st_lhead(obj, 1, &b) == 0;
    st_lw.obj = obj;
    st_lw.copy = keep == 0 ? 1u : 0u;
    st_lw.seq = (va && vb ? (b.seq - a.seq < 0x80000000u ? b.seq : a.seq) : va ? a.seq : vb ? b.seq : 0u) + 1u;
    st_lw.len = len;
    n = (ST_LPAY_OFF + len + ST_SECTOR - 1u) / ST_SECTOR;
    for (s = 0; s < n; s++)
        if (st_erase(st_lsector(obj, st_lw.copy) + s * ST_SECTOR))
            return -1;
    st_lw.on = 1;
    return 0;
}

/* n payload bytes (RAM) at payload offset off of the write in progress, a page at a time: 0 ok */
static int st_lput(uint32_t off, const void *src, uint32_t n)
{
    const uint8_t *s = src;
    uint32_t at;
    if (!st_lw.on || off > st_lw.len || n > st_lw.len - off)
        return -1;
    at = st_lsector(st_lw.obj, st_lw.copy) + ST_LPAY_OFF + off;
    while (n) {
        uint32_t k = 256u - (at & 255u);
        if (k > n)
            k = n;
        if (st_prog(at, s, k))
            return -1;
        at += k;
        s += k;
        n -= k;
    }
    return 0;
}

/* the payload of the write in progress reads back whole with CRC crc: 0 */
static int st_lcheck(uint32_t crc)
{
    uint32_t c;
    return st_lw.on && st_lcrc(st_lw.obj, st_lw.copy, st_lw.len, &c) == 0 && c == crc ? 0 : -1;
}

/* the write in progress committed if its payload reads back with CRC crc: the commit record last, read back. 0 ok;
 * else nothing is committed (the previous copy stays current). The write is over either way */
static int st_lcommit(uint32_t crc)
{
    st_hdr_t h, chk;
    int bad = st_lcheck(crc);
    st_lw.on = 0;
    if (bad)
        return -1;
    h.magic = ST_MAGIC;
    h.type = (uint16_t)st_lw.obj;
    h.slot = (uint16_t)st_lw.copy;
    h.seq = st_lw.seq;
    h.len = st_lw.len;
    h.crc = crc;
    h.rsv[0] = h.rsv[1] = 0xFFFFFFFFu;
    h.hcrc = st_crc32(&h, sizeof h - 4u);
    if (st_prog(st_lsector(st_lw.obj, st_lw.copy), &h, sizeof h) ||
        st_lhead(st_lw.obj, st_lw.copy, &chk) || memcmp(&chk, &h, sizeof h))
        return -1;
    return 0;
}

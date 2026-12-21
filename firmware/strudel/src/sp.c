/* Public API: the query side (events that start in a span). */
#include "sp_int.h"
#include "rat.h"

static const sp_time ZERO = {0, 1}, ONE = {1, 1}, HALF = {1, 2};

int sp__set_root(sp_part *p, node_t root)
{
    if (root && root >= p->tree_used) return -1;
    p->root_node = root;
    return 0;
}

static int time_ok(sp_time t) { return t.den > 0 && t.num != INT64_MIN; }

static int64_t round_half_up(sp_time x, int *e) { return rat_floor(rat_add(x, HALF, e)).num; }   /* Math.round */

/* The MIDI note of a value, or 0 when it has none that MIDI can carry. */
static int out_note(const sp_part *p, const value_t *v, int64_t *note, int *e)
{
    int64_t n;
    sp_time x;
    if (val_get(v, V_NOTE, &x) == 0) {
        n = round_half_up(x, e);
    } else if (val_get(v, V_N, &x) == 0) {
        /* n without a note: a step of the part's scale, as if the code ended in
         * .scale("<root>3:<scale>") (the spec; Ruling B) */
        n = scale_step(x, p->part_root, 3, p->part_scale);
    } else {
        return 0;
    }
    if (n < 0 || n > 127) return 0;
    *note = n;
    return 1;
}

/* round(clamp(gain x velocity, 0, 1) x 127), defaults gain 1, velocity 0.9 */
static int64_t out_velocity(const value_t *v, int *e)
{
    sp_time g = ONE, vel = {9, 10};
    val_get(v, V_GAIN, &g);
    val_get(v, V_VEL, &vel);
    sp_time x = rat_mul(g, vel, e);
    x = rat_min(rat_max(x, ZERO), ONE);
    return round_half_up(rat_mul(x, (sp_time){127, 1}, e), e);
}

/* Whether the event has a length: end = begin + (whole.end - whole.begin) x clip is after
 * begin. A clip of 0 or less (or a whole of no length) gives a note MIDI cannot play. */
static int has_length(const hap_t *h)
{
    sp_time clip;
    if (rat_cmp(h->whole.e, h->whole.b) <= 0) return 0;
    return val_get(h->v, V_CLIP, &clip) != 0 || clip.num > 0;
}

typedef struct { uint16_t i; uint8_t note, vel; } okey_t;
_Static_assert(SP_SCRATCH_BYTES / sizeof(hap_t) <= 65536, "okey_t indexes the haps with 16 bits");

int sp_query(sp_part *p, sp_time begin, sp_time end, sp_event *out, uint32_t max, sp_error *err)
{
    sp_error dummy;
    if (!err) err = &dummy;
    if (!p || !time_ok(begin) || !time_ok(end) || (max && !out)) {
        sp_err_set(err, 0, 0, "sp_query: bad arguments");
        return -1;
    }
    qctx_t q = {p, err, 0};
    scratch_reset();
    if (rat_cmp(begin, end) >= 0 || !p->root_node) return 0;

    haps_t hs = query(&q, (node_t)p->root_node, (span_t){begin, end});
    if (q.fail) return -1;
    okey_t *k = scratch_alloc(hs.n * (uint32_t)sizeof *k);
    if (!k) {
        q_fail(&q, MSG_SCRATCH);
        return -1;
    }

    /* keep the onsets (Strudel's hasOnset) that start in the span; sort by begin, then note, stably */
    uint32_t nk = 0;
    int e = 0;
    for (uint32_t i = 0; i < hs.n; i++) {
        const hap_t *h = &hs.h[i];
        int64_t note, vel;
        if (!h->has_whole || rat_cmp(h->whole.b, h->part.b) != 0) continue;
        if (rat_cmp(h->whole.b, begin) < 0 || rat_cmp(h->whole.b, end) >= 0) continue;
        if (!out_note(p, h->v, &note, &e)) continue;
        vel = out_velocity(h->v, &e);
        if (vel <= 0) continue;   /* velocity 0 would be a note-off */
        if (!has_length(h)) continue;
        uint32_t j = nk++;
        for (; j > 0; j--) {
            const hap_t *o = &hs.h[k[j - 1].i];
            int c = rat_cmp(h->whole.b, o->whole.b);
            if (c > 0 || (c == 0 && note >= k[j - 1].note)) break;
            k[j] = k[j - 1];
        }
        k[j] = (okey_t){(uint16_t)i, (uint8_t)note, (uint8_t)vel};
    }

    if (nk > max) {   /* never a silent truncation: the caller would play something else */
        q_fail(&q, "sp_query: more events than max");
        return -1;
    }
    uint32_t n = nk;
    for (uint32_t i = 0; i < n; i++) {
        const hap_t *h = &hs.h[k[i].i];
        out[i].begin = h->whole.b;
        out[i].end = h->whole.e;
        sp_time clip;
        if (val_get(h->v, V_CLIP, &clip) == 0)
            out[i].end = rat_add(h->whole.b, rat_mul(rat_sub(h->whole.e, h->whole.b, &e), clip, &e), &e);
        out[i].note = k[i].note;
        out[i].velocity = k[i].vel;
        out[i].cell = val_cell(h->v);
        out[i].source_note = val_source_note(h->v);
    }
    if (e) {
        q_fail(&q, MSG_OVERFLOW);
        return -1;
    }
    return (int)n;
}

/* reset the part's tree, parse, keep the root; on error the part plays nothing (sp.h) */
int sp_compile(sp_part *p, const char *src, uint32_t len, sp_error *err)
{
    sp_error dummy;
    if (!err) err = &dummy;
    if (!p || (!src && len)) {
        sp_err_set(err, 0, 0, "sp_compile: bad arguments");
        return -1;
    }
    p->tree_used = 0;
    p->root_node = 0;
    p->slider_count = 0;
    scratch_reset();   /* argument lists live there while compiling */
    sp_error e = {0, 0, {0}};   /* the parser's working copy: err is written only on failure */
    node_t root = js_parse(p, src ? src : "", len, &e);
    scratch_reset();
    if (!root) {
        p->slider_count = 0;
        *err = e;
        return -1;
    }
    p->root_node = root;
    return 0;
}

void sp_set_slider(sp_part *p, uint32_t i, int32_t value_q16)
{
    if (!p || i >= p->slider_count || i >= SP_MAX_SLIDERS) return;
    if (p->slider_min[i] < p->slider_max[i]) {
        if (value_q16 < p->slider_min[i]) value_q16 = p->slider_min[i];
        if (value_q16 > p->slider_max[i]) value_q16 = p->slider_max[i];
    }
    int64_t a = value_q16 < 0 ? -(int64_t)value_q16 : value_q16, b = 65536;
    while (b) { int64_t t = a % b; a = b; b = t; }   /* gcd (65536 for 0): the fraction stays reduced */
    p->slider[i] = (sp_time){value_q16 / a, 65536 / a};
}

uint32_t sp_slider_count(const sp_part *p) { return p ? p->slider_count : 0; }

int sp_slider_info(const sp_part *p, uint32_t i, sp_slider *out)
{
    if (!p || !out || i >= p->slider_count || i >= SP_MAX_SLIDERS) return -1;
    if (rat_q16(p->slider[i], &out->value)) return -1;   /* never: compile and sp_set_slider keep it in range */
    out->min = p->slider_min[i];
    out->max = p->slider_max[i];
    out->step = p->slider_step[i];
    return 0;
}

void sp_set_part_scale(sp_part *p, uint32_t root, uint32_t scale)
{
    if (!p) return;
    if (root < 12) p->part_root = (uint8_t)root;
    if (scale < 16) p->part_scale = (uint8_t)scale;
}

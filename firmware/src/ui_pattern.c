/* SPDX-License-Identifier: GPL-3.0-only
 * The panel's editable subset of Strudel. Store the composition as ordinary
 * playable source in the track's existing project object. A small comment per
 * row keeps the knob settings, including disabled operators and empty slots.
 * Only accept a document that regenerates byte for byte: never rewrite an
 * uploaded expression the panel does not fully understand. */

#define FM1_PANEL_PATTERNS 1
#define CP_PAGE 16
#define CP_EUCLID_MAX 256   /* strudel/src/pattern.c euclid_structure */
/* Each element needs at least a token and a separator (the wrapper more
 * than covers the last separator). Share this space between the kit rows. */
/* Even the shortest NOTES wrapper consumes over 48 bytes. */
#define CP_CAP ((SPT_CODE_MAX - 48u) / 2u)
static const char *const cp_op_name[] = {"NEW","REV","PLY","FAST","SLOW","EARLY","LATE","DROP","ITER",
    "LPF","HPF","OCT+","OCT-","REPEAT","ECHO","REVERB","FREEZE",
    "CRUSH","DRIVE","TREM","GAIN","GATE","GHOST","STUT","HARM","PAN","VOL",
    "DETUNE","ACID ENV","ACCENT","DUCK","STRUM","HUMANIZE","ADD","UNISON","VIBRATO","PITCH"};
static const char *const cp_fn[] = {"","rev","ply","fast","slow","early","late","degradeBy","iter",
    "","","transpose","transpose","segment","","","","","","","gain","legato","off","sometimesBy","superimpose","","","","","","","","","add","","",""};
static const uint8_t cp_default[] = {0,0,2,2,2,1,1,3,4,1+7*PFX_STEPS,1+4*PFX_STEPS,1,1,8,4,4,10,6,2,3,7,5,2,4,7,50,50,14,55,40,80,12,10,CP_ZERO,3,20,50};
_Static_assert(NELEM(cp_op_name)==CP_NOPS && NELEM(cp_fn)==CP_NOPS && NELEM(cp_default)==CP_NOPS &&
               NELEM(cp_min)==CP_NOPS && NELEM(cp_max)==CP_NOPS,"FX metadata");
typedef struct {
    uint8_t note, alt;                 /* MIDI + 1, zero for a rest / no alternate */
    uint16_t repeat:3, weight:3, drop:4, group:6;
} cp_cell;
#define CP_DEPTH 3
_Static_assert(sizeof(cp_cell)==4,"packed panel steps");
#define CP_GROUPS 16
enum { CG_SPLIT, CG_ALT, CG_RANDOM, CG_STACK };
static const char *const cp_sep[]={" "," ","|",","};
/* One-based indices stay valid across a working copy and undo. Re-reading
 * the accepted source compacts the pool after deletion or replacement. */
typedef struct { uint8_t len, mode; cp_cell cells[CP_PAGE]; } cp_group;
typedef struct { uint8_t used; cp_group data[CP_GROUPS]; } cp_bank;
typedef struct {
    uint16_t start, len;                 /* slice of the part's packed cells */
    uint8_t cycles;                      /* 0 = one cycle per page */
    uint16_t hits, steps;               /* zero hits bypasses Euclid */
    uint8_t rot, rate;                  /* rate 2 = normal */
    uint8_t gen, knob[4];               /* live generator over the source cells */
    uint16_t mask;                     /* STRUCT onsets before rotation */
    uint8_t gate_off;
    cp_op ops[CP_OPS];
} cp_row;
/* Four pins per instrument, including independent lanes of the same kit.
 * The low byte addresses a lane and FX slot. Zero leaves the knob idle. */
enum { PIN_FREE, PIN_AMOUNT, PIN_EVERY, PIN_LENGTH, PIN_ON, PIN_DEPTH, PIN_SPEED,
       PIN_HITS, PIN_DIVS, PIN_ROT, PIN_RATE, PIN_COUNT };
typedef struct { uint16_t key[4]; } cp_pins;
static int pin_lane(int key) { return (key>>5)&7; }
static int pin_slot(int key) { return key&31; }
static int pin_kind(int key) { return key>>8; }
static int pin_id(int lane,int slot,int kind)
{
    return (kind<<8) | (lane<<5) | (kind<PIN_HITS ? slot : 0);
}
_Static_assert(NLANE==8 && CP_OPS==32,"home pin address");
typedef struct {
    cp_row row[NLANE];
    cp_cell cells[CP_CAP];
    mx_bank motion;
    cp_bank groups;
    cp_pins pins;
    uint16_t used;
    uint16_t version;
    uint8_t valid, drum, locked;  /* locked records a failed decode for host diagnostics only */
} cp_track;
/* Resize in a separate buffer so even a failed compile cannot disturb
 * adjacent lanes. These buffers stay off the audio and firmware stacks. */
typedef struct __attribute__((may_alias)) {
    cp_row row;
    mx_bank motion;
    cp_cell cells[CP_CAP];
    cp_bank groups;
    cp_pins pins;
} cp_edit;
#if defined(SP_SHARED_CANVAS)
_Static_assert(sizeof(cp_edit)<=sizeof cv_workspace.pattern.edit,"composer fits LCD workspace");
#define cp_work (*(cp_edit *)(void *)cv_workspace.pattern.edit)
#else
static cp_edit cp_work __attribute__((section(".pool")));
#endif
static char cp_undo[SPT_CODE_MAX+1] __attribute__((section(".pool")));
/* Only one instrument is edited or drawn at a time. cp_get returns a
 * view valid until the next call for a different part. */
static cp_track cp_cache __attribute__((section(".pool")));
static uint8_t cp_cached_track;
#ifdef SP_SHARED_CANVAS
#define cp_text cv_workspace.pattern.source
_Static_assert(sizeof cp_text > SPT_CODE_MAX, "panel source fits");
#else
static char cp_text[SPT_CODE_MAX + 1] __attribute__((section(".pool")));
#endif
static uint32_t cp_size;

static void cp_put(const char *s)
{
    while (*s && cp_size <= SPT_CODE_MAX)
        cp_text[cp_size++] = *s++;
}
static void cp_number(int n)
{
    char b[16];
    fmt_int(b, n);
    cp_put(b);
}
static void cp_field(int n) { cp_put(" "); cp_number(n); }
static int cp_count(const cp_row *r)
{
    int n = CP_OPS;
    while (n && !r->ops[n-1].type) n--;
    return n;
}
/* One representation for the display and the Strudel operand. Base zero
 * displays the written offsets. An ALT root advances once per step time.
 * Each node needs at most a separator and three characters (-96 to 96). */
#define CP_ADD_TEXT (MX_CAP*4+1)
static int cp_add_values(char *b,const uint8_t *d,int i,int base)
{
    int start=i, x=d[i++];
    if (x<MX_SPLIT) fmt_int(b,base+(x==MX_BASE ? 0 : x-CP_ZERO));
    else {
        int alt=!start || (x>=MX_ALT && x<MX_PICK);
        *b++=alt ? '<' : '[';
        for (int j=0;j<mx_count(x);j++) {
            if (j) *b++=x>=MX_PICK ? '|' : ' ';
            i=cp_add_values(b,d,i,base);
            b+=str_len(b);
        }
        *b++=alt ? '>' : ']';
        *b=0;
    }
    return i;
}
static void cp_transform(const cp_op *o,const mx_bank *motion)
{
    char b[16];
    if (o->bypass || !*cp_fn[o->type])
        return;
    if (o->every > 1) {
        cp_put(o->length > 1 ? ".everyFor(" : ".every(");
        cp_number(o->every);
        if (o->length > 1) { cp_put(","); cp_number(o->length); }
        cp_put(",x=>x");
    }
    cp_put(".");
    cp_put(cp_fn[o->type]);
    cp_put("(");
    if (o->type == CP_HARM) cp_put("y=>y.transpose(");
    if (o->type == CP_ADD) {
        cp_put("note(");
        int base=o->amount-CP_ZERO;
        if (o->sweep) {
            const mx_src *s=&motion->src[o->sweep-MX_FIRST];
            cp_put("\"");
            char offsets[CP_ADD_TEXT];
            cp_add_values(offsets,s->data,0,base);
            cp_put(offsets);
            cp_put("\"");
            if (s->time!=3) {
                cp_put(s->time<3 ? ".fast(" : ".slow(");
                cp_number(s->time<3 ? 8>>s->time : s->time-2);
                cp_put(")");
            }
        } else cp_number(base);
        cp_put(")");
    } else if (o->type == CP_EARLY || o->type == CP_LATE || o->type == CP_GHOST) {
        fmt_fix(b, o->amount * 625, 4);
        cp_put(b);
    } else if (o->type == CP_DROP || o->type == CP_GAIN || o->type == CP_GATE || o->type == CP_STUTTER) {
        fmt_fix(b, o->amount, 1);
        cp_put(b);
    } else if (o->type == CP_UP || o->type == CP_DOWN)
        cp_number(o->amount * (o->type == CP_UP ? 12 : -12));
    else if (o->type != CP_REV)
        cp_number(o->amount);
    if (o->type == CP_HARM) cp_put(")");
    if (o->type == CP_GHOST) cp_put(",y=>y.gain(0.5)");
    if (o->type == CP_STUTTER) cp_put(",y=>y.ply(2)");
    cp_put(o->every > 1 ? "))" : ")");
}

static int cp_pages(const cp_row *r)
{
    return r->len ? (r->len + CP_PAGE - 1) / CP_PAGE : 1;
}
static int cp_cycles(const cp_row *r)
{
    return r->cycles ? r->cycles : cp_pages(r);
}
static void cp_write_cell(const cp_cell *c, const cp_bank *bank)
{
    if (c->group) {
        const cp_group *g=&bank->data[c->group-1];
        /* An interior space marks the full group editor. A compact
         * two-note <a b> remains the PRESETS shortcut on older patterns. */
        cp_put(g->mode==CG_ALT ? "< " : "[");
        for (int j=0; j<g->len; j++) {
            if (j) cp_put(cp_sep[g->mode]);
            cp_write_cell(&g->cells[j],bank);
        }
        cp_put(g->mode==CG_ALT ? ">" : "]");
        if (c->weight) { cp_put("@"); cp_number(c->weight+1); }
        if (c->drop) { cp_put("?0."); cp_number(c->drop); }
        return;
    }
    if (!c->note) {
        cp_put("~");
        return;
    }
    if (c->alt) cp_put("<");
    cp_number(c->note - 1);
    if (c->alt) { cp_field(c->alt - 1); cp_put(">"); }
    if (c->repeat) { cp_put("*"); cp_number(c->repeat + 1); }
    if (c->weight) { cp_put("@"); cp_number(c->weight + 1); }
    if (c->drop) { cp_put("?0."); cp_number(c->drop); }
}
#include "ui_generate.c"

static void cp_write_notes(const cp_row *r,const cp_cell *cells,const cp_bank *bank,const mx_bank *motion)
{
    if (r->gen==GEN_RIB) {
        gen_rib(r);
        return;
    }
    cp_put("\nnote(\"");
    if (gen_free(r)) {
        cp_put("<");
        for (int i=0;i<gen_period(r);i++) {
            cp_cell c=cells[gen_index(r,i)];
            c.weight=0;
            if (i) cp_put(" ");
            cp_write_cell(&c,bank);
        }
        cp_put(">");
    } else if (r->gen && r->gen!=GEN_STRUCT) {
        cp_cell out[32];
        int n=gen_make(r,cells,out);
        cp_sequence(out,n,bank);
    } else cp_sequence(cells,r->len,bank);
    cp_put("\")");
    if (r->gen && r->gen!=GEN_STRUCT) {
        if (gen_free(r)) cp_put(".fast(16)");
        if (r->knob[3]!=10) {
            cp_op gate={CP_GATE,r->knob[3],1,1,0,0};
            cp_transform(&gate,motion);
        }
    } else if (!r->gen && r->hits) {
        cp_put(".euclidRot(");
        cp_number(r->hits);
        cp_put(",");
        cp_number(r->steps);
        cp_put(",");
        cp_number(r->rot);
        cp_put(")");
    }
}

static void cp_write_row(const cp_row *r, const cp_cell *cells, int lane, const cp_bank *bank, const mx_bank *motion, const cp_pins *pins)
{
    int i;
    cp_put("//");
    cp_field(lane);
    cp_field(r->len);
    cp_field(r->hits);
    cp_field(r->steps);
    cp_field(r->rot);
    cp_field(r->rate);
    int count = cp_count(r), ext = count > 3;
    for (i = 0; i < count; i++)
        ext |= r->ops[i].type > CP_ITER || r->ops[i].length > 1 || r->ops[i].bypass;
    if (ext) { cp_put(" fx="); cp_number(count); }
    for (i = 0; i < (ext ? count : 3); i++) {
        const cp_op *o = &r->ops[i];
        cp_field((o->type>=32 ? CP_EXT : 0) + (o->type&31) + 32 * o->bypass + 64 * (o->sweep>=MX_FIRST ? MX_FIRST : o->sweep));
        cp_field(cp_stored_amount(*o));
        cp_field(o->every);
        if (ext) cp_field(o->length);
        if (o->type==CP_VIB) { cp_put(" v="); cp_number(o->release); }
        if (o->type==CP_DUCK) {
            cp_put(" d="); cp_number(o->source); cp_field(o->release);
        }
        if (o->sweep>=MX_FIRST) {
            const mx_src *s=&motion->src[o->sweep-MX_FIRST];
            cp_put(" m=");
            cp_number(s->shape);
            cp_field(s->lo);
            cp_field(s->hi);
            cp_field(s->time);
            cp_field(s->size);
            for (int j=0;j<s->size;j++) cp_field(s->data[j]);
        }
    }
    /* The first populated row owns all four assignments. */
    if (pins && (pins->key[0] || pins->key[1] || pins->key[2] || pins->key[3])) {
        cp_put(" home=");
        for (i=0;i<4;i++) cp_field(pins->key[i]);
    }
    /* Omit the optional duration on auto, keeping v1 projects byte-identical. */
    if (r->cycles) { cp_put(" bars="); cp_number(r->cycles); }
    if (r->gen) {
        /* Preserve input cells even when a mask silences every note. */
        cp_put(" gen="); cp_number(r->gen);
        for (i=0;i<4;i++) cp_field(r->knob[i]);
        if (r->gen==GEN_STRUCT) { cp_put(" mask="); cp_number(r->mask); cp_field(r->gate_off); }
        cp_put(" src="); cp_sequence(cells,r->len,bank);
    }
    cp_write_notes(r,cells,bank,motion);
    if (cp_cycles(r) > 1) {
        cp_put(".slow(");
        cp_number(cp_cycles(r));
        cp_put(")");
    }
    if (r->rate != 2) {
        cp_put(r->rate < 2 ? ".slow(" : ".fast(");
        cp_number(1 << (r->rate < 2 ? 2 - r->rate : r->rate - 2));
        cp_put(")");
    }
    /* The gate grid repeats every bar, even over a multi-bar melody.
     * Resolve degrees before chromatic OCT/HARM mark the source pitch. */
    if (r->gen==GEN_STRUCT && !r->gate_off) gen_structure(r);
    for (i=0;i<count;i++) if (r->ops[i].type==CP_ADD) cp_transform(&r->ops[i],motion);
    for (i=0;i<count;i++) if (r->ops[i].type!=CP_ADD) cp_transform(&r->ops[i],motion);
}

static int cp_write(const cp_track *p, int replace, const cp_edit *edit)
{
    int l, any = 0;
#ifdef SP_SHARED_CANVAS
    SPT_SYNC();
#endif
    cp_size = 0;
    cp_put(p->drum ? "// FM1 DRUM 1\nstack(\n" : "// FM1 NOTES 1\n");
    for (l = 0; l < (p->drum ? NLANE : 1); l++) {
        const cp_row *r = l == replace ? &edit->row : &p->row[l];
        if (!r->len) continue;
        if (any) cp_put(",\n");
        cp_write_row(r, l == replace ? edit->cells : p->cells + r->start, l,
                     l == replace ? &edit->groups : &p->groups,
                     l == replace ? &edit->motion : &p->motion,
                     any ? 0 : edit ? &edit->pins : &p->pins);
        any = 1;
    }
    if (p->drum) cp_put("\n)");
    if (!any) cp_size = 0;
    if (cp_size > SPT_CODE_MAX) return 0;
    cp_text[cp_size] = 0;
    return 1;
}

static int cp_read_cell(const char **src,cp_track *p,cp_cell *c,int l,int depth)
{
    uint8_t v;
    int alternate=cp_take(src,"< ");
    if (alternate || cp_take(src,"[")) {
        if (depth>=CP_DEPTH || p->groups.used>=CP_GROUPS) return 0;
        c->group=++p->groups.used;
        cp_group *g=&p->groups.data[c->group-1];
        if (alternate) g->mode=CG_ALT;
        do {
            if (g->len==CP_PAGE) return 0;
            cp_cell *child=&g->cells[g->len++];
            if (!cp_read_cell(src,p,child,l,depth+1)) return 0;
            if (!c->note) c->note=child->note;
            if (cp_take(src,alternate ? ">" : "]")) {
                if (cp_take(src,"@")) {
                    if (!cp_read_num(src,2,8,&v)) return 0;
                    c->weight=v-1;
                }
                if (cp_take(src,"?0.")) {
                    if (!cp_read_num(src,1,9,&v)) return 0;
                    c->drop=v;
                }
                return g->len>=2;
            }
            if (!alternate && g->len==1)
                g->mode=**src==',' ? CG_STACK : **src=='|' ? CG_RANDOM : CG_SPLIT;
        } while (cp_take(src,cp_sep[g->mode]));
        return 0;
    }
    if (cp_take(src, "~")) return 1;
    int alt = cp_take(src, "<");
    if (!cp_read_num(src, 0, 127, &c->note)) return 0;
    if (p->drum && (alt || c->note != DRUM_LANE_NOTE[l])) return 0;
    c->note++;
    if (alt) {
        if (!cp_read_num(src, 0, 127, &c->alt) || !cp_take(src, ">")) return 0;
        c->alt++;
    }
    if (cp_take(src, "*")) {
        if (!cp_read_num(src, 2, 8, &v)) return 0;
        c->repeat=v-1;
    }
    if (cp_take(src, "@")) {
        if (!cp_read_num(src, 2, 8, &v)) return 0;
        c->weight=v-1;
    }
    if (cp_take(src, "?0.")) {
        if (!cp_read_num(src, 1, 9, &v)) return 0;
        c->drop=v;
    }
    return 1;
}
static int cp_read_row(const char **src, cp_track *p)
{
    uint8_t l;
    int i;
    cp_row *r;
    if (!cp_take(src, "//") || !cp_read_num(src, 0, p->drum ? NLANE - 1 : 0, &l)) return 0;
    r = &p->row[l];
    r->start = p->used;
    if (r->len || !cp_read_value(src, 1, CP_CAP - p->used, &r->len) ||
        !cp_read_value(src, 0, CP_EUCLID_MAX, &r->hits) ||
        !cp_read_value(src, 1, CP_EUCLID_MAX, &r->steps) ||
        r->hits > r->steps || !cp_read_num(src, 0, r->steps - 1, &r->rot) ||
        !cp_read_num(src, 0, 4, &r->rate)) return 0;
    if (!cp_read_ops(src, r->ops,&p->motion)) return 0;
    if (p->drum) for (i=0;i<CP_OPS;i++) if (r->ops[i].type>=CP_ADD) return 0;
    if (!p->used && cp_take(src," home="))
        for (i=0; i<4; i++)
            if (!cp_read_value(src,0,PIN_COUNT*256-1,&p->pins.key[i])) return 0;
    if (cp_take(src, " bars=") && !cp_read_num(src, 1, 255, &r->cycles)) return 0;
    p->used += r->len;
    if (cp_take(src," gen=")) {
        if (!cp_read_num(src,1,GEN_COUNT-1,&r->gen) || !gen_allowed(r->gen,p->drum)) return 0;
        for (i=0;i<4;i++)
            if (!cp_read_num(src,gen_lo[r->gen][i],gen_hi[r->gen][i],&r->knob[i])) return 0;
        if (r->gen==GEN_STRUCT && (!cp_take(src," mask=") ||
            !cp_read_value(src,0,65535,&r->mask) || !cp_read_num(src,0,1,&r->gate_off))) return 0;
        if (!cp_take(src," src=")) return 0;
    } else if (!cp_take(src, "\nnote(\"")) return 0;
    for (i = 0; i < r->len; i++) {
        cp_cell *c = &p->cells[r->start + i];
        if (i && !cp_take(src, " ")) return 0;
        if (!cp_read_cell(src,p,c,l,0)) return 0;
    }
    if (r->gen) {
        if (!cp_take(src,r->gen==GEN_RIB ? "\nnote(irand(" : "\nnote(\"")) return 0;
    } else if (!cp_take(src, "\")")) return 0;
    while (**src && **src != '\n') (*src)++;  /* verify suffix with cp_write */
    return 1;
}
static int cp_read(cp_track *p, const char *s)
{
    memset(&p->motion,0,sizeof p->motion);
    memset(&p->pins,0,sizeof p->pins);
    memset(&p->groups,0,sizeof p->groups);
    const char *start = s;
    if (!*s) return 1;
    if (!cp_take(&s, p->drum ? "// FM1 DRUM 1\nstack(\n" : "// FM1 NOTES 1\n")) return 0;
    do {
        if (!cp_read_row(&s, p)) return 0;
    } while (cp_take(&s, "\n") && *s == '/');
    for (int i=0;i<4;i++) {
        int key=p->pins.key[i],kind=pin_kind(key);
        if (!key) continue;
        const cp_row *r=&p->row[pin_lane(key)];
        int type=r->ops[pin_slot(key)].type;
        if (!kind || !r->len || (kind>=PIN_HITS ? pin_slot(key)!=0 : !type)) return 0;
        if (kind==PIN_AMOUNT && type==CP_REV) return 0;
        if ((kind==PIN_DEPTH || kind==PIN_SPEED) && !cp_motion(type)) return 0;
    }
    return cp_write(p, -1, 0) && str_eq(start, cp_text);
}
static void cp_reset_row(cp_row *r)
{
    int i;
    memset(r, 0, sizeof *r);
    r->steps = 16;
    r->rate = 2;
    for (i = 0; i < CP_OPS; i++) r->ops[i].length = r->ops[i].every = 1;
}
static void cp_reset_track(cp_track *p, int drum)
{
    memset(p, 0, sizeof *p);
    p->drum = (uint8_t)drum;
    for (int i = 0; i < NLANE; i++) cp_reset_row(&p->row[i]);
}

/* The caller supplies a terminated buffer. Reuse the main-loop cache as
 * scratch, leaving it invalid until cp_get reads the published track. */
static int cp_accept(uint32_t t, const char *src, uint32_t len)
{
    cp_reset_track(&cp_cache, drum_track(&trk[t]));
    return !len || (cp_read(&cp_cache, src) && cp_size == len);
}

static cp_track *cp_get(uint32_t t)
{
    cp_track *p = &cp_cache;
    int d = drum_track(&trk[t]);
    if (!p->valid || cp_cached_track != t || p->version != spt_sw_ver[t] || p->drum != d) {
        if (!cp_accept(t, spt_source(t), spt_len[t])) {
            cp_reset_track(p, d);
            p->locked = 1;
        }
        cp_cached_track = t;
        p->version = spt_sw_ver[t];
        p->valid = 1;
    }
    return p;
}

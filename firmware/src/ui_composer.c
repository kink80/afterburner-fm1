/* SPDX-License-Identifier: GPL-3.0-only
 * ARP opens Strudel Notes directly. Each part has one list entry. In a kit
 * the first eight black keys select independent patterns for its drums. */
#include "ui_pattern.c"

enum { CP_CLOSED, CP_LIST, CP_NOTES, CP_RHYTHM, CP_CHAIN, CP_HARMONY, CP_MIX };
static struct {
    uint8_t timing;
    uint32_t arp_t0, back_t0;
    uint8_t page, lane, slot, track, append, clear, overview, more;
    uint16_t cursor, preview_cell;
    uint16_t undo_cursor;
    uint8_t can_undo, undo_append;
    uint16_t undo_version;
    uint32_t notice_at, touch_at, drum_edit_t0;
    uint8_t touch;
    char notice[64];
} cp;
static uint8_t wave_hold;
typedef struct { uint8_t on,depth,at[MX_DEPTH+1],advanced; } mx_cursor;
static mx_cursor mx_ui;
static struct {
    uint32_t t0;
    uint16_t version,end;   /* exclusive, in top-level steps */
    uint8_t count,mode;
} wrap;
static struct { uint8_t held,used,kind; uint32_t start; } pin_edit;
typedef struct {
    uint8_t depth, at[CP_DEPTH], append, mode, first;
    uint16_t lo,end;  /* Open rest interval [lo,end), in original source positions. */
} cp_zoom;
static cp_zoom zoom;
/* FX and SCL each own a tap and a momentary hold. A hold never
 * changes the page underneath, including when started from Home. */
static struct { uint32_t since; uint8_t key, held, used, glo, back; } nav;
static uint16_t cp_zoom_version;

/* Keep the edit position of each instrument while moving between rows. */
static struct {
    uint16_t cursor, version;
    uint8_t slot, append;
} cp_pos[NTRK][NLANE] __attribute__((section(".pool")));

static uint8_t cp_lane[NTRK];    /* last drum key selected in each kit */
static int cp_selected_lane(int t) { return drum_track(&trk[t]) ? cp_lane[t] : 0; }
static void cp_remember(void)
{
    cp_pos[cp.track][cp.lane].cursor = cp.cursor;
    cp_pos[cp.track][cp.lane].append = cp.append;
    cp_pos[cp.track][cp.lane].slot = cp.slot;
    cp_pos[cp.track][cp.lane].version = spt_sw_ver[cp.track];
}
static void cp_pick(int t, int l)
{
    cp.timing=0;
    cp.arp_t0=cp.back_t0=0;
    wrap.t0=wrap.count=0;
    preview_req = 0;
    mx_ui.on=wave_hold=pin_edit.held=0;
    zoom.depth=zoom.end=0;
    track_select(t);
    cp.drum_edit_t0 = 0;
    cp.track = t;
    cp_lane[t] = cp.lane = l;
    cp.touch = cp.preview_cell = 0;
    cp.more = cp.overview = cp.slot = cp.cursor = cp.can_undo = cp.append = cp.clear = 0;
    if (cp_pos[t][l].version == spt_sw_ver[t]) {
        cp.cursor = cp_pos[t][l].cursor;
        cp.append = cp_pos[t][l].append;
        cp.slot = cp_pos[t][l].slot;
    }
    cp.notice[0] = 0;
}
static void cp_scroll(int delta)
{
    int t = clamp((int)song.sel + delta, 0, NTRK - 1);
    if (t != cp.track) {
        cp_remember();
        cp_pick(t, cp_selected_lane(t));
    }
}
static void cp_notice(const char *s)
{
    cp.notice_at = fm1_ms;
    str_cpy(cp.notice, s, sizeof cp.notice);
}
#include "ui_harmony.c"

static int cp_muted(int t, int l)
{
    return trk[t].p[P_MUTE] || (drum_track(&trk[t]) && (drum_mute[t] & (1u << l)));
}
static void cp_change(uint8_t *v, int delta, int lo, int hi)
{
    *v = (uint8_t)clamp((int)*v + delta, lo, hi);
}
static void cp_copy_row(cp_edit *edit, const cp_track *p,int lane)
{
    const cp_row *r = &p->row[lane];
#ifdef SP_SHARED_CANVAS
    SPT_SYNC();
#endif
    edit->motion=p->motion;
    edit->pins=p->pins;
    edit->groups=p->groups;
    edit->row = *r;
    memcpy(edit->cells, p->cells + r->start, r->len * sizeof(cp_cell));
}
/* Audio amounts and waveform controls live in comments. Changing them
 * leaves the compiled notes, timing and filter history intact. */
static int cp_audio_only(const cp_row *prev, const cp_cell *cells,int slot)
{
    cp_op *o = &cp_work.row.ops[slot];
    if (cp.page && cp.page!=CP_CHAIN) return 0;
    if (memcmp(prev,&cp_work.row,__builtin_offsetof(cp_row,ops)) ||
        memcmp(cells,cp_work.cells,prev->len*sizeof *cells)) return 0;
    /* Compare the two stacks without PITCH so inserting, removing and
     * bypassing a bend can all preserve an already sounding drone. */
    int n=cp_count(prev), m=cp_count(&cp_work.row);
    if (o->type==CP_PITCH || prev->ops[slot].type==CP_PITCH || n!=m) {
        int a=0,b=0;
        for (;;) {
            while (a<n && prev->ops[a].type==CP_PITCH) a++;
            while (b<m && cp_work.row.ops[b].type==CP_PITCH) b++;
            if (a==n || b==m) return a==n && b==m;
            if (memcmp(&prev->ops[a++],&cp_work.row.ops[b++],sizeof *o)) return 0;
        }
    }
    if (*cp_fn[o->type] || !o->type || o->type==CP_FREEZE || o->type==CP_ACCENT ||
        o->type==CP_DETUNE || o->type>=CP_STRUM) return 0;
    cp_op saved=*o;
    o->sweep=prev->ops[slot].sweep;
    o->amount=prev->ops[slot].amount;
    int same=!memcmp(prev,&cp_work.row,sizeof *prev);
    *o=saved;
    return same;
}
static void cp_mark_undo(uint16_t cursor, uint8_t append)
{
    cp.undo_cursor = cursor;
    cp.undo_append = append;
    cp.undo_version = spt_sw_ver[song.sel];
    cp.can_undo = 1;
    cp.notice[0] = 0;
}

static int cp_commit(cp_track *p, uint16_t cursor, uint8_t append,int lane,int slot)
{
    const cp_row *prev = &p->row[lane];
    sp_error err;
    int same_groups=!memcmp(&p->groups,&cp_work.groups,sizeof p->groups);
    if (!cp_work.row.len)
        for (int i=0;i<4;i++)
            if (pin_lane(cp_work.pins.key[i])==lane) cp_work.pins.key[i]=0;
    int same_row=same_groups && !memcmp(&p->motion,&cp_work.motion,sizeof p->motion) && !memcmp(prev, &cp_work.row, sizeof *prev) &&
        !memcmp(p->cells + prev->start, cp_work.cells, prev->len * sizeof(cp_cell));
    if (same_row && !memcmp(&p->pins,&cp_work.pins,sizeof p->pins))
        return 1;
    if (!cp_write(p, lane, &cp_work)) {
        cp_notice("TRACK FULL");
        return 0;
    }
    if (same_row || (same_groups && cp_audio_only(prev,p->cells + prev->start,slot))) {
        uint32_t t = song.sel;
        if (!spt_source_fits(t,cp_size,spt_part[t].slider_count)) {
            cp_notice("PROJECT TEXT FULL");
            return 0;
        }
        spt_replace_source(t,cp_text,cp_size);
        if (!same_row) {
            pfx_stage(t,spt_source(t),spt_sw_ver[t]);
            RING_PUBLISH();
            pfx_ready[t] = 2;
        }
        p->valid = 0;
    } else if (spt_try_load(song.sel, cp_text, cp_size, &err, 1)) {
        cp_notice(err.msg);
        return 0;
    }
    /* Sibling drums share a source version. A local edit leaves their positions valid. */
    for (int i = 0; i < NLANE; i++)
        if (cp_pos[song.sel][i].version == p->version)
            cp_pos[song.sel][i].version = spt_sw_ver[song.sel];
    /* Keep a single source snapshot, including other drum lanes and
     * assignments. The cached row still describes the old source. */
    cp_write(p,-1,0);
    memcpy(cp_undo,cp_text,cp_size+1);
    cp_mark_undo(cursor,append);
    /* The next cp_get sees the new version and repacks all lanes. */
    return 1;
}

static int cp_base(void) { return cp.cursor / CP_PAGE * CP_PAGE; }
static void cp_resize(cp_row *r, int length)
{
    int n = clamp(length, 0, CP_CAP);
    if (n > r->len)
        memset(cp_work.cells + r->len, 0, (n - r->len) * sizeof(cp_cell));
    r->len = n;
}
static void cp_limit_cursor(const cp_row *r)
{
    if (cp.cursor >= r->len) {
        cp.cursor = r->len ? r->len - 1 : 0;
        cp.append = 0;
    }
}
#define ARP_VISIBLE 8   /* Screen width only. Drum pads and automatic bars still use CP_PAGE. */
/* Keep the cursor and playback indices in the original row. Only the
 * melodic overview skips runs. Even an all-rest group is a real step. */
static int arp_rest(const cp_cell *c) { return !c->note && !c->group; }
static int arp_start(const cp_cell *cells,int len,int pos)
{
    if (pos>=len || arp_rest(cells+pos))
        while (pos>0 && arp_rest(cells+pos-1)) pos--;
    return pos;
}
static int arp_next(const cp_cell *cells,int len,int pos)
{
    if (pos<len && !arp_rest(cells+pos)) return pos+1;
    while (pos<len && arp_rest(cells+pos)) pos++;
    return pos;
}
static int arp_move(const cp_cell *cells,int len,int pos,int delta)
{
    pos=arp_start(cells,len,pos);
    for (;delta<0 && pos;delta++) pos=arp_start(cells,len,pos-1);
    for (;delta>0 && pos<len;delta--) {
        int next=arp_next(cells,len,pos);
        /* Trailing silence and the append slot share one plus. */
        if (next==len && (arp_rest(cells+pos) || len==CP_CAP)) break;
        pos=next;
    }
    return pos;
}
static void cp_page_move(const cp_row *r, int direction)
{
    int next = cp_base() + direction * CP_PAGE;
    if (next < 0 || next >= (int)CP_CAP || next > cp_pages(r) * CP_PAGE) return;
    cp.cursor = next;
    cp.append = 0;
}
/* Keep the last note selected for immediate knob edits. The next key
 * advances unless SELECT explicitly placed the cursor for replacement. */
static void cp_enter(cp_row *r, uint8_t note)
{
    if (cp.append) {
        if (zoom.end && cp.cursor+1>=zoom.end) { cp_notice("END OF REST"); return; }
        if (cp.cursor + 1 >= (int)CP_CAP) {
            cp_notice("TRACK FULL");
            return;
        }
        cp.cursor++;
    }
    if (cp.cursor >= r->len) cp_resize(r, cp.cursor + 1);
    cp_cell *c = &cp_work.cells[cp.cursor];
    if (!note || c->group) *c = (cp_cell){.weight=c->weight};
    c->note = note;
    cp.append = 1;
}
static void cp_drum_hit(cp_row *r, int pos, int toggle)
{
    if (pos >= (int)CP_CAP) return;
    if (pos >= r->len) cp_resize(r, (pos / CP_PAGE + 1) * CP_PAGE);
    cp.cursor = pos;
    cp_cell *c = &cp_work.cells[pos];
    *c = (cp_cell){.note = toggle && c->note ? 0 : DRUM_LANE_NOTE[cp.lane] + 1, .weight=c->weight};
}
static uint32_t cp_key(int j)
{
    return hm_mode(song.sel) ? (uint32_t)clamp(53+j+12*song.octave,0,127) : kb_map(TSEL, j);
}
static void cp_adjust(cp_cell *c,int drum,int preset,const int *k)
{
    c->weight=clamp(c->weight+k[2],0,7);
    if (c->group) {
        c->drop=clamp(c->drop-k[3],0,9);
        if (k[0] || k[1]) cp_notice("ARP  OPEN STEP");
        return;
    }
    if (k[0]) {
        if (drum) c->note=k[0]>0 ? DRUM_LANE_NOTE[cp.lane]+1 : 0;
        else {
            if (!c->note) c->note=61;
            cp_change(&c->note,k[0],1,128);
        }
    }
    if (!c->note) return;
    /* Preserve edits to compact alternates in saved projects. New
     * alternates use the step editor like all other groups. */
    if (preset && c->alt) {
        cp_change(&c->alt, preset, 1, 128);
        if (c->alt == c->note) c->alt = 0;
    }
    c->repeat=clamp(c->repeat+k[1],0,7);
    c->drop=clamp(c->drop-k[3],0,9);
}
static void cp_notes(cp_row *r, int drum, uint32_t keys, int sel, int preset, const int *k,
                     int rest, int del)
{
    int j;
    if (sel || del) cp.append = 0;
    if (sel && !drum) {
        cp.cursor=zoom.end ? clamp((int)cp.cursor+sel,zoom.lo,zoom.end-1) :
                             arp_move(cp_work.cells,r->len,cp.cursor,sel);
    } else if (sel) {
        int last = cp_pages(r) * CP_PAGE - 1;
        if (cp_base() >= r->len && cp_base() > 0) last = cp_base() + CP_PAGE - 1;
        cp.cursor = clamp((int)cp.cursor + sel, 0, clamp(last, 0, CP_CAP - 1));
    }
    if (drum) {
        int base = cp_base();
        for (j = 0; j < 27; j++)
            if ((keys & (1u << j)) && !key_black(j))
                cp_drum_hit(r, base + key_place(j), 1);
        if (rest && cp.cursor < r->len) {
            cp_cell *hit=&cp_work.cells[cp.cursor];
            *hit=(cp_cell){.weight=hit->weight};
        }
    } else {
        /* In a gap, deleting restores silence without shifting a neighbour. */
        if (del && zoom.end) {
            cp_cell *c=cp_work.cells+cp.cursor;
            *c=(cp_cell){.weight=c->weight};
        } else if (del && r->len && cp.cursor <= r->len) {
            if (cp.cursor == r->len) cp.cursor--;
            for (j = cp.cursor; j + 1 < r->len; j++) cp_work.cells[j] = cp_work.cells[j + 1];
            r->len--;
            if (!r->len) cp_reset_row(r);
        }
        if (rest && !zoom.end && !cp.append && cp.cursor<r->len &&
            arp_rest(cp_work.cells+cp.cursor)) {
            /* REC on a selected gap extends the silence by one position. */
            if (r->len==CP_CAP) { cp_notice("TRACK FULL"); return; }
            int at=arp_next(cp_work.cells,r->len,cp.cursor);
            for (int i=r->len;i>at;i--) cp_work.cells[i]=cp_work.cells[i-1];
            cp_work.cells[at]=(cp_cell){0};
            r->len++;
        } else if (rest) cp_enter(r, 0);
        for (j = 0; j < 27; j++) {
            if (!(keys & (1u << j))) continue;
            uint32_t n = cp_key(j);
            if (n <= 127) cp_enter(r, (uint8_t)(n + 1));
        }
    }
    if (cp.cursor>=r->len && k[0] && (!drum || k[0]>0)) {
        cp_resize(r,drum ? cp_base()+CP_PAGE : cp.cursor+1);
        cp.append=!drum;
    }
    if (cp.cursor<r->len) cp_adjust(&cp_work.cells[cp.cursor],drum,preset,k);
}
#include "ui_substeps.c"

/* Audition against the chord at this step's source onset. Each split
 * subdivides just its parent's share. Other group modes share an onset. */
static int cp_source_beat(const cp_row *r)
{
    int bars=cp_cycles(r);
    if (cp.cursor>=r->len) return 0;
    const cp_cell *cells=cp_work.cells;
    int len=r->len,at=cp.cursor;
    uint64_t start=0,width=bars,den=1;
    for (int d=0;;d++) {
        int before=0,total=0;
        for (int i=0;i<len;i++) {
            if (i==at) before=total;
            total+=1+cells[i].weight;
        }
        start=start*total+width*before;
        den*=total;
        width*=1+cells[at].weight;
        if (d>=zoom.depth || !cells[at].group) break;
        const cp_group *g=&cp_work.groups.data[cells[at].group-1];
        at=zoom.at[d];
        if (at>=g->len) break;
        cells=g->cells;
        len=g->len;
        if (g->mode!=CG_SPLIT) { cells+=at; at=0; len=1; }
    }
    return (int)(4u*(start/den) + 4u*(start%den)/den);
}
static void cp_rhythm(cp_row *r, const int *k)
{
    if (r->gen) {
        int old=r->knob[0];
        for (int i=0;i<4;i++) cp_change(&r->knob[i],k[i],gen_lo[r->gen][i],gen_hi[r->gen][i]);
        if (r->gen==GEN_STRUCT && old!=r->knob[0]) r->mask=gen_masks[r->knob[0]];
        return;
    }
    r->steps = clamp(r->steps + k[1], 1, CP_EUCLID_MAX);
    r->hits = clamp(r->hits + k[0], 0, r->steps);
    cp_change(&r->rot, k[2], 0, r->steps - 1);
    cp_change(&r->rate, k[3], 0, 4);
}
/* Print the generated loop to the ordinary step editor. For a free
 * arp print the whole phase cycle, never truncate at a bar boundary. */
static int gen_print(cp_row *r)
{
    if (r->gen==GEN_RIB) { cp_notice("LIVE RIB"); return 0; }
    int bars=cp_cycles(r), n=cp_count(r);
    int gate=r->knob[3]!=10;
    if (gate && n==CP_OPS) { cp_notice("MAKE ROOM FOR GATE"); return 0; }
    cp_cell out[32];
    int count=gen_make(r,cp_work.cells,out);
    if (gen_free(r)) {
        int period=gen_period(r);
        count=16;
        while (count%period && count<=CP_CAP) count+=16;
        bars*=count/16;
        if (count+r->len>CP_CAP || bars>255) { cp_notice("LOOP TOO LONG"); return 0; }
        /* Keep the source beyond the output until the last read. */
        for (int i=r->len-1;i>=0;i--) cp_work.cells[count+i]=cp_work.cells[i];
        for (int i=0;i<count;i++) {
            cp_work.cells[i]=cp_work.cells[count+gen_index(r,i%period)];
            cp_work.cells[i].weight=0;
        }
    } else memcpy(cp_work.cells,out,count*sizeof *out);
    for (int i=0;i<count;i++) if (cp_work.cells[i].group) {
        cp_notice("PRINT SIMPLE CELLS ONLY");
        return 0;
    }
    if (gate) {
        for (int i=n;i>0;i--) r->ops[i]=r->ops[i-1];
        r->ops[0]=(cp_op){CP_GATE,r->knob[3],1,1,0,0};
        for (int i=0;i<4;i++) {
            int key=cp_work.pins.key[i];
            if (key && pin_lane(key)==cp.lane && pin_kind(key)<PIN_HITS) cp_work.pins.key[i]++;
        }
    }
    r->cycles=bars;
    r->len=count;
    r->hits=r->gen=0;
    cp_limit_cursor(r);
    return 1;
}
#define CP_VISIBLE 7
static int cp_allowed(int type, int drum)
{
    return !drum || (type != CP_UP && type != CP_DOWN && type != CP_FREEZE && type != CP_HARM && type!=CP_STRUM && type!=CP_DETUNE && type<CP_ADD);
}
/* Move pins with their effect, even when two slots have the same type.
 * A negative destination removes the slot and slides later slots left. */
static void cp_move_pins(int from,int to)
{
    for (int k=0;k<4;k++) {
        int key=cp_work.pins.key[k], pos=pin_slot(key);
        if (!key || pin_lane(key)!=cp.lane || pin_kind(key)>=PIN_HITS) continue;
        if (pos==from) cp_work.pins.key[k]=to<0 ? 0 : key+to-from;
        else if (pos>from && (to<0 || pos<=to)) cp_work.pins.key[k]--;
        else if (pos<from && to>=0 && pos>=to) cp_work.pins.key[k]++;
    }
}
#include "ui_motion.c"

static void cp_new_op(cp_op *o,int type)
{
    o->type=type;
    o->amount=cp_default[type];
    o->sweep=o->source=o->release=0;
    if (type==CP_VIB) o->release=4; /* 5 Hz */
    if (type==CP_DUCK) {
        o->release=4;
        for (int i=0;i<NTRK;i++) if (i!=song.sel && drum_track(&trk[i])) {
            o->source=i*(NLANE+1)+1;
            break;
        }
    }
}
static void cp_move_fx(cp_row *r,int move)
{
    int n=cp_count(r);
    if (cp.slot>=n) return;
    int to = clamp(cp.slot + move, 0, n-1);
    cp_move_pins(cp.slot,to);
    cp_op pick = r->ops[cp.slot];
    int step = to > cp.slot ? 1 : -1;
    while (cp.slot != to) {
        r->ops[cp.slot] = r->ops[cp.slot + step];
        cp.slot += step;
    }
    r->ops[to] = pick;
}

static void cp_chain(cp_row *r, const int *k, uint32_t keys, int del, int toggle, int sel, int drum)
{
    int n = cp_count(r);
    cp_change(&cp.slot, sel, 0, n && (cp.overview || n == CP_OPS) ? n-1 : n);
    for (int j = 0; j < 27; j++) {
        if (!(keys & (1u << j)) || (key_black(j) && (drum || key_place(j)>=CP_NOPS-CP_ADD))) continue;
        int type = key_black(j) ? CP_ADD+key_place(j) : key_place(j) + (cp.more ? CP_CRUSH : 1);
        if (type >= CP_NOPS) continue;
        if (!cp_allowed(type, drum)) { cp_notice("MELODIC PATTERNS ONLY"); continue; }
        if (n == CP_OPS) { cp_notice("32 FX - CHAIN FULL"); break; }
        cp.slot = n++;
        cp_new_op(&r->ops[cp.slot],type);
    }
    if (del && cp.slot < n) {
        cp_move_pins(cp.slot,-1);
        for (int i = cp.slot; i < n-1; i++) r->ops[i] = r->ops[i+1];
        r->ops[--n] = (cp_op){0,0,1,1,0,0};
        if (cp.slot && cp.slot == n) cp.slot--;
        return;
    }
    cp_op *o = &r->ops[cp.slot];
    if (k[0]) {
        int type = clamp(o->type + k[0], 1, drum ? CP_HUMAN : CP_NOPS-1);
        while (!cp_allowed(type, drum)) type += k[0] > 0 ? 1 : -1;
        if (type != o->type) {
            for (int k=0;k<4;k++)
                if (pin_lane(cp_work.pins.key[k])==cp.lane && pin_slot(cp_work.pins.key[k])==cp.slot &&
                    (pin_kind(cp_work.pins.key[k])==PIN_AMOUNT || pin_kind(cp_work.pins.key[k])==PIN_DEPTH ||
                     pin_kind(cp_work.pins.key[k])==PIN_SPEED)) cp_work.pins.key[k]=0;
            cp_new_op(o,type);
        }
    }
    if (!o->type) return;
    if (toggle) o->bypass ^= 1;
    mx_shift(o,k[1]);
    cp_change(&o->every, k[2], 1, 16);
    cp_change(&o->length, k[3], 1, o->every);
}

#include "ui_perform.c"

static void cp_start(int page)
{
    go_home();
    song.grid = 0;
    cp.page = page;
    if (page==CP_HARMONY) hm_pos=hm_can_undo=hm_scales=0;
    cp_pick(song.sel, cp_selected_lane(song.sel));
    ui.msg_t = ui.pg_down = 0;
    kb_mask = 0;
    kb_lock = page == CP_NOTES && !drum_track(TSEL) && !hm_mode(song.sel) ? KB_NOTES : 1;
}

static void cp_leave(void)
{
    wrap.t0=wrap.count=0;
    cp_remember();
    preview_req = 0;
    memset(&nav,0,sizeof nav);
    cp.drum_edit_t0 = cp.clear = 0;
    cp.arp_t0=cp.back_t0=zoom.depth=zoom.end=0;
    cp.page = kb_lock = perf_solo = drum_solo_mask = 0;
    layer_masks();
    go_home();
}

static uint32_t cp_button(void)
{
    if (nav.held) return nav.key-1;
    if (cp.page==CP_MIX) return B_GLO;
    if (cp.page==CP_HARMONY) return B_SCL;
    if (cp.page==CP_CHAIN) return B_FX;
    return cp.page==CP_RHYTHM ? B_SEQ : B_ARP;
}

/* A mixer visit keeps the cursor, note group and FX value editor intact.
 * The mixer always addresses whole instruments, including the kit. */
static void cp_global(void)
{
    wrap.t0=wrap.count=0;
    if (cp.page==CP_MIX) {
        if (!nav.back) { cp_leave(); return; }
        cp.page=nav.back;
        nav.back=0;
        kb_lock=cp.page==CP_NOTES && !drum_track(TSEL) && !hm_mode(song.sel) ? KB_NOTES : 1;
    } else {
        nav.back=cp.page;
        if (!cp.page) cp_start(CP_MIX);
        else cp.page=CP_MIX;
        kb_lock=1;
        preview_req=0;
        wave_hold=pin_edit.held=0;
    }
    cp.touch=0;
    cp.notice[0]=0;
    ui.force=1;
}
static void cp_tempo(int delta)
{
    song.g[G_BPM]=clamp(song.g[G_BPM]+accel(EN_SELECT,delta,200),GP[G_BPM].min,GP[G_BPM].max);
}
static void cp_mute(void)
{
    if (cp.page!=CP_MIX && drum_track(TSEL) && !TSEL->p[P_MUTE])
        drum_mute[song.sel]^=1u<<cp.lane;
    else TSEL->p[P_MUTE]=!TSEL->p[P_MUTE];
}
static void cp_voice(int delta)
{
    if (!delta || drum_track(TSEL)) return;
    TSEL->p[P_VOICE]=clamp(TSEL->p[P_VOICE]+delta,V_POLY,V_UNISON);
    panic_req |= 1u<<song.sel;
    cp.notice[0]=0;
}
static void cp_solo(int on)
{
    perf_solo=on ? 1u<<song.sel : 0;
    drum_solo_mask=on && cp.page!=CP_MIX && drum_track(TSEL) ? (uint8_t)~(1u<<cp_selected_lane(song.sel)) : 0;
}

static void cp_confirm_clear(cp_track *p)
{
    if (cp.page == CP_LIST) {
        /* One instrument owns one source. Snapshot it before the source pool
         * compacts, and let the version change invalidate every lane cursor. */
        memcpy(cp_undo,spt_source(song.sel),spt_len[song.sel]+1);
        spt_clear(song.sel);
        cp_mark_undo(cp.cursor,cp.append);
    } else {
        cp_copy_row(&cp_work,p,cp.lane);
        cp_reset_row(&cp_work.row);
        if (!cp_commit(p,cp.cursor,cp.append,cp.lane,cp.slot)) return;
    }
    preview_req = cp.preview_cell = cp.cursor = cp.append = cp.slot = 0;
}

#define CP_PRESS(b) (pressed & (1u << panel.btn[b]))
#define CP_DOWN(b) (fm1_in.buttons & (1u << panel.btn[b]))
#include "ui_wrap.c"
static int cp_input(uint32_t pressed, uint32_t notes, uint32_t now)
{
    int k[4], i, sel, algo, preset;
    int arp=!!CP_PRESS(B_ARP), seq=!!CP_PRESS(B_SEQ), fx=0, scl=0;
    /* Resolve a nested HOME gesture before the global Home handler.
     * A hold exits once and consumes the release on the performance page. */
    int leave=!!CP_PRESS(B_HOME);
    if (cp.page==CP_NOTES && (zoom.depth || zoom.end) && (leave || cp.back_t0)) {
        int event=btn_hold(&cp.back_t0,B_HOME,now,1);
        if (event==BT_NONE) return 1;
        if (event==BT_TAP) {
            cp_track *p=cp_get(song.sel);
            if (p->version!=cp_zoom_version) zoom.depth=zoom.end=0;
            else if (zoom.depth) cp_zoom_out(p,&p->row[cp.lane]);
            else {
                const cp_row *r=&p->row[cp.lane];
                cp.cursor=arp_start(p->cells+r->start,r->len,cp.cursor);
                cp.append=zoom.end=0;
            }
            cp.touch=cp.notice[0]=cp.preview_cell=preview_req=0;
            return 1;
        }
        leave=1;
    }
    if (leave || !layer_allowed()) {
        if (nav.held) cp_solo(0);
        memset(&nav,0,sizeof nav);
        if (!cp.page) return 0;
        if (leave) ui.home_t0=2u;
        cp_leave();
        return 1;
    }
    if (!cp.page && (ui.ly || ui.layer || ui.ml.on || mom.n)) return 0;
    if (!nav.key && !cp.clear && (CP_PRESS(B_FX) || CP_PRESS(B_SCL))) {
        nav.key=1+(CP_PRESS(B_FX) ? B_FX : B_SCL);
        nav.since=now;
        nav.held=nav.used=0;
    }
    if (nav.key) {
        int follow=nav.key==B_SCL+1;
        if (!CP_DOWN(nav.key-1)) {
            if (!nav.held && !nav.used) { scl=follow; fx=!follow; }
            if (nav.held) { cp_solo(0); ui.force=1; cp.touch=0; }
            nav.key=nav.held=0;
        } else if (follow && cp.page==CP_NOTES && (CP_PRESS(B_OCTDN) || CP_PRESS(B_OCTUP))) {
            nav.used=1;
            song.octave=clamp(song.octave+!!CP_PRESS(B_OCTUP)-!!CP_PRESS(B_OCTDN),-3,3);
            return 1;
        } else if (!nav.used) {
            if (follow) {
                for (i=0;i<4;i++) {
                    k[i]=panel_enc(EN_K1+i);
                    if (k[i]) nav.held=1;
                }
            }
            if (now-nav.since >= (uint32_t)HOLD_MS[settings_hold%4u]*1000u*FM1_TICKS_PER_US) {
                if (!follow && cp.page==CP_CHAIN) nav.used=1;
                else nav.held=1;
            }
            if (nav.held && follow) {
                int move=panel_enc(EN_ALGO)+k[0];
                if (move) {
                    if (cp.page) cp_scroll(move);
                    else track_select(clamp((int)song.sel+move,0,NTRK-1));
                }
                sel=panel_enc(EN_SELECT);
                panel_enc(EN_PRESET);
                if (k[1] || sel || k[2]) {
                    hm_undo=harmony;
                    hm_can_undo=1;
                    hm_link_edit(k[1]+sel,k[2]);
                }
                cp_voice(k[3]);
                if (CP_PRESS(B_PLAY)) transport_req=song.playing ? 2 : 1;
                return 1;
            }
            if (nav.held && !cp.page) cp_solo(1);
        }
    }
    if (!cp.page) {
        if (!arp && !seq && !fx && !scl) return 0;
        cp_start(arp ? CP_NOTES : seq ? CP_RHYTHM : fx ? CP_CHAIN : CP_HARMONY);
        arp=seq=fx=scl=0;
    }
    uint32_t save = btn_hold(&ui.save_t0, B_SAVE, now, 1);
    if (save == BT_TAP && !cp.clear) {
        cp_leave();
        for (i = 0; i < (int)NPAGES; i++)
            if (PAGES[i].graph == GR_SLOTS) {
                ui.home = 0;
                ui.page = i;
                page_entered();
                ui.act = 4;  /* PROJECT > SAVE, still requires OCT+ */
                break;
            }
        return 1;
    }
    sel = panel_enc(EN_SELECT);
    algo = panel_enc(EN_ALGO);
    preset = panel_enc(EN_PRESET);
    for (i = 0; i < 4; i++) k[i] = panel_enc(EN_K1 + i);
    if (cp.track != song.sel || cp.lane != cp_selected_lane(song.sel))
        cp_pick(song.sel, cp_selected_lane(song.sel));
    if (cp.clear) {
        /* Consume encoder motion and keys without changing the target. */
        cp_track *target = cp_get(song.sel);
        if (target->version != cp.undo_version) cp.clear = 0;
        if (cp.clear && pressed == (1u << panel.btn[B_OCTUP])) cp_confirm_clear(target);
        if (CP_PRESS(B_SAVE)) ui.save_t0 |= 2u;  /* cancel only */
        if (pressed) cp.clear = 0;
        return 1;
    }
    if (CP_PRESS(B_PLAY)) transport_req = song.playing || seq_counting() ? 2 : 1;
    if (algo) cp_scroll(algo);
    /* GLO alone opens the mixer. A combination consumes its release. */
    if (CP_PRESS(B_GLO)) nav.glo=1;
    if (nav.glo && CP_DOWN(B_GLO)) {
        if (sel && (cp.page!=CP_MIX || !song.g[G_CLOCK])) {
            cp_tempo(sel);
            char b[16]="BPM  ";
            fmt_int(b+5,song.g[G_BPM]);
            cp_notice(b);
            nav.glo=2;
        }
        if (CP_PRESS(B_REC)) { cp_mute(); nav.glo=2; }
        return 1;
    }
    if (nav.glo) {
        int open=nav.glo==1;
        nav.glo=0;
        if (open) { cp_global(); return 1; }
    }
    if (cp.page==CP_MIX) {
        if (!(arp || seq || fx || scl)) {
            if (nav.held) cp_solo(1);
            if (CP_PRESS(B_REC)) cp_mute();
            for (int j=0;j<27;j++) if ((notes & (1u<<j)) && key_black(j)) {
                unsigned t=key_place(j);
                if (t<NTRK) trk[t].p[P_MUTE]=!trk[t].p[P_MUTE];
            }
            int clock=!!CP_PRESS(B_OCTUP)-!!CP_PRESS(B_OCTDN);
            if (clock) song.g[G_CLOCK]=clamp(song.g[G_CLOCK]+clock,0,GP[G_CLOCK].max);
            if (sel && !song.g[G_CLOCK]) cp_tempo(sel);
            if (preset) {
                int level=TSEL->p[P_LEVEL]+preset;
                TSEL->p[P_LEVEL]=clamp(level,0,TP[P_LEVEL].max);
                cp.touch=song.sel+1;
                cp.touch_at=fm1_ms;
            }
            for (i=0;i<4;i++)
                if (k[i] && cp_get(song.sel)->pins.key[i]) cp_home_turn(i,k[i]);
            kb_lock=1;
            return 1;
        }
        nav.back=0;
        mx_ui.on=0;
    }
    /* Tap to descend. The instrument list is available only by holding
     * ARP at the top level, so a held key cannot also open a step. */
    int detail=0;
    if (cp.page!=CP_NOTES || seq || fx || scl || save==BT_HOLD) cp.arp_t0=0;
    else if (arp || cp.arp_t0) {
        int gesture=btn_hold(&cp.arp_t0,B_ARP,now,!zoom.depth && !zoom.end);
        detail=gesture==BT_TAP;
        arp=gesture==BT_HOLD;
    }
    if (arp || seq || fx || scl || save==BT_HOLD) wrap.t0=wrap.count=0;
    if (fx && mx_ui.on) {
        mx_ui.advanced=0;
        if (mx_ui.depth) mx_ui.depth--;
        else mx_ui.on=0;
        cp.notice[0]=cp.touch=0;
        return 1;
    }
    if (arp || seq || fx || scl) {
        if ((fx && cp.page==CP_CHAIN) || (seq && cp.page==CP_RHYTHM)) return 1;
        cp.timing=0;
        mx_ui.on=wave_hold=pin_edit.held=0;
        zoom.depth=zoom.end=cp.more=0;
        cp.overview=0;
        if (arp) cp.page=cp.page==CP_NOTES ? CP_LIST : CP_NOTES;
        else if (seq) cp.page=CP_RHYTHM;
        else if (fx) cp.page=CP_CHAIN;
        else {
            if (cp.page==CP_HARMONY) hm_scales^=1;
            else { hm_scales=0; hm_pos=0; }
            cp.page=CP_HARMONY;
        }
        cp.notice[0]=cp.touch=0;
        preview_req=0;
    }
    if (cp.page==CP_HARMONY) {
        if (nav.held) cp_solo(1);
        kb_lock=1;
        if (sel || preset || pressed || notes) cp.touch=0;
        for (i=0;i<4;i++) if (k[i]) { cp.touch=i+1; cp.touch_at=fm1_ms; }
        hm_input(sel,preset,k,notes,CP_PRESS(B_EDIT),CP_PRESS(B_REC),save==BT_HOLD,
                 !!CP_PRESS(B_OCTUP)-!!CP_PRESS(B_OCTDN));
        return 1;
    }
    if (cp.page == CP_LIST) {
        if (k[0]) {
            if (spt_active(song.sel)) cp_notice("ENGINE LOCKED BY PATTERN");
            else {
                select_engine(eng_step(TSEL->eng_req, k[0]));
                cp_pick(song.sel, 0);
            }
        }
        if (preset) eng_list_step(preset);
    }
    cp_track *p = cp_get(song.sel);
    if (cp.page==CP_LIST && !p->drum) {
        if (k[1] || k[2]) hm_link_edit(k[1],k[2]);
        cp_voice(k[3]);
    }
    /* Pick the lane before processing white keys from the same frame.
     * A selector by itself never writes a hit or creates an empty row. */
    if (!mx_ui.on && p->drum && notes) {
        for (i = 0; i < 27; i++) {
            if (!(notes & (1u << i)) || !key_black(i)) continue;
            notes &= ~(1u << i);
            int l = key_place(i);
            if (l >= NLANE) continue;
            if (cp.lane != l) {
                cp_remember();
                cp_pick(song.sel, l);
            }
            cp.preview_cell = 0;
            if (!song.playing && !transport_req && !cp_muted(song.sel, l))
                preview_req = (song.sel << 8) | (DRUM_LANE_NOTE[l] + 1);
        }
    }
    cp_row *r = &p->row[cp.lane];
    if (p->version!=cp_zoom_version) zoom.depth=zoom.end=0;
    if (p->version != cp.undo_version) cp.can_undo = 0;
    const mx_src *mod=mx_get(p,&r->ops[cp.slot]);
    if (!mod || mod->shape!=MX_PAT || save==BT_HOLD) mx_ui.on=0;
    if (nav.held) cp_solo(1);
    if (wrap.version!=p->version) wrap.count=0;
    if (save!=BT_HOLD && mx_ui.on && !mx_ui.depth) {
        int action=mx_wrap_input(p,mod,pressed,notes,now,k);
        if (action==1) return 1;
        if (action==2) pressed |= 1u << panel.btn[B_LFO];
    } else wrap.t0=0;
    /* REC clears a hit. Only a hold on EDIT requests a lane clear. */
    int clear_lane = 0;
    if (cp.page == CP_NOTES && p->drum && !zoom.depth &&
        (CP_PRESS(B_EDIT) || cp.drum_edit_t0)) {
        uint32_t edit = btn_hold(&cp.drum_edit_t0,B_EDIT,now,1);
        pressed &= ~(1u << panel.btn[B_EDIT]);
        clear_lane = edit == BT_HOLD;
    } else cp.drum_edit_t0 = 0;
    if (clear_lane || (cp.page == CP_LIST && CP_PRESS(B_EDIT))) {
        cp.drum_edit_t0 = cp.touch = cp.notice[0] = 0;
        if (clear_lane ? r->len : p->used) {
            cp.clear = 1;
            cp.undo_version = p->version;
        } else cp_notice(clear_lane ? "LANE EMPTY" : p->drum ? "KIT EMPTY" : "PATTERN EMPTY");
        return 1;
    }
    if (cp.page==CP_LIST && CP_PRESS(B_REC)) cp_mute();
    kb_lock = cp.page == CP_NOTES && !p->drum && !hm_mode(song.sel) ? KB_NOTES : 1;
    if (cp_muted(song.sel, cp.lane)) preview_req = 0;
    if (sel || preset || pressed || notes || cp.page == CP_LIST) cp.touch = 0;
    for (i = 0; i < 4; i++) if (k[i]) {
        cp.touch = i+1;
        cp.touch_at = fm1_ms;
    }
    if (mx_ui.on) {
        if (pressed || notes || sel || k[0] || k[1] || k[2] || k[3]) {
            mx_cursor before=mx_ui;
            cp.notice[0]=0;
            cp_copy_row(&cp_work,p,cp.lane);
            mx_edit(&cp_work.row.ops[cp.slot],sel,k,notes,CP_PRESS(B_LFO),
                    CP_PRESS(B_ENV),CP_PRESS(B_EDIT),CP_PRESS(B_REC));
            if (!cp_commit(p,cp.cursor,cp.append,cp.lane,cp.slot)) mx_ui=before;
        }
        return 1;
    }
    if (cp.page==CP_RHYTHM) {
        /* PRESETS selects the view, or the parameter while assigning. */
        sel=0;
        if (r->gen!=GEN_STRUCT) notes=0;
    }
    if (cp.page==CP_RHYTHM && !pin_edit.held && save!=BT_HOLD && !CP_PRESS(B_EDIT)) {
        if (preset) {
            cp.timing=preset>0;
            cp.notice[0]=0;
            return 1;
        }
        if (CP_PRESS(B_OCTDN) || CP_PRESS(B_OCTUP)) cp.timing=0;
        if (cp.timing) {
            if (!k[0] && !k[1]) return 1;
            uint16_t old=cp.cursor;
            uint8_t append=cp.append;
            cp_copy_row(&cp_work,p,cp.lane);
            if (k[0] && (r->len || k[0]>0)) {
                cp_resize(&cp_work.row,clamp((int)r->len+k[0],1,CP_CAP));
                cp_limit_cursor(&cp_work.row);
            }
            if (cp_work.row.len) cp_change(&cp_work.row.cycles,k[1],0,255);
            if (!cp_commit(p,old,append,cp.lane,cp.slot)) { cp.cursor=old; cp.append=append; }
            return 1;
        }
    }
    int remove_fx=0;
    if (cp.page==CP_CHAIN || cp.page==CP_RHYTHM) {
        if (CP_PRESS(B_EDIT)) {
            cp.timing=0;
            pin_edit.held=1;
            pin_edit.used=0;
            pin_edit.start=fm1_ms;
            pin_edit.kind=cp.page==CP_RHYTHM ? PIN_HITS :
                r->ops[cp.slot].type==CP_REV ? PIN_ON : PIN_AMOUNT;
            cp.notice[0]=0;
        }
        /* PRESETS changes the view. Moving a slot is an explicit edit. */
        if (cp.page==CP_CHAIN && preset) {
            if (pin_edit.held) {
                int old=cp.slot;
                pin_edit.used=1;
                cp_copy_row(&cp_work,p,cp.lane);
                cp_move_fx(&cp_work.row,preset);
                if (!cp_commit(p,cp.cursor,cp.append,cp.lane,cp.slot)) cp.slot=old;
                else cp_notice("FX MOVED");
            } else {
                cp.overview=preset>0 && cp_count(r);
                cp.more=cp.notice[0]=0;
            }
            return 1;
        }
        if (pin_edit.held) {
            int parameter=cp.page==CP_RHYTHM ? preset : sel;
            if (CP_DOWN(B_EDIT) || parameter || k[0] || k[1] || k[2] || k[3]) {
                cp_assign(p,k,parameter);
                return 1;
            }
            pin_edit.held=0;
            remove_fx=cp.page==CP_CHAIN && !pin_edit.used && fm1_ms-pin_edit.start<450;
        }
    } else pin_edit.held=0;
    /* ADD has a signed base and an independent pattern of offsets. */
    if (cp.page==CP_CHAIN && !cp.more && r->ops[cp.slot].type==CP_ADD && CP_PRESS(B_LFO)) {
        if (!mod) {
            cp_copy_row(&cp_work,p,cp.lane);
            mx_bank *bank=&cp_work.motion;
            if (bank->used==MX_SLOTS) { cp_notice("6 MODS FULL"); return 1; }
            cp_work.row.ops[cp.slot].sweep=MX_FIRST+bank->used;
            bank->src[bank->used++]=(mx_src){.shape=MX_PAT,.hi=2*CP_ZERO,.time=3,
                .size=2,.data={MX_SPLIT,CP_ZERO}};
            if (!cp_commit(p,cp.cursor,cp.append,cp.lane,cp.slot)) return 1;
        }
        mx_ui=(mx_cursor){.on=1};
        cp.overview=cp.notice[0]=0;
        return 1;
    }
    int wave_tap=0;
    if (cp.page!=CP_CHAIN || cp.more || (!cp_motion(r->ops[cp.slot].type) && r->ops[cp.slot].type!=CP_DUCK && r->ops[cp.slot].type!=CP_VIB)) wave_hold=0;
    else if (CP_PRESS(B_LFO)) wave_hold=1;
    if (wave_hold && !(fm1_in.buttons & (1u<<panel.btn[B_LFO]))) {
        cp.touch=0;
        int accent_keys=wave_hold==3;
        wave_tap=wave_hold==1;
        wave_hold=0;
        if (!accent_keys && mod && mod->shape==MX_PAT) {
            mx_ui=(mx_cursor){.on=1};
            cp.overview=cp.notice[0]=0;
            return 1;
        }
    }
    /* ENV opens one extra row of shortcuts. A pick returns to the
     * normal 16 white keys, so there is no hidden bank to remember. */
    if (cp.page == CP_CHAIN && CP_PRESS(B_ENV)) {
        cp.more ^= 1;
        cp.overview = cp.notice[0] = 0;
        return 1;
    }
    if (cp.page != CP_CHAIN || pressed || sel || preset || k[0] || k[1] || k[2] || k[3]) cp.more = 0;
    if (cp.page != CP_CHAIN || !cp_count(r) || notes || k[0] || k[1] || k[2] || k[3]) cp.overview = 0;
    else if (cp.overview && cp.slot>=cp_count(r)) cp.slot=cp_count(r)-1;
    if (cp.page == CP_LIST && save != BT_HOLD) return 1;
    if (detail) {
        cp.notice[0]=cp.touch=0;
        cp_zoom_version=p->version;
        const cp_cell *cells=p->cells+r->start;
        if (!p->drum && !zoom.depth && cp.cursor<r->len && arp_rest(cells+cp.cursor)) {
            if (!zoom.end) {
                cp.cursor=zoom.lo=arp_start(cells,r->len,cp.cursor);
                zoom.end=arp_next(cells,r->len,cp.cursor);
                cp.append=0;
            }
        } else cp_zoom_in(p,r);
        return 1;
    }
    if (!wave_tap && !remove_fx && save != BT_HOLD && !notes && !sel && !preset && !k[0] && !k[1] && !k[2] && !k[3] &&
        !(cp.page==CP_RHYTHM && r->gen==GEN_STRUCT && CP_PRESS(B_LFO)) &&
        !(cp.page == CP_CHAIN && CP_PRESS(B_LFO)) && !CP_PRESS(B_REC) && !CP_PRESS(B_EDIT) && !CP_PRESS(B_OCTDN) && !CP_PRESS(B_OCTUP)) return 1;
    cp_zoom before=zoom;
    uint16_t cursor = cp.cursor;
    uint8_t append = cp.append, slot = cp.slot;
    cp_copy_row(&cp_work, p,cp.lane);
    r = &cp_work.row;
    if (save == BT_HOLD) {
        if (cp.can_undo) {
            zoom.depth=zoom.end=0;
            sp_error err;
            if (spt_try_load(song.sel,cp_undo,str_len(cp_undo),&err,1)) {
                cp_notice(err.msg);
                return 1;
            }
            cp_write(p,-1,0);
            memcpy(cp_undo,cp_text,cp_size+1);
            for (int j=0;j<NLANE;j++)
                if (cp_pos[song.sel][j].version==p->version)
                    cp_pos[song.sel][j].version=spt_sw_ver[song.sel];
            cp.undo_version=spt_sw_ver[song.sel];
            cp.cursor = cp.undo_cursor;
            cp.append = cp.undo_append;
            cp.undo_append=append;
            cp.undo_cursor=cursor;
            cp_notice("UNDO");
            return 1;
        } else cp_notice("NO EDIT TO UNDO");
    } else if (cp.page == CP_NOTES) {
        int dir = !!CP_PRESS(B_OCTUP) - !!CP_PRESS(B_OCTDN);
        if (dir && p->drum && !zoom.depth) cp_page_move(r,dir);
        else sel+=dir*ARP_VISIBLE;
        if (zoom.depth)
            cp_sub_edit(r,p->drum,notes,sel,preset,k,CP_PRESS(B_REC),CP_PRESS(B_EDIT));
        else cp_notes(r, p->drum, notes, sel, preset, k, CP_PRESS(B_REC), CP_PRESS(B_EDIT));
    } else if (cp.page == CP_RHYTHM) {
        int mode=!!CP_PRESS(B_OCTUP)-!!CP_PRESS(B_OCTDN);
        if (p->drum && !r->len && (k[0] > 0 || mode)) {
            /* Generate directly from a single sustained drum hit. */
            cp_resize(r, 1);
            cp_work.cells[0].note = DRUM_LANE_NOTE[cp.lane] + 1;
        }
        if (r->len) {
            if (CP_PRESS(B_LFO) && r->gen==GEN_STRUCT) r->gate_off^=1;
            else if (mode) {
                do { r->gen=(r->gen+mode+GEN_COUNT)%GEN_COUNT; } while (!gen_allowed(r->gen,p->drum));
                memcpy(r->knob,gen_start[r->gen],4);
                r->mask=r->gen==GEN_STRUCT ? gen_masks[0] : 0;
                r->gate_off=cp.touch=0;
            } else if (r->gen==GEN_STRUCT) {
                cp_rhythm(r,k);
                if (CP_PRESS(B_REC)) r->mask=gen_masks[r->knob[0]];
                for (int j=0;j<27;j++) if ((notes&(1u<<j)) && !key_black(j) && key_place(j)<r->knob[2])
                    r->mask^=gen_bit(r,key_place(j));
            } else if (r->gen && CP_PRESS(B_REC)) {
                if (!gen_print(r)) return 1;
            } else cp_rhythm(r, k);
        } else cp_notice(p->drum ? "K1  GENERATE HITS" : "ENTER NOTES FIRST");
    } else if (!r->len) {
        cp_notice("ENTER NOTES FIRST");
    } else {
        int jump = !!CP_PRESS(B_OCTUP) - !!CP_PRESS(B_OCTDN);
        if (jump) cp_change(&cp.slot, jump * (cp.overview ? 4 : CP_VISIBLE), 0, cp_count(r) ? cp_count(r)-1 : 0);
        if (wave_hold) {
            cp_op *o=&r->ops[cp.slot];
            if (notes && o->type==CP_ACCENT) {
                wave_hold=3;
                mx_accent(o,notes);
            } else if (k[0] || k[1] || k[2] || k[3]) {
                wave_hold=2;
                if (o->type==CP_VIB) {
                    cp_change(&o->amount,k[1],0,100);
                    cp_change(&o->release,k[3],0,7);
                } else if (o->type==CP_DUCK) {
                    int from=clamp(o->source/(NLANE+1)+k[0],0,NTRK-1);
                    int key=drum_track(&trk[from]) ? clamp(o->source%(NLANE+1)+k[1],0,NLANE) : 0;
                    o->source=from*(NLANE+1)+key;
                    cp_change(&o->amount,k[2],0,100);
                    cp_change(&o->release,k[3],0,7);
                } else mx_turn(o,k);
            }
        } else cp_chain(r, k, notes, remove_fx, CP_PRESS(B_REC), sel, p->drum);
        if (notes) cp.more = 0;
        cp_op *o = &r->ops[cp.slot];
        if (wave_tap && cp_motion(o->type)) {
            if (o->sweep>=MX_FIRST && cp_work.motion.src[o->sweep-MX_FIRST].shape==MX_SIN)
                cp_work.motion.src[o->sweep-MX_FIRST].shape=MX_COS;
            else o->sweep=!o->sweep ? 26 : o->sweep>=2 && o->sweep<62 ? o->sweep+60 : 0;
        }
    }
    if (!cp_commit(p, cursor, append,cp.lane,cp.slot)) {
        zoom=before;
        cp.slot = slot;
        cp.cursor = cursor;
        cp.append = append;
    } else if (cp.page == CP_NOTES && !song.playing && !transport_req) {
        /* Only audition an accepted edit or a move onto an existing note.
         * Melodic key presses already sound through keyboard_block. */
        const cp_cell *c = cp.cursor < r->len ? &cp_work.cells[cp.cursor] : 0;
        if (zoom.depth) c=cp_child(&cp_work);
        int moved = cp.cursor != cursor || (zoom.depth && sel);
        int changed = p->version != spt_sw_ver[song.sel];
        int mode=hm_mode(song.sel);
        if (save == BT_HOLD || CP_PRESS(B_REC) || CP_PRESS(B_EDIT) || (notes && !p->drum && !mode))
            preview_req = 0;
        else if (moved || changed || (notes && mode)) {
            uint8_t note = c ? (preset && c->alt ? c->alt : c->note) : 0;
            cp.preview_cell = cp.cursor + 1;
            if (mode && note && !cp_muted(song.sel,cp.lane)) {
                int beat=cp_source_beat(r);
                hm_audition(hm_at_beat((uint32_t)beat),mode,note-61);
            } else preview_req = note && !cp_muted(song.sel, cp.lane) ? (song.sel << 8) | note : 0;
        }
    }
    cp_zoom_version=spt_sw_ver[song.sel];
    return 1;
}
#undef CP_PRESS
#undef CP_DOWN

/* The LEDs and FX timeline use the open gate. Ignore stale cell indices
 * while a new compilation is waiting for its first window. */
typedef struct { uint16_t cell; uint8_t note; } cp_gate;  /* both one-based */
static cp_gate cp_sounding(const cp_track *p)
{
    int lane = cp.lane;
    uint32_t t = song.sel;
    if (cp_muted(t, lane)) return (cp_gate){0};
    if (song.playing) {
        uint32_t n = spt_nq[t];
        for (uint32_t i = 0; i < n && i < SPT_OFFS; i++) {
            const spt_off *o = &spt_offq[t][i];
            if (p->drum && o->note != DRUM_LANE_NOTE[lane]) continue;
            return (cp_gate){spt_pver[t] == p->version ? o->cell : 0, o->note + 1};
        }
    } else {
        uint16_t on = preview_on;
        if (on && (on >> 8) == t && (!p->drum || (on & 255) == DRUM_LANE_NOTE[lane] + 1))
            return (cp_gate){cp.preview_cell, on & 255};
    }
    return (cp_gate){0};
}

/* Show the other drums playing alongside the selected pattern. */
static uint32_t cp_kit_playing(void)
{
    uint32_t t = song.sel, mask = 0, n = spt_nq[t];
    if (!song.playing || TSEL->p[P_MUTE]) return 0;
    for (uint32_t i = 0; i < n && i < SPT_OFFS; i++)
        mask |= 1u << drum_lane(spt_offq[t][i].note);
    return mask & ~(drum_mute[t] | drum_solo_mask);
}

static uint32_t cp_leds(uint32_t *mid)
{
    if (cp.page==CP_MIX) {
        uint32_t keys=0;
        for (int j=0;j<27;j++) if (key_black(j)) {
            unsigned t=key_place(j);
            if (t<NTRK && !trk[t].p[P_MUTE] && (!perf_solo || (perf_solo & (1u<<t)))) keys|=1u<<j;
        }
        return keys;
    }
    if (nav.held && !cp.page) return fm1_in.notes;
    cp_track *p = cp_get(song.sel);
    cp_row *r = &p->row[cp.lane];
    uint32_t mask = 0, j, drums = p->drum ? cp_kit_playing() : 0;
    cp_gate gate = cp_sounding(p);
    if (cp.page==CP_HARMONY) return fm1_in.notes | pitch_led(TSEL,60+harmony.tonic);
    if (cp.page == CP_NOTES && !p->drum)
        return fm1_in.notes | (gate.note ? pitch_led(TSEL, gate.note - 1) : 0);
    for (j = 0; j < 27; j++) {
        uint32_t i = key_place(j);
        if (key_black(j)) {
            if (cp.page==CP_CHAIN && !p->drum && i<CP_NOPS-CP_ADD && r->ops[cp.slot].type==CP_ADD+i) mask |= 1u<<j;
            if (p->drum && i < NLANE) {
                if (i == cp.lane || (drums & (1u << i))) mask |= 1u << j;
                else if (p->row[i].len && !cp_muted(song.sel, i)) *mid |= 1u << j;
            }
            continue;
        }
        if (cp.page==CP_RHYTHM && r->gen==GEN_STRUCT && i<gen_steps(r) && gen_hit(r,i)) mask |= 1u<<j;
        if (cp.page == CP_NOTES && p->drum && cp_base() + i < r->len && p->cells[r->start + cp_base() + i].note) {
            if (song.playing && gate.cell != cp_base() + i + 1) *mid |= 1u << j;
            else mask |= 1u << j;
        }
        if (cp.page == CP_CHAIN) {
            if (cp.more) i += CP_CRUSH-1;
            for (int f = 0; f < CP_OPS; f++)
                if (r->ops[f].type == i+1 && !r->ops[f].bypass) *mid |= 1u << j;
            if (i+1 == r->ops[cp.slot].type) mask |= 1u << j;
        }
    }
    return mask | fm1_in.notes;
}

/* Each view fits the fixed LCD in strips no higher than 124 pixels.
 * A part badge and the same four knob positions anchor the layout. */
static const char *cp_message(void)
{
    return cp.notice[0] && fm1_ms-cp.notice_at < 1700 ? cp.notice : spt_msg[song.sel];
}
static void cp_ratio(char *b, int a, int n)
{
    fmt_int(b,a);
    str_cpy(b+str_len(b)," / ",4);
    fmt_int(b+str_len(b),n);
}
static const char *cp_state(void)
{
    return cp_muted(song.sel,cp.lane) ? "MUTED" : perf_solo ? "SOLO" :
           song.playing ? "LIVE" : "READY";
}
static void cp_head(const cp_track *p, const char *title)
{
    char b[16] = {'T',(char)('1'+song.sel),0};
    cv_rrect(8,6,26,17,3,T_THEME,T_BG);
    cv_text_in(8,7,26,&AF_S,b,T_INK,T_THEME);
    sound_name(TSEL,b);
    const char *name = !p->drum || cp.page == CP_LIST ? b :
        cp.lane == 3 ? "CLOSED HAT" : cp.lane == 4 ? "OPEN HAT" : drum_lane_name(TSEL,cp.lane);
    cv_free_text(40,6,&AF_M,name,T_TEXT,T_BG,180-text_w(&AF_S,title));
    cv_text_r(232,7,&AF_S,title,T_MID,T_BG);
    cv_rect(8,29,224,1,T_LINE);
}
static int cp_hot(void)
{
    return fm1_ms-cp.touch_at < 750 ? (int)cp.touch-1 : -1;
}
static void cp_knob(int k, const char *title, const char *value, int num)
{
    char b[12];
    int x = 6+k*58, hot = k == cp_hot();
    uint16_t bg = hot ? T_THEME : T_BG;
    if (!value) {
        fmt_int(b,num);
        value = b;
    }
    if (hot) cv_rrect(x,2,54,45,5,bg,T_BG);
    cv_text_in(x,6,54,&AF_S,title,hot ? T_INK : T_MID,bg);
    cv_text_in(x,24,54,text_w(&AF_M,value) > 50 ? &AF_S : &AF_M,value,
               hot ? T_INK : (cp.page == CP_CHAIN ? k == 1 : k == 0) ? T_THEME : T_TEXT,bg);
}

#include "ui_harmony_draw.c"

/* Left-to-right order matches the eight drum selector keys. */
static void cp_kit_strip(const cp_track *p, int y)
{
    for (int l = 0; l < NLANE; l++) {
        int x = 5 + (l%4)*58, top = y + (l/4)*19, sel = l == cp.lane;
        char key[2] = {(char)('1'+l),0};
        const char *name = l == 3 ? "C.HAT" : l == 4 ? "O.HAT" : drum_lane_name(TSEL,l);
        uint16_t bg = sel ? T_SEL : T_SURF;
        uint16_t fg = sel ? T_INK : p->row[l].len ? T_TEXT : T_MID;
        cv_rrect(x,top,56,17,3,bg,T_BG);
        cv_text_on(x+3,top+1,&AF_S,key,sel ? T_INK : T_THEME,bg);
        cv_text_in(x+11,top+1,44,&AF_S,name,fg,bg);
        if (cp_muted(song.sel,l)) cv_rect(x+3,top+8,50,1,fg);
    }
}

static void cp_list(void)
{
    /* The hardware caches one track. Finish each strip before decoding
     * another row and reselect the active part for its drum selectors. */
    for (int t = 0; t < NTRK; t++) {
        cp_track *p = cp_get(t);
        const cp_row *r = p->row;
        int sel = (int)song.sel == t;
        char b[16] = {'T',(char)('1'+t),0};
        uint16_t bg = sel ? T_TINT : T_SURF;
        cv_begin(240,17,T_BG);
        cv_rrect(6,0,228,16,3,bg,T_BG);
        cv_text_on(11,0,&AF_S,b,sel ? T_THEME : T_MID,bg);
        if (sel) cv_rect(6,1,2,14,T_THEME);
        sound_name(&trk[t],b);
        cv_free_text(35,0,&AF_S,p->drum ? "DRUMS" : b,sel ? T_THEME : T_TEXT,bg,83);
        if (trk[t].p[P_MUTE]) cv_text_on(119,0,&AF_S,"M",T_ACCENT,bg);
        if (hm_mode(t)) {
            cv_text_r(228,0,&AF_S,hm_modes[hm_mode(t)],T_THEME,bg);
        } else if (!p->used) {
            cv_text_r(228,0,&AF_S,"EMPTY",T_MID,bg);
        } else {
            int n = p->drum ? NLANE : r->len < CP_PAGE ? r->len : CP_PAGE;
            for (int j = 0; j < n; j++) {
                int a = j*r->len/n, end = (j+1)*r->len/n;
                int h = 2;
                if (p->drum) h = !p->row[j].len ? 2 : cp_muted(t,j) ? 5 : 12;
                else for (int i = a; i < end; i++) {
                    int note = p->cells[r->start+i].note;
                    if (note) { h = clamp(7+(note-61)/3,4,12); break; }
                }
                int x = j*96/n;
                cv_rect(134+x,14-h,(j+1)*96/n-x-2,h,h==2 ? T_DIM : T_THEME);
            }
        }
        cv_blit(0,48+t*17);
    }
    const cp_track *p = cp_get(song.sel);
    cv_begin(240,42,T_BG);
    if (p->drum) cp_kit_strip(p,1);
    else cv_text_in(0,12,240,&AF_S,
                    "ALGO  PART    PRESETS  SOUND",T_MID,T_BG);
    cv_blit(0,150);
}
static void cp_fx_tile(const cp_op *o, int x, int y, int hot)
{
    uint16_t bg = hot ? T_SEL : T_SURF;
    if (!o->type) {
        cv_rect(x+25,y+7,5,2,T_LINE);
        return;
    }
    uint16_t fg = hot ? T_INK : o->bypass ? T_MID : T_TEXT;
    cv_rrect(x,y,55,16,3,bg,T_BG);
    cv_text_in(x,y,55,&AF_S,cp_op_name[o->type],fg,bg);
    if (o->bypass) cv_rect(x+4,y+8,47,1,fg);
    else if (o->every > 1)
        cv_rect(x+4,y+14,47*o->length/o->every,1,hot ? T_INK : T_ACCENT);
}
/* The same order as the list. Empty positions remain visible so that
 * one vertical jump always corresponds to four slots. */
static void cp_stack_map(const cp_row *r)
{
    for (int pass = 0; pass < 2; pass++) {
        cv_begin(240,72,T_BG);
        for (int j = 0; j < 16; j++) {
            int i = j+pass*16, x = 5+j%4*58, y = 1+j/4*18, hot = i == cp.slot;
            const cp_op *o = &r->ops[i];
            cp_fx_tile(o,x,y,hot);
        }
        cv_blit(0,48+72*pass);
    }
}

/* The empty stack and its + slot show the white key map. */
static void cp_stack_keys(int drum)
{
    char b[16];
    for (int pass = 0; pass < 2; pass++) {
        cv_begin(240,72,T_BG);
        /* The legend uses four 18 px lines per strip. */
        for (int j = 0; j < 8; j++) {
            int k = (j%4) + pass*4 + (j/4)*8 + 1;
            int x = 8 + (j/4)*116, y = 1 + j%4*18;
            if (cp.more && k>CP_NOPS-CP_CRUSH) continue;
            fmt_int(b,k);
            if (cp.more) k += CP_CRUSH-1;
            cv_rrect(x,y,24,16,3,T_TINT,T_BG);
            cv_text_in(x,y,24,&AF_S,b,T_THEME,T_TINT);
            cv_text(x+31,y,&AF_S,cp_op_name[k],cp_allowed(k,drum) ? T_TEXT : T_DIM);

        }
        cv_blit(0,48+pass*72);
    }
}

#include "ui_wrap_draw.c"
#include "ui_fx_scope.c"

static void cp_assign_view(const cp_track *p)
{
    int key=cp_pin_target(p);
    cv_begin(240,118,T_BG);
    cp_head(p,"HOME KNOBS");
    int seq=cp.page==CP_RHYTHM;
    const char *target=seq ? gen_names[p->row[cp.lane].gen] : key>0 ? cp_pin_label(p,key) : "SELECT";
    cv_text(8,38,&AF_S,target,T_THEME);
    cv_text_r(232,37,&AF_M,key<0 ? "EMPTY" : pin_edit.kind>=PIN_HITS ? cp_pin_label(p,key) : pin_names[pin_edit.kind],T_ACCENT,T_BG);
    cv_text(8,66,&AF_S,seq ? "PRESETS  PARAMETER" : "SELECT  PARAMETER",T_MID);
    cv_free_text(8,90,&AF_S,*cp_message() ? cp_message() : "TURN A HOME KNOB",T_TEXT,T_BG,224);
    cv_blit(0,0);
    cv_begin(240,122,T_BG);
    for (int i=0;i<4;i++) {
        int n=p->pins.key[i],x=7+i%2*116,y=2+i/2*58;
        uint16_t bg=n && n==key ? T_THEME : T_SURF;
        char b[]="K1";
        b[1]+=i;
        cv_rrect(x,y,110,52,5,bg,T_BG);
        cv_text(x+6,y+5,&AF_S,b,bg==T_THEME ? T_INK : T_THEME);
        cv_text_r(x+104,y+4,&AF_M,cp_pin_label(p,n),bg==T_THEME ? T_INK : T_TEXT,bg);
        if (n) {
            if (p->drum) cv_text(x+6,y+28,&AF_S,drum_lane_name(TSEL,pin_lane(n)),bg==T_THEME ? T_INK : T_MID);
            if (pin_kind(n)<PIN_HITS) cv_text_r(x+104,y+28,&AF_S,pin_names[pin_kind(n)],bg==T_THEME ? T_INK : T_MID,bg);
        }
    }
    cv_blit(0,118);
}

static void cp_clear_prompt(const cp_track *p)
{
    int y = cp.page == CP_LIST ? 192 : 190;
    const char *question = cp.page == CP_NOTES ? "CLEAR THIS DRUM LANE?" :
                           p->drum ? "CLEAR ALL DRUM LANES?" : "CLEAR THIS PATTERN?";
    cv_begin(240,240-y,T_BG);
    cv_rect(8,0,224,1,T_LINE);
    cv_text_in(0,6,240,&AF_S,question,T_ACCENT,T_BG);
    cv_text_in(0,26,240,&AF_S,"OCT-  CANCEL    OCT+  CLEAR",T_TEXT,T_BG);
    cv_blit(0,y);
}

#include "ui_arp.c"
static void cp_notes_view(cp_track *p, const cp_row *r)
{
    const cp_cell empty = {0};
    cp_cell *cells=p->cells+r->start;
    int cursor=cp.cursor,len=r->len;
    if (p->version!=cp_zoom_version) zoom.depth=zoom.end=0;
    if (zoom.depth) {
        cp_cell *parent=cursor<len ? cp_parent(cells+cursor,&p->groups) : 0;
        cp_group *g=parent && parent->group ? &p->groups.data[parent->group-1] : 0;
        cells=g ? g->cells : parent;
        len=g ? g->len : parent && zoom.first;
        cursor=zoom.at[zoom.depth-1];
    }
    const cp_cell *c = cursor < len ? cells+cursor : &empty;
    arp_roll(p,r,cells,len,cursor,c);
}

/* One tile per written position through 32. Repeat, weight and the
 * generator affect playback, never the number of cells in this map. */
static void cp_phrase_map(const cp_track *p,const cp_row *r,int lane,int y)
{
    int len=r->len, rows=len>16 ? 2 : 1, bins=clamp(len,1,32);
    int cols=rows==2 ? 16 : bins, h=54/rows;
    int current=cp.page==CP_RHYTHM && r->gen!=GEN_RIB ? cp_sounding(p).cell-1 : -1;
    for (int i=0;i<bins;i++) {
        int col=i%cols,x=8+224*col/cols,w=224*(col+1)/cols-(x-8)-2;
        int top=y+(i/cols)*h, on=0, a=i*len/bins, b=(i+1)*len/bins;
        for (int j=a;j<b;j++) on|=!arp_rest(p->cells+r->start+j);
        int live=current>=a && current<b;
        uint16_t ink=live ? T_ACCENT : cp_muted(song.sel,lane) ? T_DIM : T_THEME;
        cv_rect(x,top,w,h-3,col%4 ? T_SURF : T_GRID);
        if (on) cv_rect(x+1,top+4,w-2,h-11,ink);
        else cv_rect(x+w/2-2,top+h/2-2,4,2,T_DIM);
        if (live) cv_rect(x,top+h-3,w,2,T_ACCENT);
    }
}
static void cp_phrase_info(const cp_track *p,const cp_row *r,int x,int y,int w)
{
    char b[24];
    if (r->gen==GEN_RIB) {
        str_cpy(b,"ARP ",5);
        fmt_int(b+4,r->len);
    } else {
        int rests=0;
        for (int i=0;i<r->len;i++) rests+=arp_rest(p->cells+r->start+i);
        fmt_int(b,rests);
        str_cpy(b+str_len(b),rests==1 ? " REST" : " RESTS",7);
    }
    cv_text_in(x,y,w,&AF_S,b,T_THEME,T_BG);
}

static void cp_rhythm_view(const cp_track *p, const cp_row *r)
{
    bits_t bits;
    int steps=r->gen ? gen_steps(r) : r->steps, hits=r->hits;
    if (r->gen) {
        hits=0;
        for (int i=0;i<steps;i++) hits+=gen_hit(r,i);
    } else bjorklund(r->hits,r->steps,&bits);
    int bars = cp_cycles(r);
    unsigned period = 4*bars;
    unsigned ph = ((spt_win/SPT_WINS % period)*3584 + pfx_phase) << r->rate;
    if (r->gen==GEN_STRUCT) { period=4; ph=pfx_phase*4; }
    int current = song.playing && hits ? (int)((ph % (period*3584))*steps / (period*3584)) : -1;
    char b[24];
    cv_begin(240,68,T_BG);
    cp_head(p,cp.timing ? "SEQ TIMING" : gen_names[r->gen]);
    const char *msg = cp_message();
    if (*msg) cv_free_text(8,37,&AF_S,msg,T_ACCENT,T_BG,224);
    else {
        str_cpy(b,"ARP  ",sizeof b);
        fmt_int(b+5,r->len);
        cv_text(8,36,&AF_S,b,T_TEXT);
        str_cpy(b,r->cycles ? "BARS  " : "AUTO  ",sizeof b);
        fmt_int(b+6,bars);
        cv_text_in(78,36,84,&AF_S,b,T_THEME,T_BG);
        cv_text_r(232,36,&AF_S,cp_state(),song.playing ? T_ACCENT : T_MID,T_BG);
    }
    for (int i = 0; i < 16; i++)
        cv_rect(8+14*i,58,12,4,song.playing && i == (int)(spt_win&15) ? T_ACCENT : i%4 ? T_LINE : T_DIM);
    cv_blit(0,0);
    cv_begin(240,122,T_BG);
    if (cp.timing) {
        cv_text(8,4,&AF_S,"ARP POSITIONS",T_TEXT);
        if (r->gen==GEN_RIB) {
            str_cpy(b,"RIB ",5);
            fmt_int(b+4,gen_steps(r));
            cv_text_r(232,4,&AF_S,b,T_ACCENT,T_BG);
        } else cp_phrase_info(p,r,148,4,84);
        cp_phrase_map(p,r,cp.lane,31);
        cv_text(8,94,&AF_S,"K1  RESIZE",T_MID);
        cv_text_r(232,94,&AF_S,"K2  DURATION",T_THEME,T_BG);
    } else if (r->gen==GEN_STRUCT) {
        cv_text(8,4,&AF_S,"WHITE KEYS  TOGGLE",T_TEXT);
        cv_text_r(232,4,&AF_S,r->gate_off ? "BYPASS" : "ON",T_ACCENT,T_BG);
        for (int i=0;i<16;i++) {
            int x=8+i%8*28,y=26+i/8*29,on=i<steps && gen_hit(r,i);
            uint16_t bg=on ? T_THEME : T_SURF;
            cv_rrect(x,y,25,24,3,bg,T_BG);
            fmt_int(b,i+1);
            cv_text_in(x,y+4,25,&AF_S,i<steps ? b : "-",on ? T_INK : T_DIM,bg);
            if (i==current) cv_rect(x,y+24,25,2,T_ACCENT);
        }
        cv_text(8,94,&AF_S,"REC  RESET",T_MID);
        cv_text_r(232,94,&AF_S,r->gate_off ? "LFO  ENABLE" : "LFO  BYPASS",T_THEME,T_BG);
    } else if (steps <= 32) {
        for (int i = 0; i < steps; i++) {
            unsigned angle = ((i*65536u)/steps)<<16;
            int x = sine_i(angle), y = -sine_i(angle + 0x40000000u);
            int on = r->gen ? gen_hit(r,i) : hits && bit(&bits,(i+steps-r->rot)%steps);
            int radius = i == current ? 5 : on ? 4 : 2;
            if (i == current) cv_line(62,60,62+x*47/32768,60+y*47/32768,T_ACCENT);
            cv_rect(62+x*49/32768-radius,60+y*49/32768-radius,radius*2,radius*2,
                    i == current ? T_ACCENT : on ? T_THEME : T_DIM);
        }
        cv_rect(60,58,4,4,T_THEME);
        cv_text(130,12,&AF_S,"OCT +/-  MODE",T_MID);
        fmt_int(b,hits);
        cv_text(130,29,&AF_L,hits ? b : "OFF",T_ACCENT);
        fmt_int(b,steps);
        str_cpy(b+str_len(b),r->gen ? " STEPS" : " DIVS",7);
        cv_text(130,65,&AF_M,b,T_TEXT);
        cv_text(130,90,&AF_S,"PRESETS  >",T_THEME);
    } else {
        int rows = (steps+31)/32, cols = (steps+rows-1)/rows;
        int w = 224/cols, h = 108/rows;
        for (int i = 0; i < steps; i++) {
            int on = r->gen ? gen_hit(r,i) : hits && bit(&bits,(i+steps-r->rot)%steps);
            int height = on ? h*3/4 : h/8+1;
            cv_rect((240-cols*w)/2+i%cols*w,6+i/cols*h+(h-height)/2,w-2,height,
                    i == current ? T_ACCENT : on ? T_THEME : T_DIM);
        }
    }
    cv_blit(0,68);
    cv_begin(240,50,T_BG);
    if (cp.timing) {
        cp_knob(0,"ARP LEN",0,r->len);
        cp_knob(1,"BARS",r->cycles ? 0 : "AUTO",r->cycles);
    } else if (r->gen) {
        for (int k=0;k<4;k++) cp_knob(k,gen_labels[r->gen][k],gen_label(r,k),gen_value(r,k,r->knob[k]));
    } else {
        cp_knob(0,"HITS",hits ? 0 : "OFF",hits);
        cp_knob(1,"DIVS",0,steps);
        cp_knob(2,"ROTATE",0,r->rot);
        cp_knob(3,"RATE",cp_rates[r->rate],0);
    }
    cv_blit(0,190);
}

static void cp_browser(const cp_track *p, const cp_row *r)
{
    int list = cp.page == CP_LIST, n = cp_count(r);
    char b[24];
    cv_begin(240,48,T_BG);
    cp_head(p,list ? "INSTRUMENTS" : cp.overview ? "FX STACK" : cp.more ? "MORE FX" : "ADD FX");
    const char *msg = cp_message();
    if (*msg) cv_free_text(8,31,&AF_S,msg,T_ACCENT,T_BG,224);
    else {
        const cp_op *o = &r->ops[cp.slot];
        if (cp.overview) cp_ratio(b,cp.slot+1,n);
        cv_text(8,31,&AF_S,list ? ENGINES[TSEL->eng_req]->name : cp.overview ? b :
                r->len ? "WHITE KEYS" : "NO NOTES",T_THEME);
        cv_text_r(232,31,&AF_S,!cp.overview ? cp_state() : o->bypass ? "BYPASSED" :
                  !song.playing ? "ENABLED" : (spt_win>>4)%o->every < o->length ? "LIVE" : "WAITING",
                  T_ACCENT,T_BG);
    }
    cv_blit(0,0);
    if (list) cp_list();
    else if (cp.overview) cp_stack_map(r);
    else cp_stack_keys(p->drum);
    if (cp.clear) { cp_clear_prompt(p); return; }
    cv_begin(240,48,T_BG);
    cv_rect(8,0,224,1,T_LINE);
    if (list && !p->drum) {
        const char *engine=ENGINES[TSEL->eng_req]->name;
        cp_knob(0,"ENGINE",text_w(&AF_S,engine)>50 ? "K1" : engine,0);
        cp_knob(1,"FOLLOW",hm_modes[hm_mode(song.sel)],0);
        cp_knob(2,"OCT",0,harmony.link[song.sel].oct);
        cp_knob(3,"VOICE",N_VOICE[TSEL->p[P_VOICE]],0);
        cv_blit(0,192);
        return;
    }
    const char *a = list ? p->drum ? "BLACK 1-8  DRUM    ARP  HITS" : "ARP  NOTES    SEQ  RHYTHM" :
                    cp.overview ? "SELECT  FX    OCT-/+  ROW" :
                    !r->len ? "ARP  ENTER NOTES FIRST" : p->drum ? "TAP A WHITE KEY TO ADD" :
                    "B1 ADD  B2 UNI  B3 VIB  B4 PITCH";
    const char *z = list ? p->drum ? "EDIT  CLEAR KIT    REC  MUTE" : "ALGO  PART   REC  MUTE   FX  SOLO" :
                    cp.overview ? "EDIT + PRESETS  MOVE" : cp.more ? "ENV  BACK" : p->drum ? "ENV  MORE FX    K1  TYPE" : "WHITE  ADD    ENV  MORE FX";
    cv_text_in(0,6,240,&AF_S,a,T_TEXT,T_BG);
    cv_text_in(0,26,240,&AF_S,z,T_MID,T_BG);
    cv_blit(0,192);
}

/* Each fader shows the stored level. No playhead, meters or pattern
 * decoding here. Split at the canvas boundary on the hardware. */
static void cp_mix_view(void)
{
    char b[16];
    int clock=clamp(song.g[G_CLOCK],0,GP[G_CLOCK].max);
    cv_begin(240,36,T_BG);
    cv_rrect(7,8,35,18,3,T_THEME,T_BG);
    cv_text_in(7,9,35,&AF_S,"GLO",T_INK,T_THEME);
    cv_text_on(48,7,&AF_M,"MIXER",T_TEXT,T_BG);
    cv_text_on(100,9,&AF_S,"dB",T_MID,T_BG);
    if (!clock) {
        fmt_int(b,song.g[G_BPM]);
        cv_text_r(171,7,&AF_M,b,T_THEME,T_BG);
        cv_text_on(175,9,&AF_S,"BPM",T_MID,T_BG);
    } else cv_text_r(196,9,&AF_S,"EXT CLOCK",T_MID,T_BG);
    cv_text_r(233,9,&AF_S,N_CLOCK[clock],T_THEME,T_BG);
    cv_blit(0,0);
    cv_begin(240,112,T_BG);
    for (int t=0;t<NTRK;t++) {
        const track_t *track=&trk[t];
        int level=clamp(track->p[P_LEVEL],0,TP[P_LEVEL].max);
        int selected=t==(int)song.sel, hot=cp_hot()==t;
        int quiet=track->p[P_MUTE] || (perf_solo && !(perf_solo & (1u<<t)));
        int x=3+39*t;
        uint16_t bg=selected ? T_TINT : T_SURF;
        uint16_t ink=quiet ? T_DIM : hot ? T_ACCENT : T_THEME;
        cv_rrect(x,0,37,112,5,bg,T_BG);
        char tag[3]={'T',(char)('1'+t),0};
        if (selected) cv_rrect(x+4,4,29,17,3,T_THEME,bg);
        cv_text_in(x,5,37,&AF_S,tag,selected ? T_INK : T_MID,selected ? T_THEME : bg);
        sound_name(track,b);
        const char *name=drum_track(track) ? "DRUMS" : b;
        if (name==b && text_w(&AF_S,name)>35) {
            for (int j=1;b[j];j++) if (b[j]==' ') { b[j]=0; break; }
        }
        if (text_w(&AF_S,name)>35) {
            if (name!=b) str_cpy(b,"KIT",sizeof b);
            while (text_w(&AF_S,b)>35) b[str_len(b)-1]=0;
            name=b;
        }
        if (track->p[P_MUTE]) name="MUTE";
        else if (perf_solo & (1u<<t)) name="SOLO";
        cv_text_in(x,24,37,&AF_S,name,T_TEXT,bg);
        int y=101-(level*54+TP[P_LEVEL].max/2)/TP[P_LEVEL].max;
        for (int j=0;j<7;j++) {
            int w=j%3 ? 3 : 6;
            cv_rect(x+10-w,47+j*9,w,1,T_DIM);
            cv_rect(x+27,47+j*9,w,1,T_DIM);
        }
        cv_rect(x+15,45,6,59,T_BG);
        if (level) cv_rect(x+16,y,4,104-y,ink);
        cv_rrect(x+8,y-4,22,9,2,ink,bg);
        cv_rect(x+11,y,16,1,T_INK);
    }
    cv_blit(0,36);
    cv_begin(240,92,T_BG);
    for (int t=0;t<NTRK;t++) {
        int x=3+39*t;
        int level=clamp(trk[t].p[P_LEVEL],0,TP[P_LEVEL].max);
        int muted=trk[t].p[P_MUTE], solo=perf_solo & (1u<<t);
        int quiet=muted || (perf_solo && !solo), hot=cp_hot()==t;
        int db=LEVEL_DB_X10[level];
        if (!level) str_cpy(b,"OFF",sizeof b);
        else if (db>-10 && db<10) {
            str_cpy(b,db<0 ? "-0.0" : "0.0",sizeof b);
            b[db<0 ? 3 : 2]='0'+(db<0 ? -db : db);
        } else fmt_fix(b,db,1);
        cv_text_in(x,3,37,&AF_S,b,quiet ? T_MID : hot ? T_ACCENT : T_TEXT,T_BG);
    }
    cv_text(7,23,&AF_S,"ALGO  TRACK",T_MID);
    cv_text_r(233,23,&AF_S,"PRESETS  LEVEL",T_THEME,T_BG);
    cv_rect(7,42,226,1,T_LINE);
    for (int k=0;k<4;k++) cp_home_column(k);
    cv_blit(0,148);
}

static int cp_draw(void)
{
    if (nav.held && nav.key==B_SCL+1) { hm_follow_view(); return 1; }
    if (!cp.page) return 0;
    if (cp.page==CP_MIX) {
        int mono=ux.mono;
        if (mono) palette_set(3);
        cp_mix_view();
        if (mono) palette_set(UI_GREY_INDEX);
        return 1;
    }
    cp_track *p = cp_get(song.sel);
    const cp_row *r = &p->row[cp.lane];
    /* GREY blends text with one channel. Use ICE on Strudel panels only
     * for this palette, restoring the preference even on the first frame. */
    int grey = ux.mono;
    if (grey) palette_set(3);
    const mx_src *mod=mx_get(p,&r->ops[cp.slot]);
    if (wrap.count && wrap.version==p->version && mx_ui.on && mod && mod->shape==MX_PAT)
        cp_wrap_view(p,r,mod);
    else if (mx_ui.on && mod && mod->shape==MX_PAT) mx_draw(p,&r->ops[cp.slot],mod);
    else if (pin_edit.held) cp_assign_view(p);
    else if (cp.page == CP_HARMONY) hm_view();
    else if (cp.page == CP_NOTES) cp_notes_view(p,r);
    else if (cp.page == CP_RHYTHM) cp_rhythm_view(p,r);
    else {
        int n = cp_count(r);
        if (!n || cp.page == CP_LIST) cp.overview = 0;
        cp_change(&cp.slot,0,0,n && (cp.overview || n == CP_OPS) ? n-1 : n);
        if (cp.page == CP_CHAIN && !cp.overview && !cp.more && cp.slot < n) cp_scope(p,r);
        else cp_browser(p,r);
    }
    if (grey) palette_set(UI_GREY_INDEX);
    return 1;
}

/* HOME shows the written pattern. Pack the entire phrase into at most
 * 16 columns. Each kit lane uses its own length and shares the same width. */
static void cp_home_map(const cp_track *p, int lane)
{
    if (p->row[0].gen==GEN_RIB) {
        const uint8_t *notes=gen_rib_preview(p->row);
        int steps=gen_steps(p->row);
        /* Fixed pitch axis from MIDI 51 to 74 keeps SHIFT visible. */
        for (int i=0;i<steps;i++) {
            int x=224*i/steps, w=224*(i+1)/steps-x-2;
            cv_rect(8+x,2,w,54,i%4 ? T_SURF : T_GRID);
            cv_rect(8+x,3+2*(74-notes[i]),w,5,cp_muted(song.sel,lane) ? T_DIM : T_THEME);
        }
        return;
    }
    if (!p->drum) {
        cp_phrase_map(p,p->row,lane,2);
        return;
    }
    for (int l=0;l<NLANE;l++) {
        const cp_row *r=&p->row[l];
        int n=clamp(r->len,1,32),y=7*l+2;
        uint16_t ink=cp_muted(song.sel,l) ? T_DIM : l==lane ? T_ACCENT : T_THEME;
        for (int j=0;j<n;j++) {
            int offset=224*j/n,x=8+offset,w=224*(j+1)/n-offset-2;
            cv_rect(x,y,w,5,l==lane ? T_TINT : j%4 ? T_SURF : T_GRID);
            for (int i=j*r->len/n;i<(j+1)*r->len/n;i++)
                if (p->cells[r->start+i].note) { cv_rect(x,y,w,5,ink); break; }
        }
    }
}

static void cp_home(void)
{
    int t = song.sel, lane = cp_selected_lane(t);
    const cp_track *p = cp_get(t);
    const cp_row *r = &p->row[lane];
    char b[64], name[16];
    sound_name(TSEL,name);
    int muted = cp_muted(t,lane);
    int hot = ui.hot_t && ui.hot_col < 4 && focus_value[0];
    int steps=r->gen==GEN_RIB ? gen_steps(r) : r->len;
    fmt_int(b,steps);
    const char *value = muted ? "MUTE" : r->len ? b : "EMPTY";
    const char *unit = value == b ? r->gen==GEN_RIB ? "RIB" : "ARP" : "";
    if (hot) {
        str_cpy(b,focus_value,focus_digits+1);
        value = b;
        unit = focus_value+focus_digits;
    }
    cv_begin(240,H_FOOT,T_BG);
    const char *title = hot ? focus_label : name;
    int big = large_face_has(title) && text_w(&AF_L,title) <= 107;
    cv_free_text(8,big ? -6 : 1,big ? &AF_L : &AF_M,title,T_TEXT,T_BG,108);
    int end = *unit ? 228-text_w(&AF_S,unit) : 232;
    const aafont_t *face = large_face_has(value) && text_w(&AF_L,value) <= end-118 ? &AF_L : &AF_M;
    cv_free_text(end-clamp(text_w(face,value),0,end-118),face == &AF_L ? -6 : 1,
                 face,value,hot || muted || r->len ? T_ACCENT : T_MID,T_BG,end-117);
    if (*unit) cv_text_r(232,10,&AF_S,unit,T_MID,T_BG);
    cv_rect(8,28,6,6,muted ? T_DIM : T_THEME);
    int mode=hm_mode(t);
    if (mode) {
        str_cpy(b,N_NOTE[harmony.tonic],4);
        str_cpy(b+str_len(b),"  ",3);
        str_cpy(b+str_len(b),hm_modes[mode],10);
    }
    cv_free_text(20,23,&AF_S,hot ? name : p->drum ? drum_lane_name(TSEL,lane) :
                 mode ? b : ENGINES[TSEL->eng_req]->name,T_THEME,T_BG,130);
    /* Show selection and mute independently. */
    for (int i = 0; i < NTRK; i++) {
        int x = 160+i*12;
        cv_rect(x,27,10,6,trk[i].p[P_MUTE] ? T_LINE :
                i == t ? T_THEME : T_DIM);
        if (i == t) cv_rect(x,35,10,2,T_THEME);
    }
    cv_blit(0,Y_FOOT);

    int h = graph_h();
    cv_begin(240,h,T_BG);
    if (!p->used) {
        const char *keys[] = {"ARP","SEQ","FX","SCL"};
        const char *pages[] = {p->drum ? "DRUMS" : "NOTES","RHYTHM","EFFECTS","HARMONY"};
        for (int i = 0; i < 4; i++) {
            int pitch = h/4, y = i*pitch+(pitch-18)/2;
            uint16_t bg = i ? T_SURF : T_THEME;
            cv_rrect(8,y,49,18,3,bg,T_BG);
            cv_text_in(8,y+1,49,&AF_S,keys[i],i ? T_TEXT : T_INK,bg);
            cv_text(68,y,&AF_M,pages[i],i ? T_TEXT : T_THEME);
        }
    } else {
        cp_home_map(p,lane);
        if (h == H_GRAPH) {
            fmt_int(b,cp_cycles(r));
            str_cpy(b+str_len(b),cp_cycles(r)==1 ? " BAR" : " BARS",6);
            cv_text(8,63,&AF_S,b,T_TEXT);
            if (r->gen==GEN_RIB || !r->hits) cp_phrase_info(p,r,60,63,120);
            else {
                str_cpy(b,"EUC  ",6);
                cp_ratio(b+5,r->hits,r->steps);
                cv_text_in(60,63,120,&AF_S,b,T_THEME,T_BG);
            }
            int n = cp_count(r);
            str_cpy(b,"FX  ",5);
            fmt_int(b+4,n);
            cv_text_r(232,63,&AF_S,b,T_THEME,T_BG);
            if (!n) cv_text(8,92,&AF_S,r->len ? "FX    ADD EFFECTS" : "ARP    ADD HITS",T_MID);
            for (int i = 0; i < n && i < 8; i++)
                cp_fx_tile(&r->ops[i],5+i%4*58,84+i/4*18,0);
        }
    }
    cv_blit(0,Y_GRAPH);
}

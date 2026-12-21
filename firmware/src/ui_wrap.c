/* SPDX-License-Identifier: GPL-3.0-only
 * Select a run ending at the last entry. Only the range and its modifiers
 * live across frames. The shared compiler scratch is rebuilt on acceptance. */
static int cp_wrap_fits(const cp_bank *bank,const cp_cell *c,int room)
{
    if (!c->group) return 1;
    if (!room) return 0;
    const cp_group *g=&bank->data[c->group-1];
    for (int i=0;i<g->len;i++)
        if (!cp_wrap_fits(bank,g->cells+i,room-1)) return 0;
    return 1;
}
static int mx_wrap_fits(const uint8_t *d,int at,int room)
{
    if (d[at]<MX_SPLIT) return 1;
    if (!room) return 0;
    int j=at+1;
    for (int i=0;i<mx_count(d[at]);i++,j=mx_skip(d,j))
        if (!mx_wrap_fits(d,j,room-1)) return 0;
    return 1;
}
static int mx_wrap(int first,uint32_t notes,int rest)
{
    cp_op *o=&cp_work.row.ops[cp.slot];
    mx_src *s=&cp_work.motion.src[o->sweep-MX_FIRST];
    uint8_t *d=s->data;
    int i=mx_child(d,0,first),j=i;
    int insert=(notes || rest) && wrap.end<mx_count(d[0]);
    if (s->size+1+!!(notes || rest)>MX_CAP) { cp_notice("PATTERN FULL"); return 0; }
    for (int n=0;n<wrap.count;n++,j=mx_skip(d,j))
        if (!mx_wrap_fits(d,j,MX_DEPTH-1)) { cp_notice("3 LEVELS MAX"); return 0; }
    /* A group in the packed preorder stream costs exactly one byte. */
    for (int n=s->size++;n>i;n--) d[n]=d[n-1];
    d[i]=MX_SPLIT+16*wrap.mode+wrap.count-1;
    d[0]-=wrap.count-1;
    mx_ui.at[0]=first+1;
    mx_ui.advanced=1;
    if (insert) {
        for (int n=s->size++;n>j+1;n--) d[n]=d[n-1];
        d[j+1]=MX_BASE;
        d[0]++;
    }
    if (notes || rest) mx_edit(o,0,(int[4]){0},notes,0,0,0,rest);
    return 1;
}
static int cp_wrap_steps(int first,int drum,uint32_t notes,int rest)
{
    cp_bank *bank=&cp_work.groups;
    cp_row *r=&cp_work.row;
    cp_cell *cells=cp_work.cells;
    if (bank->used==CP_GROUPS) { cp_notice("16 GROUPS MAX"); return 0; }
    cp_group *g=&bank->data[bank->used];
    g->mode=wrap.mode;
    g->len=wrap.count;
    cp_cell parent={.group=bank->used+1,.weight=wrap.weight,.drop=wrap.drop};
    for (int i=0;i<wrap.count;i++) {
        cp_cell c=cells[first+i];
        if (!cp_wrap_fits(bank,&c,CP_DEPTH-1)) { cp_notice("3 LEVELS MAX"); return 0; }
        if (!parent.note) parent.note=c.note;
        g->cells[i]=c;
    }
    bank->used++;
    cells[first]=parent;
    if (drum) {
        /* White keys are fixed positions. Leave every other beat in place. */
        for (int i=first+1;i<wrap.end;i++) cells[i]=(cp_cell){0};
    } else {
        int next=first+1,extra=rest;
        for (int j=0;j<27;j++) if ((notes&(1u<<j)) && cp_key(j)<=127) extra++;
        int len=r->len-wrap.count+1+extra;
        if (len>(int)CP_CAP) { cp_notice("TRACK FULL"); return 0; }
        if (next+extra>wrap.end) {
            for (int i=r->len-1;i>=wrap.end;i--) cells[next+extra+i-wrap.end]=cells[i];
        } else {
            for (int i=wrap.end;i<r->len;i++) cells[next+extra+i-wrap.end]=cells[i];
        }
        for (int i=0;i<extra;i++) cells[next+i]=(cp_cell){0};
        r->len=len;
    }
    cp.cursor=first;
    cp.append=!drum;
    if (drum && notes) {
        /* A confirming tap on the new roll must not toggle it off. */
        for (int j=0;j<27;j++)
            if ((notes&(1u<<j)) && cp_base()+key_place(j)==first) notes&=~(1u<<j);
    }
    if (notes || rest) cp_notes(r,drum,notes,0,0,(int[4]){0},rest,0);
    return 1;
}
/* Return 0 for normal panel input, 1 when consumed, 2 to enter detail. */
static int cp_wrap_input(cp_track *p,const cp_row *r,const mx_src *s,
                         uint32_t pressed,uint32_t notes,uint32_t now,const int *k)
{
    if (!wrap.count) {
        int alt=!!CP_PRESS(B_ENV);
        if (!alt && !CP_PRESS(B_LFO) && !wrap.t0) return 0;
        int event=alt ? BT_TAP : btn_hold(&wrap.t0,B_LFO,now,1);
        if (event==BT_NONE) return 1;
        wrap.t0=cp.touch=cp.notice[0]=0;
        int len=s ? mx_count(s->data[0]) : r->len;
        int end=s ? mx_ui.at[0]+!mx_ui.advanced : cp.cursor+1;
        if (end>len) end=len;
        if (event==BT_HOLD) {
            if (s && end) mx_ui.at[0]=end-1;
            return 2;
        }
        if (end<2 || (!s && cp.cursor>len)) {
            cp_notice("PLAY TWO STEPS OR HOLD LFO");
            return 1;
        }
        wrap.version=p->version;
        wrap.end=end;
        wrap.count=2;
        wrap.mode=alt ? CG_ALT : CG_SPLIT;
        wrap.weight=wrap.drop=0;
        return 1;
    }
    if (CP_PRESS(B_EDIT)) {
        wrap.count=cp.notice[0]=cp.touch=0;
        return 1;
    }
    int modes=s ? 3 : 4;
    if (CP_PRESS(B_ENV)) wrap.mode=(wrap.mode+1)%modes;
    cp_change(&wrap.mode,k[0],0,modes-1);
    cp_change(&wrap.count,k[1],2,wrap.end>CP_PAGE ? CP_PAGE : wrap.end);
    if (!s) {
        cp_change(&wrap.weight,k[2],0,7);
        cp_change(&wrap.drop,-k[3],0,9);
    }
    for (int i=0;i<(s ? 2 : 4);i++) if (k[i]) {
        cp.notice[0]=0;
        cp.touch=i+1;
        cp.touch_at=fm1_ms;
    }
    int rest=!!CP_PRESS(B_REC) && (s || !p->drum);
    if (!CP_PRESS(B_LFO) && !notes && !rest) return 1;
    int first=wrap.end-wrap.count;
    uint16_t cursor=cp.cursor;
    uint8_t append=cp.append;
    mx_cursor before=mx_ui;
    cp_copy_row(&cp_work,p,cp.lane);
    if (s ? !mx_wrap(first,notes,rest) : !cp_wrap_steps(first,p->drum,notes,rest)) return 1;
    if (!cp_commit(p,cursor,append,cp.lane,cp.slot)) {
        cp.cursor=cursor;
        cp.append=append;
        mx_ui=before;
        return 1;
    }
    wrap.count=cp.touch=cp.notice[0]=cp.preview_cell=preview_req=0;
    if (notes && !s && !song.playing && !transport_req && !cp_muted(song.sel,cp.lane)) {
        int note=cp_work.cells[cp.cursor].note;
        if (note && p->drum) preview_req=(song.sel<<8)|note;
        else if (note && hm_mode(song.sel)) {
            cp_row *row=&cp_work.row;
            hm_audition(hm_at(cp.cursor*cp_cycles(row)/row->len),hm_mode(song.sel),note-61);
        }
    }
    return 1;
}

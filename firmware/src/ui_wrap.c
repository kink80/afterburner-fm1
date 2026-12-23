/* SPDX-License-Identifier: GPL-3.0-only
 * Only FX value patterns use range selection. ARP edits a single
 * container in ui_substeps.c. */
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
/* Return 0 for normal panel input, 1 when consumed, 2 to enter detail. */
static int mx_wrap_input(cp_track *p,const mx_src *s,uint32_t pressed,
                         uint32_t notes,uint32_t now,const int *k)
{
    if (!wrap.count) {
        int alt=!!CP_PRESS(B_ENV);
        if (!alt && !CP_PRESS(B_LFO) && !wrap.t0) return 0;
        int event=alt ? BT_TAP : btn_hold(&wrap.t0,B_LFO,now,1);
        if (event==BT_NONE) return 1;
        wrap.t0=cp.touch=cp.notice[0]=0;
        int len=mx_count(s->data[0]);
        int end=mx_ui.at[0]+!mx_ui.advanced;
        if (end>len) end=len;
        if (event==BT_HOLD) {
            if (end) mx_ui.at[0]=end-1;
            return 2;
        }
        if (end<2) {
            cp_notice("PLAY TWO STEPS OR HOLD LFO");
            return 1;
        }
        wrap.version=p->version;
        wrap.end=end;
        wrap.count=2;
        wrap.mode=alt ? CG_ALT : CG_SPLIT;
        return 1;
    }
    if (CP_PRESS(B_EDIT)) {
        wrap.count=cp.notice[0]=cp.touch=0;
        return 1;
    }
    if (CP_PRESS(B_ENV)) wrap.mode=(wrap.mode+1)%3;
    cp_change(&wrap.mode,k[0],0,2);
    cp_change(&wrap.count,k[1],2,wrap.end>CP_PAGE ? CP_PAGE : wrap.end);
    for (int i=0;i<2;i++) if (k[i]) {
        cp.notice[0]=0;
        cp.touch=i+1;
        cp.touch_at=fm1_ms;
    }
    int rest=!!CP_PRESS(B_REC);
    if (!CP_PRESS(B_LFO) && !notes && !rest) return 1;
    int first=wrap.end-wrap.count;
    uint16_t cursor=cp.cursor;
    uint8_t append=cp.append;
    mx_cursor before=mx_ui;
    cp_copy_row(&cp_work,p,cp.lane);
    if (!mx_wrap(first,notes,rest)) return 1;
    if (!cp_commit(p,cursor,append,cp.lane,cp.slot)) {
        cp.cursor=cursor;
        cp.append=append;
        mx_ui=before;
        return 1;
    }
    wrap.count=cp.touch=cp.notice[0]=cp.preview_cell=preview_req=0;
    return 1;
}

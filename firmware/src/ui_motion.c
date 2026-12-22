/* SPDX-License-Identifier: GPL-3.0-only */
static const char *const cp_rates[]={"/4","/2","x1","x2","x4","x8"};
static const char *const mx_names[]={"CURVE","SIN","COS","TRI","SAW","DOWN","SQR","RAND","PERLIN","PAT","NOTE"};
static const char *const mx_modes[]={"SPLIT","ALT","PICK"};
static const mx_src *mx_get(const cp_track *p,const cp_op *o)
{
    return o->sweep>=MX_FIRST ? &p->motion.src[o->sweep-MX_FIRST] : 0;
}
static const char *mx_time(char *b,int time)
{
    if (time<3) return cp_rates[5-time];
    fmt_int(b,time-2);
    str_cpy(b+str_len(b),time==3 ? " bar" : " bars",6);
    return b;
}
static void mx_init(mx_src *s,const cp_op *o)
{
    int m=o->sweep<2 ? 24 : o->sweep-2, speed=m/10%6;
    int range=5*(m%10+1);
    s->shape=o->sweep==1 ? MX_CURVE : MX_SIN+m/60;
    s->lo=clamp(o->amount-range,cp_min[o->type],cp_max[o->type]);
    s->hi=clamp(o->amount+range,cp_min[o->type],cp_max[o->type]);
    s->time=speed ? 5-speed : 6;
    s->size=0;
}
static void mx_turn(cp_op *o,const int *k)
{
    mx_bank *b=&cp_work.motion;
    int fresh=o->sweep<MX_FIRST;
    if (fresh && b->used==MX_SLOTS) { cp_notice("6 MODS FULL"); return; }
    mx_src *s=&b->src[fresh ? b->used : o->sweep-MX_FIRST];
    if (fresh) mx_init(s,o);
    cp_change(&s->shape,k[0],MX_CURVE,o->type==CP_DETUNE ? MX_NOTE : MX_PAT);
    if (!s->shape) { o->sweep=1; return; }
    if (fresh) o->sweep=MX_FIRST+b->used++;
    if (s->shape==MX_PAT) {
        if (!s->size) {
            s->size=2;
            s->data[0]=MX_SPLIT;
            s->data[1]=o->amount;
        }
    } else {
        cp_change(&s->lo,k[1],cp_min[o->type],s->hi);
        cp_change(&s->hi,k[2],s->lo,cp_max[o->type]);
    }
    cp_change(&s->time,k[3],0,66);
}
/* LFO + white keys is a shortcut for a one-bar accent mask.
 * MX_BASE follows K2. Inactive steps stay silent when depth changes. */
static void mx_accent(cp_op *o,uint32_t notes)
{
    mx_bank *b=&cp_work.motion;
    if (o->sweep<MX_FIRST) {
        if (b->used==MX_SLOTS) { cp_notice("6 MODS FULL"); return; }
        o->sweep=MX_FIRST+b->used++;
        b->src[o->sweep-MX_FIRST]=(mx_src){.shape=MX_PAT,.hi=100,.time=3,.size=17,.data={MX_SPLIT+15}};
    }
    mx_src *s=&b->src[o->sweep-MX_FIRST];
    if (s->shape!=MX_PAT || s->size!=17 || s->data[0]!=MX_SPLIT+15) {
        cp_notice("USE PAT EDITOR");
        return;
    }
    for (int j=0;j<27;j++) if ((notes&(1u<<j)) && !key_black(j)) {
        uint8_t *d=&s->data[1+key_place(j)];
        *d=*d ? 0 : MX_BASE;
    }
}
/* K2 in FX and Amount on Home shift the range or the whole pattern. */
static void mx_shift(cp_op *o,int delta)
{
    if (!delta) return;
    int lo=cp_min[o->type],hi=cp_max[o->type],old=o->amount;
    cp_change(&o->amount,delta,lo,hi);
    if (o->type==CP_ADD || o->sweep<MX_FIRST) return;
    mx_src *s=&cp_work.motion.src[o->sweep-MX_FIRST];
    delta=o->amount-old;
    if (s->shape==MX_PAT) {
        for (int i=1;i<s->size;i++)
            if (s->data[i]<MX_BASE && (o->type!=CP_ACCENT || s->data[i])) cp_change(&s->data[i],delta,lo,hi);
    } else {
        cp_change(&s->lo,delta,lo,hi);
        cp_change(&s->hi,delta,lo,hi);
    }
}
static int mx_display(int type,int v)
{
    if (type==CP_PITCH) return (v-50)*PITCH_CT;
    if (type==CP_ADD) return v-CP_ZERO;
    return cp_filter(type) ? pfx_value(pfx_hz,v) : type==CP_PAN ? 2*v-100 : v;
}

/* Index each open group by the cursor in its parent. There are no
 * pointers into an old plan after source reload, undo or track changes. */
static int mx_group(const mx_src *s)
{
    int g=0;
    for (int i=0;i<mx_ui.depth;i++) {
        if (mx_ui.at[i]>=mx_count(s->data[g])) { mx_ui.depth=i; break; }
        int j=mx_child(s->data,g,mx_ui.at[i]);
        if (s->data[j]<MX_SPLIT) { mx_ui.depth=i; break; }
        g=j;
    }
    cp_change(&mx_ui.at[mx_ui.depth],0,0,mx_count(s->data[g]));
    return g;
}
static void mx_edit(cp_op *o,int sel,int *k,uint32_t notes,int group,int mode,int del,int rest)
{
    mx_src *s=&cp_work.motion.src[o->sweep-MX_FIRST];
    int g=mx_group(s), lo=cp_min[o->type], hi=cp_max[o->type];
    uint8_t *d=s->data,*at=&mx_ui.at[mx_ui.depth];
    int n=mx_count(d[g]);
    if (sel || k[2] || group || del || k[0] || k[1]) mx_ui.advanced=0;
    cp_change(at,sel+k[2],0,n);
    int i=mx_child(d,g,*at), add=*at==n;
    if (mode && mx_ui.depth) d[g]=MX_SPLIT+(d[g]-MX_SPLIT+16)%48;
    cp_change(&s->time,k[3],0,66);
    if (group && !add) {
        if (mx_ui.depth==MX_DEPTH || (s->size==MX_CAP && d[i]<MX_SPLIT)) { cp_notice("GROUP FULL"); return; }
        if (d[i]<MX_SPLIT) {
            for (int j=s->size++;j>i;j--) d[j]=d[j-1];
            d[i]=MX_SPLIT;
        }
        mx_ui.at[++mx_ui.depth]=mx_count(d[i])==1 ? 1 : 0;
        return;
    }
    if (del && add) { i=mx_child(d,g,--*at); add=0; }
    int zero=o->type==CP_ADD ? CP_ZERO : o->amount;
    int step=k[0]+k[1]*8, value=add || d[i]>=MX_BASE ? zero : d[i];
    if (!notes && !step && !del && !rest) return;
    if (step && !add && d[i]>=MX_SPLIT) { cp_notice(mx_ui.depth ? "LFO  EDIT GROUP" : "HOLD LFO  EDIT GROUP"); return; }
    if (add) {
        if (n==16 || s->size==MX_CAP) { cp_notice("PATTERN FULL"); return; }
        for (int j=s->size++;j>i;j--) d[j]=d[j-1];
        d[g]++;
    } else {
        int end=mx_skip(d,i), drop=del && n>1;
        if (drop) d[g]--;
        for (int j=end;j<s->size;j++) d[j-end+i+1-drop]=d[j];
        s->size-=end-i-1+drop;
        if (drop) return;
    }
    for (int j=0;j<27;j++) if (notes&(1u<<j)) value=o->type==CP_ADD ? CP_ZERO+j-7 : lo+(hi-lo)*j/26;
    d[i]=rest ? MX_BASE : del ? zero : clamp(value+step,lo,hi);
    if (notes || rest) { (*at)++; mx_ui.advanced=1; }
}

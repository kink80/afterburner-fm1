/* SPDX-License-Identifier: GPL-3.0-only
 * Home is another view of the same row, never a copy of the value. */
static const char *const pin_names[]={"CLEAR","AMOUNT","EVERY","LENGTH","ON/OFF","DEPTH","SPEED","HITS","DIVS","ROTATE","RATE"};

static void cp_wave_edit(cp_op *o,int shape,int depth,int speed)
{
    if (o->sweep>=MX_FIRST) {
        mx_src *s=&cp_work.motion.src[o->sweep-MX_FIRST];
        if (speed) cp_change(&s->time,-speed,0,66);
        if (depth && s->shape!=MX_PAT) {
            cp_change(&s->lo,-depth*5,cp_min[o->type],(s->lo+s->hi)/2);
            cp_change(&s->hi,depth*5,s->lo,cp_max[o->type]);
        }
        return;
    }
    int m=o->sweep<2 ? 24 : o->sweep-2;
    int wave=clamp((o->sweep==1 ? 0 : m/60+1)+shape,0,2);
    if (!wave && (depth || speed)) wave=1;
    o->sweep=!wave ? 1 : 2+60*(wave-1)+10*clamp(m/10%6+speed,0,5)+clamp(m%10+depth,0,9);
}

static int cp_pin_target(const cp_track *p)
{
    const cp_row *r=&p->row[cp.lane];
    if (!pin_edit.kind) return 0;
    if (!r->len || (cp.page==CP_CHAIN && !r->ops[cp.slot].type)) return -1;
    return pin_id(cp.lane,cp.slot,pin_edit.kind);
}

static void cp_assign(cp_track *p,const int *k,int sel)
{
    int rhythm=cp.page==CP_RHYTHM;
    int first=rhythm ? PIN_HITS : p->row[cp.lane].ops[cp.slot].type==CP_REV ? PIN_EVERY : PIN_AMOUNT;
    int count=(rhythm ? PIN_RATE : cp_motion(p->row[cp.lane].ops[cp.slot].type) ?
               PIN_SPEED : PIN_ON)-first+2;
    if (sel) {
        int n=pin_edit.kind ? pin_edit.kind-first+1 : 0;
        n=((n+sel)%count+count)%count;
        pin_edit.kind=n ? first+n-1 : PIN_FREE;
        pin_edit.used=1;
        cp.notice[0]=0;
    }
    int key=cp_pin_target(p);
    for (int i=0;i<4;i++) if (k[i]) {
        pin_edit.used=1;
        if (key<0) { cp_notice("SELECT A PATTERN OR FX"); return; }
        if (p->pins.key[i]==key) return;
        cp_copy_row(&cp_work,p,cp.lane);
        for (int j=0;j<4;j++)
            if (cp_work.pins.key[j]==key) cp_work.pins.key[j]=0;
        cp_work.pins.key[i]=key;
        if (cp_commit(p,cp.cursor,cp.append,cp.lane,cp.slot)) {
            char b[24]="HOME K1  ";
            b[6]='1'+i;
            str_cpy(b+9,key ? "ASSIGNED" : "CLEARED",14);
            cp_notice(b);
        }
        return;
    }
}

static void cp_home_turn(int k,int delta)
{
    cp_track *p=cp_get(song.sel);
    int key=p->pins.key[k];
    if (!key) {
        ui_message("FX / SEQ  HOLD EDIT");
        return;
    }
    int lane=pin_lane(key),slot=pin_slot(key),kind=pin_kind(key);
    cp_copy_row(&cp_work,p,lane);
    cp_row *r=&cp_work.row;
    cp_op *o=&r->ops[slot];
    if (kind>=PIN_HITS) {
        int steps[4]={0};
        steps[kind-PIN_HITS]=delta;
        cp_rhythm(r,steps);
    } else if (kind==PIN_DEPTH || kind==PIN_SPEED) {
        if (!cp_motion(o->type)) return;
        cp_wave_edit(o,0,kind==PIN_DEPTH ? delta : 0,kind==PIN_SPEED ? delta : 0);
    } else if (kind==PIN_ON) o->bypass=delta<0;
    else if (kind==PIN_AMOUNT) mx_shift(o,delta);
    else {
        if (kind==PIN_EVERY) cp_change(&o->every,delta,1,16);
        cp_change(&o->length,kind==PIN_LENGTH ? delta : 0,1,o->every);
    }
    if (!cp_commit(p,0,0,lane,slot)) ui_message(cp.notice);
}

static int cp_percent(int type)
{
    return type==CP_ACID || type==CP_ACCENT || type==CP_DUCK || type==CP_VOL || type==CP_DROP || (type>=CP_ECHO && type<=CP_FREEZE) ||
           type==CP_GAIN || type==CP_GATE || type==CP_STUTTER;
}
static int cp_display_amount(const cp_op *o)
{
    if (o->type==CP_ADD || o->type==CP_PAN || o->type==CP_PITCH) return mx_display(o->type,o->amount);
    if (o->type==CP_VOL || o->type>=CP_DETUNE) return o->amount;
    return cp_filter(o->type) ? pfx_value(pfx_hz,o->amount) :
           cp_percent(o->type) ? o->amount*10 :
           o->type==CP_TREM ? 1<<(o->amount-1) : o->amount;
}
static const char *cp_pin_label(const cp_track *p,int key)
{
    int type=p->row[pin_lane(key)].ops[pin_slot(key)].type;
    if (pin_kind(key)>=PIN_HITS) return gen_labels[p->row[pin_lane(key)].gen][pin_kind(key)-PIN_HITS];
    return !key ? "FREE" : cp_op_name[type];
}
static void cp_home_column(int k)
{
    const cp_track *p=cp_get(song.sel);
    int key=p->pins.key[k];
    if (!key) {
        char label[]="K1";
        label[1]+=k;
        if (cp.page==CP_MIX) cv_text_in(4+k*58,59,58,&AF_S,label,T_DIM,T_BG);
        else draw_column(k,label,"-","",T_DIM,-1,ICON_NONE);
        return;
    }
    int kind=pin_kind(key);
    const cp_row *r=&p->row[pin_lane(key)];
    const cp_op *o=&r->ops[pin_slot(key)];
    int v=0,lo=0,hi=1;
    const char *name=cp_pin_label(p,key),*unit="",*value=0;
    char b[16],label[12];
    if (kind>=PIN_HITS && r->gen) {
        int i=kind-PIN_HITS;
        v=gen_value(r,i,r->knob[i]);
        lo=gen_value(r,i,gen_lo[r->gen][i]);
        hi=gen_value(r,i,gen_hi[r->gen][i]);
        value=gen_label(r,i);
        if (i==3 && r->gen!=GEN_RIB) unit="%";
    } else switch (kind) {
    case PIN_HITS: v=r->hits; hi=r->steps; if (!v) value="OFF"; break;
    case PIN_DIVS: v=r->steps; lo=1; hi=CP_EUCLID_MAX; break;
    case PIN_ROT: v=r->rot; hi=r->steps-1; break;
    case PIN_RATE: v=r->rate; hi=4; value=cp_rates[v]; break;
    case PIN_ON: v=!o->bypass; value=v ? "ON" : "OFF"; break;
    case PIN_EVERY: v=o->every; lo=1; hi=16; unit="ev"; break;
    case PIN_LENGTH: v=o->length; lo=1; hi=o->every; unit="len"; break;
    case PIN_DEPTH: case PIN_SPEED:
        str_cpy(label,name,6);
        str_cpy(label+str_len(label),kind==PIN_DEPTH ? " DEP" : " SPD",5);
        name=label;
        if (o->sweep<2) { value="OFF"; break; }
        if (o->sweep>=MX_FIRST) {
            const mx_src *s=mx_get(p,o);
            if (kind==PIN_SPEED) { value=mx_time(b,s->time); hi=66; v=66-s->time; }
            else if (s->shape==MX_PAT) value="PAT";
            else { v=s->hi-s->lo; hi=cp_max[o->type]-cp_min[o->type]; v=v*100/hi; hi=100; unit="%"; }
        } else if (kind==PIN_DEPTH) { v=((o->sweep-2)%10+1)*10; hi=100; unit="%"; }
        else { v=(o->sweep-2)/10%6; hi=5; value=cp_rates[v]; }
        break;
    case PIN_AMOUNT:
        v=o->amount; lo=cp_min[o->type]; hi=cp_max[o->type];
        fmt_int(b,cp_display_amount(o)); value=b;
        unit=cp_filter(o->type) ? "Hz" : cp_percent(o->type) ? "%" : o->type==CP_DETUNE || o->type==CP_VIB || o->type==CP_PITCH ? "ct" : o->type==CP_ADD ? "steps" : o->type==CP_STRUM || o->type==CP_HUMAN ? "ms" : "";
        break;
    }
    if (!value) { fmt_int(b,v); value=b; }
    if (cp.page==CP_MIX) {
        int x=4+k*58;
        char display[20];
        str_cpy(display,value,sizeof display);
        str_cpy(display+str_len(display),unit,sizeof display-str_len(display));
        cv_text_in(x,48,58,&AF_S,name,T_MID,T_BG);
        cv_text_in(x,67,58,&AF_S,text_w(&AF_S,display)>56 ? value : display,
                   kind<PIN_HITS && o->bypass ? T_DIM : T_THEME,T_BG);
        return;
    }
    draw_column(k,name,value,unit,kind<PIN_HITS && o->bypass ? T_DIM : VAL(k),
                hi>lo ? (v-lo)*1000/(hi-lo) : -1,ICON_NONE);
}

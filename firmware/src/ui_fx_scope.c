/* SPDX-License-Identifier: GPL-3.0-only
 * One fixed panel. Each strip fits the existing shared LCD buffer.
 * Time runs across the graph. The bottom rail indexes the source cells,
 * so it still follows the sounding note through a pattern transform. */
static int cp_curve_y(int amount)
{
    return 73 - (clamp(amount,16,PFX_CUTOFF*16)-16)*69/((PFX_CUTOFF-1)*16);
}
static void cp_scope_graph(const cp_track *p, const cp_row *r, const cp_op *o,
                           int pos, int live, uint16_t theme, uint16_t accent)
{
    int type = o->type, amount = o->amount;
    int base = cp_curve_y(amount*16);
    const mx_src *s=mx_get(p,o);
    if (type==CP_DUCK) {
        int from=o->source/(NLANE+1), key=o->source%(NLANE+1);
        char b[16]={'T',(char)('1'+from),' ',0};
        str_cpy(b+3,key ? drum_lane_name(&trk[from],key-1) : "ALL",sizeof b-3);
        cv_text(8,1,&AF_S,b,theme);
        fmt_int(b,duck_ms[o->release]);
        str_cpy(b+str_len(b)," ms",4);
        cv_text_r(232,1,&AF_S,b,T_TEXT,T_BG);
        /* Gain after one trigger, scaled to the selected recovery time. */
        for (int x=0;x<224;x++) {
            int y=23+amount*(223-x)*38/22300;
            cv_rect(8+x,y,1,65-y,T_TINT);
            cv_rect(8+x,y,1,3,theme);
        }
        cv_text(8,70,&AF_S,wave_hold ? "RELEASE LFO  BACK" : "HOLD LFO  SOURCE",T_MID);
        return;
    }
    if (type==CP_ADD) {
        char label[CP_ADD_TEXT];
        cv_text(8,6,&AF_S,"LFO  EDIT OFFSETS",theme);
        if (s) {
            cv_text_r(232,6,&AF_S,mx_time(label,s->time),T_MID,T_BG);
            cp_add_values(label,s->data,0,0);
            cv_free_text(8,30,&AF_M,label,T_TEXT,T_BG,224);
        } else cv_text(8,30,&AF_M,"BASE ONLY",T_TEXT);
        cv_text(8,64,&AF_S,"C4 = 0    K2  BASE",T_MID);
        return;
    }
    unsigned span=s ? mx_ticks(s) : 3584, tick=live ? pfx_tick : 0;
    unsigned origin=tick-tick%span;
    if (s) pos=tick%span*224/span;
    for (int x = 0; x < 224; x++) {
        int beat = x%56 == 0;
        cv_rect(8+x,0,1,77,beat ? T_LINE : x%14 == 0 ? T_GRID : T_SURF);
        if (type == CP_CRUSH || type == CP_DRIVE) {
            /* Transfer curve for one sine period at half scale. */
            int sample = sine_i((unsigned)x*(0xffffffffu/224))/2;
            if (type == CP_CRUSH) {
                int step = 1 << (16-amount);
                sample = (sample+step/2) & -step;
            } else sample = clamp(sample*(1<<amount),-32768,32767);
            int y = 38-sample/1024;
            cv_rect(8+x,y<38 ? y : 38,1,y<38 ? 38-y : y-38,T_TINT);
            cv_rect(8+x,y-1,1,3,theme);
        } else if (type == CP_TREM) {
            int y = 73 - pfx_trem(x*16,amount)/480;
            cv_rect(8+x,y,1,77-y,T_TINT);
            cv_rect(8+x,y,1,3,theme);
        } else if (cp_motion(type)) {
            int y = cp_curve_y(mx_amount(&p->motion,o->sweep,amount*16,origin+x*span/224));
            cv_rect(8+x,y,1,77-y,beat ? T_LANE : T_TINT);
            if (o->sweep && x%7 < 4) cv_rect(8+x,base,1,1,T_MID);
            cv_rect(8+x,y-1,1,2,theme);
        }
    }
    int cell = cp_sounding(p).cell - 1;
    int bins = r->len < 16 ? r->len : 16;
    for (int i = 0; i < bins; i++) {
        int a = i*r->len/bins, b = (i+1)*r->len/bins;
        int x = i*224/bins, end = (i+1)*224/bins;
        int on = 0;
        for (int j = a; j < b; j++) if (p->cells[r->start+j].note) { on = 1; break; }
        cv_rect(8+x,81,end-x-2,6,cell >= a && cell < b ? accent : on ? T_TEXT : T_LINE);
    }
    for (int i = 0; i < 16; i++) {
        int x = 8+i*14;
        int note = r->len ? p->cells[r->start+i*r->len/16].note : 0;
        if (cp_motion(type)) {
            if (o->sweep && !s) cv_rect(x-1,cp_curve_y(amount*16+pfx_wave(o->sweep,origin+i*224))-2,4,4,theme);
        } else if (type >= CP_CRUSH && type <= CP_TREM) continue;
        else if (type == CP_ECHO || type == CP_ROOM) {
            /* Send amount, shown as repeat peaks or a continuous tail.
             * The global delay and room times are independent of this page. */
            int h = 2 + amount*(16-i)*7/16;
            cv_rect(x,74-h,type == CP_ECHO ? 5 : 13,h,T_TINT);
            cv_rect(x,74-h,type == CP_ECHO ? 5 : 13,3,live && pos/14 == i ? accent : theme);
        } else if (type == CP_UP || type == CP_DOWN || type == CP_HARM) {
            if (!note) continue;
            int y = 38-clamp(note-61,-10,10);
            cv_rect(x,y,12,2,T_MID);
            cv_rect(x,y+(type == CP_UP ? -8 : type == CP_HARM ? -2 : 8)*amount,12,4,theme);
        } else if (type == CP_GHOST) {
            if (note) {
                cv_rect(x,17,11,6,theme);
                cv_rect(8+((i+amount)%16)*14,51,11,4,T_MID);
            }
        } else if (type == CP_GATE) {
            if (note) cv_rect(x,28+i%2*13,clamp(amount*14/10,1,232-x),8,theme);
        } else if (type == CP_STUTTER) {
            if (note) {
                cv_rect(x,12,5,52,theme);
                cv_rect(x+7,64-5*amount,5,5*amount,T_MID);
            }
        } else if (type == CP_DROP) {
            if (note) {
                cv_frame(x,6,11,65,T_DIM);
                cv_rect(x+2,69-6*(10-amount),7,6*(10-amount),theme);
            }
        } else if (type && note) {
            int h = type == CP_REV ? 36 : 5 + 63*amount/cp_max[type];
            cv_rect(x,73-h,12,h,T_TINT);
            cv_rect(x,73-h,12,3,theme);
        }
    }
    if (!live) return;
    if (type == CP_REV) pos = 223-pos;
    cv_rect(8+pos,0,1,77,accent);
    if (cp_motion(type)) {
        int y = cp_curve_y(mx_amount(&p->motion,o->sweep,amount*16,tick));
        cv_rect(5+pos,y-3,7,7,accent);
        cv_rect(7+pos,y-1,3,3,T_INK);
    }
}

static void cp_scope(const cp_track *p, const cp_row *r)
{
    static const char *const detail[] = {"ADD","REVERSE","PLY","FAST","SLOW","EARLY","LATE",
        "DROP","ITERATE","LOW PASS","HIGH PASS","OCTAVE +","OCTAVE -","REPEAT","ECHO","REVERB","FREEZE",
        "BIT CRUSH","DRIVE","TREMOLO","GAIN","GATE","GHOST","STUTTER","HARMONY","PAN","VOLUME",
        "DETUNE","ACID ENV","ACCENT","DUCK","STRUM","HUMANIZE","ADD","UNISON","VIBRATO","PITCH"};
    static const char *const param[] = {"","AMT","HITS","RATE","RATE","SHIFT","SHIFT",
        "DROP","STEPS","BASE","BASE","OCT","OCT","GRID","SEND","SEND","MIX",
        "BITS","DRIVE","RATE","GAIN","LENGTH","SHIFT","CHANCE","SEMI","PAN","LEVEL","CENTS","DEPTH","BOOST","DEPTH","GAP","JITTER","BASE","OSC","DEPTH","CENTS"};
    int n = cp_count(r), t = song.sel;
    const cp_op *o = &r->ops[cp.slot];
    int type=o->type,hz=cp_filter(type),pct=cp_percent(type);
    const char *labels[] = {"TYPE",param[type],"EVERY","LENGTH"};
    int values[] = {type,cp_display_amount(o),o->every,o->length};
    const mx_src *mod=mx_get(p,o);
    mx_src fallback;
    if (!mod) { mx_init(&fallback,o); mod=&fallback; }
    const char *shape=wave_hold || o->sweep>=MX_FIRST ? mx_names[mod->shape] : o->sweep<2 ? o->sweep ? "CURVE" : "OFF" : o->sweep<62 ? "SIN" : "COS";
    int hot = cp_hot();
    unsigned phase = pfx_phase;
    int cycle = (spt_win / SPT_WINS) % o->every;
    const char *state = cp_muted(t,cp.lane) ? "MUTED" : o->bypass ? "BYPASSED" :
        !song.playing ? "READY" : spt_pver[t] != p->version || cycle >= o->length ? "WAITING" : 0;
    uint16_t theme = T_THEME, accent = T_ACCENT;
    char b[24] = "FX  ";
    cv_begin(240,100,T_BG);
    cp_ratio(b+4,cp.slot+1,n);
    cp_head(p,b);
    const char *msg = cp_message();
    if (*msg) cv_free_text(8,35,&AF_S,msg,accent,T_BG,224);
    else for (int i = 0; i < 3; i++) {
        int j = cp.slot+i-1, x = 8+i*76;
        if (j < 0 || j >= CP_OPS || j > n) continue;
        cv_text_in(x,35,72,&AF_S,j == n ? "+ NEW" : cp_op_name[r->ops[j].type],
                   i == 1 ? theme : T_MID,T_BG);
        if (j < n && r->ops[j].bypass) cv_rect(x+10,43,52,1,T_MID);
        if (i == 1) cv_rect(x+6,53,60,2,theme);
        if (i < 2 && j+1 < CP_OPS) {
            cv_line(x+71,40,x+74,43,T_DIM);
            cv_line(x+71,46,x+74,43,T_DIM);
        }
    }
    cv_text(8,62,&AF_S,hot > 0 && !wave_hold ? labels[hot] : detail[type],T_TEXT);
    if (cp_motion(type)) {
        cv_text(74,81,&AF_S,"LFO",T_MID);
        cv_text(101,81,&AF_S,shape,o->sweep ? theme : T_MID);
    }
    if (type==CP_VIB) cv_text(82,81,&AF_S,"LFO+K4",T_THEME);
    if ((type==CP_DETUNE || type==CP_UNISON) &&
        (TSEL->engine!=0 || TSEL->p[P_E0]==AW_SYNC || TSEL->p[P_E0]==AW_SUB))
        state="USE SAW";
    cv_rect(8,86,6,6,state ? T_MID : accent);
    cv_text(20,81,&AF_S,state ? state : "LIVE",state ? T_MID : accent);
    int val = hot>0 && !wave_hold ? values[hot] : values[1];
    if (!wave_hold && hot<0 && o->sweep && !state && type!=CP_ADD) {
        int offset=mx_amount(&p->motion,o->sweep,o->amount*16,pfx_tick)-o->amount*16;
        if (hz) val=pfx_modulated(pfx_hz,o->amount,offset);
        else val=mx_display(type,clamp(o->amount*16+offset,0,1600)/16);
    }
    const char *unit = hot >= 2 && !wave_hold ? "bars" : hz ? "Hz" : pct ? "%" :
                       type == CP_EARLY || type == CP_LATE || type == CP_GHOST ? "/16" :
                       type==CP_DETUNE || type==CP_VIB || type==CP_PITCH ? "ct" : type==CP_ADD ? (hm_mode(t)>=HM_SCALE ? "deg" : "st") : type==CP_STRUM || type==CP_HUMAN ? "ms" : type == CP_CRUSH ? "bits" : type == CP_TREM ? "/bar" : type == CP_HARM ? "st" : "";
    fmt_int(b,val);
    if ((hot == 0 && !wave_hold) || (!val && !cp_motion(type) && type!=CP_ADD && type!=CP_VIB)) cv_text_r(232,67,&AF_M,cp_op_name[type],accent,T_BG);
    else {
        cv_text_r(hz && (wave_hold || hot < 2) ? 211 : *unit ? 198 : 232,60,&AF_L,b,accent,T_BG);
        cv_text_r(232,72,&AF_S,unit,T_MID,T_BG);
    }
    cv_blit(0,0);
    cv_begin(240,90,T_BG);
    cp_scope_graph(p,r,o,phase/16,!state,o->bypass ? T_DIM : theme,accent);
    cv_blit(0,100);
    cv_begin(240,50,T_BG);
    if (wave_hold && type==CP_VIB) {
        cp_knob(1,"DEPTH",0,o->amount);
        cp_knob(3,"HZ",0,o->release+1);
    } else if (wave_hold && type==CP_DUCK) {
        int from=o->source/(NLANE+1), key=o->source%(NLANE+1);
        cp_knob(0,"TRACK",0,from+1);
        cp_knob(1,"KEY",key ? drum_lane_name(&trk[from],key-1) : "ALL",0);
        cp_knob(2,"DEPTH",0,o->amount);
        cp_knob(3,"MS",0,duck_ms[o->release]);
    } else if (wave_hold) {
        int pat=mod->shape==MX_PAT;
        cp_knob(0,"SOURCE",shape,0);
        cp_knob(1,pat ? "RELEASE" : "MIN",pat ? "LFO" : 0,mx_display(type,mod->lo));
        cp_knob(2,pat ? "TO" : "MAX",pat ? "EDIT" : 0,mx_display(type,mod->hi));
        cp_knob(3,"TIME",mod->shape==MX_NOTE ? "HIT" : mx_time(b,mod->time),0);
    } else for (int k = 0; k < 4; k++) {
        cp_knob(k,labels[k],k == 0 ? cp_op_name[type] : k == 2 && o->every == 1 ? "ALL" :
                !values[k] && !cp_motion(type) && type!=CP_ADD && type!=CP_VIB ? "-" : 0,values[k]);
    }
    cv_blit(0,190);
}

static void mx_draw(const cp_track *p,const cp_op *o,const mx_src *s)
{
    char b[20];
    const uint8_t *d=s->data;
    int g=mx_group(s), n=mx_count(d[g]), at=mx_ui.at[mx_ui.depth];
    int i=mx_child(d,g,at),v=at<n ? d[i] : -1;
    int add=o->type==CP_ADD;
    const char *tag=v<0 ? "+" : v==MX_BASE ? add ? "0" : "BASE" : v>=MX_SPLIT ? mx_modes[(v-MX_SPLIT)/16] : 0;
    int value=mx_display(o->type,tag ? o->amount : v);
    cv_begin(240,90,T_BG);
    cp_head(p,add ? "OFFSETS" : "VALUES");
    cv_text(8,36,&AF_M,cp_op_name[o->type],T_THEME);
    cv_text(62,36,&AF_M,mx_ui.depth ? mx_modes[(d[g]-MX_SPLIT)/16] : add ? "ALT" : "PAT",T_TEXT);
    fmt_int(b,value);
    cv_text_r(232,32,&AF_L,tag ? tag : b,T_ACCENT,T_BG);
    cv_free_text(8,68,&AF_S,*cp_message() ? cp_message() :
        mx_ui.depth ? "ENV  MODE    LFO  IN    FX  BACK" : add ? "C4 = 0    LFO  GROUP    FX  BACK" : "KEYS  WRITE    LFO  GROUP    FX  BACK",T_MID,T_BG,224);
    cv_blit(0,0);
    cv_begin(240,100,T_BG);
    int j=g+1;
    for (int k=0;k<=n;k++) {
        int x=8+224*k/(n+1), w=224*(k+1)/(n+1)-224*k/(n+1)-2;
        uint16_t color=k==at ? T_ACCENT : T_THEME;
        cv_rect(x,4,w,67,T_SURF);
        if (k==n) {
            cv_rect(x+w/2-3,36,7,1,color);
            cv_rect(x+w/2,33,1,7,color);
        } else {
            if (add) {
                char num[CP_ADD_TEXT];
                cp_add_values(num,d,j,0);
                /* A dense row can be narrower than a signed value. The
                 * header always shows the selected value or group mode. */
                if (text_w(&AF_S,num)>w)
                    str_cpy(num,d[j]>=MX_PICK ? "?" : d[j]>=MX_ALT ? "<" :
                            d[j]>=MX_SPLIT ? "[" : d[j]<CP_ZERO ? "-" : "+",2);
                cv_text_in(x,30,w,&AF_S,num,color,T_SURF);
            } else {
                int a=d[j], level=a>=MX_BASE ? o->amount : a;
                int h=2+level*56/cp_max[o->type];
                cv_rect(x,71-h,w,h,a==MX_BASE ? T_DIM : color);
                if (a>=MX_SPLIT) cv_text_in(x,1,w,&AF_S,a>=MX_PICK ? "?" : a>=MX_ALT ? "<" : "[",color,T_BG);
            }
            j=mx_skip(d,j);
        }
        if (k==at) cv_rect(x,76,w,3,T_ACCENT);
    }
    cv_text(8,82,&AF_S,add ? "REC  ZERO    EDIT  DELETE" : "REC  BASE     EDIT  DELETE",T_MID);
    cp_ratio(b,s->size,MX_CAP);
    cv_text_r(232,82,&AF_S,b,T_DIM,T_BG);
    cv_blit(0,90);
    cv_begin(240,50,T_BG);
    if (!mx_ui.depth && cp_hot()<0) {
        cp_phrase(&p->row[cp.lane],s,at-(mx_ui.advanced && at),4);
        cv_text(8,27,&AF_S,"ENV  ALT",T_THEME);
        cv_text_r(232,27,&AF_S,"HOLD LFO  EDIT",T_MID,T_BG);
        cv_blit(0,190);
        return;
    }
    cp_knob(0,cp_filter(o->type) ? "Hz" : "VALUE",tag,value);
    cp_knob(1,"COARSE","x8",0);
    cp_knob(2,"STEP",at==n ? "+" : 0,at+1);
    cp_knob(3,add ? "PER STEP" : "TIME",mx_time(b,s->time),0);
    cv_blit(0,190);
}

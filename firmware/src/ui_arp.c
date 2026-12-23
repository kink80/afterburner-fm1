/* SPDX-License-Identifier: GPL-3.0-only
 * One continuous timeline of source steps before generators or FX.
 * Only the view follows the cursor. Drum key addressing stays page based. */
/* Signs refer to the displayed offset, never the preceding note. */
enum { ARP_PLAIN, ARP_BELOW, ARP_ABOVE, ARP_GROUP };
static uint16_t arp_ink(int kind)
{
    if (kind==ARP_BELOW) return ux.light ? RGB(18,84,170) : RGB(108,192,255);
    if (kind==ARP_ABOVE) return ux.light ? RGB(0,104,72) : RGB(103,231,173);
    if (kind==ARP_GROUP) return ux.light ? RGB(103,52,174) : RGB(209,164,255);
    return T_TEXT;
}

/* Small chevrons share a baseline with the number. The right-facing
 * chevron is reserved for containers and their child counts. */
static void arp_icon(int x,int y,int kind,uint16_t ink)
{
    for (int d=-3;d<=3;d++) {
        int a=d<0 ? -d : d;
        if (kind==ARP_GROUP) cv_rect(x+1-a,y+d,2,1,ink);
        else cv_rect(x+d,y-1+(kind==ARP_ABOVE ? a-1 : 1-a),1,2,ink);
    }
}

static void arp_strip(const cp_track *p,const cp_row *r,const cp_cell *cells,
                      int len,int base,int cursor)
{
    cp_gate gate=cp_sounding(p);
    int kit=p->drum && !zoom.depth;
    int relative=!p->drum && hm_mode(song.sel)!=HM_ABS;
    int compact=!p->drum && !zoom.depth && !zoom.end;
    int pos=base;
    for (int j=0;j<(kit ? CP_PAGE : ARP_VISIBLE);j++) {
        int i=pos,x=9+28*(j%ARP_VISIBLE);
        if (!kit && (zoom.depth ? i>=CP_PAGE || i>len :
                     zoom.end ? i>=zoom.end : i>len || i==CP_CAP)) break;
        pos=compact ? arp_next(cells,len,i) : i+1;
        int y=kit ? 2+33*(j/ARP_VISIBLE) : 8,h=kit ? 30 : 44;
        int mid=y+h/2;
        const cp_cell *c=i<len ? cells+i : 0;
        int selected=i==cursor;
        int playing=!zoom.depth && !r->gen && gate.cell==i+1;
        int filled=c && (c->note || c->group);
        int modified=filled && (c->alt || c->repeat || c->weight || c->drop);
        int kind=ARP_PLAIN;
        if (filled && c->group) kind=ARP_GROUP;
        else if (filled && relative && c->note!=61) kind=c->note<61 ? ARP_BELOW : ARP_ABOVE;
        uint16_t fg=arp_ink(kind);
        uint16_t bg=filled ? ux_mix(T_SURF,fg,modified ? 22 : 9) : T_SURF;
        if (playing) { bg=T_THEME; fg=T_INK; }
        if (selected) {
            cv_rrect(x,y,26,h,4,T_ACCENT,T_BG);
            cv_rrect(x+2,y+2,22,h-4,2,bg,T_ACCENT);
        } else cv_rrect(x,y,26,h,4,bg,T_BG);
        if (!filled) {
            /* Hatch only folded time. Leave the centre clear for the count
             * or the trailing +, and the outer two pixels for selection. */
            int folded=compact && pos-i>1;
            if (folded) {
                for (int dx=4;dx<=16;dx+=4) {
                    cv_line(x+dx,mid-10,x+dx+5,mid-15,T_MID);
                    cv_line(x+dx,mid+15,x+dx+5,mid+10,T_MID);
                }
            }
            if ((compact && pos==len) || (zoom.depth && i==len)) {
                uint16_t plus=selected ? T_ACCENT : T_THEME;
                cv_rect(x+8,mid-1,10,2,plus);
                cv_rect(x+12,mid-5,2,10,plus);
                break;
            }
            if (folded) {
                char count[8];
                fmt_int(count,pos-i);
                if (pos-i<100) cv_text_in(x,y+CAP_IN(M,h),26,&AF_M,count,T_TEXT,bg);
                else cv_text_in(x,y+CAP_IN(S,h),26,&AF_S,count,T_TEXT,bg);
            }
            continue;
        }
        char label[12];
        if (c->group) fmt_int(label,p->groups.data[c->group-1].len);
        else if (p->drum) fmt_int(label,i+1);
        else hm_note_label(label,c->note-1);
        int32_t bounds[4];
        text_ink(&AF_S,label,bounds);
        int w=bounds[2]-bounds[0];
        if (kind!=ARP_PLAIN && w<=13) {
            int left=x+(26-9-w)/2;
            arp_icon(left+3,mid,kind,fg);
            cv_text_in(left+9,mid-8,w,&AF_S,label,fg,bg);
        } else if (kind!=ARP_PLAIN) {
            /* A signed two-digit degree still needs its direction. */
            arp_icon(x+13,mid-9,kind,fg);
            cv_text_in(x,mid-3,26,&AF_S,label,fg,bg);
        } else if (w>22) {
            int cut=label[1]=='#' ? 2 : 1;
            char pitch[3];
            str_cpy(pitch,label,cut+1);
            cv_text_in(x,15,26,&AF_S,pitch,fg,bg);
            cv_text_in(x,29,26,&AF_S,label+cut,fg,bg);
        } else cv_text_in(x,mid-8,26,&AF_S,label,fg,bg);
    }
}

static void arp_roll(const cp_track *p,const cp_row *r,const cp_cell *cells,
                     int len,int cursor,const cp_cell *focus)
{
    char b[32],label[24];
    int extent=len+(zoom.depth && len<CP_PAGE);
    if (cursor>=extent) extent=cursor+1;
    int last=extent>ARP_VISIBLE ? extent-ARP_VISIBLE : 0;
    int base=clamp(cursor-(ARP_VISIBLE-1)/2,0,last);
    int mode=hm_mode(song.sel);
    cv_begin(240,68,T_BG);
    int kit=p->drum && !zoom.depth;
    int gap=zoom.end && !zoom.depth;
    int span=0;
    if (!zoom.depth && !p->drum) {
        if (gap) base=clamp(cursor-3,zoom.lo,zoom.end-ARP_VISIBLE>zoom.lo ? zoom.end-ARP_VISIBLE : zoom.lo);
        else {
            cursor=arp_start(cells,len,cursor);
            int right=arp_move(cells,len,cursor,ARP_VISIBLE/2);
            base=arp_move(cells,len,right,1-ARP_VISIBLE);
            if (cursor<len && arp_rest(cells+cursor)) span=arp_next(cells,len,cursor)-cursor;
        }
    }
    if (kit) {
        base=cp_base();
        cp_ratio(b,base/CP_PAGE+1,cp_pages(r)+(base && base>=len));
        cp_head(p,b);
        cp_kit_strip(p,30);
    } else {
        cp_head(p,zoom.depth ? cp_modes[zoom.mode] : gap ? "REST" : mode ? hm_modes[mode] : "NOTES");
        if (zoom.depth) {
            /* The path uses one-based positions, never pool indices. */
            fmt_int(b,cp.cursor+1);
            for (int d=1;d<zoom.depth;d++) {
                int n=str_len(b);
                b[n++]='.';
                fmt_int(b+n,zoom.at[d-1]+1);
            }
        } else if (cursor<len) cp_ratio(b,cursor+1,len);
        else fmt_int(b,cursor+1);
        const char *title=!zoom.depth && cursor>=len ? "NEW" : "STEP";
        cv_text(8,43,&AF_S,title,T_MID);
        cv_text(15+text_w(&AF_S,title),41,&AF_M,b,T_ACCENT);
        if (zoom.depth) {
            static const char *const how[]={"IN ONE STEP","ONE PER LOOP","PICK ONE","TOGETHER"};
            str_cpy(b,how[zoom.mode],sizeof b);
        } else if (gap) {
            cp_ratio(b,cursor-zoom.lo+1,zoom.end-zoom.lo);
        } else if (span) {
            fmt_int(b,span);
            str_cpy(b+str_len(b),span==1 ? " REST" : " RESTS",7);
        } else {
            int bars=cp_cycles(r);
            fmt_int(b,bars);
            str_cpy(b+str_len(b),bars==1 ? " BAR" : " BARS",6);
        }
        cv_text_r(232,43,&AF_S,b,T_MID,T_BG);
    }
    cv_blit(0,0);
    cv_begin(240,68,T_BG);
    arp_strip(p,r,cells,len,base,cursor);
    cv_blit(0,68);
    cv_begin(240,52,T_BG);
    int sounding=focus->note || focus->group;
    if (focus->group) {
        const cp_group *g=&p->groups.data[focus->group-1];
        cp_knob(0,"GROUP",g->mode==CG_ALT ? "ALT" : cp_modes[g->mode],0);
        cp_knob(1,"STEPS",0,g->len);
    } else if (sounding) {
        if (p->drum) cp_knob(0,"HIT","ON",0);
        else {
            hm_note_label(label,focus->note-1);
            if (focus->alt) {
                int n=str_len(label);
                label[n++]='/';
                hm_note_label(label+n,focus->alt-1);
            }
            cp_knob(0,!mode ? "NOTE" : mode==HM_ROOT ? "SEMI" : mode>=HM_FULL ? "INVERT" : "DEGREE",label,0);
        }
        cp_knob(1,"REPEAT",0,focus->repeat+1);
    }
    if (sounding) {
        cp_knob(2,"WEIGHT",0,focus->weight+1);
        fmt_int(b,100-10*focus->drop);
        str_cpy(b+str_len(b),"%",2);
        cp_knob(3,"CHANCE",b,0);
    } else {
        cv_text(8,16,&AF_S,p->drum ? "KEY  HIT" : "KEY  NOTE",T_THEME);
        if (cursor<len) cp_knob(2,"WEIGHT",0,focus->weight+1);
    }
    cv_blit(0,136);
    if (cp.clear) { cp_clear_prompt(p); return; }
    cv_begin(240,52,T_BG);
    cv_rect(8,10,224,1,T_LINE);
    const char *msg=cp_message();
    if (*msg) cv_free_text(8,24,&AF_S,msg,T_ACCENT,T_BG,224);
    else if (cp_hot()==2 && r->gen==GEN_RIB)
        cv_text_in(0,24,240,&AF_S,"SOURCE ONLY   /   RIB ACTIVE",T_MID,T_BG);
    else {
        const char *left=zoom.depth || gap ? "HOME  BACK" : kit ? "REC  CLEAR" : "REC  REST";
        const char *right=zoom.depth ? "PRESETS  MODE" : gap ? "SELECT  STEP" :
                          span ? "ARP  OPEN REST" : "ARP  OPEN STEP";
        cv_text(8,24,&AF_S,left,T_MID);
        cv_text_r(232,24,&AF_S,right,T_MID,T_BG);
    }
    cv_blit(0,188);
}

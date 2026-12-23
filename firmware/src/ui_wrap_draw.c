/* SPDX-License-Identifier: GPL-3.0-only
 * Format FX value steps without using the compiler's shared scratch. Stop
 * long subtrees at a token boundary, leaving room for the closing marks. */
#define CP_LABEL (40+6+2*(MX_DEPTH+1)+1)
static int mx_group_label(char *b,int n,int type,const uint8_t *d,int i)
{
    int v=d[i];
    if (v<MX_SPLIT) {
        if (v==MX_BASE) str_cpy(b+n,type==CP_ADD ? "0" : "BASE",5);
        else fmt_int(b+n,mx_display(type,v));
        return n+str_len(b+n);
    }
    int mode=(v-MX_SPLIT)/16;
    b[n++]=mode==CG_ALT ? '<' : '[';
    for (int j=0,at=i+1;j<mx_count(v);j++,at=mx_skip(d,at)) {
        if (n>=40) { b[n++]='.'; break; }
        if (j) b[n++]=*cp_sep[mode];
        n=mx_group_label(b,n,type,d,at);
    }
    b[n++]=mode==CG_ALT ? '>' : ']';
    b[n]=0;
    return n;
}
static int cp_token(char *b,int n,const cp_row *r,const mx_src *s,int i)
{
    return mx_group_label(b,n,r->ops[cp.slot].type,s->data,mx_child(s->data,0,i));
}
/* Show as much context as will fit around the selected expression. */
static void cp_phrase(const cp_row *r,const mx_src *s,int at,int y)
{
    char b[CP_LABEL];
    int len=mx_count(s->data[0]),after=at+1;
    if (wrap.count) {
        after=wrap.end;
        at=after-wrap.count;
        int n=0;
        b[n++]=wrap.mode==CG_ALT ? '<' : '[';
        for (int i=at;i<after;i++) {
            if (n>=40) { b[n++]='.'; break; }
            if (i>at) b[n++]=*cp_sep[wrap.mode];
            n=cp_token(b,n,r,s,i);
        }
        b[n++]=wrap.mode==CG_ALT ? '>' : ']';
        b[n]=0;
    } else if (at<len) cp_token(b,0,r,s,at);
    else str_cpy(b,"+",2);
    int w=text_w(&AF_S,b);
    int x=after>=len ? 232-w : at ? (240-w)/2 : 8;
    if (x<8) x=8;
    cv_free_text(x,y,&AF_S,b,T_ACCENT,T_BG,232-x);
    int right=x+w+5;
    for (int i=at-1;i>=0 && x>12;i--) {
        cp_token(b,0,r,s,i);
        x-=text_w(&AF_S,b)+5;
        if (x<8) break;
        cv_text(x,y,&AF_S,b,T_TEXT);
    }
    for (int i=after;i<len && right<224;i++) {
        cp_token(b,0,r,s,i);
        w=text_w(&AF_S,b);
        if (right+w>232) break;
        cv_text(right,y,&AF_S,b,T_TEXT);
        right+=w+5;
    }
}
static const char *const cp_modes[]={"SPLIT","ALTERNATE","RANDOM","STACK"};
static void cp_wrap_view(const cp_track *p,const cp_row *r,const mx_src *s)
{
    static const char *const hints[]={"IN ONE STEP","ONE PER LOOP","PICK ONE","PLAY TOGETHER"};
    char b[24];
    cv_begin(240,96,T_BG);
    cp_head(p,"GROUP");
    cv_text(8,38,&AF_M,cp_modes[wrap.mode],T_THEME);
    fmt_int(b,wrap.end-wrap.count+1);
    int n=str_len(b);
    b[n++]='-';
    fmt_int(b+n,wrap.end);
    cv_text_r(232,38,&AF_M,b,T_TEXT,T_BG);
    cv_text(8,62,&AF_S,hints[wrap.mode],T_MID);
    int len=mx_count(s->data[0]);
    int start=clamp(wrap.end-16,0,len);
    for (int i=start;i<len && i<start+16;i++) {
        int selected=i>=wrap.end-wrap.count && i<wrap.end;
        cv_rect(8+14*(i-start),83,12,10,selected ? T_ACCENT : T_LANE);
    }
    cv_blit(0,0);
    cv_begin(240,94,T_BG);
    cp_phrase(r,s,0,9);
    cv_rect(8,35,224,1,T_LINE);
    cv_text(8,48,&AF_S,"LFO  APPLY",T_THEME);
    cv_text_r(232,48,&AF_S,"EDIT  CANCEL",T_MID,T_BG);
    const char *msg=cp_message();
    cv_free_text(8,70,&AF_S,*msg ? msg : "PLAY A KEY TO CONTINUE",*msg ? T_ACCENT : T_TEXT,T_BG,224);
    cv_blit(0,96);
    cv_begin(240,50,T_BG);
    cp_knob(0,"MODE",wrap.mode==CG_ALT ? "ALT" : cp_modes[wrap.mode],0);
    cp_knob(1,"STEPS",0,wrap.count);
    cv_blit(0,190);
}

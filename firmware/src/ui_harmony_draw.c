/* SPDX-License-Identifier: GPL-3.0-only */
static void hm_view(void)
{
    char b[36], name[16];
    int n=harmony.n, t=song.sel;
    const hm_chord *c=hm_pos<n ? &harmony.chord[hm_pos] : 0;
    cv_begin(240,110,T_BG);
    cv_rrect(8,5,39,19,3,T_THEME,T_BG);
    cv_text_in(8,7,39,&AF_S,"SCL",T_INK,T_THEME);
    cv_text(54,5,&AF_M,hm_scales ? "SCALES" : "HARMONY",T_TEXT);
    if (n) {
        cp_ratio(b,hm_pos+1,n);
        cv_text_in(135,7,55,&AF_S,c ? b : "+",T_MID,T_BG);
    }
    cv_text_r(232,6,&AF_S,"KEY",T_MID,T_BG);
    cv_text(8,31,&AF_M,n ? hm_styles[harmony.style].name : "CHOOSE PRESET",T_THEME);
    cv_text_r(232,21,&AF_L,N_NOTE[harmony.tonic],T_ACCENT,T_BG);
    if (n) {
        int beats=hm_beat_units(&harmony), total=beats ? hm_beats() : hm_bars();
        fmt_int(b,total);
        str_cpy(b+str_len(b),beats ? total==1 ? " BEAT" : " BEATS" : total==1 ? " BAR" : " BARS",7);
        cv_text_in(125,33,58,&AF_S,b,T_MID,T_BG);
    }
    cv_rect(8,54,224,1,T_LINE);
    for (int i=0; i<8; i++) {
        int j=(hm_pos/8)*8+i;
        int x=5+i%4*58,y=60+i/4*24, hot=j==hm_pos;
        uint16_t bg=hot ? T_SEL : T_SURF;
        cv_rrect(x,y,55,21,3,bg,T_BG);
        if (j<n && hm_scales) str_cpy(b,hm_scale_names[hm_scale(&harmony.chord[j])],sizeof b);
        else if (j<n) hm_name(b,&harmony.chord[j]);
        else str_cpy(b,j==n ? "+" : "-",2);
        if (text_w(&AF_S,b)>53) cv_free_text(x+2,y+3,&AF_S,b,hot ? T_INK : T_TEXT,bg,51);
        else cv_text_in(x,y+3,55,&AF_S,b,hot ? T_INK : j<n ? T_TEXT : T_DIM,bg);
        if (j<n && harmony.chord[j].bars>1)
            cv_rect(x+3,y+18,harmony.chord[j].bars>=HM_BEAT_FIRST ?
                    2*(harmony.chord[j].bars-16) : 3*harmony.chord[j].bars,2,hot ? T_INK : T_ACCENT);
    }
    cv_blit(0,0);
    cv_begin(240,80,T_BG);
    if (c && hm_scales) {
        cv_text(8,2,&AF_M,hm_root(c),T_ACCENT);
        cv_free_text(40,2,&AF_M,hm_scale(c) ? SCALES[hm_scale(c)-1].name : "AUTO",T_TEXT,T_BG,187);
    } else if (c) {
        hm_name(b,c);
        cv_text(8,2,&AF_M,b,T_ACCENT);
        uint8_t notes[5];
        int count=hm_render(c,HM_FULL,0,0,0,notes);
        for (int i=0; i<count; i++)
            cv_text_in(79+31*i,4,30,&AF_S,N_NOTE[notes[i]%12],T_TEXT,T_BG);
    } else cv_text(8,3,&AF_S,n ? "TURN K1 TO ADD A CHORD" : "PRESETS  STYLE    KEYS  ROOT",T_THEME);
    cv_rect(8,26,224,1,T_LINE);
    b[0]='T'; b[1]='1'+t; b[2]=0;
    cv_text(8,32,&AF_S,b,T_THEME);
    sound_name(TSEL,name);
    cv_free_text(29,32,&AF_S,name,T_TEXT,T_BG,93);
    cv_text_r(232,32,&AF_S,drum_track(TSEL) ? "DRUMS" :
              n ? hm_modes[hm_mode(t)] : "ABS",T_THEME,T_BG);
    if (!drum_track(TSEL)) cv_text(131,32,&AF_S,"HOLD",T_MID);
    const char *msg=cp_message();
    cv_free_text(8,56,&AF_S,*msg ? msg : "OCT+ BEATS  OCT- BARS  SCL  MODE",
                 *msg ? T_ACCENT : T_MID,T_BG,224);
    cv_blit(0,110);
    cv_begin(240,50,T_BG);
    cp_knob(0,"ROOT",c ? hm_root(c) : "-",0);
    if (hm_scales) {
        cp_knob(1,"SCALE",c ? hm_scale_names[hm_scale(c)] : "-",0);
        cp_knob(2,"OCT",drum_track(TSEL) ? "-" : 0,harmony.link[t].oct);
    } else {
        cp_knob(1,"TYPE",c ? hm_quality[c->quality] : "-",0);
        cp_knob(2,"EXT",c ? hm_ext[c->ext] : "-",0);
    }
    cp_knob(3,c && c->bars>=HM_BEAT_FIRST ? "BEATS" : "BARS",c ? 0 : "-",
            c ? c->bars>=HM_BEAT_FIRST ? c->bars-16 : c->bars : 0);
    cv_blit(0,190);
}

/* Momentary per-instrument follow controls. Keep the underlying cursor. */
static void hm_follow_view(void)
{
    int t=song.sel, mode=hm_mode(t);
    const cp_track *p=cp_get(t);
    int fixed=p->drum;
    static const char *const description[]={
        "Written pitches", "Semitones from root", "Degrees of the scale",
        "Chord tones", "Full chord", "Shell voicing"
    };
    cv_begin(240,110,T_BG);
    cp_head(p,"FOLLOW");
    for (int i=0;i<6;i++) {
        int x=8+i%3*76,y=37+i/3*34;
        int hot=!fixed && mode==i;
        uint16_t bg=hot ? T_THEME : T_SURF;
        cv_rrect(x,y,71,29,4,bg,T_BG);
        cv_text_in(x,y+7,71,&AF_S,hm_modes[i],hot ? T_INK : fixed ? T_DIM : T_TEXT,bg);
    }
    cv_blit(0,0);
    cv_begin(240,80,T_BG);
    cv_free_text(8,3,&AF_M,fixed ? "Drums" : description[mode],T_TEXT,T_BG,224);
    cv_free_text(8,30,&AF_S,fixed ? "MELODIC PATTERNS ONLY" :
        mode>=HM_FULL && TSEL->p[P_VOICE]!=V_POLY ? "K4  SET VOICE TO POLY" :
        "SELECT  MODE    ALGO  PART",T_THEME,T_BG,224);
    cv_text(8,55,&AF_S,"RELEASE SCL TO RETURN",T_MID);
    cv_blit(0,110);
    cv_begin(240,50,T_BG);
    cp_knob(0,"PART",0,t+1);
    cp_knob(1,"FOLLOW",fixed ? "-" : hm_modes[mode],0);
    cp_knob(2,"OCT",fixed ? "-" : 0,harmony.link[t].oct);
    cp_knob(3,"VOICE",fixed ? "-" : N_VOICE[TSEL->p[P_VOICE]],0);
    cv_blit(0,190);
}

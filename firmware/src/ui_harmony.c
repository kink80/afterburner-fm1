/* SPDX-License-Identifier: GPL-3.0-only
 * SCL edits one shared progression. Notes stay in their original sources
 * with C4 as zero. Only the scheduler and stopped auditions resolve them. */
static const char *const hm_modes[]={"ABS","ROOT","SCALE","TONES","FULL","SHELL"};
static const char *const hm_quality[]={"MAJ","MIN","DIM","SUS2","SUS4","AUG"};
static const char *const hm_ext[]={"OFF","6","7","M7","9","M9","ADD9"};
static int hm_pos, hm_can_undo, hm_scales;
static const char *const hm_scale_names[]={
    "AUTO","CHROM","MAJOR","MINOR","DORIAN","MIXO","MAJ PEN","MIN PEN","HAR MIN",
    "PHRYG","LYDIAN","LOCR","MEL MIN","M BLUES","WHOLE","HW DIM","DIM",
    "IONIAN","AEOL","BLUES","M BLU+","HAR MAJ","BEBOP","ALTERED"
};
_Static_assert(sizeof hm_scale_names/sizeof *hm_scale_names==HM_SCALES+1,"scale labels");
static hm_song hm_undo;

static void hm_start(void)
{
    if (harmony.n) return;
    hm_preset(1);
    /* Existing lines stay absolute. New lines can follow the tonic
     * immediately, even before a first source cell exists. */
    for (int t=0; t<NTRK; t++)
        if (!spt_len[t] && !drum_track(&trk[t])) harmony.link[t].mode=HM_ROOT;
}
static void hm_audition(int pos, int mode, int degree)
{
    int t=song.sel;
    if (song.playing || transport_req || drum_track(TSEL) || !harmony.n || pos>=harmony.n) return;
    uint8_t notes[5];
    int n = hm_render(&harmony.chord[pos],mode,harmony.link[t].oct,degree,0,notes);
    if (!n) { preview_req=0; return; }
    fm1_irq_off();
    for (int j=1; j<=4; j++) preview_more[j-1]=j<n ? notes[j]+1 : 0;
    preview_req=(uint16_t)(0x8000 | (t<<8) | (notes[0]+1));
    fm1_irq_on();
}
static void hm_link_edit(int delta, int oct)
{
    int t=song.sel;
    if (drum_track(TSEL)) {
        cp_notice("MELODIC PATTERNS ONLY");
        return;
    }
    int mode=hm_mode(t);
    hm_start();
    hm_link *link=&harmony.link[t];
    link->mode=clamp(mode+delta,HM_ABS,HM_SHELL);
    link->oct=clamp(link->oct+oct,-2,2);
    cp.notice[0]=0;
    if (link->mode>=HM_FULL && TSEL->p[P_VOICE]!=V_POLY) cp_notice("SET VOICE TO POLY");
    hm_changed();
}
static void hm_input(int sel,int preset,int *k,uint32_t keys,int del,int add,int undo,int unit)
{
    int n=harmony.n;
    hm_pos=clamp(hm_pos+sel,0,n==HM_CAP ? n-1 : n);
    if (undo) {
        if (!hm_can_undo) { cp_notice("NO EDIT TO UNDO"); return; }
        harmony=hm_undo;
        hm_can_undo=0;
        hm_pos=0;
        hm_changed();
        cp_notice("UNDO HARMONY");
        return;
    }
    if (unit) {
        if (hm_pos>=harmony.n) { cp_notice("SELECT A CHORD"); return; }
        hm_undo=harmony;
        hm_can_undo=1;
        harmony.chord[hm_pos].bars=unit>0 ? HM_BEAT_FIRST : 1u;
        harmony.style=0;
        if (spt_pack_len()>SPT_STORE_MAX) {
            harmony=hm_undo;
            hm_can_undo=0;
            cp_notice("PROJECT TEXT FULL");
            return;
        }
        hm_changed();
        hm_audition(hm_pos,HM_FULL,0);
        return;
    }
    if (!preset && !keys && !del && !add && !k[0] && !k[1] && !k[2] && !k[3]) {
        if (sel) hm_audition(hm_pos,HM_FULL,0);
        return;
    }
    if (hm_scales && k[2] && !k[0] && !k[1] && !k[3] && !keys && !preset && !del && !add) {
        hm_link_edit(0,k[2]);
        return;
    }
    if (add && n==HM_CAP) { cp_notice("48 CHORDS MAX"); return; }
    if (del && hm_pos>=n) return;
    hm_undo=harmony;
    hm_can_undo=1;
    cp.notice[0]=0;
    int style=harmony.style;
    if (preset || keys) {
        hm_start();
        if (preset) {
            hm_preset(clamp(style+preset,1,HM_STYLES-1));
            hm_pos=0;
        }
        for (int i=0; i<27; i++) if (keys & (1u<<i)) {
            harmony.tonic=(5+i)%12;
            break;
        }
        if (hm_pos>=harmony.n) hm_pos=0;
    } else if (del) {
        for (int i=hm_pos; i<n-1; i++) harmony.chord[i]=harmony.chord[i+1];
        harmony.chord[--harmony.n]=(hm_chord){0};
        harmony.style=0;
        if (!harmony.n) harmony=(hm_song){0};
        if (hm_pos && hm_pos>=harmony.n) hm_pos--;
    } else {
        if (!n) {
            hm_start();
            memset(harmony.chord,0,sizeof harmony.chord);
            harmony.n=0;
        }
        if (add || hm_pos==n) {
            if (n==HM_CAP) return;
            int from=hm_pos<n ? hm_pos : n-1;
            hm_pos=n;
            harmony.chord[n]=n ? harmony.chord[from] : (hm_chord){.bars=1};
            harmony.n++;
        }
        harmony.style=0;
        hm_chord *c=&harmony.chord[hm_pos];
        c->delta=clamp(c->delta+k[0],-11,11);
        if (hm_scales) hm_set_scale(c,clamp(hm_scale(c)+k[1],0,HM_SCALES));
        else {
            c->quality=clamp(c->quality+k[1],0,HQ_COUNT-1);
            c->ext=clamp(c->ext+k[2],0,HX_COUNT-1);
        }
        c->bars=clamp(c->bars+k[3],c->bars>=HM_BEAT_FIRST ? HM_BEAT_FIRST : 1,
                      c->bars>=HM_BEAT_FIRST ? 31 : 16);
    }
    if (spt_pack_len()>SPT_STORE_MAX) {
        harmony=hm_undo;
        hm_can_undo=0;
        cp_notice("PROJECT TEXT FULL");
        return;
    }
    hm_changed();
    hm_audition(hm_pos,HM_FULL,0);
}
static void hm_note_label(char *b,int note)
{
    if (hm_mode(song.sel)) fmt_int(b,note-60);
    else note_name(b,note);
}
static const char *hm_root(const hm_chord *c)
{
    return N_NOTE[(12+harmony.tonic+c->delta)%12];
}
static void hm_name(char *b,const hm_chord *c)
{
    static const char *const suffix[]={"","m","dim","sus2","sus4","aug"};
    str_cpy(b,hm_root(c),4);
    str_cpy(b+str_len(b),suffix[c->quality],5);
    if (c->ext) str_cpy(b+str_len(b),hm_ext[c->ext],5);
}

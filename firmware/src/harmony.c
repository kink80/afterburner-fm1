/* SPDX-License-Identifier: GPL-3.0-only
 * One progression per project. Resolve source degrees while filling the
 * scheduler, never in the audio interrupt. Stored roots are signed offsets
 * from the tonic, keeping the bass contour intact across transpositions. */
#define HM_CAP 48
#define HM_OLD_CAP 16
#define HM_BEAT_FIRST 17u          /* 17..31 encode 1..15 beats; 1..16 still mean bars */
enum { HM_ABS, HM_ROOT, HM_SCALE, HM_TONES, HM_FULL, HM_SHELL };
enum { HQ_MAJ, HQ_MIN, HQ_DIM, HQ_SUS2, HQ_SUS4, HQ_AUG, HQ_COUNT };
enum { HX_NONE, HX_6, HX_7, HX_M7, HX_9, HX_M9, HX_ADD9, HX_COUNT };
/* The five unused bits of the s11 chord carry an optional Strudel scale.
 * Old quality, extension and bar counts are unchanged. Zero means AUTO. */
typedef struct {
    int8_t delta;
    uint8_t quality:3, scale3:1, ext:3, scale4:1;
    uint8_t bars:5, scale0:3;
} hm_chord;
#define HM_SCALES ((int)(sizeof SCALES/sizeof SCALES[0]))
_Static_assert(HM_SCALES<=31, "five bits for the scale override");
static int hm_scale(const hm_chord *c)
{
    return c->scale0 + 8*c->scale3 + 16*c->scale4;
}
static void hm_set_scale(hm_chord *c,int scale)
{
    c->scale0=scale&7;
    c->scale3=(scale>>3)&1;
    c->scale4=scale>>4;
}
typedef struct { uint8_t mode; int8_t oct; } hm_link;
typedef struct {
    uint8_t n, tonic, style;
    hm_chord chord[HM_CAP];
    hm_link link[NTRK];
} hm_song;
/* Version 4 of the pattern store had 16 bar-length chords. Keep its exact
 * layout so old project slots and backups can be loaded and, when possible,
 * saved again without taking more flash space. */
typedef struct {
    uint8_t n, tonic, style;
    hm_chord chord[HM_OLD_CAP];
    hm_link link[NTRK];
} hm_song_v4;
_Static_assert(sizeof(hm_song_v4)==63 && sizeof(hm_song)==159, "portable harmony trailers");
static hm_song harmony;
static int drum_track(const track_t *t);

#define HC(d,q,e) {.delta=d,.quality=HQ_##q,.ext=HX_##e,.bars=1}
#define HS(d,q,s,b) {.delta=d,.quality=HQ_##q,.bars=b,.scale0=((s)+1)&7,.scale3=((s)+1)>>3}
static const struct { const char *name; hm_chord chord[4]; } hm_styles[] = {
    {"CUSTOM",{{0}}},
    {"TECHNO",     {HC(0,MIN,NONE),HC(0,MIN,NONE),HC(1,MAJ,NONE),HC(-2,MAJ,NONE)}},
    {"DUB TECHNO", {HC(0,MIN,9),HC(0,MIN,7),HC(-2,SUS4,7),HC(0,MIN,9)}},
    {"DARK TECHNO",{HC(0,MIN,NONE),HC(-4,MAJ,NONE),HC(1,MAJ,NONE),HC(0,MIN,NONE)}},
    {"DEEP HOUSE", {HC(0,MIN,9),HC(5,MIN,7),HC(-2,MAJ,7),HC(3,MAJ,M7)}},
    {"HOUSE",      {HC(0,MIN,7),HC(3,MAJ,M7),HC(-2,MAJ,6),HC(5,MAJ,7)}},
    {"TRANCE",     {HC(0,MIN,NONE),HC(-4,MAJ,NONE),HC(3,MAJ,NONE),HC(-2,MAJ,NONE)}},
    {"AMBIENT",    {HC(0,MAJ,M9),HC(5,MAJ,M7),HC(-3,MIN,7),HC(-5,SUS2,NONE)}},
    {"NEO SOUL",   {HC(0,MAJ,M7),HC(-3,MIN,9),HC(2,MIN,9),HC(-5,MAJ,9)}},
    {"II V I",     {HC(2,MIN,7),HC(-5,MAJ,7),HC(0,MAJ,M7),HC(0,MAJ,6)}},
    {"MACABRA",    {HC(0,MIN,9),HC(-2,MAJ,6),HC(-4,MAJ,M7),HC(-2,MAJ,6)}},
    {"MODAL ARP",  {HS(0,MIN,2,3),HS(0,MAJ,1,1),HS(-4,MAJ,9,2),HS(-5,MIN,8,2)}}
};
#undef HC
#undef HS
#define HM_STYLES (int)(sizeof hm_styles / sizeof hm_styles[0])
static int hm_valid(const hm_song *h)
{
    if (!h->n || h->n > HM_CAP || h->tonic >= 12 || h->style >= HM_STYLES) return 0;
    for (int i=0; i<h->n; i++) {
        const hm_chord *c = &h->chord[i];
        if (c->delta < -11 || c->delta > 11 || c->quality >= HQ_COUNT ||
            c->ext >= HX_COUNT || hm_scale(c)>HM_SCALES || !c->bars || c->bars > 31) return 0;
    }
    for (int t=0; t<NTRK; t++)
        if (h->link[t].mode > HM_SHELL || h->link[t].oct < -2 || h->link[t].oct > 2) return 0;
    return 1;
}
static void hm_preset(int style)
{
    harmony.style = style;
    harmony.n = 4;
    memcpy(harmony.chord,hm_styles[style].chord,sizeof hm_styles[style].chord);
    memset(harmony.chord+4,0,(HM_CAP-4)*sizeof(hm_chord));
}
static int hm_beat_length(const hm_chord *c)
{
    return c->bars < HM_BEAT_FIRST ? 4*c->bars : c->bars-16;
}
static int hm_beat_units(const hm_song *h)
{
    for (int i=0;i<h->n;i++) if (h->chord[i].bars>=HM_BEAT_FIRST) return 1;
    return 0;
}
static int hm_legacy(const hm_song *h)
{
    return h->n<=HM_OLD_CAP && !hm_beat_units(h);
}
static int hm_beats(void)
{
    int n = 0;
    for (int i=0; i<harmony.n; i++) n += hm_beat_length(&harmony.chord[i]);
    return n;
}
static int hm_bars(void)
{
    return hm_beats()/4;
}
static int hm_at_beat(uint64_t beat)
{
    if (!harmony.n) return 0;
    beat %= (uint32_t)hm_beats();
    for (int i=0; i<harmony.n; i++) {
        int length=hm_beat_length(&harmony.chord[i]);
        if (beat < (uint32_t)length) return i;
        beat -= (uint32_t)length;
    }
    return 0;
}
static int hm_at(uint32_t bar) { return hm_at_beat((uint64_t)bar*4u); }
/* An event can begin in any sixteenth of a bar, including at a beat boundary
 * within a query window. Use its onset, not the window's bar, for the chord. */
static int hm_at_time(int64_t num, int64_t den)
{
    if (num<=0 || den<=0) return hm_at_beat(0);
    uint64_t bar=(uint64_t)(num/den), rem=(uint64_t)(num%den);
    return hm_at_beat(bar*4u + (rem*4u)/(uint64_t)den);
}
static int hm_mode(int t)
{
    if (!harmony.n || drum_track(&trk[t]) || (spt_len[t] &&
        (spt_len[t] < 14 || memcmp(spt_source(t),"// FM1 NOTES 1",14)))) return HM_ABS;
    return harmony.link[t].mode;
}
static void hm_changed(void)
{
    for (int t=0; t<NTRK; t++) spt_gen[t]++;
}
static int hm_intervals(const hm_chord *c, int *iv)
{
    static const uint8_t third[] = {4,3,3,2,5,4}, fifth[] = {7,7,6,7,7,8};
    int q=c->quality, e=c->ext;
    iv[0]=0; iv[1]=third[q]; iv[2]=fifth[q];
    if (!e) return 3;
    iv[3] = e==HX_6 ? 9 : e==HX_M7 || e==HX_M9 ? 11 : e==HX_ADD9 ? 14 : 10;
    iv[4] = 14;
    return e==HX_9 || e==HX_M9 ? 5 : 4;
}
/* Tones repeat each octave. Put a compound ninth in the next octave
 * for full voicings and between root and third for indexed degrees. */
static int hm_render(const hm_chord *c, int mode, int oct, int degree, int shift, uint8_t out[5])
{
    int iv[7], n = hm_intervals(c,iv);
    int root = 60 + harmony.tonic + c->delta + oct*12 + shift;
    if (mode==HM_ROOT) {
        iv[0]=degree;
        n=1;
    } else if (mode==HM_FULL || mode==HM_SHELL) {
        if (mode==HM_SHELL) {
            if (n>3) iv[2]=iv[3];
            n=3;
        }
        /* A trigger's degree selects a rotation, zero is root position. */
        int rot = (degree%n+n)%n;
        for (int i=0; i<rot; i++) iv[i]+=12;
    } else {
        if (mode==HM_SCALE && hm_scale(c)) {
            const scale_def *s=&SCALES[hm_scale(c)-1];
            n=s->nsteps;
            int j=(degree%n+n)%n;
            iv[0]=s->semitones[j]+12*((degree-j)/n);
            n=1;
        } else if (mode==HM_SCALE) {
            int minor = c->quality==HQ_MIN || c->quality==HQ_DIM;
            iv[1]=2; iv[2]=minor ? 3 : 4; iv[3]=5;
            iv[4]=c->quality==HQ_DIM ? 6 : c->quality==HQ_AUG ? 8 : 7;
            iv[5]=minor && c->ext!=HX_6 ? 8 : 9;
            iv[6]=c->ext==HX_M7 || c->ext==HX_M9 ? 11 :
                  minor || c->ext==HX_7 || c->ext==HX_9 ? 10 : 11;
            n=7;
        } else if (iv[n-1]==14) {
            for (int i=n-1; i>1; i--) iv[i]=iv[i-1];
            iv[1]=2;
            if (iv[2]==2) { for (int i=2; i<n-1; i++) iv[i]=iv[i+1]; n--; }
        }
        if (n>1) {
            int j = (degree%n+n)%n;
            iv[0] = iv[j] + 12*((degree-j)/n);
            n=1;
        }
    }
    int used=0;
    for (int i=0; i<n; i++) {
        int note=root+iv[i];
        if ((unsigned)note<128) out[used++]=(uint8_t)note;
    }
    return used;
}

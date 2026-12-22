/* SPDX-License-Identifier: GPL-3.0-only
 * Native rhythm tools. The generated pattern is ordinary Strudel.
 * Only the panel needs the original cells and the generator parameters. */
enum { GEN_OFF, GEN_GATE, GEN_RAND, GEN_PRESET, GEN_ARP, GEN_STRUCT, GEN_RIB, GEN_COUNT };
static const char *const gen_names[]={"EUCLID","T-GATE","RGEN","PGEN","TRANCE ARP","STRUCT","RIB"};
static const char *const gen_labels[][4]={
    {"HITS","DIVS","ROTATE","RATE"}, {"DENS","SEED","STEPS","GATE"},
    {"DENS","SEED","STEPS","GATE"}, {"DENS","SEED","STYLE","GATE"},
    {"DIR","RESET","RHYTHM","GATE"}, {"GRID","ROTATE","STEPS","GATE"},
    {"RANGE","SHIFT","STEPS","CYCLE"}
};
static const uint8_t gen_lo[][4]={{0},{0,0,1,1},{0,0,1,1},{0,0,0,1},{0,0,0,1},{0,0,1,1},{1,0,1,0}};
static const uint8_t gen_hi[][4]={{0},{100,99,32,10},{100,99,32,10},{100,99,5,10},{3,16,4,10},{5,15,16,10},{15,9,32,127}};
static const uint8_t gen_start[][4]={{0},{65,1,16,7},{50,2,16,10},{50,0,0,8},{0,0,0,9},{0,0,16,7},{10,2,16,46}};
static int gen_allowed(int gen,int drum)
{
    return !drum || (gen!=GEN_ARP && gen!=GEN_RIB);
}
/* Panel fields are unsigned. RIB stores SHIFT as an index into -9..0. */
static int gen_value(const cp_row *r,int k,int v)
{
    if (r->gen==GEN_RIB) return k==1 ? v-9 : v;
    return k==3 ? v*10 : v;
}
static void gen_rib(const cp_row *r)
{
    /* Query the selected cycle in Strudel. The ARP cells stay in src=. */
    cp_put("\nnote(irand("); cp_number(r->knob[0]);
    cp_put(").add("); cp_number(gen_value(r,1,r->knob[1]));
    cp_put(").seg("); cp_number(r->knob[2]);
    cp_put(").add(60)).rib("); cp_number(r->knob[3]);
    cp_put(",1)");
}
/* Home previews the source before FX. Sample Strudel's signal at each
 * segment onset only when a control changes, outside the LCD scratch
 * arena. Playback always uses the compiled ribbon above. */
static const uint8_t *gen_rib_preview(const cp_row *r)
{
    static uint8_t last[4], notes[32];
    const uint8_t *k=r->knob;
    if (memcmp(last,k,sizeof last)) {
        int err=0, n=k[2], base=60+gen_value(r,1,k[1]);
        for (int i=0;i<n;i++) {
            sp_time x=time_to_rand((sp_time){k[3]*n+i,n},&err);
            notes[i]=base+x.num*k[0]/x.den;
        }
        memcpy(last,k,sizeof last);
    }
    return notes;
}
/* One bit per white key, low bit first. Only the rhythm is stored. */
static const uint16_t gen_masks[]={0xf4db,0xffff,0x5555,0x4444,0x4949,0};
static int gen_bit(const cp_row *r,int step)
{
    int n=r->knob[2];
    return 1u<<((step+16*n-r->knob[1])%n);
}
static const char *gen_label(const cp_row *r,int k)
{
    static const char *const styles[]={"TRANCE","HOUSE","TECH","BREAK","DUB","FUNK"};
    static const char *const direction[]={"UP","DOWN","BOUNCE","MIX"};
    static const char *const rhythm[]={"EVEN","GALLOP","OFF","SKIP","3-3-2"};
    int v=r->knob[k];
    if (r->gen==GEN_STRUCT && !k) {
        static const char *const grid[]={"SWITCH","FULL","EVEN","OFFBT","3-3-2","EMPTY"};
        return r->mask==gen_masks[v] ? grid[v] : "CUSTOM";
    }
    if (r->gen==GEN_PRESET && k==2) return styles[v];
    if (r->gen==GEN_ARP) {
        if (!k) return direction[v];
        if (k==1 && !v) return "FREE";
        if (k==2) return rhythm[v];
    }
    return 0;
}
static void cp_sequence(const cp_cell *cells,int n,const cp_bank *bank)
{
    for (int i=0;i<n;i++) {
        if (i) cp_put(" ");
        cp_write_cell(&cells[i],bank);
    }
}
/* A fixed threshold per step makes density changes additive. At 50%
 * each PGEN style lands on its signature rhythm, independent of seed. */
static int gen_hit(const cp_row *r,int i)
{
    static const uint16_t styles[]={0xdddd,0x4444,0x5151,0x4989,0x4104,0x2529};
    static const uint16_t rhythm[]={0xffff,0xbbbb,0x4444,0x7777,0x4949};
    const uint8_t *k=r->knob;
    if (r->gen==GEN_RIB) return 1;
    if (r->gen==GEN_STRUCT) return !!(r->mask&gen_bit(r,i));
    if (r->gen==GEN_ARP) return rhythm[k[2]]>>i&1;
    unsigned x=(k[1]*37u+i+1u)*0x9e3779b9u;
    x=(x^(x>>16))*0x85ebca6bu;
    int rank=(x>>16)%100;
    if (r->gen==GEN_PRESET) rank=rank/2+((styles[k[2]]>>i)&1 ? 0 : 50);
    return rank<k[0];
}
static int gen_free(const cp_row *r)
{
    return r->gen==GEN_ARP && !r->knob[1] && !r->knob[2];
}
static int gen_period(const cp_row *r)
{
    return r->knob[0]==2 && r->len>1 ? 2*r->len-2 : r->len;
}
static int gen_index(const cp_row *r,int i)
{
    int dir=r->knob[0], n=r->len;
    if (r->knob[1]) i%=r->knob[1];
    if (dir==3) return mx_rand(i+7)*n/4096;
    if (dir==2) {
        i%=gen_period(r);
        return i<n ? i : 2*n-2-i;
    }
    return dir ? n-1-i%n : i%n;
}
static int gen_steps(const cp_row *r)
{
    return r->gen==GEN_GATE || r->gen==GEN_RAND || r->gen==GEN_STRUCT || r->gen==GEN_RIB ? r->knob[2] : 16;
}
/* Each onset lasts to the next grid hit, or the end of the bar. A
 * leading gap is a rest. Strudel samples the melody at each onset. */
static void gen_structure(const cp_row *r)
{
    int steps=gen_steps(r);
    cp_put(".struct(\"");
    for (int i=0;i<steps;) {
        if (i) cp_put(" ");
        cp_put(gen_hit(r,i) ? "1" : "~");
        int j=i+1;
        while (j<steps && !gen_hit(r,j)) j++;
        if (j>i+1) { cp_put("@"); cp_number(j-i); }
        i=j;
    }
    cp_put("\")");
    if (r->knob[3]!=10) {
        cp_op gate={CP_GATE,r->knob[3],1,1,0,0};
        cp_transform(&gate,0);
    }
}
/* T-GATE slices sustained cells. RGEN stretches each hit up to the
 * next onset. PGEN and ARP advance one source cell per hit. */
static int gen_make(const cp_row *r,const cp_cell *cells,cp_cell out[32])
{
    int n=0,cursor=0,steps=gen_steps(r);
    for (int i=0;i<steps;i++) {
        if (!gen_hit(r,i)) {
            if (r->gen==GEN_RAND && n && out[n-1].note && !out[n-1].group && out[n-1].weight<7)
                out[n-1].weight++;
            else out[n++]=(cp_cell){0};
            continue;
        }
        int j=r->gen==GEN_GATE ? i*r->len/steps :
              r->gen==GEN_ARP ? gen_index(r,cursor) : cursor%r->len;
        out[n]=cells[j];
        out[n++].weight=0;
        cursor++;
    }
    return n;
}

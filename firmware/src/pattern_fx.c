/* SPDX-License-Identifier: GPL-3.0-only
 * Compact pattern FX settings shared by the composer and audio scheduler. */
#define CP_OPS 32
_Static_assert(CP_OPS <= 32, "one active bit per effect");
enum { CP_OFF, CP_REV, CP_PLY, CP_FAST, CP_SLOW, CP_EARLY, CP_LATE, CP_DROP, CP_ITER,
       CP_LPF, CP_HPF, CP_UP, CP_DOWN, CP_REPEAT, CP_ECHO, CP_ROOM, CP_FREEZE,
       CP_CRUSH, CP_DRIVE, CP_TREM, CP_GAIN, CP_GATE, CP_GHOST, CP_STUTTER, CP_HARM, CP_PAN, CP_VOL, CP_DETUNE, CP_ACID, CP_ACCENT, CP_DUCK, CP_STRUM, CP_HUMAN, CP_ADD, CP_NOPS };
/* Legacy codes below 8192 retain the s18 bit layout. */
#define CP_EXT 8192
/* Signed ADD offsets use the same unsigned storage as other FX. */
#define CP_ZERO 48
typedef struct { uint8_t type, amount, every, length, bypass:1, sweep:7, source, release; } cp_op;
_Static_assert(sizeof(cp_op) == 7, "compact pattern row");
/* Seven intervals between each pair of original cutoff settings.
 * Source values 1..16 keep their s4/s5 meaning, finer values use 17+. */
#define PFX_STEPS 7
#define PFX_CUTOFF (15*PFX_STEPS+1)
static int cp_filter(int type) { return type == CP_LPF || type == CP_HPF; }
static int cp_motion(int type) { return cp_filter(type) || type==CP_PAN || type==CP_VOL || type==CP_DETUNE || type==CP_ACID || type==CP_ACCENT; }
static int cp_stored_amount(cp_op o)
{
    if (!cp_filter(o.type)) return o.amount;
    return (o.amount-1)%PFX_STEPS ? o.amount+16 : 1+(o.amount-1)/PFX_STEPS;
}
static const uint8_t cp_min[] = {0,0,2,2,2,1,1,1,2,1,1,1,1,2,1,1,1,4,1,1,1,1,1,1,1,0,0,0,0,0,0,1,1,0};
static const uint8_t cp_max[] = {0,0,8,4,4,15,15,9,16,PFX_CUTOFF,PFX_CUTOFF,3,3,32,10,10,10,8,5,4,10,20,15,9,12,100,100,100,100,100,100,50,30,2*CP_ZERO};
static int cp_take(const char **src, const char *s)
{
    const char *p = *src;
    while (*s)
        if (*p++ != *s++) return 0;
    *src = p;
    return 1;
}
static int cp_read_value(const char **src, int lo, int hi, uint16_t *v)
{
    int x = 0;
    const char *p = *src;
    if (*p == ' ') p++;
    if (*p < '0' || *p > '9') return 0;
    while (*p >= '0' && *p <= '9') {
        x = x * 10 + *p++ - '0';
        if (x > hi) return 0;
    }
    if (x < lo) return 0;
    *src = p;
    *v = (uint16_t)x;
    return 1;
}
static int cp_read_num(const char **src, int lo, int hi, uint8_t *v)
{
    uint16_t value;
    if (!cp_read_value(src, lo, hi, &value)) return 0;
    *v = (uint8_t)value;
    return 1;
}

/* The last six motion codes index the instrument's detailed controls.
 * On disk the index is implicit in row order, so moving/deleting a tap
 * cannot leave a dangling reference. Groups use preorder, one byte per
 * group or value. A header holds the mode and arity minus one. */
enum { MX_FIRST=122, MX_SLOTS=128-MX_FIRST, MX_CAP=48, MX_DEPTH=3, MX_BASE=127,
       MX_SPLIT=128, MX_ALT=144, MX_PICK=160 };
enum { MX_CURVE, MX_SIN, MX_COS, MX_TRI, MX_SAW, MX_DOWN, MX_SQUARE, MX_RAND, MX_PERLIN, MX_PAT, MX_NOTE };
typedef struct { uint8_t shape, lo, hi, time, size, data[MX_CAP]; } mx_src;
typedef struct { uint8_t used; mx_src src[MX_SLOTS]; } mx_bank;

static int mx_count(int header) { return (header&15)+1; }
static int mx_skip(const uint8_t *d,int i)
{
    int left=1;
    while (left) {
        int x=d[i++];
        left--;
        if (x>=MX_SPLIT) left+=mx_count(x);
    }
    return i;
}
static int mx_child(const uint8_t *d,int group,int n)
{
    int i=group+1;
    while (n--) i=mx_skip(d,i);
    return i;
}
static int mx_read(const char **src,cp_op *o,mx_bank *b)
{
    if (b->used==MX_SLOTS || !cp_take(src," m=")) return 0;
    mx_src *s=&b->src[b->used];
    o->sweep=MX_FIRST+b->used++;
    int lo=cp_min[o->type],hi=cp_max[o->type];
    if (!cp_read_num(src,MX_SIN,o->type==CP_DETUNE ? MX_NOTE : MX_PAT,&s->shape) ||
        !cp_read_num(src,lo,hi,&s->lo) || !cp_read_num(src,s->lo,hi,&s->hi) ||
        !cp_read_num(src,0,66,&s->time) || !cp_read_num(src,0,MX_CAP,&s->size)) return 0;
    if (!s->size) return s->shape!=MX_PAT;
    /* Validate the whole tree once, before publishing it to the ISR. */
    int depth=0, left[MX_DEPTH+2]={1};
    for (int i=0;i<s->size;i++) {
        if (depth<0 || !cp_read_num(src,lo,MX_PICK+15,&s->data[i])) return 0;
        int x=s->data[i];
        if (!i && (x<MX_SPLIT || x>=MX_ALT)) return 0;
        left[depth]--;
        if (x>=MX_SPLIT) {
            if (depth>MX_DEPTH) return 0;
            left[++depth]=mx_count(x);
        } else if (x>hi && x!=MX_BASE) return 0;
        while (depth>=0 && !left[depth]) depth--;
    }
    return depth<0;
}
static int cp_read_ops(const char **src, cp_op *ops, mx_bank *bank)
{
    uint8_t count = 3;
    int ext = cp_take(src, " fx=");
    if (ext && !cp_read_num(src, 1, CP_OPS, &count)) return 0;
    for (int i = 0; i < count; i++) {
        cp_op *o = &ops[i];
        uint16_t code;
        if (!cp_read_value(src, 0, ext ? CP_EXT+MX_FIRST*64+63 : CP_ITER, &code)) return 0;
        o->type = (code & 31) + (code>=CP_EXT ? 32 : 0);
        code%=CP_EXT;
        o->source=o->release=0;
        o->bypass = (code >> 5) & 1;
        o->sweep = code >> 6;
        if (o->type==CP_ADD) {
            if (o->sweep && o->sweep!=MX_FIRST) return 0;
        } else if (o->sweep>MX_FIRST || (o->sweep && !cp_motion(o->type))) return 0;
        o->length = 1;
        if (o->type >= CP_NOPS ||
            !cp_read_num(src, cp_min[o->type], cp_max[o->type] + (cp_filter(o->type) ? 16 : 0), &o->amount) ||
            !cp_read_num(src, 1, 16, &o->every) ||
            (ext && !cp_read_num(src, 1, o->every, &o->length))) return 0;
        if (o->type==CP_DUCK && (!cp_take(src," d=") ||
            !cp_read_num(src,0,NTRK*(NLANE+1)-1,&o->source) || !cp_read_num(src,0,7,&o->release))) return 0;
        if (o->sweep==MX_FIRST) {
            if (!mx_read(src,o,bank)) return 0;
            if (o->type==CP_ADD && bank->src[o->sweep-MX_FIRST].shape!=MX_PAT) return 0;
        }
        if (cp_filter(o->type))
            o->amount = o->amount <= 16 ? 1 + PFX_STEPS*(o->amount-1) : o->amount - 16;
    }
    return count;
}
/* A row of audio taps. The foreground writes a staging plan, and the audio
 * interrupt takes it only when the corresponding code starts playing. */
/* Seven bits for amount, six for type and three for duck recovery.
 * DUCK stores a trigger instead of motion. */
typedef struct { uint16_t code; uint8_t phase, motion; } pfx_tap;
_Static_assert(CP_NOPS<=64 && PFX_CUTOFF<128,"tap packing");
static int pfx_code(cp_op o) { return o.amount | o.type<<7 | o.release<<13; }
static int pfx_type(pfx_tap o) { return (o.code>>7)&63; }
static int pfx_amount(pfx_tap o) { return o.code&127; }
static const uint16_t duck_ms[]={40,60,90,120,160,240,360,600};
typedef struct {
    uint16_t ver, total;
    uint8_t drum, n[NLANE];
    pfx_tap op[NLANE][CP_OPS];
    mx_bank bank;
} pfx_plan;
static pfx_plan pfx_pending[NTRK] __attribute__((section(".pool")));
static pfx_plan pfx_active[NTRK];
static volatile uint8_t pfx_ready[NTRK];
typedef struct {
    uint32_t cycle, mask[NLANE];
    uint16_t filled, pos;
    uint16_t from, alpha, goal;
    uint8_t ramp, tap, row;
    uint8_t freeze, sends, playing, taps, lane[NVOICE];
    int32_t low[NVOICE][CP_OPS], send[2][CTL];
    int8_t pan;
    uint8_t pans;

} pfx_state;
static pfx_state pfx[NTRK];
static struct { uint32_t age; uint16_t decay, boost; } acid_env[NTRK][NVOICE] __attribute__((section(".pool")));
static int16_t pfx_grain[NTRK][256] __attribute__((section(".pool")));

static void pfx_sync(void); /* spt.c: transport, current version and cycle */

/* One pole, Q12, 1-exp(-2*pi*Hz/44100). */
static const uint16_t pfx_hz[] = {0,60,90,130,180,250,350,500,700,1000,1400,2000,2800,4000,6000,9000,14000};
static const uint16_t pfx_alpha[] = {0,35,52,75,104,143,199,282,389,544,741,1016,1347,1779,2354,2960,3539};
/* Interpolate both the label and the one-pole coefficient on the
 * same grid. The original 16 detents are exact at either end. */
static int pfx_value(const uint16_t *table, int amount)
{
    int i = 1 + (amount-1)/PFX_STEPS, r = (amount-1)%PFX_STEPS;
    return table[i] + (r ? ((table[i+1]-table[i])*r + PFX_STEPS/2)/PFX_STEPS : 0);
}
/* The display and the audio cores share a 16-point cycle. Q4 phase in
 * display columns and Q4 cutoff indices keep the motion between points
 * smooth, even at slow tempos. The last point joins the first. */
static volatile unsigned pfx_phase;
static volatile unsigned pfx_tick;
static int pfx_curve(unsigned phase)
{
    static const int8_t delta[] = {0,4,17,21,7,-7,-11,-7,0,14,17,2,-13,-17,-10,-5,0};
    unsigned j = phase / 224;
    int a = phase % 224;
    return (delta[j]*(224-a) + delta[j+1]*a)/14;
}
/* One bar is 3584 ticks. Convert to oscillator phase only once per
 * block per active tap. Q4 offsets include negative half cycles. */
static int pfx_wave(int motion,unsigned tick)
{
    if (!motion) return 0;
    if (motion==1) return pfx_curve(tick%3584);
    int m=motion-2;
    unsigned phase=((tick%14336u)*(0xffffffffu/14336u+1u))<<((m/10)%6);
    if (m>=60) phase+=0x40000000u;
    return sine_i(phase)*(m%10+1)*80/32767;
}
/* Clock divisions x8, x4, x2, then one to 64 bars. */
static unsigned mx_ticks(const mx_src *s)
{
    return s->time<3 ? 448u<<s->time : (s->time-2)*3584u;
}
/* Integer-cycle Strudel random in Q12. Expand 2^29/300 to keep
 * intermediate values in 32 bits on the audio core. */
extern uint32_t xorwise(uint32_t);
static int mx_rand(unsigned n)
{
    n%=300;
    int32_t x=(int32_t)xorwise(n*1789569u+n*212u/300u)%536870912;
    return (x<0 ? -x : x)>>17;
}
static int mx_pattern(const uint8_t *d,int base,unsigned loop,unsigned pos,unsigned span)
{
    int i=0;
    while (d[i]>=MX_SPLIT) {
        unsigned n=mx_count(d[i]), k;
        if (d[i]>=MX_PICK) k=mx_rand(loop+17*i)*n/4096;
        else if (d[i]>=MX_ALT) { k=loop%n; loop/=n; }
        else { pos*=n; k=pos/span; pos%=span; }
        i=mx_child(d,i,k);
    }
    return d[i]==MX_BASE ? base : d[i]*16;
}
static int mx_value(const mx_src *s,int base,unsigned tick)
{
    unsigned span=mx_ticks(s),pos=tick%span,loop=tick/span;
    if (s->shape==MX_NOTE) return base; /* chosen on each voice */
    if (s->shape==MX_PAT) return mx_pattern(s->data,base,loop,pos,span);
    int x=pos*4096/span, v;
    switch (s->shape) {
    case MX_TRI: v=x<2048 ? 2*x : 8192-2*x; break;
    case MX_SAW: v=x; break;
    case MX_DOWN: v=4096-x; break;
    case MX_SQUARE: v=x<2048 ? 4096 : 0; break;
    case MX_RAND: v=mx_rand(loop); break;
    case MX_PERLIN: {
        int a=mx_rand(loop),b=mx_rand(loop+1);
        int h=(6*x-15*4096)*x/4096+10*4096;
        int smooth=((x*x/4096*x/4096)*h)/4096;
        v=a+(b-a)*smooth/4096;
        break;
    }
    default:
        v=2048+sine_i(((unsigned)x<<20)+(s->shape==MX_COS ? 0x40000000u : 0u))*2048/32767;
    }
    return s->lo*16+((s->hi-s->lo)*clamp(v,0,4096)+128)/256;
}
static int mx_amount(const mx_bank *b,int motion,int base,unsigned tick)
{
    return motion<MX_FIRST ? base+pfx_wave(motion,tick) :
        mx_value(&b->src[motion-MX_FIRST],base,tick);
}
static int pfx_level(const pfx_plan *p,pfx_tap o)
{
    return clamp(mx_amount(&p->bank,o.motion&127,pfx_amount(o)*16,pfx_tick),0,1600);
}
static int pfx_modulated(const uint16_t *table, int base, int offset)
{
    int q = clamp(base*16 + offset, 16, PFX_CUTOFF*16);
    int v = pfx_value(table, q/16);
    return q%16 ? v + (pfx_value(table,q/16+1)-v)*(q%16)/16 : v;
}
/* One shared phase per block, independent of voice retriggering.
 * A triangle ranges from unity down to one eighth and back. */
static int pfx_trem(unsigned phase, int amount)
{
    int x = (phase << (amount-1)) % 3584u;
    return 4096 + (x < 1792 ? 1792-x : x-1792)*16;
}
static __attribute__((noinline)) void pfx_voice(uint32_t t, uint32_t vi, uint32_t lane,
        int32_t *b, int32_t *dst, uint32_t n)
{
    pfx_state *s = &pfx[t];
    if (s->lane[vi] != lane) {
        memset(s->low[vi], 0, sizeof s->low[vi]);
        s->lane[vi] = lane;
    }
    for (uint32_t j = 0; j < pfx_active[t].n[lane]; j++) {
        if (!(s->mask[lane] & (1u << j))) continue;
        pfx_tap o = pfx_active[t].op[lane][j];
        int type = pfx_type(o), amount = pfx_amount(o);
        if (type == CP_LPF || type == CP_HPF) {
            int32_t z = s->low[vi][j];
            int ramp = s->ramp && s->tap == j && s->row == lane;
            int a;
            if (o.motion)
                a = pfx_modulated(pfx_alpha, 0, mx_amount(&pfx_active[t].bank,o.motion,ramp ? s->alpha : amount*16,pfx_tick));
            else a = ramp ? s->alpha : pfx_value(pfx_alpha, amount);
            for (uint32_t i = 0; i < n; i++) {
                int32_t x = clamp(b[i], -262143, 262143);
                z += ((x-z)*a) >> 12;
                b[i] = type == CP_LPF ? z : x-z;
            }
            s->low[vi][j] = z;
        } else if (type==CP_DETUNE) {
            continue;  /* applied to the oscillators before rendering */
        } else if (type==CP_ACCENT) {
            /* The velocity boost was applied at scheduling. */
            continue;
        } else if (type==CP_ACID) {
            /* Independent filter envelope with a short decay and 34% sustain. */
            int depth=clamp(pfx_level(&pfx_active[t],o)+acid_env[t][vi].boost,0,1600);
            int cut=32*256+(depth*(170+((acid_env[t][vi].decay*330)>>15))>>5);
            tsvf_t f;
            tsvf_coef(&f,cut,58+depth/40);
            /* Two signed 16-bit integrators share the existing history
             * word. Leave headroom for resonance inside the filter. */
            int32_t u=(int16_t)s->low[vi][j], v=s->low[vi][j]>>16;
            for (uint32_t i=0;i<n;i++)
                b[i]=tsvf_lp(&f,clamp(b[i],-65535,65535)>>2,&u,&v)*4;
            s->low[vi][j]=(uint16_t)clamp(u,-32768,32767) | (uint32_t)clamp(v,-32768,32767)<<16;
        } else if (type==CP_DUCK) {
            int from=o.motion/(NLANE+1), key=o.motion%(NLANE+1);
            uint32_t stamp=duck_stamp[from][key], age=duck_clock-stamp;
            unsigned span=duck_ms[o.code>>13]*FS/1000;
            int dip=stamp && age<span ? (span-age)*amount*327u/span : 0;
            /* Interpolate from the previous block to avoid a hard edge. */
            int last=s->low[vi][j];
            for (uint32_t i=0;i<n;i++) {
                int gain=32768-last-(dip-last)*(int)(i+1)/CTL;
                b[i]=mulq15(clamp(b[i],-65535,65535),gain);
            }
            s->low[vi][j]=dip;
        } else if (type == CP_CRUSH) {
            /* Round to the nearest signed PCM level. Never add DC to rests. */
            int step = 1 << (16-amount);
            for (uint32_t i = 0; i < n; i++) {
                int x = clamp(b[i],-32768,32767-step/2);
                b[i] = (x + step/2) & -step;
            }
        } else if (type == CP_DRIVE) {
            for (uint32_t i = 0; i < n; i++) {
                int x = clamp(b[i],-32768,32767);
                b[i] = clamp(x*(1 << amount),-32768,32767);
            }
        } else if (type == CP_TREM || type==CP_VOL) {
            int gain = type==CP_VOL ? pfx_level(&pfx_active[t],o)*32768/1600 : pfx_trem(pfx_phase,amount);
            for (uint32_t i = 0; i < n; i++) b[i] = mulq15(clamp(b[i],-65535,65535),gain);
        } else {
            int32_t *send = s->send[type == CP_ROOM];
            for (uint32_t i = 0; i < n; i++)
                send[i] += mulq15(clamp(b[i], -65535, 65535), amount * 3276);
        }
    }
    for (uint32_t i = 0; i < n; i++) dst[i] += b[i];
}

static __attribute__((noinline)) void pfx_send(track_t *t, int32_t *d, int32_t *v, uint32_t n)
{
    pfx_state *s = &pfx[t-trk];
    int32_t level = LEVEL_Q12[t->p[P_LEVEL] & 127];
    for (uint32_t i = 0; i < n; i++) {
        d[i] += (clamp(s->send[0][i], -65535, 65535) * level) >> 12;
        v[i] += (clamp(s->send[1][i], -65535, 65535) * level) >> 12;
    }
}

/* Capture one mono grain, ignoring the silence before the first onset.
 * Overlap its last 32 samples with its head to avoid a click at the seam. */
static __attribute__((noinline)) void pfx_hold(pfx_state *s, int32_t *b, uint32_t n)
{
    int16_t *grain=pfx_grain[s-pfx];
    for (uint32_t i = 0; i < n; i++) {
        if (s->filled < 256) {
            if (s->filled || b[i]) grain[s->filled++] = clamp(b[i], -32768, 32767);
            continue;
        }
        int j = s->pos, y = grain[j];
        if (j >= 224) y += ((grain[j-224] - y) * (j-224)) >> 5;
        s->pos = j == 255 ? 32 : j+1;
        b[i] += ((y - b[i]) * s->freeze) / 10;
    }
}

/* Keep the ordinary path free of drum lookups, scratch buffers and per-voice
 * filtering. This function only runs while a pattern has active audio taps. */
static __attribute__((noinline)) void pfx_render(track_t *t, voice_t *v, int32_t *dst,
                                              uint32_t n, vmod_t *m)
{
    uint32_t ti = t-trk, lane = t->engine == ENGI_DRUM ? drum_lane(v->note) : 0;
    const engine_t *e = ENGINES[t->engine];
    if (!pfx[ti].mask[lane]) {
        e->render(t,v,dst,n,m);
        return;
    }
    unsigned vi=v-t->v;
    if (acid_env[ti][vi].age!=v->age) {
        acid_env[ti][vi].age=v->age;
        acid_env[ti][vi].decay=32767;
        const pfx_plan *plan=&pfx_active[ti];
        int boost=0;
        for (int j=0;j<plan->n[lane];j++) {
            pfx_tap o=plan->op[lane][j];
            if (pfx_type(o)==CP_ACCENT && (pfx[ti].mask[lane]&(1u<<j)))
                boost+=pfx_level(plan,o)/2;
        }
        acid_env[ti][vi].boost=clamp(boost,0,800);
    } else acid_env[ti][vi].decay=(acid_env[ti][vi].decay*32297)>>15; /* ~150 ms to 5% */
    m->cutoff+=(acid_env[ti][vi].boost*acid_env[ti][vi].decay)>>12;
    int base=t->p[P_E1];
    if (e==&ENG_ANALOG && t->p[P_E0]!=AW_SYNC) {
        const pfx_plan *p=&pfx_active[ti];
        for (int j=0;j<p->n[lane];j++) {
            pfx_tap o=p->op[lane][j];
            if (pfx_type(o)!=CP_DETUNE || !(pfx[ti].mask[lane]&(1u<<j))) continue;
            const mx_src *src=o.motion>=MX_FIRST ? &p->bank.src[o.motion-MX_FIRST] : 0;
            t->p[P_E1]=src && src->shape==MX_NOTE ?
                src->lo+(((v->mrnd+32768)*(src->hi-src->lo+1))>>16) : pfx_level(p,o)/16;
        }
    }
    int32_t tmp[CTL] = {0};
    e->render(t,v,tmp,n,m);
    t->p[P_E1]=base;
    pfx_voice(ti, v-t->v, lane, tmp, dst, n);
}

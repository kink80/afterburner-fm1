/* SPDX-License-Identifier: GPL-3.0-only */
static void pfx_stage(uint32_t t, const char *src, uint16_t ver)
{
    pfx_plan *p = &pfx_pending[t];
    pfx_ready[t] = 0;
    RING_PUBLISH();
    p->ver = ver;
    p->total = 0;
    p->bank.used=0;
    memset(p->n, 0, sizeof p->n);
    p->drum = cp_take(&src, "// FM1 DRUM 1\nstack(\n");
    if (p->drum || cp_take(&src, "// FM1 NOTES 1\n")) {
        while (cp_take(&src, "//")) {
            uint8_t lane;
            uint16_t field;
            cp_op ops[CP_OPS];
            if (!cp_read_num(&src, 0, p->drum ? NLANE-1 : 0, &lane) || p->n[lane]) break;
            for (int j = 0; j < 5; j++)
                if (!cp_read_value(&src, 0, SPT_CODE_MAX, &field)) goto done;
            int n = cp_read_ops(&src, ops,&p->bank);
            if (!n) break;
            for (int j = 0; j < n; j++) {
                cp_op o = ops[j];
                if (o.bypass || o.type==CP_ADD || !(o.type>=CP_PAN || o.type == CP_LPF || o.type == CP_HPF || (o.type >= CP_ECHO && o.type <= CP_TREM))) continue;
                if (p->drum && (o.type==CP_FREEZE || o.type==CP_PITCH)) continue;
                p->op[lane][p->n[lane]++] = (pfx_tap){
                    pfx_code(o), (o.every-1)*16 + o.length-1, o.type==CP_DUCK ? o.source : o.sweep};
                p->total++;
            }
            for (int j = 0; j < 2; j++) {
                while (*src && *src != '\n') src++;
                if (*src) src++;
            }
        }
    }
done:
    RING_PUBLISH();
    pfx_ready[t] = 1;
}

/* Cutoff edits keep the transport version. The foreground publishes
 * a complete plan before marking it dirty. A knob can move several
 * times before this interrupt runs, so take the latest targets. */
static __attribute__((noinline)) void pfx_retune(pfx_state *s, pfx_plan *p, const pfx_plan *next)
{
    /* Adding/bypassing PITCH may renumber audio taps without a note
     * recompile. Rebuild the masks before rendering the current block. */
    if (p->total!=next->total) goto rebuild;
    p->bank=next->bank;
    for (int l = 0; l < NLANE; l++) for (int j = 0; j < p->n[l]; j++) {
        pfx_tap *o = &p->op[l][j], target = next->op[l][j];
        if (pfx_type(*o)!=pfx_type(target)) goto rebuild;
        if (!cp_filter(pfx_type(*o))) { *o=target; continue; }
        /* A ramp cannot continue across a change of units. */
        if (!!o->motion!=!!target.motion && s->tap==j && s->row==l) s->ramp=0;
        o->motion=target.motion;
        if (o->code==target.code) continue;
        int sweep=target.motion;
        s->from = s->ramp && s->tap == j && s->row == l ? s->alpha :
                  sweep ? pfx_amount(*o)*16 : pfx_value(pfx_alpha,pfx_amount(*o));
        s->tap = j;
        s->row = l;
        s->goal = sweep ? pfx_amount(target)*16 : pfx_value(pfx_alpha,pfx_amount(target));
        s->ramp = 24;
        *o = target;
    }
    return;
rebuild:
    *p=*next;
    /* Re-evaluate the mask, keeping filter history if its slots stayed put. */
    s->cycle=spt_c-1;
    s->pitch_ct16=0;
    s->ramp=0;
}

/* Compute transport-synced bends once per part, even for chords. */
static __attribute__((noinline)) void pfx_motion(pfx_state *s,const pfx_plan *p)
{
    int pan=0, pitch=0;
    int lanes=p->drum ? NLANE : 1;
    for (int l=0;l<lanes;l++) for (int j=0;j<p->n[l];j++) {
        pfx_tap o=p->op[l][j];
        int type=pfx_type(o);
        if (type!=CP_PAN && type!=CP_PITCH) continue;
        if (spt_c%(1u+(o.phase>>4))>(o.phase&15u)) continue;
        int offset=pfx_level(p,o)-800;
        if (type==CP_PITCH) pitch+=offset*PITCH_CT;
        else pan+=offset;
    }
    s->pan=clamp(pan*64/800,-64,64);
    s->pitch_ct16=clamp(pitch,-19200,19200); /* one octave either way */
}

/* Once per block, before splitting the parts between audio cores. */
static __attribute__((noinline)) void pfx_sync(void)
{
    unsigned phase = song.playing && spt_L ? (spt_s * 3584u) / spt_L : 0;
    pfx_phase = phase < 3584 ? phase : 0;
    pfx_tick=spt_c*3584u+pfx_phase;
    for (uint32_t t = 0; t < NTRK; t++) {
        pfx_plan *p = &pfx_active[t];
        pfx_state *s = &pfx[t];
        uint16_t ver = song.playing ? spt_pver[t] : spt_sw_ver[t];
        if (p->ver != ver && pfx_ready[t] && pfx_pending[t].ver == ver) {
            if (p->total || pfx_pending[t].total) {
                *p = pfx_pending[t];
                memset(s, 0, sizeof *s);
            } else p->ver = ver;
        }
        if (pfx_ready[t] == 2 && pfx_pending[t].ver == p->ver) {
            pfx_retune(s,p,&pfx_pending[t]);
            pfx_ready[t] = 1;
        }
        /* 24 control blocks at 44.1 kHz, about 17 ms. */
        if (s->ramp) {
            s->ramp--;
            s->alpha = s->goal + ((int)s->from - s->goal)*s->ramp/24;
        }
        if (!p->total) continue;
        int on = song.playing && !trk[t].p[P_MUTE] && (trk[t].engine == ENGI_DRUM) == p->drum;
        if (s->playing != on || s->cycle != spt_c) {
            s->playing = on;
            s->cycle = spt_c;
            s->freeze = s->sends = s->taps = s->moving = 0;
            s->pan=s->pitch_ct16=0;
            uint32_t changed=0;
            int lanes=p->drum ? NLANE : 1;
            for (int l = 0; l < lanes; l++) {
                uint32_t mask = 0;
                for (int j = 0; on && j < p->n[l]; j++) {
                    pfx_tap o = p->op[l][j];
                    int type=pfx_type(o);
                    if (type==CP_PITCH) { s->moving=1; continue; }
                    if (type==CP_DETUNE || type>=CP_STRUM) continue; /* handled in spt_feel */
                    if (spt_c % (1u + (o.phase >> 4)) > (o.phase & 15u)) continue;
                    if (type==CP_FREEZE) s->freeze=pfx_amount(o);
                    else if (type==CP_PAN) s->moving=1;
                    else {
                        s->taps = 1;
                        mask |= 1u << j;
                        if (type==CP_ECHO || type==CP_ROOM) s->sends = 1;
                    }
                }
                changed |= mask ^ s->mask[l];
                s->mask[l] = mask;
            }
            if (changed) memset(s->low,0,sizeof s->low);
            if (!s->freeze) s->filled = s->pos = 0;
        }
        if (s->moving) pfx_motion(s,p);
        if (s->sends) memset(s->send, 0, sizeof s->send);
    }
}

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
                if (o.type == CP_FREEZE && p->drum) continue;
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
static void pfx_retune(pfx_state *s, pfx_plan *p, const pfx_plan *next)
{
    p->bank=next->bank;
    for (int l = 0; l < NLANE; l++) for (int j = 0; j < p->n[l]; j++) {
        pfx_tap *o = &p->op[l][j], target = next->op[l][j];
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
            s->freeze = s->sends = s->taps = s->pans = 0;
            s->pan=0;
            for (int l = 0; l < NLANE; l++) {
                uint32_t mask = 0;
                for (int j = 0; on && j < p->n[l]; j++) {
                    pfx_tap o = p->op[l][j];
                    if (spt_c % (1u + (o.phase >> 4)) > (o.phase & 15u)) continue;
                    int type=pfx_type(o);
                    if (type==CP_HUMAN || type==CP_STRUM) continue;
                    if (pfx_type(o) == CP_FREEZE) s->freeze = pfx_amount(o);
                    else if (pfx_type(o)==CP_PAN) s->pans=1;
                    else {
                        s->taps = 1;
                        mask |= 1u << j;
                        if (pfx_type(o) == CP_ECHO || pfx_type(o) == CP_ROOM) s->sends = 1;
                    }
                }
                if (mask != s->mask[l]) {
                    memset(s->low, 0, sizeof s->low);
                }
                s->mask[l] = mask;
            }
            if (!s->freeze) s->filled = s->pos = 0;
        }
        /* Stereo position belongs to the whole instrument. Its voice
         * buffers and the delay/reverb sends remain mono. */
        if (s->pans) {
            int pan=0;
            for (int l=0;l<NLANE;l++) for (int j=0;j<p->n[l];j++) {
                pfx_tap o=p->op[l][j];
                if (pfx_type(o)==CP_PAN && spt_c%(1u+(o.phase>>4))<=(o.phase&15u))
                    pan+=pfx_level(p,o)-800;
            }
            s->pan=clamp(pan*64/800,-64,64);
        }
        if (s->sends) memset(s->send, 0, sizeof s->send);
    }
}

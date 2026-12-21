/* SPDX-License-Identifier: GPL-3.0-only
 * The path records child positions, never pool indices. A single note or
 * blank is a virtual group until the player actually adds a second child. */
static cp_cell *cp_parent(cp_cell *c,cp_bank *bank)
{
    for (int d=1; d<zoom.depth && c; d++) {
        if (!c->group) return 0;
        cp_group *g=&bank->data[c->group-1];
        int i=zoom.at[d-1];
        c=i<g->len ? &g->cells[i] : 0;
    }
    return c;
}
static void cp_zoom_in(const cp_cell *c,const cp_bank *bank)
{
    if (zoom.depth==CP_DEPTH) { cp_notice("3 LEVELS MAX"); return; }
    zoom.at[zoom.depth++]=0;
    zoom.first=zoom.append=c && !c->group && c->note;
    zoom.mode=c && c->group ? bank->data[c->group-1].mode : 0;
}
static void cp_zoom_out(cp_track *p,cp_row *r)
{
    zoom.append=0;
    if (--zoom.depth) {
        cp_cell *c=cp_parent(p->cells+r->start+cp.cursor,&p->groups);
        zoom.mode=c && c->group ? p->groups.data[c->group-1].mode : 0;
    }
}
static const cp_cell *cp_child(cp_edit *edit)
{
    if (cp.cursor>=edit->row.len) return 0;
    cp_cell *c=cp_parent(&edit->cells[cp.cursor],&edit->groups);
    if (!c || !c->group) return zoom.at[zoom.depth-1] ? 0 : c;
    cp_group *g=&edit->groups.data[c->group-1];
    int i=zoom.at[zoom.depth-1];
    return i<g->len ? &g->cells[i] : 0;
}
static void cp_sub_edit(cp_row *r,int drum,uint32_t keys,int sel,int preset,const int *k,
                        int rest,int del,int deeper,int cycle)
{
    cp_bank *bank=&cp_work.groups;
    cp_cell *parent=cp_parent(&cp_work.cells[cp.cursor],bank);
    if (!parent) { zoom.depth=0; return; }
    int present=cp.cursor<r->len;
    cp_group *g=present && parent->group ? &bank->data[parent->group-1] : 0;
    int len=g ? g->len : present && (parent->note || zoom.first);
    uint8_t *at=&zoom.at[zoom.depth-1];
    if (sel) {
        *at=clamp(*at+sel,0,len==CP_PAGE ? len-1 : len);
        zoom.append=0;
    }
    if (deeper) {
        if (!g || *at>=len) cp_notice("SPLIT THIS STEP FIRST");
        else cp_zoom_in(&g->cells[*at],bank);
        return;
    }
    if (cycle) {
        zoom.mode=(zoom.mode+1)%4;
        if (g) g->mode=zoom.mode;
        return;
    }
    if (del) {
        if (!g) { cp_notice("ARP BACK TO DELETE"); return; }
        if (*at==len) (*at)--;
        for (int i=*at;i+1<len;i++) g->cells[i]=g->cells[i+1];
        if (--g->len==1) {
            if (parent->weight) g->cells[0].weight=parent->weight;
            if (parent->drop) g->cells[0].drop=parent->drop;
            *parent=g->cells[0];
            zoom.mode=parent->group ? bank->data[parent->group-1].mode : 0;
            zoom.first=1;
        }
        if (*at && *at>=g->len) (*at)--;
        zoom.append=0;
        return;
    }
    int note=0;
    for (int j=0;j<27;j++) if (keys & (1u<<j)) {
        uint32_t n=drum ? DRUM_LANE_NOTE[cp.lane] : cp_key(j);
        if (n<=127) note=n+1;
        break;
    }
    int enter=note || rest;
    if (!enter && !k[0] && ((!preset && !k[1] && !k[2] && !k[3]) || *at>=len)) return;
    int pos=*at+(enter && zoom.append);
    if (pos>=CP_PAGE) { cp_notice("16 SUBSTEPS MAX"); return; }
    if (!g && pos && bank->used==CP_GROUPS) { cp_notice("16 GROUPS MAX"); return; }
    if (!present) cp_resize(r,drum ? cp_base()+CP_PAGE : cp.cursor+1);
    if (!g && pos) {
        g=&bank->data[bank->used];
        g->cells[0]=*parent;
        *parent=(cp_cell){.group=++bank->used,.weight=g->cells[0].weight};
        g->cells[0].weight=0;
        g->mode=zoom.mode;
    }
    if (g && pos>=len) g->len=pos+1;
    cp_cell *c=g ? &g->cells[pos] : parent;
    if (enter) {
        if (!note || c->group) *c=(cp_cell){0};
        c->note=note;
        zoom.first=zoom.append=1;
        *at=pos;
        if (!drum) cp.append=1;
    }
    cp_adjust(c,drum,preset,k);
    if (!drum && !present) cp.append=1;
}

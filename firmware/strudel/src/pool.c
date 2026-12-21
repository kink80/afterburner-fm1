#include "sp_int.h"

#ifdef SP_SHARED_CANVAS
#define scratch_mem cv_workspace.pattern.scratch
#else
static uint64_t scratch_mem[SP_SCRATCH_BYTES / 8];
#endif
static uint32_t scratch_used, scratch_hi, scratch_peak;   /* bytes used from the bottom and from the top */
static uint32_t tree_peak;   /* test hook: the most tree any part has used (compiles roll back) */
_Static_assert(SP_TREE_BYTES % 8 == 0 && SP_TREE_BYTES <= 65528, "tree offsets are 16-bit (node_t)");
_Static_assert(SP_SCRATCH_BYTES % 8 == 0, "scratch is 8-byte aligned");

void *tree_alloc(sp_part *p, uint32_t bytes)
{
    uint32_t n = (bytes + 7u) & ~7u;
    if (n < bytes || n > SP_TREE_BYTES - p->tree_used) return NULL;
    void *r = p->tree + p->tree_used;
    p->tree_used += n;
    if (p->tree_used > tree_peak) tree_peak = p->tree_used;
    return r;
}

void *scratch_alloc(uint32_t bytes)
{
    uint32_t n = (bytes + 7u) & ~7u;
    if (n < bytes || n > SP_SCRATCH_BYTES - scratch_used - scratch_hi) return NULL;
    void *r = (uint8_t *)scratch_mem + scratch_used;
    scratch_used += n;
    if (scratch_used + scratch_hi > scratch_peak) scratch_peak = scratch_used + scratch_hi;
    return r;
}

void *scratch_alloc_hi(uint32_t bytes)
{
    uint32_t n = (bytes + 7u) & ~7u;
    if (n < bytes || n > SP_SCRATCH_BYTES - scratch_used - scratch_hi) return NULL;
    scratch_hi += n;
    if (scratch_used + scratch_hi > scratch_peak) scratch_peak = scratch_used + scratch_hi;
    return (uint8_t *)scratch_mem + SP_SCRATCH_BYTES - scratch_hi;
}

void scratch_reset(void) { scratch_used = 0; scratch_hi = 0; }

void *scratch_mark(void) { return (uint8_t *)scratch_mem + scratch_used; }

void scratch_release(void *mark)
{
    uintptr_t base = (uintptr_t)scratch_mem, m = (uintptr_t)mark;
    if (m >= base && m <= base + scratch_used) scratch_used = (uint32_t)(m - base);
}

void scratch_pack(void *base, uint32_t n, uint32_t size)
{
    uint32_t stride = (size + 7u) & ~7u;
    uint8_t *b = base;
    for (uint32_t i = 1; i < n; i++)   /* forwards: each element moves down, never onto one not yet moved */
        for (uint32_t k = 0; k < size; k++) b[i * size + k] = b[i * stride + k];
}

uint32_t sp__tree_used(const sp_part *p) { return p->tree_used; }
uint32_t sp__scratch_peak(void) { return scratch_peak; }
void     sp__scratch_peak_reset(void) { scratch_peak = 0; }   /* compile and query reset scratch first */
uint32_t sp__tree_peak(void) { return tree_peak; }
void     sp__tree_peak_reset(void) { tree_peak = 0; }

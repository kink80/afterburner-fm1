/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#define CV_MAX (240u * 124u)      /* the graph strip is 240 x 124 */
#ifdef STRUDEL_DEVICE
/* Draw and Strudel evaluation run sequentially in the main loop. Wait
 * for the last LCD DMA before borrowing its buffer in spt.c. The ISR
 * only consumes published event slots, never this workspace. */
static union {
    uint16_t pixels[CV_MAX];
    struct {
        sp_part spare;
        uint64_t compile_tree[SP_TREE_BYTES/8];
        uint64_t scratch[SP_SCRATCH_BYTES / 8];
        /* Kept separate from the tree and scratch through compile + query.
         * cp_write waits for the LCD and consumes this before the next draw. */
        char source[2001];
        /* The row being edited stays live through compile and undo. */
        uint64_t edit[768];
    } pattern;
} cv_workspace __attribute__((section(".pool")));
_Static_assert(sizeof(cv_workspace.pattern) <= sizeof(cv_workspace.pixels), "Strudel workspace fits the canvas");
#define cv_px cv_workspace.pixels
#define SP_SHARED_CANVAS 1
#else
static uint16_t cv_px[CV_MAX] __attribute__((section(".pool")));
#endif

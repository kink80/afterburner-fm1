/* SPDX-License-Identifier: GPL-3.0-only
 * The PI32v2 has a 23.75 KiB main stack. Limit recursion independently
 * of the number of cells, which is bounded by the tree and source pools. */
#define STRUDEL_DEVICE 1
#define SP_EXTERNAL_TREE 1
#define SP_TREE_BYTES 16384
/* Shared with the LCD canvas. strudel_workspace.h checks the combined size. */
#define SP_SCRATCH_BYTES 32768
#define SP_MAX_NEST 12
#define SP_MAX_PARSE_DEPTH 8
#define SP_MAX_MINI_DEPTH 8
#define SP_MAX_LAMBDA_DEPTH 3
#include "../strudel/include/sp.h"

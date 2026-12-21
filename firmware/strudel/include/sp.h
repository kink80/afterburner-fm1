/* strudel-fm1 public API. Freestanding, integer only. AGPL-3.0.
 *
 * The contract, for the firmware that calls it:
 *
 * - One caller at a time. No two sp_* calls may overlap, sp_compile included: every call
 *   shares one static scratch pool, and sp_compile resets it and rewrites the part's tree, so
 *   a compile from an interrupt or a USB callback while a query runs corrupts that query. Make
 *   every call from one thread or loop.
 * - sp_query returns the number of events written to out, or -1. On -1 the contents of out
 *   are undefined. It never truncates: when more events start in the span than max, it fails
 *   with "more events than max". Independently of max, one query holds all of its events in
 *   the scratch pool at once, 76 bytes each on a 32-bit target (84 on a 64-bit host): with the
 *   default 16 KB that is at most 215 events per query (195 on the host), fewer when the
 *   pattern makes more events than it returns. More is the error "out of memory: too many
 *   events for the scratch pool"; query a shorter span.
 * - err (which may be NULL) is written only when a call fails; a successful call leaves it
 *   as it was. Compile errors carry a 1-based line and column of the source (the column counts
 *   bytes, not characters); query errors carry line 0, col 0.
 * - Events with no length are dropped: a clip (or legato) of 0 or less would give end <= begin,
 *   which MIDI cannot play, so such an event is not returned (as a note outside 0..127 or a
 *   velocity of 0 is not). Every returned event has begin < end.
 * - A failed sp_compile leaves the part silent (its queries return 0 events). To keep playing
 *   through a typo, compile into a spare sp_part and, if that succeeds, memcpy it over the live
 *   one: an sp_part holds no pointers (its tree is addressed by offsets), so a copy is a valid
 *   part. sp_compile also sets the part's sliders to the values in the code.
 * - A pattern nested more deeply than SP_MAX_NEST fails to compile ("pattern nested too
 *   deeply"), so a compiled pattern never fails a query for its depth.
 * - Memory: everything is static. The library's own RAM is SP_SCRATCH_BYTES plus 552 bytes of
 *   other statics on a 32-bit target (16,936 bytes with the defaults; make check32 prints it);
 *   each part is the caller's sizeof(sp_part), 16,464 bytes with the defaults. So one part
 *   needs 33,400 bytes, four 82,792. Stack: README.md, Stack.
 * - Sliders count in the order slider( appears in the code, also inside a control that has no
 *   effect: .lpf(slider(...)) takes an index, as in Strudel, so the knob page shows a knob for
 *   it that changes nothing.
 */
#ifndef SP_H
#define SP_H

#include <stdint.h>
#include <stddef.h>

/* Pool sizes and limits: the library and its user must be built with the same values
 * (-D on both). The tree is addressed by 16-bit offsets, so at most 65528 bytes. */
#ifndef SP_TREE_BYTES
#define SP_TREE_BYTES    16384   /* per part */
#endif
#ifndef SP_SCRATCH_BYTES
#define SP_SCRATCH_BYTES 16384   /* shared by all parts; queries are not reentrant */
#endif
/* Recursion limits (they bound the firmware's stack: README.md, Stack) and a query's work */
#ifndef SP_MAX_NEST
#define SP_MAX_NEST         64      /* nodes on a pattern's longest path: query nesting, compile-time walks */
#endif
#ifndef SP_MAX_PARSE_DEPTH
#define SP_MAX_PARSE_DEPTH  32      /* nested code: calls, arguments, functions as arguments */
#endif
#ifndef SP_MAX_MINI_DEPTH
#define SP_MAX_MINI_DEPTH   32      /* nested mini-notation: brackets, operator arguments */
#endif
#ifndef SP_MAX_LAMBDA_DEPTH
#define SP_MAX_LAMBDA_DEPTH 8       /* lambdas inside lambdas: x => x.every(2, y => ...) is 2 */
#endif
#ifndef SP_MAX_VISITS
#define SP_MAX_VISITS       65536   /* pattern nodes visited in one query */
#endif
#ifndef SP_MAX_PIECES
#define SP_MAX_PIECES       8192    /* cycle pieces in one query */
#endif
#define SP_MAX_SLIDERS   4

typedef struct { int64_t num, den; } sp_time;   /* reduced, den > 0 */

typedef struct {
    sp_time begin, end;   /* the event's whole: where it starts and how long it lasts (end > begin) */
    uint8_t note;         /* MIDI note 0..127 */
    uint8_t velocity;     /* 1..127: gain x velocity (default 0.9) x 127, as Strudel's midi.mjs computes it,
                           * clamped to 127 where Strudel's MIDI output fails (gain x velocity > 1) */
    uint16_t cell;        /* one-based outer mini-notation step, 0 if no source step */
    uint8_t source_note;   /* MIDI + 1 before transpose, or 0 if unchanged */
} sp_event;

typedef struct { uint16_t line, col; char msg[64]; } sp_error;

/* A slider's value and range, all q16 (x 65536). The range is the literal min, max and step of
 * slider(value, min, max, step); omitted: min 0, max 1 (Strudel's defaults), step 0 = none.
 * Each literal (the value too) must be within -32768..32767, or sp_compile fails ("slider: min,
 * max and step must be within -32768..32767"). sp_set_slider clamps to [min, max] whenever
 * min < max; the code's initial value is kept as written, also outside the range. */
typedef struct { int32_t value, min, max, step; } sp_slider;

/* One part's compiled pattern and its pools; fixed size, allocate statically. No pointers. */
typedef struct sp_part {
    sp_time  slider[SP_MAX_SLIDERS];   /* values, denominator 65536 (first: keeps tree 8-byte aligned) */
#ifdef SP_EXTERNAL_TREE
    /* Integration owns an aligned compile buffer and relocatable live trees. */
    uint8_t *tree;
#else
    uint8_t  tree[SP_TREE_BYTES];
#endif
    uint32_t tree_used;
    uint32_t slider_count;
    int32_t  slider_min[SP_MAX_SLIDERS], slider_max[SP_MAX_SLIDERS], slider_step[SP_MAX_SLIDERS];   /* q16 */
    uint32_t root_node;                /* handle (tree offset) of the compiled pattern's root */
    uint8_t  part_root;                /* 0..11 (C..B) */
    uint8_t  part_scale;               /* Felucca's SCALE index; 0 = CHR */
} sp_part;

int  sp_compile(sp_part *p, const char *src, uint32_t len, sp_error *err);   /* 0 ok */
int  sp_query(sp_part *p, sp_time begin, sp_time end,
              sp_event *out, uint32_t max, sp_error *err);   /* events that start in [begin, end); count or -1 */
void sp_set_slider(sp_part *p, uint32_t i, int32_t value_q16);   /* slider i (order of appearance in the code) */
uint32_t sp_slider_count(const sp_part *p);
int sp_slider_info(const sp_part *p, uint32_t i, sp_slider *out);   /* 0 ok; -1 if i >= sp_slider_count */
void sp_set_part_scale(sp_part *p, uint32_t root, uint32_t scale);   /* root 0..11 (C..B); scale: Felucca's SCALE index */

#endif

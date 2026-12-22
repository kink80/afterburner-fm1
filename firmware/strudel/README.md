# AFTERBURNER integration notes

This fork omits the optional third-party tune fixtures and their golden files. Tune benchmarks below are historical. The remaining cases exercise the pattern language and the C engine. See [the hardware profile](../../docs/DEVICE.md) for active limits.

# strudel-fm1

A freestanding, integer-only C library that compiles a subset of Strudel (the live-coding pattern language) and returns note events, for the Felucca/FM-1 synth firmware. It ports Strudel's pattern code (mini-notation, pattern functions, random and signals) and is therefore licensed AGPL-3.0, like Strudel. Run `make test` to build the library, check that it needs nothing from libc but `memcpy`/`memset` (also built for two 32-bit targets: see Firmware integration), run the unit tests and compare the engine's events for every case in `tests/cases.txt` with `tests/golden/`. `make golden` rewrites `tests/golden/` from real Strudel (needs Node and a Strudel checkout in `STRUDEL_DIR`, default `~/work2/strudel`); `make test` never needs Node.

## What it plays

One expression per part, in Strudel's syntax (`n("<0 [2 4]>*2").scale("<C:minor A:minor>").every(4, x => x.rev())`), with all of Strudel's mini-notation. Functions:

| Group | Functions |
|---|---|
| Building | `n`, `note`, `stack`, `cat`, `seq`, `fastcat`, `slowcat`, `silence`, `pure` |
| Time | `fast`, `slow`, `early`, `late`, `rib` / `ribbon`, `rev`, `ply`, `iter`, `off`, `superimpose`, `layer` |
| Groove | `palindrome`, `brak`, `inside`, `outside`, `press`, `pressBy`, `swing`, `swingBy` |
| Slices and repeats | `zoom`, `linger`, `bite`, `plyWith` / `plywith`, `echo` |
| Structure, chance | `struct`, `mask`, `beat`, `euclid`, `euclidRot`, `every`, `firstOf`, `lastOf`, `degradeBy`, `degrade`, `sometimesBy`, `sometimes`, `often`, `rarely`, `almostNever`, `almostAlways`, `segment` / `seg` |
| Values | `add`, `sub`, `mul`, `div`, `range`, `scale`, `scaleTranspose`, `transpose` |
| Signals | `sine`, `cosine`, `saw`, `tri`, `square`, `rand`, `irand`, `perlin` |
| Note controls | `gain` and `velocity` (note velocity), `clip` and `legato` (note length) |
| Knobs | `slider(value, min, max, step)`, numbered in the order they appear in the code. `sp_slider_info` gives a slider's value, min, max and step (q16; min 0, max 1, step 0 = none when omitted; all literal numbers within -32768..32767, else a compile error). `sp_set_slider` clamps to [min, max] whenever min < max; the code's initial value is kept as written |
| Accepted, no effect | Sound controls (`cutoff`, `lpf`, `lpq`, `room`, `delay`, `delaytime`, `delayfeedback`, `attack`, `decay`, `sustain`, `release`, `shape`, `pan`, `orbit`, ...) and visuals (`color`, `pianoroll`, `punchcard`) |
| Error | everything else, including `s`, `bank`, `jux`, `voicing`, `dict`, `chop`, `striate` |

See the [groove and slice examples](../../docs/STRUDEL.md#groove-slices-and-note-repeats) for repeat limits and live controls.

See [ribbon loops and beats](../../docs/STRUDEL.md#ribbon-loops-and-beats-in-uploaded-code) for examples.
Both methods query the original pattern with live arguments. Ribbon intersects the source events with each loop, while beat takes the whole duration from the selected division. Use short query spans for dense patterns. Like Strudel's `restartJoin`, a ribbon may query the entire requested span once per loop to preserve signal sampling. Fixed segment grids can query just the overlapping part.

Where it differs from Strudel on purpose (a MIDI note cannot carry what Strudel would do):

- Velocity is `gain × velocity` clamped to 1, so at most 127; Strudel's MIDI output fails on (drops) a note whose `gain × velocity` is above 1, as `.gain(1.2)` gives.
- A note of no length (a `clip` or `legato` of 0 or less) is dropped, as a note outside 0..127 or a velocity of 0 is.
- A slider used only by a control that has no effect (`.lpf(slider(0.5, 0, 1))`) still takes the next slider index, as Strudel numbers them; the knob page shows a knob for it that changes nothing.

`tests/tunes/` holds 19 of the tunes from Strudel's website (`website/src/repl/tunes.mjs`), reduced to what the engine plays; each file's header says what was dropped and why. Each is compared with Strudel over 16 cycles.

## Memory

The [FM-1 device profile](../src/strudel_device.h) provides 32 KiB of shared scratch space
inside the [LCD canvas](../src/strudel_workspace.h). Playback still accepts up to 16 events per
sixteenth per track. Each compiled pattern can use up to 16 KiB of the 64 KiB tree arena.
The standalone library and its tests use the defaults below.

Two pools, both fixed in size and set in `include/sp.h` (the library and its user must agree): `SP_TREE_BYTES` per part holds the compiled pattern, `SP_SCRATCH_BYTES` is shared by all parts and holds one query's events while it runs (queries are not reentrant). Running out of either is an error with a message, never a crash. `make test` prints each case's use and the peaks; `make measure` runs the cases with pools big enough for all of them, to show what a case that does not fit would need. The figures below are from the host (arm64, 64-bit pointers: an event in scratch is 80 bytes; on a 32-bit target it is 72).

| Peak (bytes) | Tree | Scratch: compile | Scratch: one cycle `[k, k+1)` |
|---|---|---|---|
| The 304 test patterns | 1,072 | 432 | 5,376 (`lambda_dag`) |
| The 19 tunes (as reduced) | 15,480 (`sml1_trimmed`) | 1,256 | 11,008 (`amensister`) |

The device queries a cycle (or less) at a time. The tests also query each case's whole range (16 cycles for the tunes) at once; ten tunes need more scratch for that than 16 KB (up to 160,768 bytes, `amensister`), which `make test` reports and does not count as a failure. Two whole tunes need a bigger tree than 16 KB, `swimming` 63,528 bytes and `sml1` 21,872 (a note name in a string takes 88 bytes, 40 of them the word that `note()` replaces and leaves behind); the tests expect both to fail with "out of memory: pattern too big for the tree pool" and play trimmed versions.

Events per query: a query holds every event it returns in scratch at once, an event plus a 4-byte sort key, so with the default 16 KB it can return at most 215 events on a 32-bit target (72 + 4 bytes each) and 195 on the host (80 + 4; `build/unit` checks this), fewer when the pattern makes events it does not return (ones that started before the span, or have no note). More is the error "out of memory: too many events for the scratch pool": query a shorter span. Separately, `sp_query` fails with "more events than max" when more events start in the span than its `out[]` holds; it never returns a truncated list.

Static RAM, with the defaults: the library's own statics are the scratch pool, 16,384 bytes, plus 552 on a 32-bit target (`binds[]` in `structure.c`, 512, and a few counters): 16,936 bytes, which `make check32` prints. Each part is the caller's `sp_part`, 16,464 bytes. One part: 33,400 bytes; four: 82,792.

## Stack

The library recurses; `make stack` prints its frames (`-fstack-usage` with the shipped flags) and then, with `tools/stack_levels.sh`, the bytes each level of each recursion takes: the sum of the frames on the cycle of calls that one level makes, function by function, and the totals at `sp.h`'s limits. The figures below are host arm64 clang -O2. Rerun `make stack` with the firmware's compiler (JieLi PI32v2 clang) and check the chains in the script still match its inlining.

| Recursion | Limit (`sp.h`) | Bytes per level: the chain | At the limit |
|---|---|---|---|
| Query nesting (`sp_query`), one level per pattern node on the path | 64 (`SP_MAX_NEST`) | 1,648 worst for `euclid` with three patterned arguments, from `query` 144 + `with_args` 192 + 3 × `join_level` 304 + `apply_euclid` 96 + `apply_structure` 304. With patterned arguments, `echo` uses 1,584, `range` 1,440, `ribbon` 1,376, `zoom` 1,360 and `beat` 1,264. | 105,776 (64 × 1,648 + `sp_query`'s 304) |
| Code nesting (parser: calls, arguments, functions as arguments) | 32 (`SP_MAX_PARSE_DEPTH`) | 704: `parse_unary` 176 + `call` 272 + `parse_expr` 128 + `parse_term` 128 (a function as an argument is two levels for the same 704) | 22,528 |
| Mini-notation nesting | 32 (`SP_MAX_MINI_DEPTH`) | 752 from `slice` 144 + `stack_or_choose` 128 + `sequence` 208 + `element` 272 | 24,064 |
| Lambdas inside lambdas | 8 (`SP_MAX_LAMBDA_DEPTH`) | none of their own: each is a function argument, within the parser's levels | - |
| Compile-time walks of the tree (lambdas, `n()`/`note()`, the nesting check) | 64 (`SP_MAX_NEST`) | 96 (`subst`, lambda substitution), 64 (`map_node`, `sh_scan`, `pf_node`, `nest_height`), 48 (`node_unmark`) | 6,144 |

The host estimates at the default limits are 105,776 bytes for a query and 47,184 bytes for compilation. The hardware profile sets lower nesting limits in [strudel_device.h](../src/strudel_device.h) and checks available stack before descending. `sp_compile` rejects a pattern with more than `SP_MAX_NEST` nodes on a path ("pattern nested too deeply"), so a compiled pattern never fails a query for its depth. Lambdas are substituted while compiling, so they add nothing to a query.

The limits (and the pool sizes) can be set with `-D` when building the library and its user, e.g. `-DSP_MAX_NEST=32` to halve the worst query stack; `SP_MAX_VISITS` (65,536 node visits) and `SP_MAX_PIECES` (8,192 cycle pieces) bound a query's work rather than its stack.

## Firmware integration

`include/sp.h` opens with the contract: one caller at a time (no `sp_*` call, compile included, may overlap another, so none from an interrupt or a USB callback), what `sp_query` returns and when it fails, that `err` is written only on failure, how to keep a part playing through a typo (compile into a spare `sp_part`, `memcpy` it over the live one), and the RAM.

The firmware must provide `memcpy` and `memset` and its compiler's 64-bit integer division helpers, nothing else: no floating point, and no 64-bit overflow-checked multiply helper (`__mulodi4`; clang inlines `__builtin_mul_overflow` on 64-bit integers). `make check32` (run by `make test`, `tools/check32.sh`) builds the library with `-Werror` for each 32-bit target Apple's clang supports without a sysroot and fails on any other undefined symbol. What it needs there:

- `armv7m-none-eabi`: `__aeabi_ldivmod`, `__aeabi_uldivmod`, `__aeabi_memcpy`, `__aeabi_memcpy8`, `__aeabi_memclr4`, `__aeabi_memclr8`
- `i386-elf`: `__divdi3`, `__moddi3`, `__udivdi3`, `__umoddi3`, `memcpy`, `memset`

The FM-1's JieLi AC79 is neither: run the check once with JieLi's PI32v2 clang before integrating (add its target to `tools/check32.sh`), and rerun `make stack` with it.

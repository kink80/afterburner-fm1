# AFTERBURNER pattern engine

**Hardware profile** — AFTERBURNER 0.6.0 reports `AFTERBURNER v0.6.0-s24`, uses product `FM-1_681019` and provides six parts. The older host baseline, INFO examples, limits and protocol history below describe the development branch. Use [the device guide](DEVICE.md) for this release.

This fork adds Strudel-notation pattern tracks to Felucca 1.6.1 (branch `strudel`,
from a53ecf4). The editor protocol for pattern code is in "Editor protocol" below.

See the [hardware guide](DEVICE.md) for panel controls, limits, storage and installation.

## Ribbon loops and beats in uploaded code

Use AFTERBURNER 0.5.0 or later and upload one expression per track.
One cycle is one bar, and positions start at zero.

```js
n(irand(10).sub(7).seg(16)).scale("c:minor").rib(46,1)
```

`.rib(offset,cycles)` and `.ribbon(offset,cycles)` repeat a section of the
live pattern. The example plays source cycle 46 every bar. For a live
selector, change the ending to `.rib(slider(46,0,99,1),1)`. Turn the first
Home knob to pick a different source cycle from the next sixteenth onward.
Offsets and lengths can be fractional. A note spanning a loop boundary
is cut at that boundary, and a note already sounding at the source offset
starts at the beginning of each pass. A zero length gives silence.

```js
note(36).beat(2,32).slow(2)
```

`.beat(position,divisions)` gives the source value at that position one
division of the cycle. Here 32 divisions span two bars, so MIDI note 36
starts at step 2 of each 32-step loop (one eighth of a bar after the
downbeat) and lasts one sixteenth of a bar. For several hits in one bar
use `note(36).beat("0,7,10",16)`. Positive positions wrap, so 18 on
a 16-step grid plays at 2. Use a positive division count.

## Groove, slices and note repeats

Use AFTERBURNER 0.6.0 or later and upload one expression per part.
The panel FX menu is unchanged.

### Change the groove

| Method | What you hear |
| --- | --- |
| `.palindrome()` | Reverse every second cycle. |
| `.brak()` | Every second cycle plays at double speed, starting a quarter of a bar late. |
| `.inside(4,rev)` | Reverse each quarter of the bar separately. |
| `.outside(4,rev)` | Reverse a four-bar phrase. |
| `.press()` or `.pressBy(.5)` | Start each note halfway through its own duration, keeping its end. |
| `.swing(4)` or `.swingBy(1/3,4)` | Delay the second eighth of each quarter by one third of an eighth. |

Try `note("60 61 62 63 64 65 66 67").inside(4,rev).swing(4)`.
For straight eighths alternating with swung eighths use
`note("60*8").swingBy("<0 .5>",4)`.

### Rearrange the ANGLE loop

```js
n(irand(10).seg(16)).scale("c:minor").rib(46,1).bite(4,"0 0 2 1")
```

`.bite(count,indices)` divides the source into equal slices. This plays the
first quarter twice, then the third and second quarters. Each slice fills
its index's time slot. `.bite(4,slider(0,0,3,1))` lets you pick a quarter
and stretch it across the bar. `.zoom(.25,.75)` stretches the middle half.

```js
note("c3 eb3 g3 bb3").linger("<1 .5 .25 .125>")
```

`.linger(fraction)` repeats the opening fraction at its original speed.
Use positive fractions. Zero gives silence and a negative length is an error.

### Transform repeats and add note echoes

```js
n("0 3 5 7").plyWith(4,x=>x.add(n(2))).scale("c:minor")
```

Each note becomes four hits. The first plays unchanged and each following
hit adds two scale degrees. Use `n(2)` when adding to an `n(...)` pattern.
For a live count try `note(60).plyWith(slider(2,1,8,1),x=>x.add(note(2)))`.
A literal count can be 1–16 and a live count can be 1–8. Each successive
transformation adds nesting. The device limits a path to 12 nodes, so a
long chain can reach the limit even when its count is valid.

```js
note(36).beat(0,4).clip(.25).echo(3,1/8,.5)
```

`.echo(count,delay,feedback)` triggers new notes. Here the original hit
and two repeats are an eighth of a bar apart. Each repeat halves the
previous gain. The count includes the original and ranges from 1 to 16.
Each copy sets gain to a power of feedback, starting at 1. Very large
fractions use fixed-point rounding to keep the powers within range.

Each part can start 16 notes per sixteenth. A three-note chord with
`.echo(6,0,1)` produces 18 simultaneous starts and exceeds this limit.
Shorten the repeat count or spread the hits over several sixteenths.
All six parts still share eight voices.

## Historical host baseline

Host tests without the device build: `FELUCCA_HOST_ONLY=1 tests/run_tests.sh`.
It needs `build/gen/*.h` (not committed; the seven generated headers of 1.6.1,
copied from Virtual FM-1's `engines/felucca/generated/`). The device build
(`./build.sh`: JieLi toolchain, AC79 SDK, Docker) is not needed.

Skipped, printed by the script: M-UPGRADE entry (`ota_test`), update loader
(`ldr_test`), their ASan/UBSan runs (all need `build/felucca.fwsc`), and
`tests/target_budget.py` (needs `build/felucca.dis`).
Skipped because a tool is missing: the browser emulator (no `emcc`), the PHYS
reference test (no DaisySP checkout); inside other steps the web package builder,
`fm1pkg.js` logical image and official V15 restore checks skip themselves (they
need `felucca.fwsc` / `FM-1_v15.fwsc`). Node is present. Pillow is missing: the PNG renders of the UI test
(`tests/ui_render.py`) and the text-spacing check (`tests/text_spacing_test.py`) are skipped
silently by the script (the C lint and alignment checks still run).

Baseline on the development host (Apple Silicon macOS; the instruction counts
of the CPU-cost checks are host-specific, they are calibrated on another host):

- 98 golden renders, 0 changed, on 1 core, `FELUCCA_CPU2=0` and 2 cores;
  Felucca-Engines 108 renders as in golden.txt; 720 engine-switch sequences, 0 differ.
- UI renders: 233 screens x 10 palettes, 0 lint findings, alignment 0 off by 1 px.
- ASan/UBSan runs and fuzzers (editor 20000 seed 7, projects 5000 seed 13, samples 1000 seed 17) pass.
- Fails at baseline (Felucca code untouched): `perform_test`, check
  "FLANGER over REPEAT 1/16: +124, PHASER +157 (device ~2.1 / 2.7 %, at most 2.5 % each)":
  the PHASER host cost exceeds its bound on this host. Every other perform check passes.
- Warns at baseline: `regress` "CPU OVER BUDGET cpu/PHASE/00_BRASS: 796 instructions / sample,
  baseline 616 (+29 %, limit +25 %)" on the 1-core run (counted, does not fail the step).

The script therefore ends with `HOST TESTS FAILED` (exit 1) at baseline because of
the single `perform_test` check above; later tasks compare against this, not against zero.

## Playing

`firmware/src/spt.c` (the "playing" section) plays each pattern track; `tests/spt_test.c` checks it.

- **Time.** One cycle is one bar; cycle 0 starts at PLAY (and at a restart or MIDI Start). On
  the internal clock a bar is Felucca's own, 16 x `div_samples(1/16)`: 16 sixteenths as
  `seq_tick` counts a 1/16 track's steps (a whole number of samples each, no remainder carried)
  and as the click counts its beats, so a pattern stays with the step tracks and the click (it is
  4 x (`beat_samples()` mod 4) samples shorter than 4 x `beat_samples()`: 88,192 instead of 88,200
  at 120 BPM). Under the external clock a bar is 4 x `beat_samples()` at the measured tempo, 96
  pulses. A note fires in the 32-sample block where its
  begin falls, its off in the block where its end falls (offs before ons). The position is
  "cycle, samples into it": exact at a steady tempo. On the internal clock it is Felucca's own
  step position (a 1/16 track's in `seq_tick`, the click's) plus up to one block, and a tempo
  change while playing keeps it so (`spt_retime`): Felucca keeps the samples into the current
  1/16 step and compares them with the new step's length, so the pattern goes on from the same
  step and samples at the new length, placed so that its next bar line is the block where
  step 1 and the click's first beat fire. A slower tempo just after a bar line waits at the
  cycle's start until Felucca's step 16 has ended (one exception: at a tempo whose bar is not a
  whole number of blocks, a downbeat that played one block before step 1, as Ruling Y allows,
  stays played; a slower tempo set in exactly that block leaves it up to the rest of step 16
  before step 1, for that bar only). A big jump to a faster tempo late in a step (about 2.8 x
  or more, e.g. tap tempo or a GLO layer put back: Felucca then fires several steps in one
  block, up to 5 at 40 -> 240 BPM) can pass windows the main loop has not fetched yet: the
  pattern then catches up as they are fetched (`spt_room`), stopping a window short of the
  first one not fetched, so the notes it passes play as soon as they are fetched, within 4
  main-loop passes (64 ms; 43 ms the most the tests see) of Felucca's steps, none dropped or
  skipped. From then on each downbeat plays in step 1's block and every note at its fraction of the new bar (at a tempo
  whose bar is not a whole number of 32-sample blocks, every other downbeat may play one block
  early, as from PLAY).
  This holds for every way the internal tempo changes: the tempo encoder, tap tempo, the
  editor's parameter set, a GLO layer put back (all set `G_BPM`, which `spt_advance` reads every
  block); a project load stops the transport, and a song's sections do not change the tempo.
  A note the change moved past (a faster tempo) fires in the change's block or as the pattern
  catches up, never dropped as late (a stalled main loop drops notes, counted, as at a steady
  tempo); nothing already played plays again. Under the external clock the position follows
  the pulses: pulses since PLAY / 96 cycles plus the samples rendered since the last pulse,
  recomputed each block and never going
  back, so it stays within 1-2 blocks of each pulse over hundreds of bars (a hook in
  `midi_clock_pulse` calls `spt_pulse`). The measured tempo, and with it the bar, changes up to
  16 times a bar: the last position is then rescaled to the new bar (its samples into the
  cycle at the new length, the remainder carried: under 1/L of a sample per change, no drift),
  before a note is judged due or late, so a change drops no note. MIDI Continue resumes from
  the nearest pulse. Blocks where the external clock moves 0 samples change nothing.
- **Main loop and interrupt.** `spt_service()` runs once per pass of Felucca's main loop
  (`firmware/src/main.c`, right after `ui_input()`; the web emulator's `web_frame` mirrors it).
  It is the only caller of `sp_query` for playing: per track it fetches windows of 1/16 cycle,
  the one playing and the next 2 (at least 125 ms ahead at 240 BPM). Windows 0 and 1 of cycle 0
  have their own slots, kept ready, so PLAY and a restart play the downbeat at once. The audio
  interrupt (`spt_advance` in `events_block`, `spt_block` in `seq_tick`) only reads the slots
  and calls `trk_note_on` / `trk_note_off`. Each shared variable has one writer; a slot's window
  tag is written last (`RING_PUBLISH`, as Felucca's MIDI rings).
- **Limits.** 16 events per window (more, or any other query error: that window is silent and
  its message is the track's status); 32 sounding pattern notes per track (more: the new note
  is dropped and counted; no sounding note loses its off). A note whose window arrived too late
  is dropped and counted, never played late. `spt_status(t)` gives the last runtime error and
  the dropped count since the code was loaded. RAM: 6 slots x 396 bytes and a 512-byte off queue
  per track plus one spare window for the whole project.
- **Changes.** A re-upload takes over at the next window (within 1/16 cycle) in the same cycle
  count; the old code's sounding notes are released there. A clear releases them at once.
  STOP releases every pattern note (the position stays for MIDI Continue); PLAY and restart
  release and go to cycle 0. ROOT / SCALE changes and slider turns reach the notes from the next
  window on.
- **Interface.** `spt_service()` (main loop), `spt_block(track, n)` and `spt_advance(n)`
  (audio interrupt), `spt_status(t)` (`{msg, dropped}`). The plan's `spt_release_all(t)` is
  not there: the interrupt releases a track's pattern notes with `spt_release(track_t *)`
  (from `spt_start` / `spt_stop` and at a code switch); the main loop asks for it with
  `spt_switch(t, window)`, which `spt_load` (next window) and `spt_clear` (at once) call,
  because the main loop must not touch voices.
- **As any track.** Mute: no pattern notes. Solo of another track: silent, by the perform
  layer's mute, as Felucca's steps are (the notes still run underneath). A DRUM track gets the
  notes as played keys. Pattern notes send no MIDI out, as Felucca's step notes send none (only
  live keys do). Keys played on a pattern track sound over it. A pattern note's off releases by
  pitch (`trk_note_off`), so it also cuts a live key of the same pitch held on that track. The legacy arpeggiator, step playback and song chains are disabled.
  Clearing a row leaves it silent. A stored song cannot take over playback.

## Knobs and screen

`firmware/src/ui.c` (`home_slider`, `ui_spt_say`, `ui_msg_shown`), `firmware/src/ui_input.c` (the knobs, `spt_notice`),
`firmware/src/ui_draw.c` (`slider_fmt`, the cards, `home_code_line`), `firmware/src/editor.c` (upload errors);
`tests/spt_ui_test.c` (on `tests/ui_test.c`'s stubs: the knobs through `fm1_enc_take`), `tests/spt_test.c` (upload
errors on the message line, a degenerate slider), `tests/ui_render.c` (screens `pattern_home`, `pattern_home_4`,
`pattern_message`, `pattern_dropped`: the layout lint and alignment in every palette, FLAT, LINE and LARGE).

- **Knobs.** On HOME of a pattern track, KNOB k (1-4) turns slider k of its code: the k-th `slider()` in the code's
  order (`sp_slider`'s index). One detent moves it by its step, or by (max - min) / 128 without one, clamped to
  min .. max (`spt_slider_turn`); KNOB ACCEL (MENU) applies as on any knob, over the slider's detents from min to max
  (`spt_slider_span`: a slider of 32 detents or fewer is never accelerated, as Felucca's narrow values). The notes
  change from the next window (1/16 cycle). A slider with no range (min >= max, which the engine does not clamp)
  stays as it is. Unused knobs stay idle. Home on a panel pattern uses the assignments
  described in [Home performance controls](DEVICE.md#home-performance-controls).
  LEVELS retains the first four mixer levels. Use the edit pages for sound parameters.
  Slider turns are not recorded as automation or available as MIDI Learn targets.
- **Cards.** A slider's card reads `S1` .. `S4` and its value: an integer where the value, min, max and a detent
  are whole numbers; else the fewest places (1..3) that show all four, or, where none does (no step: a 128th of the
  range), the fewest in which one detent moves the last place: `4`, `-1.5`, `0.25`, `0.500` (0..1, no step), `1000`
  (100..8000, no step). The gauge spans min .. max; a slider with no range is DIM, without a gauge. Under MENU >
  LARGE its value keeps one face over its range (#251, sampled at up to 255 detents).
- **The code's first line.** HOME's footer shows the selected pattern track's first line (lines of blanks skipped,
  tabs as spaces, ellipsised at the footer's end) in place of the step bars (its steps are silent). HELP's hint and
  MIDI LEARN's line still take that row when they show.
- **Message line.** Felucca's header message (`ui_say`, 40 frames) says, led by the track (`T1`):
  - an upload's error: any failed `SPT_BEGIN` / `DATA` / `END` / `CLEAR`, with the line and column where it has
    them: `T1 3:14 mini: '[' is not closed`; a request for no track: the message alone. A failed `GET` (a read)
    says nothing; nor does a request that succeeds.
  - a runtime error or dropped notes (`spt_status`), polled once per main-loop pass (`ui_notices`), said once per
    change: a new message, more notes dropped (`T1 12 notes dropped: computed too late`, the count since the code
    was loaded first), or the same error after a new upload. Dropping that goes on keeps the line showing.
  `ui.msg` holds the 23 characters that fit it, so everything that reads it reads as in Felucca; the header shows
  the whole message (up to 71 characters) while it is the one showing (`ui_msg_shown`), ellipsised where the line
  ends.

## Editor protocol

`firmware/src/editor.c` (`ed_spt_handle`) and `firmware/src/spt.c` (the "uploading" section);
`tests/spt_test.c` (`requests_test`) sends the requests as an uploader does. This is the
contract for the uploader (Virtual FM-1's `strudel_upload`), against Virtual FM-1's app and a
real FM-1 running the fork alike.

**Framing** is Felucca's editor SysEx (`web/EDITOR_PROTOCOL.md`): `F0 7D 46 4C cmd args.. F7`,
every byte 7-bit, at most 640 bytes between F0 and F7, one request at a time, one reply per
request with the same cmd. Field encodings:

- **u14**: an unsigned 0..16383 in two bytes, low 7 bits first (`v & 127`, `v >> 7`). Unlike
  Felucca's parameter values, there is no +8192 offset.
- **q32**: a 32-bit value in five bytes, 7 bits each, least significant first: `u & 127`,
  `u >> 7 & 127`, `u >> 14 & 127`, `u >> 21 & 127`, `u >> 28` (the top byte holds 4 bits).
  Signed values are two's complement: read the 32 bits back and cast to `int32_t`. Slider
  values are q16 (value x 65536, as `sp_slider`): `slider(-1.5, -3, 3, 0.5)` reads value
  -98304, min -196608, max 196608, step 32768.
- **text**: ASCII bytes, then a 0.

### Requests (cmd ids 82..86)

| cmd | name | request args | reply after `track, 0` (success) |
|---|---|---|---|
| 82 | `ED_SPT_BEGIN` | track, length (u14) | nothing |
| 83 | `ED_SPT_DATA` | track, offset (u14), 0..512 code bytes | bytes received so far (u14) |
| 84 | `ED_SPT_END` | track | slider count (1 byte) |
| 85 | `ED_SPT_CLEAR` | track | nothing |
| 86 | `ED_SPT_GET` | track, offset (u14) | see below |

`track` is 0..5 (parts 1..6). Every reply starts `F0 7D 46 4C cmd track rc`:
`track` repeats the request's first byte (127 when the request has none), `rc` is 0 for
success, 1 for an error.

**Error reply** (`rc` 1), the same for all five: `track, 1, line (u14), col (u14), message
(text)`. The message is at most 63 characters. Line and column are 1-based where the error has
a place in the code (a compile error, a bad byte), else 0.

**GET reply** (`rc` 0): `track, 0, length (u14), offset (u14), n (u14), n code bytes, slider
count (1 byte), per slider value min max step (q32 each, q16 values), dropped (q32), message
(text)`.

- `length` is the track's code length (0: no code, a step track), `offset` repeats the
  request's, and the `n` code bytes are the code from `offset`, `n` = min(length - offset, 448).
  The uploader reads the whole code by asking again at `offset + n` until it reaches
  `length` (2,000 bytes: 5 requests). Every reply carries the sliders and the status.
- At most 448 code bytes per reply, not 512: with 4 sliders (80 bytes) and a 63-character
  message, a reply is 610 bytes between F0 and F7, inside the 640-byte frame. With 512 code
  bytes it would be 674.
- The sliders are the pattern's `slider()` calls in order (at most 4, `SP_MAX_SLIDERS`), each
  with its value as turned now.
- `dropped` and `message` are `spt_status`: the notes dropped since the code was loaded and
  the last runtime error (a query error, or why notes were dropped); "" for none.
- An offset past the code's length is an error.

### Uploading

1. `BEGIN track length` starts an upload of `length` bytes (at most 2,000) to the track. Any
   upload already in progress, to any track, is dropped.
2. `DATA track offset bytes`, repeated: the first at offset 0, each next one at the offset
   where the bytes so far end (the `bytes received` of the last reply), at most 512 bytes each.
   A frame of 3 + 512 argument bytes is 519 bytes between F0 and F7.
3. `END track`: once `length` bytes are in, the track compiles and plays the code, from the
   next 1/16 cycle (`spt_load`). The reply gives its slider count.

The code waits in one 2,000-byte staging buffer, apart from the tracks' code, so the track plays
its old pattern during the upload and keeps it if END fails. `BEGIN` with length 0, then
`END`, clears the track, as `CLEAR` does. `CLEAR` does not touch an upload in progress.

Errors (each an error reply; a failed request never changes what a track plays). A failed
BEGIN, DATA or END ends the upload in progress, so the uploader starts again with BEGIN, except a
malformed one (the wrong number of argument bytes, the first row): that is refused and changes
nothing, and an upload in progress goes on.

| request | error | message |
|---|---|---|
| any | wrong number of argument bytes (DATA: fewer than 3) | `malformed request: N argument bytes` |
| any | track not 0..5 | `no such track` |
| BEGIN | length over 2,000 | `code too long: N bytes (at most 2000)` |
| DATA, END | no BEGIN, or BEGIN was for another track, or the upload ended | `wrong order: no upload begun for track N` (N 1-based) |
| DATA | more than 512 bytes | `chunk too long: N bytes (at most 512)` |
| DATA | offset is not where the bytes so far end | `offset gap: expected offset N` |
| DATA | the bytes run past BEGIN's length | `data past the length given at begin: N bytes` |
| DATA | a byte other than 0x20..0x7E, `\n`, `\t` | `byte 0xHH at offset N: only printable ASCII, newline, tab` (offset in the whole code; line and column set) |
| END | fewer bytes in than BEGIN's length | `incomplete: N bytes in of the length given at begin` |
| END | the code does not compile | the engine's message, with its line and column |
| GET | offset past the code's length | `offset past the code: N bytes` |

### INFO

The fork's INFO reply (cmd 1) differs from Felucca 1.6.1's in two places; everything else,
including every capability tag, is unchanged:

- The name: `FELUCCA+STRUDEL v1.6.1-s1` (`FELUCCA_INFO_NAME " " FELUCCA_VERSION "-s1"`).
  `FELUCCA_INFO_NAME` is a build define, default `FELUCCA+STRUDEL`. Felucca's own reads
  `FELUCCA v1.6.1`. An uploader tells the two apart by the `FELUCCA+STRUDEL` prefix.
- **SPT 1**: one more capability tag after Felucca's last (`45 01 05`, CUSTOM's colours):
  `58 01` + the most code a track holds (u14, 2000: `50 0F`). `0x58` is the first byte of the
  tag. Felucca's tags are a letter, the version 1, and fixed payload bytes; `0x58` is not one
  of Felucca's letters. The uploader refuses a device without this tag.

`SPT_INFO=0` builds the 1.6.1 INFO unchanged: Felucca's `tests/editor_test.c` counts INFO's
tags back from its end, so `tests/run_tests.sh` builds that test with `-DSPT_INFO=0`.
`tests/spt_test.c` checks the fork's INFO. The M-VAVE identity (`FELUCCA_ID`: FM-1_916 in a 1.6 release build) does not change.

## Saved with the project

`firmware/src/spt.c` (the "saving" section), `firmware/src/project.c` (`spt_obj_*`),
`firmware/src/storage.c` (long objects, `st_l*`), `firmware/src/editor_backup.c` (ids 10..14);
`tests/spt_store_test.c` checks it against simulated NOR flash.

**Shared pattern memory.** Six parts share a 65,536-byte arena with a 16,384-byte
limit per compiled tree. The main loop compiles into a separate buffer. It checks both
budgets before moving live data. The audio interrupt uses separate event queues.
An edit that would exceed either budget returns "PATTERN MEMORY FULL" or
"PROJECT TEXT FULL" without overwriting the playing pattern.

**What is kept.** The FUNB project stores six instruments and omits the old step grids.
Pattern versions 3 and 4 have a 96-byte header. An optional 32-byte slider block
for T5 and T6 shares the 8,000-byte source budget. Each track stores up to
2,000 bytes of code. Version 4 also includes 63 bytes of harmony. The complete
payload fits in 8,159 bytes. The loader also accepts four-part FUNA projects
and pattern versions 1 and 2, with their 88-byte header and optional 59 bytes of harmony.
Earlier firmware cannot read new saves.

**Bound to its project.** The binding is the CRC-32 and the length of the project's bytes as
stored (the project object's commit record: its payload CRC and length; the autosave's for
`OBJ_SPTAUTO`). A copy plays only with the project it names: a load takes the newest whole copy
whose binding matches the project now in the slot (or the autosave restored), else none. So a
project stock Felucca saved over a fork slot, a stock autosave, or a project a power cut left
without its code loads with no pattern track. Felucca's projects are not touched: the binding
lives in the pattern object only. A project saved again byte for byte the same (the same music,
the same name) is the same project and keeps its code.

**Objects.** One long object per project slot, `OBJ_SPT0 + slot` (slots A..D), and one for the
autosave, `OBJ_SPTAUTO`. Their type ids come after Felucca's (`OBJ_COUNT`), so `st_load` /
`st_save` never take one and no address or layout of Felucca's objects changes. A long object
has two copies (A, B) of two 4 KB sectors each: the commit record (Felucca's `st_hdr_t`: magic,
type, copy, seq, length, payload CRC, its own CRC) at offset 0, the payload from offset 32 on (up
to 8,160 bytes).

**Atomic.** A write goes to the copy that does not go with the project there now (the current
one when neither does), with a seq newer than both: it erases the sectors the payload needs,
programs the payload, reads it back against its CRC, and only then programs the commit record
(offset 0, last), and reads that back. The record covers all six tracks, so a power cut
anywhere in a write leaves the old set of six tracks whole or the new set whole, never tracks of
both. With the binding, a power cut anywhere in a save leaves each project with its own code:
the test cuts power at each of a save's 79 flash steps, and every one leaves the old project
with the old set (79 old, 0 mixed, 0 with another project); the save that finishes loads the new.

**Flash addresses on s3.** Pattern copies for projects A and B occupy
0xAC000..0xB3FFF, C and D occupy 0xC0000..0xC7FFF and the autosave uses
0xD4000..0xD7FFF. Each gets two 8 KiB copies. Settings, autosave data and
the FM6 banks also use separate sectors after the samples. The storage driver
checks the corresponding sample header before each write. SLOOP's fourth
sample stays outside the writable range. The host simulator uses its own
virtual addresses 0xE8000..0xFBFFF.

**When.**
- A project save (SAVE > PROJECT, the editor's save) writes the slot's object first, bound to
  the project about to be saved, keeping the copy bound to the project still there; then the
  project. A failed object write fails the save (SAVE ERROR) with both as they were. With no
  pattern code, the head alone is written only when a copy holds code bound to the very project
  being saved; else nothing, so Felucca's own saves write what they always wrote.
- A rename (a new name is new project bytes) first writes the slot's code again, bound to the
  renamed project, so it keeps its code.
- PROJECT ERASE first overwrites each copy holding code bound to the project (the head alone,
  bound to none; after a re-save with only the code changed both copies are bound to it), the
  older first: a power cut in between leaves the project its newest code, never the code it
  replaced. So the same project bytes stored again later (by stock Felucca) load with no code.
- A project load (the PROJECT page, the editor's load) clears every pattern track
  (`project_restore_runtime`: a project brings no code), then loads the slot's copy bound to it.
  No such copy (a project saved by stock Felucca, or saved here without code), a damaged one (a
  commit record or CRC that fails), or one that is not a whole store: the project loads, with no
  pattern track. A newer copy damaged: an older one bound to the project loads, whole. A track
  whose stored code no longer compiles comes back without code; the others load.
- A loaded track is loaded fresh: no slider value carries over from the code playing before.
  Then each slider takes its stored value, unless that equals the value the code writes. So a
  slider written outside its range (`slider(5)`, range 0..1) comes back at 5, not clamped.
- **Autosave**: it covers the pattern code, as it covers the rest of the music. `autosave_sig`
  hashes the packed code and slider values, so a new upload, a clear or a slider turn counts as
  a change. A write puts `OBJ_SPTAUTO` first, bound to the autosave about to be written (as a
  project save: one or two sectors), then `OBJ_AUTOSAVE`. If writing `OBJ_SPTAUTO` fails, the previous complete
  autosave stays in place. The panel reports AUTOSAVE FAILED and the firmware
  retries after the retry interval. The power-on restore loads the copy of
  `OBJ_SPTAUTO` bound to the autosave restored. RESTORE LAST OFF, or no restore, leaves no
  pattern track.
- **CLEAN INIT** (the track's) clears its code and leaves the part silent. The undo brings the sound
  back, not the code. INIT, a sound load and an engine change keep the code.
- **A song** does not load these objects (see "Playing").

**Backup (BACKUP_LIST / GET / PUT, cmds 65..67).** The fork lists 18 objects: Felucca's 13 and

| id | object |
|---|---|
| 10..13 | the pattern code of slots A..D (`OBJ_SPT0 + slot`, the copy bound to the slot's project) |
| 14 | the pattern code playing now: the music's, with id 0, bound to id 0 as listed |

each as packed above (0 bytes: none; a slot whose object is bound to another project lists 0
bytes). LIST gives their length and CRC as for any object; GET reads 10..13 from flash and packs
14 from the tracks at each request, so a slider turned between LIST and GET changes id 14 (the
reader sees a CRC mismatch and asks again). PUT checks the length at begin (0, or 88..8,147
bytes), writes the pieces straight into flash, in the object's copy that is not bound to the
project there (id 14: in the autosave object's), and at commit reads them back: a CRC that does
not match, or a store that is not whole, is refused (rc 2) with nothing committed. Ids 10..13 are
then committed (rc 4 if that write fails); one bound to another project than the slot's is kept
but never plays. Id 14 is loaded into the tracks from there and never committed, so the
autosave's own copies stay as they were; code in it bound to another music than the one the last
PUT of id 0 sent is refused (rc 2). Any other write of a long object
between pieces (a save, PROJECT ERASE, the autosave) ends the PUT (rc 5, start again), as a project
save ends one of Felucca's objects.
- **Restore order.** A restore of a project slot (ids 2..5) also drops any code bound to the
  project restored (every copy, as PROJECT ERASE), and the code bound to the slot's old project no longer matches. A restore of
  the music (id 0) clears the tracks' code. So a fork backup restores 10..13 after 2..5 (their
  binding is the project as stored, which a restore of 2..5 stores again byte for byte), and 14
  after 0. A stock backup has neither, and its slots and music come back without code.
- `SPT_BACKUP` (default: `FELUCCA_FLASH`) builds the list. `SPT_BACKUP=0` gives Felucca 1.6.1's
  13 objects and refuses ids 10..14. Felucca's `tests/backup_test.c` counts 13 objects and expects
  id 10 to be refused, so `tests/run_tests.sh` builds it with `-DSPT_BACKUP=0`, as it builds
  `editor_test.c` with `-DSPT_INFO=0`. The test file is not edited.

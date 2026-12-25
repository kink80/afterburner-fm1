# AFTERBURNER on the M-VAVE FM-1

AFTERBURNER 0.9.1 retains the s19 project layout. Look for `FM-1_681019` in the
updater and `AFTERBURNER v0.9.1-s28` in editor INFO. The MIDI port advertises `FM-1 AFTERBURNER`.
On macOS it may still appear as `Felucca`. Check the updater and editor IDs.
This release is based on Felucca 1.6.1.

## Before installing

> **Upgrading from 0.6.0 or earlier** — Tracks that previously displayed CODE load empty in 0.7.0 and later. Saving over the project writes those tracks as empty. Keep the original expressions elsewhere and convert them into editable steps and FX before importing them again.

> **Switching firmware can erase user data.** On one physical FM-1, the 0.1.0 release installed from Felucca + Strudel s19 and retained all four saved projects with their patterns. After switching to stock V15 and installing 0.1.0 again, slot D was empty, the saved pattern data for all four slots and all three user samples were gone, and settings had changed. A visible project name does not guarantee its patterns survived.
>
> Before you switch, verify your backup includes the pattern objects for A–D, any unsaved working pattern, settings, presets and user samples. Keep the original audio separately. USR3 is read-only in this release. Restoring it requires a separate compatible writer. If you have no way to restore data you need, stay on the current firmware.

1. Export a full backup with the editor for the firmware currently on the FM-1.
   Keep the file off the device and check it contains your projects, presets and samples.
   Older step sequences and song chains stay silent in this build. Use a spare project
   slot for your first test.
2. This s19 layout shares storage with SLOOP. Projects A–D and user presets
   share their original sectors. Saving into an occupied slot may replace a SLOOP
   project. Start in an empty slot. The two formats are not interchangeable.
   Strudel uses free space after the audio in USR1–3. Existing samples fit when
   the complete objects including headers are at most 40, 40 and 48 KiB respectively.
   A larger set blocks writes in overlapping sectors. New uploads to USR1 and USR2
   are limited to 40 KiB including the header. Check size before starting any upload.
   USR3 is read-only for samples and SLOOP's USR4 is unavailable.
   Uploading larger samples in another firmware could overwrite Strudel data.
   Use s3 or later. Earlier builds mishandle the second note and lack access to storage on UC25HQ80 units.
3. Have the official M-VAVE V15 file and a recovery plan ready. While the device
   still responds over USB, the same installer accepts the unmodified official
   `FM-1.fwsc` for rollback. Its SHA-256 must match `STOCK_V15_SHA256` in
   `tools/fm1_install.py`. If it no longer boots or responds in update mode,
   recovery may require [FM-1-transporter](https://github.com/kurogedelic/FM-1-transporter).
   Reinstalling firmware does not restore your personal data.
4. The simulated updater, host playback and static memory checks cannot establish
   that this will boot or meet the audio deadline on your unit. Use stable USB power
   and a data cable. Close other MIDI applications.

## Install over USB

Download **afterburner-0.9.1-source.tar.gz**, **afterburner-0.9.1.fwsc** and **SHA256SUMS**
from the [release page](https://github.com/kink80/afterburner-fm1/releases/tag/v0.9.1).
In the download directory, verify the files, then extract the source. Put the firmware alongside the extracted README.
On macOS or Linux with Python 3 installed, run the following in the download directory.

```sh
grep -E '  afterburner-0\.9\.1(\.fwsc|-source\.tar\.gz)$' SHA256SUMS | shasum -a 256 -c -
tar -xzf afterburner-0.9.1-source.tar.gz
cd afterburner-fm1-0.9.1
cp ../afterburner-0.9.1.fwsc .
python3 -m venv .venv
. .venv/bin/activate
python -m pip install mido python-rtmidi
python tools/fm1_install.py --info
```

On Windows use PowerShell with `py -m venv .venv` and `.\.venv\Scripts\Activate.ps1`.
Compare `Get-FileHash .\afterburner-0.9.1.fwsc` against SHA256SUMS.

After a successful checksum and identity check, start the interactive installer.
Confirm the port and package. Leave USB connected until the reboot completes.

```sh
python tools/fm1_install.py afterburner-0.9.1.fwsc
python tools/fm1_install.py --info
```

To return to stock, download the [official V15 image](https://github.com/m-vave/fm1_open/blob/b178ac43c25f010c60a878056fb5331fe693fd62/sdk/firmware/FM-1_015.fwsc)
using GitHub's raw download button. Put the file in the same directory and run
`python tools/fm1_install.py FM-1_015.fwsc`. The installer verifies that image by checksum.
If a transfer is interrupted, keep the same device connected and follow the installer's
recovery instructions. Do not bypass identity or loader checks.

## First hardware check

> These instructions cover 0.9.1. Some illustrations show older screens. See the [previous panel guide](https://github.com/kink80/afterburner-fm1/blob/v0.9.0/docs/DEVICE.md) for 0.9.0.

Start with low monitoring volume. Press **ARP** once from HOME. Enter a few notes,
turn SELECT while stopped to audition individual notes, then press PLAY. Change
parts with ALGO and leave the first one playing. On the drum part use the first
eight black keys to select a kit voice and the white keys to toggle its hits.
Try a kick on the first beat and a snare on the second. Confirm both play.
Stop, save to a spare slot, reload it and check the rows before cycling power.
If you see SAVE ERROR or AUTOSAVE FAILED, keep the unit powered while you copy
out any new work and check the sizes of USR1–3.

| Control | Action |
| --- | --- |
| FX | Open the pattern effects. Turn PRESETS right for the stack, left for detail. Holding FX here leaves the mix alone |
| SCL | Open Harmony. Tap again to switch between chords and scales. Hold for Follow |
| GLO | Open the six-part mixer. Tap again to return |
| ARP | Open Notes. Tap on a step for detail. Hold on the main grid for Instruments |
| SEQ | Open Rhythm. A second press stays on Rhythm |
| ALGO | Change instrument |
| SELECT | Move through notes or FX slots. SEQ leaves SELECT unused |
| OCT− / OCT+ | Jump eight blocks, eight positions inside a rest, or one page of 16 drum pads |
| REC / EDIT | Insert a rest or delete a melodic cell in Notes |
| K1–K4 in Notes | Pitch or drum hit, repeats, weight, probability |
| K1–K4 in Euclid | Hits, steps, rotation, rate |
| OCT− / OCT+ in SEQ | Previous or next generator |
| PRESETS in SEQ | Right for timing (K1 written ARP positions, K2 duration in bars), left for generator controls |
| LFO in Rhythm | Bypass or restore STRUCT while it is selected |
| REC in a generator | Print the loop to Notes. In STRUCT, reset the grid. RIB stays live |
| First black key in melodic FX | Insert ADD. Tap LFO to edit its offsets |
| Second black key in melodic FX | Insert UNISON. K2 selects 1–3 oscillators |
| Third black key in melodic FX | Insert VIBRATO. K2 sets depth. Hold LFO and turn K4 for rate |
| Fourth black key in melodic FX | Insert PITCH. K2 shifts the whole note. Hold LFO for a sweep |
| SAVE | Tap for project save, hold to undo one pattern edit |
| HOME | Return one level. Hold in step detail to go straight to performance |

Six parts share eight voices. Each part can use 2,000 bytes of pattern text,
including all its drum lanes. The project holds 8,000 bytes in total.

Compiled patterns share 64 KiB. Each can use up to 16 KiB. Shortening or
clearing one immediately frees space for the others. If you see **PATTERN
MEMORY FULL** or **PROJECT TEXT FULL**, the previous pattern keeps playing.
Try shortening another part first. Event density and nesting also have limits.

You can load s16 projects. T5 and T6 start with empty patterns. Saving in
s28 uses the same six-part format as s17. Firmware s16 cannot read it. Save to a different slot
to keep the original. Legacy step grids are omitted from new saves.

Use AFTERBURNER 0.2.0 or later to edit projects with weighted groups, STRUCT
or ADD. Use 0.3.0 or later for chance on a whole group. Use 0.4.0 or later
for patterns with automated DETUNE, UNISON, VIBRATO or PITCH. The 0.8.0
panel decoder cannot read weighted rests. Keep a separate copy before
saving a pattern with a weighted rest if you need to return to 0.8.0.

**Importing patterns in this build** requires [editable panel data](STRUDEL.md#editable-patterns).
Convert source expressions to note or drum steps, effects and knob assignments
before transfer. Old tracks containing only expressions load empty.

To fit all six instruments, hardware delay is capped at about 500 ms
(previously 743 ms). The legacy slicer buffer is 23 ms per part
(previously 186 ms). Pattern FX stutter has its own buffer.
The hardware build uses one font rasterization phase, 12 levels of
pattern nesting, eight levels of parser and mini-notation nesting and three levels
of nested lambdas. It reserves stack space for error handling.

### Six-part mixer

![T3 selected with its filter and three other assignments](images/angle-glo.png)

Tap **GLO** to see all six faders. Turn **ALGO** to select a track, then
**PRESETS** to change its level. The other five levels stay put. **MASTER**
changes the volume of the whole mix. Use the track levels to balance parts.
A separate VOL effect is useful for changes within a pattern.

**K1–K4** follow the selected track’s [Home assignments](#home-performance-controls).
For example, select HPF in **FX**, hold **EDIT**, select AMOUNT with **SELECT**,
turn **K1** and release **EDIT**. On GLO or Home, K1 now changes that track’s
filter cutoff. Empty assignments stay idle.

- Tap **REC** to mute the selected track or hold **FX** in GLO to solo it.
  A muted part stays muted when you change its level. In this view the whole
  drum kit is one instrument.
- Tap black keys **1–6** to mute or unmute parts directly. The individual
  drum mutes stay as you left them.
- Turn **SELECT** for tempo. **OCT− / OCT+** select internal, USB or TRS
  clock. With an external clock, the connected device sets the tempo.
- Tap **GLO** again to return to your previous pattern position or Home.

Use **FX** on the instrument for sound changes. For reverb, tap white
key **15** in Pattern FX and turn **K2** for the amount. **REV** on white
key 1 reverses a pattern.

### Direct controls

![Effect detail, full stack and instrument follow controls](images/strudel-controls.png)

**SCL** is marked **SEL** on some panels, between FX and ENV. Hold it to change the selected
part's follow mode with K2 or SELECT. K1 or ALGO selects a part, K3
changes octave and K4 sets the voice mode. Release to return to the
previous view. Drums keep their original pitches.

Tap **FX** to edit the pattern chain. Turn **PRESETS** right for the
overview or left for detail. Hold **FX** from Home to solo the current part
or drum lane until release. Holding **FX** inside the FX editor leaves the
mix alone. A tap still returns from an FX value pattern.

**GLO + SELECT** changes tempo. In the pattern editor **GLO + REC** toggles
mute for the selected part or kit lane. In Instruments, REC alone does
the same. HOME always returns to performance.

In Notes, **tap ARP** to [edit the selected step](#step-detail).
The LFO and ENV grouping shortcuts apply only inside FX value patterns.

### Home performance controls

![Assigning LPF to K3 and editing the beat on Home](images/strudel-performance.png)

Each instrument has four Home knobs. Blank slots stay idle. A kit shares
four slots across its drum lanes. The sound itself stays editable on the
sound pages. HOME LEVELS keeps the first four levels.
[RIB](#live-rib-on-angle) uses the same assignment rules as other generators.
Your four pins stay in place when you switch generators.

1. Open **SEQ** on a written pattern or select an existing **FX** slot.
2. Hold **EDIT** to see the Home assignments. Choose the parameter with
   **PRESETS** in SEQ or **SELECT** in FX. SEQ offers the current generator's
   four controls. FX offers AMOUNT where available, EVERY, LENGTH and ON/OFF.
   PAN, VOL, LPF, HPF and PITCH also offer DEPTH and SPEED.
3. Turn the destination **K1–K4**, then release EDIT. A rhythm pin follows
   the same knob position when you change generators.
4. To unassign, choose CLEAR and turn the destination knob. Moving an effect
   with **EDIT + PRESETS** moves its assignments with it. Deleting the effect
   clears its assignments. Save the project to keep your layout.

### Automatic modulation

![Seven-bar triangle pan, two-bar smooth random filter and pattern volume](images/strudel-modulation.png)

Tap **FX** from Home to open Pattern FX. Add a low-pass filter
with white key 9, or tap **ENV** then white key 10 for volume. Tap **LFO**
on a static control for sine, again for cosine and again for OFF. Press PLAY.
The transport drives PAN, VOL, LPF, HPF and PITCH independently, even during
a single long note. Existing s13 sine, cosine and curve settings still load.

Hold **LFO** and turn the four knobs to set up a source.

| Knob | With LFO held |
| --- | --- |
| K1 | CURVE, SIN, COS, TRI, SAW up, DOWN, SQR, RAND, PERLIN or PAT |
| K2 | Minimum, in Hz for filters, −100 to +100 for pan, 0–100% for volume or −250 to +250 cents for pitch |
| K3 | Maximum in the same units |
| K4 | Time for one pass, from x8, x4 or x2 per bar to any whole number of bars from 1 to 64 |

For a slow stereo sweep, add PAN with **ENV** then white key 9. Hold
**LFO**, choose TRI, set −100 and +100, then set TIME to 7 bars. Release
LFO. The graph shows one pass. RAND holds one value per pass. PERLIN
glides between successive random values. CURVE retains its fixed one-bar
shape. Filter limits and steps use the same 106 cutoff positions as K2.

Tap LFO on a triangle, ramp, square or random source to turn it off.
Use **REC** in the FX stack for temporary bypass with settings preserved.
K2 in the stack or AMOUNT on Home shifts a configured range or value
pattern. Values stop at the control limits. Home SPEED changes duration.
Home DEPTH adjusts the span of a wave and stays idle for PAT.

### Value patterns

![Volume steps, alternate group and resulting volume pattern](images/strudel-values.png)

Hold **LFO**, turn **K1** all the way right to **PAT**, then release LFO.
The first value starts at the effect's current amount. Tap LFO on a PAT
effect to reopen it. Each effect has its own steps and clock.

- Play keys from left to right for low to high values. Each key writes
  and advances. All 27 keys work here, including black keys on drums.
- Turn **SELECT** or **K3** to pick a step. The **+** slot appends.
  **K1** adjusts the value, **K2** moves eight positions at once and
  **K4** changes the duration of the entire pattern.
- After entering values, tap **LFO** for SPLIT or **ENV** for ALT.
  **K1** chooses SPLIT, ALT or RANDOM (PICK). **K2** sets how many values
  to include, ending at the last value played or the one you selected.
  Tap **LFO** to apply, play the next value to continue or tap **EDIT** to
  cancel. ADD and PAT use one value at a time, so only K1 and K2 are active.
- Hold **LFO** for detailed editing. Inside a group, tap **ENV** to
  change mode. **FX** goes up one level and returns to the stack at the top.
- **REC** inserts the base value. **EDIT** deletes the selected item.
  Hold **SAVE** to undo the last change.

Try VOL values 100, 25, 50 and 75. Select 50 and tap LFO twice. SPLIT
plays both 25 and 50 within the middle third. ALT chooses 25 on one
pass and 50 on the next. PICK makes one repeatable random choice per
pass. The three modes correspond to `[25 50]`, `<25 50>` and `[25|50]`.
The keys and knobs edit this structure directly.

Each instrument has six detailed modulation slots shared across its kit
lanes. A value pattern fits up to 16 entries per level, three nested
group levels and 48 total values and group headers including the root.
The instrument's 2,000-byte source limit still applies. Simple LFO taps
use the original compact settings. Use s14 or later to edit the new
patterns. Earlier builds cannot interpret their extra settings.

PAN offsets the instrument's stereo position from −100 (left) to +100
(right). It affects the whole kit even if added on one drum lane. Active
pan offsets add together. The shared send buses remain mono. VOL controls
the audio of the selected pattern or drum lane, including sustained notes.
GAIN sets velocity on each new event. These panel effects use the FM‑1
audio engine. They do not add a JavaScript expression editor.

### Scale changes and groups of notes

![Modal Arp in G, step seven and its two notes](images/strudel-groups.png)

To play the forward phrase from [arp.js](https://github.com/kink80/strudel_tunes/blob/main/arp.js), start with an empty melodic part.

1. From Home tap **SCL**. Turn **PRESETS** to **MODAL ARP** and press G.
   The loop runs G minor for three bars, G major for one, E♭ Lydian for two
   and D Phrygian for two. Another key transposes all four positions.
2. Hold **SCL** and set K2 to **SCALE**. Release it. Tap **SCL** for Scales and
   set K3 to −1 to match the register in the example. **SELECT** picks
   the position. K1 changes its root offset, K2 picks AUTO or one of 23
   scales and K4 changes its bar count. K3 affects the whole selected part.
   Tap SCL again for chords. Both views share roots and durations.
3. Tap **ARP**. With the input octave at zero, play **C4, REC, E4, REC,
   G4, REC, C5**. The display shows degrees 0, 4, 7 and 12. REC enters a rest.
4. With C5 selected, tap **ARP** and play **G4** to make `[12 7]`. Tap
   **HOME** and press **REC** to enter the final rest. Press **PLAY** to hear `0 ~ 4 ~ 7 ~ [12 7] ~`.
   To hear the reversed phrase, add REV from Pattern FX.

#### Reading and weighting notes

| K3 weights one note | Tap ARP on step 2 | Turn PRESETS and play two keys |
| --- | --- | --- |
| ![Weight two](images/arp-weight.png) | ![Split with one note and an empty slot](images/arp-detail.png) | ![Three notes in Random mode](images/arp-random.png) |

ARP shows up to eight equal blocks. Turn **SELECT** to move one block at a time
or tap **OCT− / OCT+** to jump eight. Blue down and green up chevrons
mark negative and positive offsets. Zero is neutral. A violet right
chevron gives the number of members in a group. A blank cell is a rest.
The orange outline follows your selection, independently of playback.

**K3** sets relative time from 1 to 8. In `C4@2 D4 E4` the first note
starts once and occupies half the phrase. D4 and E4 get a quarter each.
**K2** sets repeats. In `C4*2@2 D4 E4` C4 sounds twice in that same half.
**REC** enters a rest. Replacing the first note with REC gives
`~@2 D4 E4`, equivalent in time to `~ ~ D4 E4`. Select the blank cell
to adjust its weight. An envelope or gate can shorten what you hear.
RIB plays its own sequence, so switch to Euclid with hits off to hear
the written timing directly.

Older projects may include a two-note alternate on one cell. Turn
**PRESETS** on that cell to edit its second pitch. For new alternates,
choose ALTERNATE in the group editor.

#### Editing rests

On a melodic track, one rest between notes is blank. Diagonal stripes
mark two or more folded rests. The number between the stripes counts
the hidden positions. A striped **+** opens the remaining silence at
the end of the phrase. An empty track shows a plain **+**. Drum pads
keep their fixed positions.

| ANGLE T3 | Inside + at step 14 | After inserting C4 |
| --- | --- | --- |
| ![Two rests, C2 and plus](images/arp-sparse.png) | ![Position 11 of 29](images/arp-gap.png) | ![C4 follows ten rests](images/arp-insert.png) |

1. On ANGLE T3, turn **SELECT** to **+** and tap **ARP**. The first
   three positions hold two rests and C2. The remaining 29 are available.
2. Turn **SELECT** to move one position or use **OCT− / OCT+** to jump
   eight. The left counter shows the original step. The right counter
   shows your position within the gap. Play a key to fill that position.
3. **EDIT** inside a gap restores silence in place. **HOME** folds the
   remaining rests back into blocks. The phrase length and other onsets
   stay fixed. Hold **SAVE** to undo an edit.

For quick entry, play a key directly on a selected rest block or **+**.
This fills the first available position. If the phrase has no trailing
rests, **+** appends a step. On the main grid, **REC** on a selected gap
adds one position and **EDIT** removes one. These two length edits shift
later steps. **K3** changes the weight of the selected position. A weighted
rest counts as one written position.

#### Step detail

1. Turn **SELECT** to a note or drum hit and tap **ARP**. The first
   member is the original note. Playing another key adds a member inside
   the same step. Neighboring steps and the parent weight stay in place.
2. Turn **PRESETS** to choose how the members play. You can do this
   before adding a second note or while the group plays. Edits take
   effect immediately. Opening a step and leaving it alone preserves it.
3. Turn **SELECT** to a member to replace it, or select **+** to append.
   **K1–K4** edit pitch or hit, repeat, weight and chance. **REC** writes
   a rest. **EDIT** deletes a member. With one member left, the group
   collapses to that member and keeps the parent duration.
4. Tap **ARP** on a member to go deeper. **HOME** returns to the previous
   level with the same member selected. Hold **HOME** to return to
   performance from any depth. Hold **SAVE** to undo the last change.

| PRESETS | Example | Playback |
| --- | --- | --- |
| SPLIT | `[12 7]` | Play 12 then 7 within the step, sharing its time by weight |
| STACK | `[12,7]` | Play both at once. Use a polyphonic voice to hear both |
| ALTERNATE | `<12 7>` | Play 12 on one pass, 7 on the next, then repeat |
| RANDOM | `[12\|7]` | Pick one on each pass. The same note can repeat |

To build `[0 [4 7]]`, play **0**, tap **ARP**, play **4**, tap **ARP**
again and play **7**. Tap **HOME** once and choose ALTERNATE with
**PRESETS** for `<0 [4 7]>`. Tap **HOME** again to return to the grid.
On that grid, K3 weights the entire group and K4 sets its chance.

| Step 2, member 3 | Back on the main grid |
| --- | --- |
| ![Stack inside the third member](images/arp-nested.png) | ![Step two has three members](images/arp-parent.png) |

The panel supports 16 members per group, three levels and 16 groups
per instrument, shared across a kit. Source size, compiler limits and
polyphony still apply. In drum detail, white keys enter hits for the
selected drum. Black keys select lanes.

### Global Harmony

![Home, global chords and scales](images/strudel-harmony.png)

From Home, tap **SCL**. Press a piano key to set the tonic. The first
key loads Techno if there is no progression. Turn **PRESETS** for another
style. The key stays put. Each chord is stored relative to that key, so
another piano key transposes even a hand-edited progression.

**Quick start** — On a fresh part, choose E, press ARP and play C4, C4,
G4, C4. Press PLAY. The same bass rhythm now follows Em, Em, F and D.
For a pad, go Home, tap ARP, hold ARP, turn ALGO to the pad, choose SHELL
with K2 and POLY with K4. Press ARP and enter a single C4 to trigger a
shell on each bar. The progression itself uses no voices.

| On Harmony | Action |
| --- | --- |
| PRESETS | Load a progression in the current key |
| Piano keys | Transpose the whole progression |
| SELECT | Select a chord or the + slot. The display shows eight slots per page |
| K1 | Change this chord's root relative to the key, up to 11 semitones either way |
| K2 | Major, minor, diminished, sus2, sus4 or augmented |
| K3 | No extension, 6, 7, major 7, 9, major 9 or add9 |
| K4 | Hold the chord for 1–16 bars or 1–15 beats |
| OCT+ / OCT− | Set the selected chord to one beat / one bar, then adjust with K4 |
| REC / EDIT | Append a copy or delete the selected chord. Deleting the last one clears Harmony |
| ALGO / SCL | Select the part / switch between chords and scales |
| Hold SCL | K1 selects the part, K2 sets Follow, K3 shifts octave and K4 selects the voice mode |
| SAVE | Hold to undo the last Harmony edit while still on this page. Tap to open project save |

Turn a knob on + to add a chord. There are 48 slots. A short orange line
marks a longer chord. Beat lengths let chords change within a bar; a four-beat
chord and a one-bar chord last the same time. The progression repeats after
its total beat length, which need not be a whole number of bars. Each new note
uses the chord at its onset. Held notes keep their original pitch.
A longer pattern can cross several chords, and a short pattern can repeat
over a longer progression. When stopped, SELECT previews the chosen chord
on the selected melodic sound. A mono instrument auditions the root.

The eleven starting points are Techno, Dub Techno, Dark Techno, Deep House,
House, Trance, Ambient, Neo Soul, II V I, Macabra and Modal Arp. Macabra uses
[the progression from Macabra](https://github.com/kink80/strudel_tunes/blob/main/macabra.js).
Choose E for Em9, D6, CM7 and D6. These are editable progressions.
Selecting a new preset replaces the current chord sequence.

![A shell pad, scale degrees and a custom chord](images/strudel-follow.png)

**Instruments** — Hold ARP on the main Notes grid. Tap ARP to return to Notes. K2 sets
FOLLOW, K3 shifts the register by up to two octaves and K4 selects the
instrument's voice mode. Use POLY for FULL and SHELL. When Harmony is
first set up, empty melodic parts start in ROOT. Existing lines stay ABS
until linked. Drums are independent.

| FOLLOW | What a key does |
| --- | --- |
| ABS | Original notes. Ignores Harmony and the register offset |
| ROOT | Semitone offset from the current chord root. C4 = 0, C♯4 = 1, G4 = 7 |
| SCALE | Index into the selected scale. AUTO uses the chord quality and extension |
| TONES | Index into the chord tones in ascending pitch-class order. Negative indices go below the root |
| FULL | Trigger the entire chord. Zero gives root position, higher indices raise successive voices |
| SHELL | Trigger root, third and seventh, or the available extension or fifth for simpler chords |

In all linked modes the physical C4 key is zero. Adjacent keys change the
number by one. The Notes screen shows these numbers. Octave and interval
effects apply after the degree is resolved. The six parts share eight
synth voices, and the scheduler accepts up to 16 notes per part per
sixteenth of a bar. Reduce stacked voices or repeats if notes drop.

Harmony is stored with the project, separately from the six pattern
sources. A single-track export does not include it. Progressions with beat
durations or more than 16 chords need 0.9.1 or later; 0.9.0 cannot load their
new pattern object. Earlier bar-only Harmony projects still load. This feature
does not add the Strudel JavaScript functions `chord()` or `.voicing()` to the
upload parser.

### Reading the display

| Home on T3 | SEQ timing on T3 | Home on T2 |
| --- | --- | --- |
| ![32 ARP positions](images/angle-home.png) | ![32 ARP positions over two bars](images/angle-timing.png) | ![16 RIB steps and 16 stored positions](images/angle-rib.png) |

**HOME** shows the selected sound and the number of written **ARP**
positions, including rests. RIB shows the generated count at the top
and the stored ARP length below the map. Turn a knob to see its value
and unit. The underline marks the selected track.

**SEQ → PRESETS right** opens timing. **K1 ARP LEN** extends with rests
or trims positions from the end. **K2 BARS** sets the duration of the
phrase before rate changes. AUTO gives one bar for positions 1–16, two
for 17–32, and another bar per additional group of 16. Setting two bars
does not fill a shorter phrase. **PRESETS left** returns to the generator.
Euclid DIVS divides the rhythm mask. RIB’s K3 STEPS sets its own length.

- ANGLE T2 has 16 written positions. Choose one bar and set RIB STEPS to 16.
- On T3 and T5, enter two rests and C2. Raise ARP LEN from 3 to **32**.
  This adds 29 trailing rests. Set BARS to 2. At equal weights, C2 is
  the third sixteenth of the first bar.
- T4 has two positions in one bar. REPEAT 8 on each gives 16 attacks.
  Weight changes the share of the phrase a position takes. Neither
  control adds positions.

Each filled tile in the melodic map is an occupied position, each dash
a rest. Read the first 16 from left to right, then the second row.
Above 32 positions the display groups adjacent positions. Striped gaps
in ARP still count at their full length. The RIB map shows its generated
pitches. Kits show eight lanes with the selected drum in orange.
The FX strip shows the first eight effects in order, with bypassed effects
crossed out.

LARGE keeps the top readout and map. TRACKS and LEVELS keep their mixer
controls. On Notes, the step number, pitch and knob values follow your
selection throughout playback. SELECT
moves the cursor. The drum grid shows the selected step and drum.

Hold ARP on the main grid for the six parts. Press SEQ for Rhythm or FX for Pattern FX.
Turn PRESETS right in FX to see the full stack.
On sound pages the large readout follows the active knob and the LFO
marker follows its phase. Sample-and-hold shows an illustrative shape.

The factory palette is ICE. A saved palette stays in place. If you have
GREY selected, Strudel uses ICE while open and restores GREY when you
leave. Choose ICE in the display settings for those colours throughout.

![Empty Home, a melody, Notes, kit overview, Drums and Pattern FX](images/strudel-composer.png)

### Find the hi-hats

Press **ARP**, then turn **ALGO** to **DRUMS** (normally T4). The numbered
pads above the steps correspond to the first eight black keys from the left.
Black key 4 plays the closed hi-hat and 5 plays the open hi-hat. The other
keys select kick, snare, clap, tom, rim and bell. Some kits substitute conga,
clave or cymbal for the last three. When stopped, a black key previews the
selected drum. White keys toggle hits in its pattern.

![Drum rows in Notes and Instruments](images/strudel-kit.png)

### Clear a kit, a drum lane or a hit

- **Whole kit** — From Home, tap **ARP**, then hold **ARP** to open Instruments.
  Turn **ALGO** to the drum track and tap **EDIT**. The display asks
  **CLEAR ALL DRUM LANES?** even when the selected drum has no hits.
- **One lane** — From Home, tap **ARP once** to open the drum grid on
  that track. Choose a drum with its black key and **hold EDIT** until
  you see **CLEAR THIS DRUM LANE?**
- **One hit** — On the grid, tap **REC** to remove the selected hit
  immediately. You can also toggle it with its white key.

Press **OCT+** to confirm a prompt or **OCT-** to cancel. Clearing removes
the affected patterns, their FX and Home knob assignments. The instrument
preset and other tracks stay intact. To undo, **hold SAVE** before making
another edit or switching tracks or lanes.

### Rhythm generators

Start with notes in **ARP**, then tap **SEQ**. Use **OCT− / OCT+** to move through Euclid,
T-GATE, RGEN, PGEN, TRANCE ARP, STRUCT and RIB. Drum lanes skip TRANCE ARP and RIB. On a blank
drum lane, choosing a generator supplies one hit. Each mode opens at its
defaults. Returning to Euclid brings back its previous settings.

| Mode | K1 | K2 | K3 | K4 |
| --- | --- | --- | --- | --- |
| T-GATE | Density | Seed | 1–32 steps | Gate % |
| RGEN | Density | Seed | 1–32 steps | Gate % |
| PGEN | Density | Seed | Style | Gate % |
| TRANCE ARP | Direction | Reset after 1–16 hits or free | Rhythm | Gate % |
| STRUCT | Grid preset | Rotate | Steps per bar, 1–16 | Gate % |
| RIB | Range 1–15 | Shift −9 to 0 | Steps 1–32 | Source cycle 0–127 |

**T-GATE** chops the source into pulses. **RGEN** advances to the next source
cell per hit and holds simple notes until the next hit for up to eight grid
steps. A seed repeats the same rhythm. Turning up density adds hits without
removing earlier ones. **PGEN** uses six starting rhythms. Set density to 50%
to hear the selected style, then turn down to thin it or up to add variation.
The seed affects which steps change away from 50%.

For the five-note trance riff, choose G minor and follow SCALE. Enter degrees
0, 4, 0, 9, 7. Select **TRANCE ARP** and leave UP, FREE and EVEN selected.
It plays 16 hits per bar and realigns after five bars. DOWN reverses the order,
BOUNCE travels both ways and MIX chooses a repeatable rearrangement.
Other rhythms restart each loop. K2 can restart the sequence earlier.

These four generators keep your source cells editable in ARP. Turn **PRESETS**
right to set **K1 ARP LEN** (source steps) and **K2 BARS** (phrase length).
AUTO allows one bar per 16 source steps, rounded up. Shortening LEN removes
trailing steps. Turn PRESETS left to return to the generator.
Rhythm assignments on HOME follow the four controls of the current mode.
Press **REC** in one of these four modes to print the result to ordinary editable steps.
Printing a free arp includes the full phase cycle. Printing requires simple
cells and enough project space. A short gate uses one FX slot. Hold **SAVE**
to undo the last change. Saving the project also works without printing.

### Live RIB on ANGLE

RIB requires AFTERBURNER 0.8.0 or later. Version 0.7.0 loads a saved RIB
track empty. Keep a copy of the original project if you plan to downgrade.

1. Load **ANGLE** from **slot C** and select **T2 Acid** with **ALGO**.
2. Tap **SEQ**. From Euclid, tap **OCT−** once for RIB. If RIB is already
   selected, stay there.
3. Press **PLAY**. In SEQ, K1 **RANGE** starts at **10**, K2 **SHIFT**
   at **−7**, K3 **STEPS** at **16** and K4 **CYCLE** at **46**.
4. Turn **K4** one click to **47** to hear a different repeating phrase.
   Turn back to **46** to recover the original. Changes take effect at
   the next sixteenth-note window.

RIB samples one source cycle and repeats it. At each step, RANGE sets
the number of possible values starting at zero. SHIFT moves them together.
With ANGLE's scale follow, the defaults give degrees −7 through +2.
For phrase duration, turn PRESETS right and adjust K2 BARS. Turn PRESETS
left to return to RIB. To put CYCLE on Home, hold EDIT in SEQ, turn
PRESETS three clicks right, turn the destination knob and release EDIT.

**ARP** edits the stored notes you hear again when you leave RIB.
**FX** edits the active chain throughout. **REC** keeps RIB live.
Saving the project preserves the generator, its settings, notes, FX and
Home assignments. To leave RIB, select **OCT+** in SEQ to return to Euclid.
The original ANGLE project keeps **ACID ENV, DRIVE, DUCK, VOL** on Home.
The stock-voice walkthrough balances the parts in GLO and leaves T2 K4 free.

### Independent gate rhythm

From Notes, tap **SEQ**, then use **OCT− / OCT+** to select STRUCT. It starts with
the SWITCH rhythm. Each lit white key starts a note using the melody's
pitch at that instant. Its length is the distance to the next hit or bar
line, scaled by **K4**. A leading gap stays silent. The grid repeats each
bar, even when **K2 BARS** stretches the source melody across several bars.

- Tap **white keys 1–16** to toggle hits. In a kit, black keys pick a lane.
- **K1** loads SWITCH, FULL, EVEN, OFFBT, 3-3-2 or EMPTY. **K2** rotates the
  grid and **K3** sets its length. **K4** sets gate length from 10% to 100%.
- Tap **LFO** to bypass or restore the grid. **REC** resets the hits
  to the current preset. Changing presets or generators replaces the grid.
  Hold **SAVE** immediately to undo an edit.

### Pattern FX

![LPF during playback, its base while turning K2, and the same chain in overview](images/strudel-fx-scope.png)

From Notes, tap **FX**. Add effects by tapping white keys. Release the
key and the effect stays on the selected row. SELECT moves along the chain,
EDIT + PRESETS moves the selected effect, REC toggles bypass and EDIT removes it.
K1 changes the type, K2 sets the amount, K3 sets the period in cycles and
K4 sets how many cycles it stays on during each period. A period of one runs
continuously. Every four with length two runs on cycles 1–2, 5–6 and so on.
Hold SAVE for one undo. Save the project to keep the chain.

| White keys | Effects in order |
| --- | --- |
| 1–4 | Reverse, repeat each event (PLY), fast, slow |
| 5–8 | Early, late, drop, iterate |
| 9–12 | Low-pass, high-pass, octave up, octave down |
| 13–16 | Repeat on a regular grid, echo, reverb, freeze |

#### ADD offsets

On a melodic track, tap **FX** to open the stack, then press the **first
black key** to insert ADD. **K2** sets a signed base from −48 to +48.
In SCALE it moves by scale degrees. In ABS and ROOT it moves by semitones.
In chord modes it shifts the tone index or inversion. ADD runs before
chromatic octave and harmony effects. Multiple ADD effects can be stacked.

1. Tap **LFO** on ADD to open Offsets. The fifth white key is always zero.
   Each key to its right adds one and each key to its left subtracts one.
2. **SELECT** or **K3** moves the cursor. **K1** adjusts one offset,
   **K2** jumps by eight, and **K4** sets the time per outer step, from
   eight steps per bar to 64 bars per step. **REC** writes zero.
   **EDIT** deletes the selected offset.
3. Tap **LFO** to group recent offsets, or **ENV** to alternate them.
   Choose the mode with **K1** and count with **K2**. Tap **LFO** to
   apply. Hold **LFO** for detailed editing. A nested ALT advances
   on each visit to its parent. **FX** goes
   back one level. In the stack, K2 shifts the base and keeps the
   written offsets intact. **REC** bypasses the whole ADD effect.

A pattern uses one of the six modulation slots on the part. Each melody
onset samples the current offset. To retrigger a held note as the offset
changes, add hits in STRUCT.

#### Build the SWITCH lead

Start with one G minor chord in Harmony, a blank melodic track set to
**SCALE**, part octave **−1**, and input octave **0**. Count white (W)
and black (B) keys separately from the left. Open Notes with **ARP**.

| Step | Keys and buttons | Result |
| --- | --- | --- |
| 1 | W5, then set K3 to 2 | `0@2` |
| 2 | W1, ARP, PRESETS to ALTERNATE, W2, ARP, B3, HOME twice, K3 to 3 | `<-7 [-5 -2]>@3` |
| 3 | W5, ARP, PRESETS to ALTERNATE, W3, W6, B4, HOME, K3 to 3 | `<0 -3 2 1>@3` |

1. Tap **SEQ**, then **OCT− twice** from Euclid for STRUCT. Keep **SWITCH**, rotation 0, 16 steps, gate 70%
   and **AUTO 1**. This already sets the gate length.
2. Tap **FX → B1**. Set **K2** to **7**. Tap **LFO** and play
   **W8, W7, W5, W5, W6**. Leave K4 at one bar per step.
3. Tap **ENV → LFO** to alternate the last pair. Tap **FX** once.
   Check for `<5 4 0 <0 2>>` in ADD.
4. Press **PLAY** if stopped. The fourth offset alternates between 0 and
   2, giving two different endings over eight bars.

#### More FX

On Pattern FX, tap **ENV** to see a second bank. Tap one of the
16 white keys to add an effect and return to the original shortcuts.
Tap ENV again to cancel. K1 also scrolls through both banks. Use K2 to
adjust the selected effect. K3 and K4 set its repeating window.

![More FX key guide, tremolo rate and drive with crush bypassed](images/strudel-more.png)

| Key | Effect | K2 |
| --- | --- | --- |
| 1 | CRUSH | 4–8 bits. Turn down for a rougher sound. |
| 2 | DRIVE | Hard clipping at levels 1–5, from 2× to 32× input gain |
| 3 | TREM | Triangle tremolo at 1, 2, 4 or 8 pulses per cycle |
| 4 | GAIN | Event velocity from 10–100% via `.gain()` |
| 5 | GATE | Note duration from 10–200% via `.legato()` |
| 6 | GHOST | Half-level copy delayed by 1–15 sixteenths of a cycle via `.off()` |
| 7 | STUT | 10–90% chance of double hits via `.sometimesBy()` and `.ply(2)` |
| 8 | HARM | Add a voice 1–12 semitones above the note via `.superimpose()` |
| 9 | PAN | Stereo position for the whole instrument, −100 to +100 |
| 10 | VOL | Audio amplitude, 0 to 100% |
| 11 | DETUNE | Total Analog oscillator width per hit, 0–100 cents |
| 12 | ACID ENV | Resonant low-pass envelope depth, 0–100% |
| 13 | ACCENT | Velocity and filter boost, 0–100% |
| 14 | DUCK | Attenuation on a trigger, 0–100% |
| 15 | STRUM | Gap between chord tones, 1–50 ms |
| 16 | HUMANIZE | Timing variation up to 1–30 ms with velocity variation |

#### Try a moving bass

1. Choose ANALOG → SQR BASS or SUB BASS. In **ARP**, enter one note and
   turn **K2** to eight repeats.
2. Tap **FX**, **ENV**, then **white key 11** for DETUNE.
3. Hold **LFO**. Set **K1** to SIN, **K2** to 0, **K3** to 50 and **K4**
   to 1 bar. Release LFO and press **PLAY**.
4. Each hit takes its own width in cents, rounded to 25, 43, 50, 43, 25,
   7, 0 and 7. Tap **REC** on DETUNE to compare with the original sound.

DETUNE samples the control at each onset, including subdivisions and
generated hits. A held note keeps its width. With eight evenly spaced
hits, a speed of ×8 samples the same point each time. For a new random
width on each hit, choose NOTE with **LFO + K1**. RAND changes on the
selected clock instead. PAT lets you write the widths as a pattern.

On Analog SAW, SQR, TRI, SIN and PWM, DETUNE balances two oscillators
around the note, even on a preset with MIX at zero. SUPER uses three.
A width of 50 cents puts the outer pair at −25 and +25 cents. Older
SUPER patterns used the stored width on each side, so they sound narrower
now. SYNC and the SUB waveform have dedicated oscillator roles and ignore
these overrides. The SUB BASS preset uses SIN and works with DETUNE.

- **Black key 2** adds **UNISON**. K2 selects one centred oscillator,
  a balanced pair or the pair plus a centre. One disables the spread.
  With UNISON alone, the width comes from the preset or defaults to 14
  cents if its detune is zero. All oscillators share one synth voice.
  On SUPER with DETUNE active, bypassing UNISON 3 sounds identical.
  Compare 1, 2 and 3 on successive hits to hear the difference.
- **Black key 3** adds **VIBRATO**. K2 sets the depth of a continuous
  sine pitch movement from 0 to 100 cents. Hold **LFO** and turn **K4**
  for 1–8 Hz. Try 15 cents at 5 Hz on a sustained note.
- **Black key 4** adds **PITCH** at zero. Turn K2 to shift the whole
  note from −250 to +250 cents in 5-cent steps. A semitone is 100 cents.
  Waveforms interpolate between settings while the note sounds.

PITCH moves all the notes in a melodic pattern together. Live keys retain
the instrument sound. **EDIT → OSC** still sets the instrument's base
tuning and mix. Multiple PITCH offsets add up, limited to one octave in
either direction. For DETUNE, UNISON and VIBRATO, the last active setting
of each kind wins. Open saved projects on firmware supporting their effects.

#### Sweep a held D3 over 32 bars

1. Select the track with the sustained D3. From Home tap **FX** and
   press the **fourth black key** from the left. If PITCH is already
   in the stack, turn **SELECT** to highlight it instead.
2. Hold **LFO** and set **K1 SIN**, **K2 −200 ct**, **K3 +200 ct**
   and **K4 32 bars**. Release LFO.
3. Start playback from the beginning. The note rises from D3 to E3
   after 8 bars, returns to D3 after 16, reaches C3 after 24 and comes
   back to D3 after 32. At 140 BPM that takes about 55 seconds.
4. Tap **REC** on PITCH to bypass the sweep, then tap it again to
   bring the sweep back in time with the transport. The note keeps
   sounding. VIBRATO can run at its own rate on top of the sweep.
   Pattern DETUNE sets the oscillator spread at each new hit.

#### Envelope and timing effects

**ACID ENV** retriggers a resonant filter per voice. Its envelope falls to
about a third of the opening depth in 150 ms. DETUNE, ACID ENV and ACCENT
accept the same waveforms and value patterns as VOL. To accent selected
sixteenths, add ACCENT, hold **LFO** and tap their white keys. The first
selection creates a one-bar pattern. Tap a key again to remove it. K2 sets
the boost. Tap LFO to open the pattern for further editing.

Add **DUCK** to the part that should dip. Hold **LFO** and turn K1 to select
the trigger track, K2 to choose ALL or one drum key, K3 for depth and K4
for recovery from 40 to 600 ms. The default is the first other kit's kick
at 80% with 160 ms recovery. A muted lane does not trigger a new dip.
ANGLE uses T1 KICK at 80% with a 240 ms recovery. Gain dips to about
20%, reaches 60% halfway through and returns to full level at 240 ms
unless another kick retriggers it.

![DUCK trigger, depth and recovery](images/angle-duck.png)

Use **STRUM** on a polyphonic chord, group or HARM stack. It spreads
simultaneous events in their source order. **HUMANIZE** adds a repeatable
positive timing offset and varies velocity in either direction. Both keep
each onset within its original sixteenth and before its original note-off.

These are native controls inspired by the
[SwitchAngel helpers](https://github.com/switchangel/strudel-scripts/blob/main/prebake.meowmeow.js).
They do not load JavaScript. Keep projects with the new controls on s19
or newer to retain editing and playback behavior.

Try **HARM** on a melodic part in POLY. It starts at a perfect fifth.
Drum rows can use keys 1–7, 9, 10, 12–14 and 16. Extra voices and repeats share the instrument's
voice and event limits. Both banks share the same 32 slots per row.

Use s14 or later for PAN, VOL and waveform controls. CRUSH, DRIVE and
TREM run in the FM-1 panel's audio chain.

#### Filters and stack controls

K2 sweeps LPF and HPF through 106 positions from 60 Hz to 14 kHz.
A turn changes only the cutoff. The audio engine moves there over about
17 ms without interrupting held notes. All 16 earlier settings keep their
frequencies. Save a project with an intermediate cutoff on s6 or later.
Earlier firmware cannot edit or apply these fine filter values.

The FX screen shows the selected effect between its neighbours. Turn a knob
to highlight its value for 750 ms. The large readout then returns to playback.
OCT−/+ jumps seven positions. Turn SELECT past the last effect for the white
key guide when there is room to add another.

For a moving filter, add **LPF** (white key 9) or **HPF** (white key 10).
Tap **LFO** once for sine, twice for cosine or three times for OFF.
See [Automatic modulation](#automatic-modulation) for ranges, times and value patterns.
Older sweeps open as CURVE. The cutoff stays between 60 Hz and 14 kHz.

The strip under the graph shows the source pattern. White marks notes
and the highlighted cell follows the sounding note. Longer rows group
their cells into 16 sections. The echo and reverb shapes illustrate send
level. They do not measure the shared effect return. Reverse changes
cursor direction, octave shows pitch shifts and drop shows chance.
On Rhythm, enable hits with K1 to see a rotating pointer on a ring of up
to 32 steps. Larger rhythms keep the grid so all divisions remain visible.

Turn **PRESETS** right in Pattern FX to see all 32 positions in reading order. A line
through an effect means bypassed. A bar below it shows the active fraction
of a repeating window. SELECT moves one position and OCT−/+ moves one row.
Turn PRESETS left or turn K1–K4 to open the selected effect. REC, EDIT and
EDIT + PRESETS work in both views. The overview keeps the same selection.

Each row holds up to 32 effects within the part's source, tree and event
limits. Early and late use sixteenths of a cycle. Drop and send amounts use
ten-percent increments. Filters show cutoff in Hz. Octaves and freeze are
for melodic parts. A drum key selects its own filter and send chain.
Pattern operations run first. Filters, crush, drive, tremolo and sends process voices in chain
order during playback. Echo and reverb use the shared returns. Freeze loops
a short mono grain of the part after filtering. If multiple freezes overlap,
the last one sets the mix. A pattern edit restarts the capture.

The panel reads earlier three-slot patterns and s4 chains. A row with
more than 16 effects needs s5 or later for panel editing. Extended chains store audio
settings in the row comment and use the local everyFor function for multi-cycle
windows. Older firmware may treat them as read-only or reject them.

### Shell chord example

On a polyphonic melodic part, create three steps spanning three bars.
Stack the three MIDI notes in each step to play one shell voicing per bar.

| Bar | Chord | Notes |
| --- | --- | --- |
| 1 | Dm7 | 50, 65, 72 |
| 2 | G7 | 43, 65, 71 |
| 3 | Cmaj7 | 48, 64, 71 |

## Rebuild and test

See [BUILDING.md](../BUILDING.md). The source includes the modified Analog engine.
The hardware profile tests run on simulated flash and MIDI. The static budget checks
do not establish real-time audio headroom.

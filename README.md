# AFTERBURNER · FM-1

<img src="docs/card.png" alt="AFTERBURNER boot screen with a pixel jet" width="180" align="right">

**A six-part Strudel groovebox for the M-VAVE FM-1.** Build a beat, give a bass line its own loop length and let a melody follow changing chords. The whole arrangement runs on the instrument.

**New in 0.9.1:** Harmony can change on a beat within a bar. A project can hold up to 48 chords, each lasting 1–15 beats or 1–16 bars. [See the Harmony controls](docs/DEVICE.md#global-harmony).

**[▶ Play AFTERBURNER in your browser](https://kink80.github.io/afterburner-fm1/)** · [Open a blank Studio](https://kink80.github.io/afterburner-fm1/?studio)

Press **Play ANGLE** to hear the demo. Tap **SEQ** on T2 and drag **KNOB 4** up one step to change the Acid loop. The demo and Studio keep separate local saves. No hardware connection is needed.

> **Back up before flashing or returning to stock.** Switching through V15 erased patterns and user samples on our test device. [Read the storage limits and recovery notes](docs/DEVICE.md#before-installing) first.

[Releases](https://github.com/kink80/afterburner-fm1/releases) · [Panel guide](docs/DEVICE.md) · [Pattern language](docs/STRUDEL.md) · [Build from source](BUILDING.md)

The name is a nod to the arcade game. The pixel jet on the boot screen was drawn for this firmware.

<br clear="right">

![FM-1 showing three views of the pattern editor](docs/images/strudel-composer.png)

[Download the animated ANGLE walkthrough](https://github.com/kink80/afterburner-fm1/releases/download/v0.9.0/ANGLE-FM1-0.9.0.html) and open it in your browser. Build five parts from scratch with factory voices and compare the results with the audio examples.

## Start with one note

1. On a fresh melodic part, press **ARP** and play a few keys. Press **REC** between notes to add rests.
2. Press **PLAY**. Turn **SELECT** to pick a note. **K2** repeats it within the step, **K3** sets its relative duration and **K4** changes the chance it plays.
3. Turn **ALGO** to a second part. Give it a different length. The two parts keep their own cycles.
4. Press **SCL** (sometimes marked **SEL**) to pick a root and progression. Hold **SCL** to decide how each part follows.
5. Press **FX** to add a filter. Hold **LFO** and turn **K1** to choose a sine wave. Set the low and high values with **K2** and **K3**, then set the sweep length with **K4**.

**Try step detail.** Play a note, tap **ARP** and play two more notes inside that step. Turn **PRESETS** to choose Split, Stack, Alternate or Random. Tap **HOME** to go back one level. [See the step controls](docs/DEVICE.md#step-detail).

![FM-1 pattern effect controls](docs/images/strudel-fx-scope.png)

| To do this | Use |
| --- | --- |
| Split a beat, alternate notes or choose one at random | [Notes and groups](docs/DEVICE.md#scale-changes-and-groups-of-notes) |
| Write separate kick, snare and hat patterns in one part | [Kit voices](docs/DEVICE.md#find-the-hi-hats) |
| Loop a random melody and change its source cycle live | [RIB on ANGLE](docs/DEVICE.md#live-rib-on-angle) |
| Generate a rhythm and turn it into editable steps | [SEQ generators](docs/DEVICE.md#rhythm-generators) |
| Build an eight-bar lead from three steps | [STRUCT and ADD](docs/DEVICE.md#build-the-switch-lead) |
| Bend a sustained note over 32 bars | [PITCH and VIBRATO](docs/DEVICE.md#sweep-a-held-d3-over-32-bars) |
| Vary the width of each bass hit | [DETUNE and UNISON](docs/DEVICE.md#try-a-moving-bass) |
| Bring in a pattern from a computer or phone | [Editable steps, FX and Home knobs](docs/STRUDEL.md#editable-patterns) |
| See the entire effect chain | [FX, then PRESETS right](docs/DEVICE.md#pattern-fx) |
| Put your favourite controls on the four knobs | [Home assignments](docs/DEVICE.md#home-performance-controls) |
| Set the selected track’s level and play its assigned knobs | [GLO and ALGO](docs/DEVICE.md#six-part-mixer) |

![GLO with T3 selected and HPF on K1](docs/images/angle-glo.png)

## Before you install

**Back up your device first.** Read the [storage and recovery notes](docs/DEVICE.md#before-installing) before downloading a package. AFTERBURNER shares flash sectors with other firmwares. Saving can replace existing projects or samples. SLOOP projects are incompatible. Legacy Felucca step sequences and song chains stay silent.

Use the [AFTERBURNER release](https://github.com/kink80/afterburner-fm1/releases) and the [USB installation instructions](docs/DEVICE.md#install-over-usb). The product ID is `FM-1_681019`. To return to stock, use the [official V15 recovery file](https://github.com/m-vave/fm1_open/blob/b178ac43c25f010c60a878056fb5331fe693fd62/sdk/firmware/FM-1_015.fwsc) with the same installer. Reinstalling firmware does not restore user data.

Six parts share eight voices. Each part can store up to 2,000 bytes of pattern text within an 8,000-byte project budget. The instrument implements [a subset of Strudel](docs/STRUDEL.md) in C. Browser JavaScript, arbitrary samples and external scripts do not run on the FM-1.

## Credits

An independent fork by [kink80](https://github.com/kink80), based on [Felucca 1.6.1](https://github.com/hugelton/Felucca/tree/a53ecf428c29c780108fd70a31b71a32a6b5c313) by Leo Kuroshita and Hügelton Instruments. The pattern engine builds on [Strudel](https://strudel.cc/). Some rhythm and performance tools draw inspiration from [Switch Angel](https://github.com/switchangel/strudel-scripts). Development included AI-assisted coding, testing and documentation.

[GPL-3.0-only](LICENSE) firmware with an [AGPLv3 pattern engine](firmware/strudel/LICENSE) and [MIT engines](firmware/engines/LICENSE). See [licensing and sound sources](LICENSING.md), [credits](CREDITS.md) and [contributing](CONTRIBUTING.md). Please report AFTERBURNER bugs [here](https://github.com/kink80/afterburner-fm1/issues).

Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments, for the original Felucca work. M-VAVE and FM-1 are trademarks of their respective owners. AFTERBURNER is an independent community project.

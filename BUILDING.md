# Building AFTERBURNER

The build makes three files in `build/`:

| File | What |
| --- | --- |
| `felucca.bin` | the firmware app |
| `loader/ota.bin` | the update loader |
| `felucca.fwsc` | the installable package (app + loader) |

## Get the source

```sh
git clone https://github.com/kink80/afterburner-fm1.git
cd afterburner-fm1
```

The five MIT-licensed [Felucca engines](https://github.com/hugelton/Felucca-Engines)
are included at c46e008 with local changes to the Analog engine.
The package includes the application and the update loader. The build retains
upstream intermediate filenames. The public release renames
`build/release-0.9.1/felucca-0.9.1.fwsc` to `afterburner-0.9.1.fwsc`
without changing its contents.

## Prerequisites (macOS)

- Python 3 with Pillow and fontTools: `pip3 install Pillow fonttools` (the UI font and icons are
  rasterised at build time)
- Docker Desktop. The JieLi toolchain is Linux x86-64 only; the build runs each tool in a
  `linux/amd64` `debian:bookworm-slim` container (Rosetta on Apple silicon). Keep the source
  tree in a folder Docker can share, e.g. under `/Users`.
- The JieLi Linux toolchain (clang 4.0.1 for pi32v2, from JieLi's package server):

  ```
  tools/get_toolchain.sh            # installs to ~/.jieli/toolchain
  ```

- The JieLi AC79 SDK (Apache-2.0). The package uses three of its files
  (`cpu/wl82/tools/uboot.boot`, `cfg_tool.bin`, `cfg/eq_cfg_hw.bin`); they are not part of this tree.

  ```
  git clone --depth 1 --branch AC79NN_SDK_V1.2.1_2023-12-13 \
      https://gitee.com/Jieli-Tech/fw-AC79_AIoT_SDK.git ~/fw-AC79_AIoT_SDK
  ```

- Node.js (optional, for the web tests).
- Emscripten (optional, `emcc`: the browser emulator, `web/emu/`).

On Linux x86-64 the toolchain runs natively and Docker is not needed.

## Build

Set `JIELI_TOOLCHAIN` and `AC79_SDK` to override the paths above.
Use a virtual environment with Pillow (including Raqm), fonttools, mido and python-rtmidi.
Run from the root of the source tree.

```sh
export PYTHON="$(command -v python3)"
"$PYTHON" tools/build.py
sh tests/strudel_device.sh
```

For the Apple silicon build tested with Homebrew, install fribidi and use the explicit QEMU path
below before running the build and tests above. This uses a local Docker image.

```sh
brew install fribidi
docker build --platform linux/amd64 -t fm1-jieli-qemu:local - <tools/Dockerfile.jieli-qemu
export JIELI_DOCKER_IMAGE=fm1-jieli-qemu:local JIELI_QEMU=1
export DYLD_FALLBACK_LIBRARY_PATH=/opt/homebrew/lib:/usr/lib
```

The app, loader and package use the fixed product number 681019. The package
contains licensed JieLi resources. Distribute the matching source and notices.
See [LICENSING.md](LICENSING.md) and [the hardware guide](docs/DEVICE.md).
The test script exercises the panel, pattern engine, storage, updater, loader,
installer and static target budget. It does not write to a connected device.

## Browser player

After generating the firmware tables, use Zig 0.14.1, Node.js 24 and Python
with Pillow. Set `ZIG` to the Zig executable if it is outside your PATH.

```sh
python3 web/emu/player.py
python3 -m http.server 8080 --bind 127.0.0.1 --directory build/player
```

Open [the local player](http://127.0.0.1:8080/). Use HTTPS for a public
deployment because the sound engine runs in an AudioWorklet. The site
is static. Publish only the files generated in `build/player` from a
clean checkout. The Source and Licenses links refer to the current commit.

The browser build uses the Strudel device profile and simulated storage.
`web/emu/angle.mjs` enters ANGLE on an empty virtual instrument, checks
cold boot and audio, then writes the demo's initial sectors. No device
backup or MIDI connection is required. Studio and ANGLE store their
projects in separate browser storage entries.

#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Build a static AFTERBURNER player with Zig, Node and the generated firmware tables."""
import os
from pathlib import Path
import re
import shutil
import subprocess
from PIL import Image

emu = Path(__file__).resolve().parent
os.chdir(emu.parents[1])
site = Path("build/player")
site.mkdir(exist_ok=True, parents=True)
if not Path('build/gen/felucca_tables.h').is_file():
    raise SystemExit('Generate the firmware tables with ./build.sh first (BUILDING.md).')
version = re.search(r'^#define FELUCCA_VERSION "([^"]+)"', Path('firmware/src/felucca.c').read_text(), re.M)[1]
# The unused command line code in hostsim.c calls POSIX functions that WASI lacks.
shim = Path('build/player-include/sys')
shim.mkdir(exist_ok=True, parents=True)
(shim / 'wait.h').write_text('int fork(void), pipe(int*), waitpid(int,int*,int), WIFEXITED(int), WEXITSTATUS(int);\n')
source = emu / 'felucca_web.c'
exports = re.findall(r'^EXPORT .*?((?:web_)\w+)\(', source.read_text(), re.M)
subprocess.run([os.environ.get('ZIG', 'zig'), 'cc', '-target', 'wasm32-wasi', '-mexec-model=reactor',
                '-O2', '-ffp-contract=off', '-std=gnu99', '-w', '-Wl,--strip-all', '-Wl,-z,stack-size=1048576',
                '-Ibuild/player-include', '-Ibuild/gen', '-Ifirmware/src', '-include', 'firmware/src/strudel_device.h',
                f'-DFELUCCA_VERSION="{version}"', *[f'-Wl,--export={f}' for f in exports],
                source, '-o', site / 'felucca.wasm'], check=True)

# Build the demo and use the firmware's actual power-on screen before the
# first gesture. Only the files below go to Pages.
subprocess.run(['node', 'web/emu/angle.mjs'], check=True)
raw = (site / 'boot.rgb565').read_bytes()
display = Image.new("RGB", (240,240))
display.putdata([((v>>11)*255//31, ((v>>5)&63)*255//63, (v&31)*255//31)
                 for v in (int.from_bytes(raw[i:i+2], 'big') for i in range(0,len(raw),2))])
display.save(site / 'boot.png')
(site / 'boot.rgb565').unlink()
(site / '.nojekyll').touch()
(site / 'fonts').mkdir(exist_ok=True)
for font in ('DotGothic16-subset.woff','OFL.txt'):
    shutil.copy(emu / 'fonts' / font, site / 'fonts')
shutil.copy(emu / 'worklet.js', site)
revision = subprocess.check_output(['git', 'rev-parse', 'HEAD'], text=True).strip()
page = (emu / 'index.html').read_text()
page = page.replace('@VERSION@', version).replace('@PREVIEW@', '').replace('@PROFILE@','afterburner')
page = page.replace('@REVISION@', revision)
(site / 'index.html').write_text(page)
print('Ready:', site.resolve())

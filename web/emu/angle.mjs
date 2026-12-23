// SPDX-License-Identifier: GPL-3.0-only
// Build the stock-voice ANGLE demo on erased virtual flash. A script of
// public panel gestures keeps real instrument backups out of the web build.
import fs from 'node:fs';
import assert from 'node:assert/strict';
import { storeSectors, restoreSectors } from './worklet.js';

const wasm = new WebAssembly.Module(fs.readFileSync('build/player/felucca.wasm'));
const buttons = 'FX SCL ENV LFO EDIT GLO HOME SAVE ARP SEQ PLAY REC OCT- OCT+'.split(' ');
const knobs = 'SELECT ALGO PRESETS K1 K2 K3 K4'.split(' ');
const W = [0,2,4,6,7,9,11,12,14,16,18,19,21,23,24,26];
const B = [1,3,5,8,10,13,15,17,20,22,25];
let ex;
const nor = () => new Uint8Array(ex.memory.buffer, ex.web_nor(), ex.web_nor_size());
const step = (blocks=8) => { while (blocks--) ex.web_render(441); };
const patterns = () => Array.from({length:6}, (_, i) =>
  Buffer.from(ex.memory.buffer, ex.web_pattern(i), 2001).toString().split('\0')[0]);

function boot(sectors) {
  ex = new WebAssembly.Instance(wasm, {}).exports;
  ex._initialize();
  ex.web_nor_erase();
  restoreSectors(nor(), sectors);
  ex.web_boot();
  if (!sectors) fs.writeFileSync("build/player/boot.rgb565",
    new Uint8Array(ex.memory.buffer, ex.web_screen(), 240*240*2));
  step(180);
}

// W and B number the lower and upper rows from the left. + holds a
// button, - releases it. Numbers after a knob are signed detents.
function play(score) {
  for (const token of score.trim().split(/\s+/)) {
    if (token.includes(':')) {
      const [name, amount] = token.split(':');
      assert.ok(knobs.includes(name), token);
      step(38);
      ex.web_enc(knobs.indexOf(name), Number(amount));
    } else if (/^[WB]\d+$/.test(token)) {
      const key = (token[0] === 'W' ? W : B)[Number(token.slice(1))-1];
      assert.ok(key !== undefined, token);
      ex.web_keys(1 << key);
      step();
      ex.web_keys(0);
    } else {
      const name = token.replace(/^[+-]/, '');
      assert.ok(buttons.includes(name), token);
      if (!token.startsWith('-')) {
        ex.web_buttons(1 << buttons.indexOf(name));
        step(token.startsWith('+') ? 93 : 8);
      }
      if (!token.startsWith('+')) ex.web_buttons(0);
      if (token === 'EDIT') step(85);
      if (token === 'OCT+') step(140);
    }
    step(17);
  }
}

boot();

// Start from zero
play(`
ARP +ARP -ARP
HOME
GLO SELECT:20
PRESETS:-6 ALGO:1 PRESETS:-19 ALGO:1 PRESETS:-17
ALGO:1 PRESETS:9 ALGO:1 PRESETS:-5 ALGO:-4 GLO
`);

// Four kicks
play(`
+EDIT W13 W15 -EDIT OCT+
EDIT K3:20 K4:-10
EDIT K1:21 HOME
ARP B1 W1 W5 W9 W13
SEQ PRESETS:1 K2:1 PRESETS:-1
FX
ENV W2 +EDIT K2:1 -EDIT
PRESETS:1 PRESETS:-1 HOME
`);

// The Acid line
play(`
ALGO:1 +EDIT W1 W15 -EDIT OCT+
EDIT EDIT EDIT EDIT EDIT EDIT K2:-10 K3:-64
EDIT K1:-6 K2:55 K3:14 K4:-64
ENV K2:-2 K3:-49 K4:-20 HOME
SCL K2:1
SCL HOME ARP +ARP -ARP K2:1 K3:-1 ARP
HOME ARP
W2 W6 W1 B2
W1 W1 B2 W3
W2 W5 W3 W1
B3 W6 B4 W1
SEQ PRESETS:1 K2:1 PRESETS:-1
OCT-
FX
ENV W12 K2:-16 +EDIT K1:1 -EDIT
ENV W2 K2:-1 +EDIT K2:1 -EDIT
ENV W14 +LFO K4:1 -LFO +EDIT K3:1 -EDIT
PRESETS:1 PRESETS:-1 HOME
`);

// The long stab
play(`
ALGO:1 +EDIT W1 W15 -EDIT OCT+
EDIT EDIT EDIT EDIT EDIT EDIT K1:7 K2:7 K3:19
EDIT K1:15 K2:-13 K3:4 K4:-64
ENV K1:2 K2:13 K3:-8 K4:78 HOME
ARP +ARP -ARP K2:-1 ARP
REC REC W5 K1:-24
SEQ PRESETS:1 K1:29 K2:2 PRESETS:-1
ARP
FX
ENV W11 K2:86 +EDIT K4:1 -EDIT
W10 K2:-11 +EDIT K1:1 -EDIT
ENV W14 +LFO K4:1 -LFO +EDIT K3:1 -EDIT
W15 K2:6 +EDIT K2:1 -EDIT
PRESETS:1 PRESETS:-1 HOME
GLO K1:1 K1:-1 GLO
`);

// Time Pulse
play(`
ALGO:1 +EDIT W2 W15 -EDIT OCT+
EDIT EDIT EDIT EDIT EDIT EDIT EDIT EDIT EDIT K4:-1 HOME
ARP +ARP -ARP ARP
W5 W5 K1:-24 K2:7
SELECT:-1 K1:-24 K2:7
SEQ PRESETS:1 K2:1 PRESETS:-1
FX
W10 K2:11 +EDIT K2:1 -EDIT
ENV W14 +LFO K4:1 -LFO +EDIT K3:1 -EDIT
PRESETS:1 PRESETS:-1 HOME
`);

// The FM layer
play(`
ALGO:1 +EDIT W2 W15 -EDIT OCT+
EDIT EDIT EDIT EDIT EDIT EDIT EDIT EDIT EDIT K4:-5 HOME
ARP +ARP -ARP K2:-1 ARP
REC REC W5 K1:-24
SEQ PRESETS:1 K1:29 K2:2 PRESETS:-1
FX
W10 K2:-11 +EDIT K1:1 -EDIT
ENV W14 +LFO K4:1 -LFO +EDIT K3:1 -EDIT
W15 K2:6 +EDIT K2:1 -EDIT
PRESETS:1 PRESETS:-1 HOME
`);

// Listen and save
play(`
ALGO:-1 ALGO:-1 ALGO:-1
ARP SAVE
K4:1 OCT+
W1 W7 W4 W6 W3
OCT+ HOME
`);

// Let the firmware persist the current session, then verify a cold boot.
step(7000);
const before = patterns();
const sectors = storeSectors(nor());
boot(sectors);
assert.deepEqual(patterns(), before);
assert.equal(ex.web_selected(), 1);
assert.equal(ex.web_tempo(), 140);
assert.match(before[1], /gen=6 10 2 16 46 .*\nnote\(irand\(10\).*\.rib\(46,1\)/);
assert.match(before[2], /home= 257 259 258 256 bars=2/);
assert.match(before[4], /note\("~ ~ 36 (?:~ ){28}~"\).slow\(2\)/);
assert.equal(before[5], '');
play('PLAY SEQ K4:1');
assert.equal(ex.web_playing(), 1);
assert.match(patterns()[1], /\.rib\(47,1\)/);
let peak = 0;
for (let i=0; i<200; i++) {
  step(1);
  for (const value of new Float32Array(ex.memory.buffer, ex.web_out_l(), 441))
    peak = Math.max(peak, Math.abs(value));
}
assert.ok(peak > 0.001 && Number.isFinite(peak));
play('K4:-1 PLAY HOME');
assert.deepEqual(patterns(), before);
fs.writeFileSync('build/player/angle.json', JSON.stringify(Object.fromEntries(
  Object.entries(sectors).map(([k,v]) => [k, Buffer.from(v).toString('base64')]))));
console.log('ANGLE verified: cold boot, five tracks, RIB 46/47, audio peak', peak);

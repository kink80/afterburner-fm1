// Runs real Strudel on tests/cases.txt and writes tests/golden/<name>.json.
// Usage: STRUDEL_DIR=~/work2/strudel node tests/oracle.mjs [case-name ...]
// Golden: {"spans":[[[bnum,bden,enum,eden,note,vel],...], ...]} (one list per queried
// span, in run.c's order: each cycle k in a..b-1, then the whole [a,b)), or {"error":"..."}.
import { readFileSync, writeFileSync, readdirSync, mkdirSync, unlinkSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { dirname, join } from 'node:path';

const here = dirname(fileURLToPath(import.meta.url));
const strudelDir = process.env.STRUDEL_DIR;
if (!strudelDir) {
  process.stderr.write('oracle: set STRUDEL_DIR to a Strudel checkout\n');
  process.exit(2);
}

// Strudel logs to the console ("loaded", warnings); keep our own output clean and
// remember what it says, to catch "Can't do arithmetic on control pattern" and to show
// each case's warnings and errors.
const say = (s) => process.stdout.write(s + '\n');
let logs = [];
for (const k of ['log', 'warn', 'info', 'debug', 'error']) console[k] = (...a) => logs.push({ k, s: a.join(' ') });
// Strudel's logger writes "%c[warn]: ..." through console.log
const isProblem = (l) => l.k === 'warn' || l.k === 'error' || /^(%c)?\[(warn|error)\]/.test(l.s);
const clean = (s) => s.replace(/^%c/, '').replace(/ background-color:.*$/, '');

const P = strudelDir + '/packages';
const core = await import(P + '/core/index.mjs');
const { mini, m, miniAllStrings } = await import(P + '/mini/index.mjs');
await import(P + '/tonal/index.mjs');
const { transpiler } = await import(P + '/transpiler/index.mjs');

// Single quotes are mini-notation too, as @strudel/web sets it up (the spec's choice).
miniAllStrings();
// `$:` becomes .p('$'), which the REPL defines; here it is the pattern itself.
core.Pattern.prototype.p = function () { return this; };
// The visuals live in @strudel/draw (not loaded here); like the engine, they change nothing.
for (const k of ['pianoroll', '_pianoroll', 'punchcard', '_punchcard']) {
  core.Pattern.prototype[k] ??= function () { return this; };
}

// Strudel's sliderWithID (packages/codemirror/slider.mjs): state set when the code is
// evaluated, read at query time through core.ref (a joined pattern, never __pure). A case's
// `sliders` replace the initial values; sliders are numbered by their place in the source
// (the transpiler's id is slider_<start offset>).
let sliderOrder = [], sliderOver = {}, sliderValues = {};
const scope = {
  ...core, mini, m,
  sliderWithID: (id, v) => {
    sliderValues[id] = v;
    const i = sliderOrder.indexOf(id);
    if (i >= 0 && sliderOver[i] !== undefined) sliderValues[id] = sliderOver[i];
    return core.ref(() => sliderValues[id]);
  },
  setcps: () => {}, setcpm: () => {},
};

const ROOTS = ['C', 'Db', 'D', 'Eb', 'E', 'F', 'Gb', 'G', 'Ab', 'A', 'Bb', 'B'];
const SCALES = ['chromatic', 'major', 'minor', 'dorian', 'mixolydian', 'major pentatonic',
  'minor pentatonic', 'harmonic minor', 'phrygian', 'lydian', 'locrian', 'melodic minor',
  'minor blues', 'whole tone', 'half-whole diminished', 'diminished'];

function partScaleName(ps) {
  const [r, s] = ps === '-' ? [0, 0] : ps.split(':').map(Number);
  if (!(r >= 0 && r < 12 && s >= 0 && s < SCALES.length)) throw new Error(`bad partscale ${ps}`);
  return `${ROOTS[r]}3:${SCALES[s].replace(/ /g, ':')}`;
}

function parseCases(text) {
  const cases = [];
  text.split('\n').forEach((line, i) => {
    if (!line.trim() || line.trim().startsWith('#')) return;
    const f = [];
    let rest = line;
    for (let k = 0; k < 4; k++) {
      const j = rest.indexOf('|');
      if (j < 0) throw new Error(`cases.txt:${i + 1}: expected 5 fields`);
      f.push(rest.slice(0, j).trim());
      rest = rest.slice(j + 1);
    }
    const [name, cycles, partscale, expect] = f;
    let sliders = {};
    const sm = /\|\s*sliders\s+(\d+=-?[\d.]+(?:,\d+=-?[\d.]+)*)\s*$/.exec(rest);
    if (sm) {
      rest = rest.slice(0, sm.index);
      for (const kv of sm[1].split(',')) { const [a, b] = kv.split('='); sliders[Number(a)] = Number(b); }
    }
    const mm = /^(-?\d+)\.\.(-?\d+)$/.exec(cycles);
    if (!mm) throw new Error(`cases.txt:${i + 1}: bad cycles ${cycles}`);
    let code = rest.trim();
    // `@tunes/<file>.js`: the code is that file's text (relative to tests/)
    if (code.startsWith('@')) code = readFileSync(join(here, code.slice(1)), 'utf8');
    cases.push({ name, a: Number(mm[1]), b: Number(mm[2]), partscale, expect, sliders, code });
  });
  return cases;
}

// a Fraction as [num, den] strings, exactly
function frac(f) {
  const [n, d = '1'] = f.toFraction().split('/');
  return [n, d];
}

function toMidi(x) {
  const v = typeof x === 'string' ? core.noteToMidi(x) : x;
  return typeof v === 'number' && Number.isFinite(v) ? Math.round(v) : undefined;
}

// the note Strudel's own scale gives step n in the part scale (Ruling B)
function scaleNote(n, scaleName) {
  const haps = core.n(core.pure(n)).scale(scaleName).queryArc(0, 1);
  return haps.length ? toMidi(haps[0].value?.note) : undefined;
}

function toEvent(hap, scaleName) {
  const v = hap.value;
  if (typeof v !== 'object' || v === null) return null;
  let note;
  if (v.note !== undefined) note = toMidi(v.note);
  else if (v.n !== undefined) note = scaleNote(v.n, scaleName);
  else return null;
  if (note === undefined || note < 0 || note > 127) return null;
  const gain = v.gain ?? 1;
  const velocity = v.velocity ?? 0.9;
  const vel = Math.round(Math.min(Math.max(gain * velocity, 0), 1) * 127);
  if (!(vel > 0)) return null;
  const clip = v.clip ?? v.legato;
  const end = clip === undefined ? hap.whole.end
    : hap.whole.begin.add(hap.whole.end.sub(hap.whole.begin).mul(clip));
  // a note of no length (clip 0 or less) MIDI cannot play: sp_query drops it too (sp.h)
  if (end.compare(hap.whole.begin) <= 0) return null;
  return { b: hap.whole.begin, e: end, note, vel };
}

function cmpEvents(x, y) {
  return x.b.compare(y.b) || x.note - y.note || x.e.compare(y.e) || x.vel - y.vel;
}

const ARITH = "Can't do arithmetic on control pattern";

function runCase(c) {
  core.logger('oracle: next case'); // defeats the logger's repeat filter
  logs = [];
  const scaleName = partScaleName(c.partscale);
  const { output } = transpiler(c.code, { wrapAsync: false, addReturn: true, emitMiniLocations: false, emitWidgets: false });
  sliderOrder = [...output.matchAll(/sliderWithID\(\s*['"]?slider_(\d+)/g)].map((x) => Number(x[1]))
    .sort((a, b) => a - b).map((n) => 'slider_' + n);
  sliderOver = c.sliders;
  sliderValues = {};
  const pat = core.reify(new Function(...Object.keys(scope), output)(...Object.values(scope)));
  const spans = [];
  for (let k = c.a; k < c.b; k++) spans.push([k, k + 1]);
  spans.push([c.a, c.b]);
  const result = spans.map(([b, e]) =>
    pat.queryArc(b, e)
      .filter((h) => h.hasOnset())
      .map((h) => toEvent(h, scaleName))
      .filter((x) => x)
      .sort(cmpEvents));
  const arith = logs.find((l) => l.s.includes(ARITH));
  if (arith) throw new Error(clean(arith.s).replace(/^\[warn\]: /, ''));
  return result;
}

function goldenJson(spans) {
  const ev = (x) => `[${[...frac(x.b), ...frac(x.e), x.note, x.vel].join(',')}]`;
  return `{"spans":[\n${spans.map((s) => `[${s.map(ev).join(',')}]`).join(',\n')}\n]}\n`;
}

const cases = parseCases(readFileSync(join(here, 'cases.txt'), 'utf8'));
const only = process.argv.slice(2);
const goldenDir = join(here, 'golden');
mkdirSync(goldenDir, { recursive: true });

const names = new Set();
let written = 0, errors = 0;
for (const c of cases) {
  if (names.has(c.name)) throw new Error(`duplicate case name ${c.name}`);
  if (!/^[A-Za-z0-9_.-]+$/.test(c.name)) throw new Error(`bad case name ${c.name}`);
  names.add(c.name);
  if (c.expect !== 'oracle' && c.expect !== 'loose') continue;
  if (only.length && !only.includes(c.name)) continue;
  let json;
  try {
    json = goldenJson(runCase(c));
  } catch (e) {
    json = JSON.stringify({ error: String(e?.message ?? e) }) + '\n';
    errors++;
    say(`oracle: ${c.name}: Strudel error: ${e?.message ?? e}`);
  }
  for (const l of logs) if (isProblem(l)) say(`oracle: ${c.name}: Strudel ${l.k === 'log' ? 'log' : l.k}: ${clean(l.s)}`);
  writeFileSync(join(goldenDir, c.name + '.json'), json);
  written++;
}

// golden files of cases that no longer exist, or no longer compare with Strudel; a case
// parked as a comment ("# T7: name | ...") keeps its golden for the task that un-parks it
if (!only.length) {
  const keep = new Set(cases.filter((c) => c.expect === 'oracle' || c.expect === 'loose').map((c) => c.name + '.json'));
  for (const m of readFileSync(join(here, 'cases.txt'), 'utf8').matchAll(/^#\s*T\d+:\s*([A-Za-z0-9_.-]+)\s*\|/gm)) {
    keep.add(m[1] + '.json');
  }
  for (const f of readdirSync(goldenDir)) {
    if (f.endsWith('.json') && !keep.has(f)) {
      unlinkSync(join(goldenDir, f));
      say(`oracle: removed stale ${f}`);
    }
  }
}
say(`oracle: ${written} golden files written (${errors} Strudel errors)`);
// An oracle or loose case that Strudel cannot run is a broken oracle (or a broken case),
// never a pass: a case that should fail says so with expect error:<text>.
if (errors) {
  say('oracle: FAILED: Strudel raised an error in a case that expects events');
  process.exit(1);
}

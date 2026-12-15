// SPDX-License-Identifier: Apache-2.0
// Procedural soundtrack for the APEX launch film: score + sound design synthesized from scratch (no samples, no third-party music).
// Every cue comes from the film's own timeline (window.FILM exported by `node tools/render_film.mjs cues cues.json`).
// Usage: node tools/film_audio.mjs cues.json out.wav
import fs from 'node:fs';

const [cuesPath, outPath] = process.argv.slice(2);
const FILM = JSON.parse(fs.readFileSync(cuesPath, 'utf8'));
const SR = 48000, DUR = FILM.DUR, N = Math.ceil(DUR * SR);
const L = new Float32Array(N), R = new Float32Array(N);       // dry bus
const RL = new Float32Array(N), RR = new Float32Array(N);     // reverb send
const TAU = Math.PI * 2;
const M = FILM.MUSIC, beat = 60 / M.bpm, bar = beat * 4;
const S = FILM.S;
const smooth = (x) => (x = Math.max(0, Math.min(1, x)), x * x * (3 - 2 * x));
const ramp = (t, a, b) => smooth((t - a) / (b - a));
let seed = 12345; const noise = () => ((seed = (seed * 1664525 + 1013904223) >>> 0) / 4294967296) * 2 - 1;
const hz = (midi) => 440 * Math.pow(2, (midi - 69) / 12);
function add(i, l, r, send = 0) { if (i < 0 || i >= N) return; L[i] += l; R[i] += r; RL[i] += l * send; RR[i] += r * send; }

// ---------- score ----------
// A minor, 100 bpm. Four chords, two bars each.
const CHORDS = [
  [45, 52, 55, 59, 60],  // Am9
  [41, 48, 52, 57, 64],  // Fmaj7
  [48, 55, 59, 64, 67],  // Cmaj7
  [43, 50, 55, 59, 64],  // G6
];
const chordAt = (t) => CHORDS[Math.floor(Math.max(0, t) / (bar * 2)) % 4];

// section levels (0..1) as functions of time
const padLvl = (t) => 0.55 * ramp(t, 0, 4) + 0.25 * ramp(t, S.title[0], S.title[0] + 3) - 0.25 * ramp(t, M.breakFrom, M.breakFrom + 1) * (1 - ramp(t, M.breakTo - 0.5, M.breakTo + 0.5));
const drums = (t) => ramp(t, M.beatFrom - 0.01, M.beatFrom) * (1 - ramp(t, M.breakFrom - 0.3, M.breakFrom)) + ramp(t, M.breakTo, M.breakTo + 0.01) * (1 - ramp(t, M.beatTo - 0.01, M.beatTo));
const arpLvl = (t) => ramp(t, S.ecus[0], S.ecus[0] + 4) * (1 - ramp(t, M.breakFrom - 0.4, M.breakFrom)) + ramp(t, M.breakTo, M.breakTo + 2) * (1 - ramp(t, S.end[0] + 2, S.end[0] + 3));
const end = (t) => 1 - ramp(t, DUR - 4.5, DUR - 0.2);

// pad: additive, detuned L/R, slow filter-like brightness swell; chords crossfade
{
  const ph = new Float64Array(64);
  for (let i = 0; i < N; i++) {
    const t = i / SR, lv = Math.max(0, padLvl(t)) * end(t); if (lv <= 0.0005) continue;
    const ci = Math.floor(t / (bar * 2)), into = t - ci * bar * 2, xf = smooth(into / 0.6);
    const cur = CHORDS[ci % 4], prev = CHORDS[(ci + 3) % 4];
    const bright = 0.35 + 0.25 * Math.sin(t * 0.21) + 0.3 * ramp(t, S.title[0], S.title[0] + 4) * (1 - ramp(t, M.breakFrom, M.breakFrom + 1) * (1 - ramp(t, M.breakTo, M.breakTo + 1)));
    let l = 0, r = 0, k = 0;
    for (const [set, w] of [[cur, xf], [prev, 1 - xf]]) {
      if (w <= 0.001) { k += set.length * 2; continue; }
      for (const m of set) {
        const f = hz(m);
        for (const [side, det] of [[0, -0.0023], [1, 0.0023]]) {
          let v = 0;
          for (let h = 1; h <= 4; h++) v += Math.sin(ph[k] * h) * Math.pow(bright, h - 1) / h;
          ph[k] += TAU * f * (1 + det) / SR;
          if (side === 0) l += v * w; else r += v * w; k++;
        }
      }
    }
    const trem = 0.85 + 0.15 * Math.sin(TAU * t * 0.13);
    add(i, l * 0.022 * lv * trem, r * 0.022 * lv * trem, 0.6);
  }
}
// sub bass: chord root, eighth notes, ducked by the kick
const kickTimes = [];
for (let t = M.beatFrom; t < M.beatTo; t += beat) if (drums(t + 0.01) > 0.5) kickTimes.push(t);
const duck = (t) => { let d = 1; for (const k of kickTimes) { if (t >= k && t < k + 0.25) d = Math.min(d, 0.35 + 0.65 * smooth((t - k) / 0.25)); } return d; };
{
  let ph = 0, kp = 0;
  for (let i = 0; i < N; i++) {
    const t = i / SR, dl = drums(t), lv = (dl * 0.9 + 0.25 * ramp(t, S.title[0] + 2, S.title[0] + 3) * (1 - dl) * (1 - ramp(t, M.breakFrom, M.breakFrom + 1))) * end(t);
    if (lv <= 0.001) { ph = 0; continue; }
    const f = hz(chordAt(t)[0] - 12), e8 = (t % (beat / 2)) / (beat / 2), env = Math.exp(-e8 * 2.2);
    ph += TAU * f / SR; while (kp < kickTimes.length - 1 && kickTimes[kp + 1] <= t) kp++;
    const v = (Math.sin(ph) + 0.25 * Math.sin(ph * 2)) * env * 0.11 * lv * duck(t);
    add(i, v, v, 0.05);
  }
}
// arpeggio: soft plucks, sixteenth notes over chord tones, ping-pong
{
  const step = beat / 4; let n = 0;
  for (let t0 = S.ecus[0]; t0 < DUR; t0 += step, n++) {
    const lv = arpLvl(t0) * end(t0); if (lv <= 0.01) continue;
    const ch = chordAt(t0), pat = [0, 2, 3, 4, 3, 2, 4, 1], m = ch[pat[n % 8]] + 12 + (n % 16 >= 8 ? 12 : 0);
    if ((n % 8 === 5 || n % 8 === 7) && n % 32 > 16) continue;
    const f = hz(m), pan = n % 2 ? 0.75 : 0.25, len = 0.32 * SR, i0 = Math.round(t0 * SR);
    for (let j = 0; j < len; j++) {
      const tt = j / SR, env = Math.exp(-tt * 13) * Math.min(1, tt * 400);
      const v = (Math.sin(TAU * f * tt) + 0.18 * Math.sin(TAU * f * 2 * tt) * Math.exp(-tt * 30)) * env * 0.05 * lv;
      add(i0 + j, v * (1 - pan) * 1.4, v * pan * 1.4, 0.45);
    }
  }
}
// drums
function kick(t0, g = 1) {
  const i0 = Math.round(t0 * SR); let ph = 0;
  for (let j = 0; j < 0.45 * SR; j++) { const tt = j / SR, f = 46 + 110 * Math.exp(-tt * 28); ph += TAU * f / SR; const v = Math.sin(ph) * Math.exp(-tt * 7.5) * 0.42 * g + (j < 120 ? noise() * 0.05 * g : 0); add(i0 + j, v, v, 0.02); }
}
function hat(t0, g = 1, open = false) {
  const i0 = Math.round(t0 * SR); let hp = 0, prev = 0; const d = open ? 0.2 : 0.045;
  for (let j = 0; j < d * 4 * SR; j++) { const tt = j / SR, n0 = noise(); hp = 0.86 * (hp + n0 - prev); prev = n0; const v = hp * Math.exp(-tt / d) * 0.05 * g; add(i0 + j, v * 0.8, v, 0.15); }
}
function clap(t0, g = 1) {
  const i0 = Math.round(t0 * SR); let bp = 0, lp = 0;
  for (let j = 0; j < 0.35 * SR; j++) { const tt = j / SR, n0 = noise(); lp += 0.35 * (n0 - lp); bp = n0 - lp; const burst = tt < 0.03 ? (Math.floor(tt / 0.009) % 2 ? 0.6 : 1) : 1; const v = bp * Math.exp(-tt * 18) * burst * 0.09 * g; add(i0 + j, v, v, 0.5); }
}
for (let t = M.beatFrom, b = 0; t < M.beatTo - 0.01; t += beat, b++) {
  const d = drums(t + 0.01); if (d < 0.5) continue;
  const inPlay = t >= S.arch[0];
  kick(t, 0.9); hat(t + beat / 2, inPlay ? 1 : 0.6, b % 8 === 7);
  if (inPlay) { hat(t + beat / 4, 0.35); hat(t + beat * 3 / 4, 0.35); if (b % 2 === 1) clap(t, 0.8); }
}

// ---------- sound design cues ----------
function tick(t0, g = 1) { const i0 = Math.round(t0 * SR); for (let j = 0; j < 0.06 * SR; j++) { const tt = j / SR, v = (Math.sin(TAU * 2600 * tt) * Math.exp(-tt * 120) + Math.sin(TAU * 5200 * tt) * Math.exp(-tt * 300) * 0.4) * 0.08 * g; add(i0 + j, v, v, 0.35); } }
function blip(t0, f, g = 1) { const i0 = Math.round(t0 * SR); for (let j = 0; j < 0.5 * SR; j++) { const tt = j / SR, v = (Math.sin(TAU * f * tt) + 0.3 * Math.sin(TAU * f * 2 * tt)) * Math.exp(-tt * 9) * Math.min(1, tt * 300) * 0.07 * g; add(i0 + j, v, v, 0.55); } }
function whoosh(tc, g = 1) {
  const a = tc - 0.7, len = 1.3, i0 = Math.round(a * SR); let lp1 = 0, lp2 = 0;
  for (let j = 0; j < len * SR; j++) {
    const tt = j / SR, u = tt / len, f = 250 + 3500 * Math.sin(Math.PI * Math.min(1, u * 1.1)) ** 2, c = Math.min(0.99, TAU * f / SR);
    const n0 = noise(); lp1 += c * (n0 - lp1); lp2 += c * (lp1 - lp2); const bp = lp1 - lp2;
    const env = Math.sin(Math.PI * u) ** 2.2, pan = 0.5 + 0.4 * Math.sin(Math.PI * (u - 0.5));
    const v = bp * env * 0.22 * g; add(i0 + j, v * (1 - pan) * 1.6, v * pan * 1.6, 0.5);
  }
}
function boom(t0, g = 1) {
  const i0 = Math.round(t0 * SR); let ph = 0, lp = 0;
  for (let j = 0; j < 3.2 * SR; j++) {
    const tt = j / SR, f = 34 + 70 * Math.exp(-tt * 6); ph += TAU * f / SR; const n0 = noise(); lp += 0.02 * (n0 - lp);
    const v = (Math.sin(ph) * Math.exp(-tt * 1.3) * 0.55 + lp * Math.exp(-tt * 3) * 1.2) * g; add(i0 + j, v, v, 0.35);
  }
  // shimmer on top
  for (const f of [hz(81), hz(88), hz(93)]) for (let j = 0; j < 3 * SR; j++) { const tt = j / SR, v = Math.sin(TAU * f * tt) * Math.exp(-tt * 1.6) * Math.min(1, tt * 50) * 0.018 * g; add(i0 + j, v, v, 0.9); }
}
function rise(t0, d, g = 1) {
  const i0 = Math.round(t0 * SR); let lp = 0, ph = 0;
  for (let j = 0; j < d * SR; j++) { const tt = j / SR, u = tt / d, c = 0.01 + 0.25 * u * u, n0 = noise(); lp += c * (n0 - lp); ph += TAU * (200 + 900 * u * u) / SR; const v = (lp * 0.5 + Math.sin(ph) * 0.03) * u ** 2.2 * 0.5 * g; add(i0 + j, v, v, 0.6); }
}
function alarm(t0) { for (let k = 0; k < 2; k++) { const i0 = Math.round((t0 + k * 0.16) * SR), f = k ? 660 : 880; for (let j = 0; j < 0.13 * SR; j++) { const tt = j / SR, sq = Math.tanh(Math.sin(TAU * f * tt) * 3) * 0.6, v = sq * Math.min(1, tt * 200) * Math.exp(-tt * 10) * 0.07; add(i0 + j, v, v, 0.4); } } }
function flat(t0, d) { const i0 = Math.round(t0 * SR); for (let j = 0; j < d * SR; j++) { const tt = j / SR, env = Math.min(1, tt * 40) * Math.min(1, (d - tt) * 8), v = Math.sin(TAU * 1000 * tt) * env * 0.035; add(i0 + j, v, v, 0.3); } }
// heartbeat monitor beeps in the "heal" scene: ticks for the living ECUs before/after the fault
for (let t = S.heal[0] + 1.2; t < S.heal[1] - 0.8; t += 0.62) { const k = S.heal[0] + 3.4, b = S.heal[0] + 5.2; if (t > k - 0.1 && t < b) continue; blip(t, 1760, 0.35); }

for (const c of FILM.CUES) {
  if (c.k === 'whoosh') { if (c.t > 0.5) whoosh(c.t, c.n === 'play' || c.n === 'end' ? 1.2 : 0.8); }
  else if (c.k === 'tick') tick(c.t, c.g ?? 1);
  else if (c.k === 'blip') blip(c.t, c.f);
  else if (c.k === 'boom') boom(c.t, 0.6);
  else if (c.k === 'rise') rise(c.t, c.d);
  else if (c.k === 'alarm') alarm(c.t);
  else if (c.k === 'flat') flat(c.t, c.d);
}
// opening heartbeat (the red dot)
for (let t = 0.2 + 0.4; t < 7; t += 0.8) { blip(t, 220, 0.6); kick(t, 0.25); }

// ---------- reverb (Schroeder: 4 combs + 2 allpasses per channel) ----------
function reverb(src, dst, off) {
  const combs = [1557, 1617, 1491, 1422].map((n) => Math.round((n + off) * SR / 44100)), fb = 0.84, damp = 0.25;
  const out = new Float32Array(N);
  for (const d of combs) { const buf = new Float32Array(d); let p = 0, lp = 0; for (let i = 0; i < N; i++) { const y = buf[p]; lp = y * (1 - damp) + lp * damp; buf[p] = src[i] + lp * fb; p = (p + 1) % d; out[i] += y * 0.25; } }
  for (const d0 of [556, 441]) { const d = Math.round((d0 + off) * SR / 44100), buf = new Float32Array(d); let p = 0; for (let i = 0; i < N; i++) { const b = buf[p], x = out[i]; const y = -x + b; buf[p] = x + b * 0.5; p = (p + 1) % d; out[i] = y; } }
  for (let i = 0; i < N; i++) dst[i] += out[i] * 0.42;
}
reverb(RL, L, 0); reverb(RR, R, 23);

// ---------- master: gentle glue, soft clip, fades, normalize ----------
let peak = 0;
for (let i = 0; i < N; i++) { const t = i / SR, f = Math.min(1, t / 0.4) * Math.min(1, (DUR - t) / 0.6); L[i] = Math.tanh(L[i] * 1.2) * f; R[i] = Math.tanh(R[i] * 1.2) * f; peak = Math.max(peak, Math.abs(L[i]), Math.abs(R[i])); }
const g = 0.89 / peak;
const buf = Buffer.alloc(44 + N * 4);
buf.write('RIFF', 0); buf.writeUInt32LE(36 + N * 4, 4); buf.write('WAVE', 8); buf.write('fmt ', 12); buf.writeUInt32LE(16, 16); buf.writeUInt16LE(1, 20); buf.writeUInt16LE(2, 22);
buf.writeUInt32LE(SR, 24); buf.writeUInt32LE(SR * 4, 28); buf.writeUInt16LE(4, 32); buf.writeUInt16LE(16, 34); buf.write('data', 36); buf.writeUInt32LE(N * 4, 40);
for (let i = 0; i < N; i++) { buf.writeInt16LE(Math.round(Math.max(-1, Math.min(1, L[i] * g)) * 32767), 44 + i * 4); buf.writeInt16LE(Math.round(Math.max(-1, Math.min(1, R[i] * g)) * 32767), 46 + i * 4); }
fs.writeFileSync(outPath, buf);
console.log(`wrote ${outPath}: ${DUR}s, peak gain ${g.toFixed(2)}`);

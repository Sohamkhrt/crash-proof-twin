// Records dashboard telemetry from the bridge while a human drives; prints a summary (ABS/TC/limiter, jitter, faults).
// Usage: node tests/record.mjs [seconds=90]
import { createRequire } from 'node:module';
import fs from 'node:fs';
const require = createRequire(new URL('../bridge/package.json', import.meta.url));
const WebSocket = require('ws');
const dur = Number(process.argv[2] ?? 90) * 1000;
const out = new URL('../docs/last_drive.csv', import.meta.url);
const rows = ['t_ms,kmh,rpm,gear,thr,brk,abs_on,abs_scale,tc_on,tc_scale,lim,mode,alive,w0,w1,w2,w3'];
const s = { n: 0, abs: 0, tc: 0, lim: 0, max: 0, minAbs: 1, minTc: 1, modes: new Set(), ev: [], jit: [[], [], [], []], miss: [0, 0, 0, 0], rtt: [], gameSeen: false };
const ws = new WebSocket('ws://localhost:8765');
ws.on('open', () => ws.send(JSON.stringify({ role: 'dash' })));
ws.on('message', (m) => {
  const d = JSON.parse(m);
  if (d.type === 'link') { if (d.game) s.gameSeen = true; if (d.rttAvg) s.rtt.push(d.rttAvg); return; }
  s.n++; s.max = Math.max(s.max, d.speed * 3.6); s.modes.add(d.mode);
  if (d.abs.on) s.abs++; if (d.tc.on) s.tc++; if (d.eng.lim) s.lim++;
  s.minAbs = Math.min(s.minAbs, d.abs.scale); s.minTc = Math.min(s.minTc, d.tc.scale);
  d.ecu.forEach((e, i) => { s.jit[i].push(e[2]); s.miss[i] = Math.max(s.miss[i], e[3]); });
  for (const e of d.ev) s.ev.push(e.slice(0, 3).join('/'));
  rows.push([d.t, (d.speed * 3.6).toFixed(1), d.rpm, d.gear, d.thr, d.brk, d.abs.on, d.abs.scale, d.tc.on, d.tc.scale, d.eng.lim, d.mode, d.alive, ...d.wheel.map((w) => (w * 3.6).toFixed(1))].join(','));
});
setTimeout(() => {
  fs.writeFileSync(out, rows.join('\n'));
  const p = (a, q) => { const b = [...a].sort((x, y) => x - y); return b.length ? b[Math.min(b.length - 1, Math.floor(b.length * q))] : 0; };
  console.log(JSON.stringify({
    samples: s.n, gameConnected: s.gameSeen, maxKmh: +s.max.toFixed(0), absSamples: s.abs, tcSamples: s.tc, limiterSamples: s.lim,
    minAbsScale: s.minAbs, minTcScale: s.minTc, modes: [...s.modes], faultEvents: s.ev,
    maxJitterUs_p50_p99_max: ['engine', 'abs', 'tc', 'gateway'].map((n, i) => `${n}: ${p(s.jit[i], .5)}/${p(s.jit[i], .99)}/${p(s.jit[i], 1)} miss=${s.miss[i]}`),
    avgLoopRttMs: s.rtt.length ? +(s.rtt.reduce((a, b) => a + b) / s.rtt.length).toFixed(2) : null,
  }, null, 1));
  process.exit(0);
}, dur);

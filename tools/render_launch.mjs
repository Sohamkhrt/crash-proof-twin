// Deterministic renderer: steps dashboard/launch.html frame by frame (render(t)) and encodes an mp4. Not tied to wall-clock, so no dropped frames.
// Usage: node tools/render_launch.mjs <out.mp4> <startSec> <endSec> [fps=30]
import { createRequire } from 'node:module';
import { spawn, execFileSync } from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';
const require = createRequire(new URL('../bridge/package.json', import.meta.url));
const WebSocket = require('ws');
const [outArg, a, b, fpsArg] = process.argv.slice(2); const out = path.resolve(outArg), t0 = Number(a), t1 = Number(b), fps = Number(fpsArg ?? 30);
const EDGE = process.env.BROWSER ?? 'C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe';
const FFMPEG = process.env.FFMPEG ?? 'ffmpeg';
const dir = path.join(process.env.TEMP, 'apex-launch-' + Date.now()); fs.mkdirSync(dir, { recursive: true });
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
const port = 9500 + Math.floor(Math.random() * 400);
const br = spawn(EDGE, ['--headless=new', '--disable-gpu', `--remote-debugging-port=${port}`, '--user-data-dir=' + dir + '\\prof', '--window-size=1920,1080', '--hide-scrollbars', 'about:blank'], { stdio: 'ignore' });
let tg; for (let i = 0; i < 150; i++) { try { tg = await (await fetch(`http://127.0.0.1:${port}/json`)).json(); if (tg.find((t) => t.type === 'page')) break; } catch {} await sleep(300); }
const cdp = new WebSocket(tg.find((t) => t.type === 'page').webSocketDebuggerUrl); await new Promise((r) => cdp.on('open', r));
let id = 0; const pend = new Map(); cdp.on('message', (m) => { const d = JSON.parse(m); if (d.id && pend.has(d.id)) { pend.get(d.id)(d); pend.delete(d.id); } });
const send = (method, params = {}) => new Promise((r) => { const i = ++id; pend.set(i, r); cdp.send(JSON.stringify({ id: i, method, params })); });
await send('Page.enable'); await send('Emulation.setDeviceMetricsOverride', { width: 1920, height: 1080, deviceScaleFactor: 1, mobile: false });
await send('Page.navigate', { url: 'http://localhost:8080/launch.html' }); await sleep(2500);
const err = (await send('Runtime.evaluate', { expression: 'typeof render', returnByValue: true })).result?.result?.value; if (err !== 'function') { console.error('render() missing'); process.exit(3); }
const n = Math.round((t1 - t0) * fps);
for (let f = 0; f < n; f++) {
  const r = await send('Runtime.evaluate', { expression: `render(${(t0 + f / fps).toFixed(4)})`, returnByValue: true });
  if (r.result?.exceptionDetails) { console.error('render error at', f, JSON.stringify(r.result.exceptionDetails).slice(0, 400)); process.exit(4); }
  const s = await send('Page.captureScreenshot', { format: 'jpeg', quality: 93 });
  fs.writeFileSync(path.join(dir, `f${String(f).padStart(6, '0')}.jpg`), Buffer.from(s.result.data, 'base64'));
  if (f % 150 === 0) console.log('frame', f, '/', n);
}
cdp.close(); br.kill();
execFileSync(FFMPEG, ['-y', '-framerate', String(fps), '-i', path.join(dir, 'f%06d.jpg'), '-c:v', 'libx264', '-crf', '14', '-preset', 'slow', '-pix_fmt', 'yuv420p', '-movflags', '+faststart', out], { stdio: 'ignore' });
console.log('rendered ->', out, n, 'frames'); process.exit(0);

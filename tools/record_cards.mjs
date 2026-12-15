// Renders the animated title / architecture / outro cards (dashboard/video.html) to an mp4. Headless, no game needed.
// Usage: node tools/record_cards.mjs <out.mp4> <startSec> <endSec>     e.g. 0 32 (intro) or 112 122 (outro)
import { createRequire } from 'node:module';
import { spawn, execFileSync } from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';
const require = createRequire(new URL('../bridge/package.json', import.meta.url));
const WebSocket = require('ws');
const [outArg, a, b] = process.argv.slice(2); const out = path.resolve(outArg); const t0s = Number(a), t1s = Number(b);
const EDGE = process.env.BROWSER ?? 'C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe';
const FFMPEG = process.env.FFMPEG ?? 'ffmpeg';
const dir = path.join(process.env.TEMP, 'apex-cards-' + Date.now()); fs.mkdirSync(dir, { recursive: true });
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
const port = 9340 + Math.floor(Math.random() * 50);
const br = spawn(EDGE, ['--headless=new', '--disable-gpu', `--remote-debugging-port=${port}`, '--user-data-dir=' + dir + '\\prof', '--window-size=1920,1080', '--hide-scrollbars', 'about:blank'], { stdio: 'ignore' });
let tg; for (let i = 0; i < 150; i++) { try { tg = await (await fetch(`http://127.0.0.1:${port}/json`)).json(); if (tg.find((t) => t.type === 'page')) break; } catch {} await sleep(300); }
const cdp = new WebSocket(tg.find((t) => t.type === 'page').webSocketDebuggerUrl); await new Promise((r) => cdp.on('open', r));
let id = 0; const pend = new Map(); const frames = [];
cdp.on('message', (m) => { const d = JSON.parse(m); if (d.id && pend.has(d.id)) { pend.get(d.id)(d); pend.delete(d.id); }
  if (d.method === 'Page.screencastFrame') { const n = frames.length; fs.writeFileSync(path.join(dir, `f${String(n).padStart(6, '0')}.jpg`), Buffer.from(d.params.data, 'base64')); frames.push(d.params.metadata.timestamp); send('Page.screencastFrameAck', { sessionId: d.params.sessionId }); } });
const send = (method, params = {}) => new Promise((r) => { const i = ++id; pend.set(i, r); cdp.send(JSON.stringify({ id: i, method, params })); });
await send('Page.enable'); await send('Emulation.setDeviceMetricsOverride', { width: 1920, height: 1080, deviceScaleFactor: 1, mobile: false });
await send('Page.navigate', { url: 'http://localhost:8080/video.html' }); await sleep(2500);
await send('Page.startScreencast', { format: 'jpeg', quality: 88, maxWidth: 1920, maxHeight: 1080, everyNthFrame: 1 });
await send('Runtime.evaluate', { expression: `startVideo(${t0s})` });
await sleep((t1s - t0s) * 1000); await send('Page.stopScreencast'); cdp.close(); br.kill();
let list = ''; for (let i = 0; i < frames.length; i++) { const dur = i + 1 < frames.length ? Math.max(0.001, frames[i + 1] - frames[i]) : 0.5; list += `file '${path.join(dir, `f${String(i).padStart(6, '0')}.jpg`).replace(/\\/g, '/')}'\nduration ${dur.toFixed(4)}\n`; }
fs.writeFileSync(path.join(dir, 'list.txt'), list);
execFileSync(FFMPEG, ['-y', '-f', 'concat', '-safe', '0', '-i', path.join(dir, 'list.txt'), '-t', String(t1s - t0s), '-vf', 'fps=30,scale=1920:1080,format=yuv420p', '-c:v', 'libx264', '-crf', '20', '-preset', 'medium', out], { stdio: 'ignore' });
console.log('cards ->', out, frames.length, 'frames'); process.exit(0);

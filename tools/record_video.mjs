// Renders the demo video: a real (headed, GPU) Edge/Chrome plays dashboard/video.html, whose live scene contains the REAL game +
// live dashboard. This script drives the game with key presses (automated pedal input), injects faults at fixed times,
// screencasts the page and encodes it with ffmpeg.   Usage: node tools/record_video.mjs <out.mp4>   (stack must be running)
import { createRequire } from 'node:module';
import { spawn, execFileSync } from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';
const require = createRequire(new URL('../bridge/package.json', import.meta.url));
const WebSocket = require('ws');
const out = path.resolve(process.argv[2] ?? 'docs/apex-demo.mp4');
const EDGE = process.env.BROWSER ?? 'C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe';
const FFMPEG = process.env.FFMPEG ?? 'ffmpeg';
const framesDir = path.join(process.env.TEMP, 'apex-frames');
fs.rmSync(framesDir, { recursive: true, force: true }); fs.mkdirSync(framesDir, { recursive: true });
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
const br = spawn(EDGE, ['--remote-debugging-port=9334', '--user-data-dir=' + process.env.TEMP + '\\apex-video-prof-' + Date.now(), '--window-size=1920,1120', '--autoplay-policy=no-user-gesture-required', '--no-first-run', 'about:blank'], { stdio: 'ignore' });
let tg; for (let i = 0; i < 150; i++) { try { tg = await (await fetch('http://127.0.0.1:9334/json')).json(); if (tg.find((t) => t.type === 'page')) break; } catch {} await sleep(300); }
const cdp = new WebSocket(tg.find((t) => t.type === 'page').webSocketDebuggerUrl);
await new Promise((r) => cdp.on('open', r));
let id = 0; const pend = new Map(); const frames = [];
cdp.on('message', (m) => { const d = JSON.parse(m);
  if (d.id && pend.has(d.id)) { pend.get(d.id)(d); pend.delete(d.id); }
  if (d.method === 'Page.screencastFrame') { const n = frames.length; fs.writeFileSync(path.join(framesDir, `f${String(n).padStart(6, '0')}.jpg`), Buffer.from(d.params.data, 'base64')); frames.push(d.params.metadata.timestamp); send('Page.screencastFrameAck', { sessionId: d.params.sessionId }); } });
const send = (method, params = {}) => new Promise((r) => { const i = ++id; pend.set(i, r); cdp.send(JSON.stringify({ id: i, method, params })); });
const ev = async (expression) => (await send('Runtime.evaluate', { expression, returnByValue: true })).result?.result?.value;
const key = (type, k) => send('Input.dispatchKeyEvent', { type, code: k, key: k, windowsVirtualKeyCode: k === 'ArrowUp' ? 38 : k === 'ArrowDown' ? 40 : 13 });
const GAME = `document.getElementById('dash').contentDocument.getElementById('game')`;
await send('Page.enable'); await send('Emulation.setDeviceMetricsOverride', { width: 1920, height: 1080, deviceScaleFactor: 1, mobile: false });
await send('Page.navigate', { url: 'http://localhost:8080/video.html' }); await sleep(3000);
// telemetry listener (for the final verification summary only)
const st = { n: 0, abs: 0, tc: 0, lim: 0, maxKmh: 0, modes: new Set() };
const tl = new WebSocket('ws://localhost:8765'); await new Promise((r) => tl.on('open', r)); tl.send(JSON.stringify({ role: 'dash' }));
tl.on('message', (m) => { const d = JSON.parse(m); if (d.type !== 'tlm') return; st.n++; st.abs += d.abs.on; st.tc += d.tc.on; st.lim += d.eng.lim; st.maxKmh = Math.max(st.maxKmh, d.speed * 3.6); st.modes.add(d.mode); });
const fault = (ecu, kind, ms) => tl.send(JSON.stringify({ type: 'fault', ecu, kind, ms }));
await send('Page.startScreencast', { format: 'jpeg', quality: 85, maxWidth: 1920, maxHeight: 1080, everyNthFrame: 1 });
await ev('startVideo()');
const T0 = Date.now(); const at = async (t) => { const w = T0 + t * 1000 - Date.now(); if (w > 0) await sleep(w); };
const T = () => ((Date.now() - T0) / 1000).toFixed(1);

// ---- navigate the game's menus behind the intro cards ----
await at(5); await ev(`${GAME}.contentWindow.focus()`); await key('keyDown', 'Enter'); await key('keyUp', 'Enter');
const clickBtn = (label) => ev(`(()=>{const d=${GAME}.contentDocument;const b=[...d.querySelectorAll('button,.af-btn')].find(e=>e.textContent.trim().toUpperCase()===${JSON.stringify(label)});if(b){b.click();return true}return false})()`);  // START SESSION lives in the (hidden) last wizard step; click() on it launches with defaults
for (let i = 0; i < 20 && !(await clickBtn('QUICK RACE')); i++) await sleep(700);
await sleep(1200); for (let i = 0; i < 20 && !(await clickBtn('START SESSION')); i++) await sleep(700);
for (let i = 0; i < 60; i++) {
  await sleep(1000);
  const r = await ev(`(()=>{const d=${GAME}.contentDocument;const b=[...d.querySelectorAll('button,.af-btn')].find(e=>e.textContent.trim().toUpperCase()==='START RACE'&&e.offsetParent);if(!b)return null;const q=b.getBoundingClientRect();return [q.x+q.width/2,q.y+q.height/2]})()`);
  if (!r) continue;
  for (const type of ['mouseMoved', 'mousePressed', 'mouseReleased']) await send('Input.dispatchMouseEvent', { type, x: r[0], y: r[1], button: 'left', clickCount: 1 });
  await sleep(2000); if (!(await ev(`${GAME}.contentDocument.body.innerText.includes('STARTING GRID')`))) break;
}
console.log(T(), 's race started, waiting for lights out');
// ---- drive: repeating launch / brake / coast on the opening straight; faults injected at fixed times ----
await at(32); await ev(`${GAME}.contentWindow.focus()`);
let faulted1 = false, faulted2 = false;
while (Date.now() - T0 < 112000) {
  const t = (Date.now() - T0) / 1000;
  if (!faulted1 && t >= 74) { faulted1 = true; fault(1, 1, 0); }       // kill ABS ECU
  if (!faulted2 && t >= 90) { faulted2 = true; fault(0, 2, 150); }     // stall ENGINE ECU
  await key('keyDown', 'ArrowUp'); await sleep(5200); await key('keyUp', 'ArrowUp');
  await key('keyDown', 'ArrowDown'); await sleep(3200); await key('keyUp', 'ArrowDown'); await sleep(500);
}
await at(122); await send('Page.stopScreencast'); tl.close(); cdp.close(); br.kill();
console.log('check:', JSON.stringify({ ...st, modes: [...st.modes] }));
let list = '';
for (let i = 0; i < frames.length; i++) { const dur = i + 1 < frames.length ? Math.max(0.001, frames[i + 1] - frames[i]) : 0.5; list += `file '${path.join(framesDir, `f${String(i).padStart(6, '0')}.jpg`).replace(/\\/g, '/')}'\nduration ${dur.toFixed(4)}\n`; }
fs.writeFileSync(path.join(framesDir, 'list.txt'), list);
execFileSync(FFMPEG, ['-y', '-f', 'concat', '-safe', '0', '-i', path.join(framesDir, 'list.txt'), '-vf', 'fps=30,scale=1920:1080,format=yuv420p', '-c:v', 'libx264', '-crf', '20', '-preset', 'medium', '-movflags', '+faststart', out], { stdio: 'inherit' });
console.log('frames', frames.length, '->', out); process.exit(0);

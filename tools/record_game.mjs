// Records the REAL game + live dashboard (http://localhost:8080/#go) in a headed Edge, driving the car with automated key presses
// (launch / brake cycles) and injecting two ECU faults. Output: mp4 of just the gameplay.
// Usage: node tools/record_game.mjs <out.mp4>     (stack must be running)
import { createRequire } from 'node:module';
import { spawn, execFileSync } from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';
const require = createRequire(new URL('../bridge/package.json', import.meta.url));
const WebSocket = require('ws');
const out = path.resolve(process.argv[2] ?? 'docs/gameplay.mp4');
const EDGE = process.env.BROWSER ?? 'C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe';
const FFMPEG = process.env.FFMPEG ?? 'ffmpeg';
const dir = path.join(process.env.TEMP, 'apex-game-' + Date.now()); fs.mkdirSync(dir, { recursive: true });
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
const log = (...a) => console.log(new Date().toLocaleTimeString(), ...a);
const PORT = 9400 + Math.floor(Math.random() * 400);
const br = spawn(EDGE, [`--remote-debugging-port=${PORT}`, '--user-data-dir=' + dir + '\\prof', '--window-size=1920,1120', '--autoplay-policy=no-user-gesture-required', '--no-first-run', '--disable-renderer-backgrounding', '--disable-backgrounding-occluded-windows', '--disable-background-timer-throttling', 'about:blank'], { stdio: 'ignore' });
let tg; for (let i = 0; i < 150; i++) { try { tg = await (await fetch(`http://127.0.0.1:${PORT}/json`)).json(); if (tg.find((t) => t.type === 'page')) break; } catch {} await sleep(300); }
const cdp = new WebSocket(tg.find((t) => t.type === 'page').webSocketDebuggerUrl); await new Promise((r) => cdp.on('open', r));
let id = 0; const pend = new Map(); const frames = [];
cdp.on('message', (m) => { const d = JSON.parse(m); if (d.id && pend.has(d.id)) { pend.get(d.id)(d); pend.delete(d.id); }
  if (d.method === 'Page.screencastFrame') { const n = frames.length; fs.writeFileSync(path.join(dir, `f${String(n).padStart(6, '0')}.jpg`), Buffer.from(d.params.data, 'base64')); frames.push(d.params.metadata.timestamp); send('Page.screencastFrameAck', { sessionId: d.params.sessionId }); } });
const send = (method, params = {}) => new Promise((r) => { const i = ++id; pend.set(i, r); cdp.send(JSON.stringify({ id: i, method, params })); });
const ev = async (expression) => (await send('Runtime.evaluate', { expression, returnByValue: true })).result?.result?.value;
const key = (type, k) => send('Input.dispatchKeyEvent', { type, code: k, key: k, windowsVirtualKeyCode: k === 'ArrowUp' ? 38 : k === 'ArrowDown' ? 40 : 13 });
const GD = `document.getElementById('game').contentDocument`;
await send('Page.enable'); await send('Emulation.setDeviceMetricsOverride', { width: 1920, height: 1080, deviceScaleFactor: 1, mobile: false });
await send('Page.navigate', { url: 'http://localhost:8080/#go' }); await sleep(6000);
let kmh = 0;
const st = { n: 0, abs: 0, tc: 0, lim: 0, maxKmh: 0, modes: new Set() };
const tl = new WebSocket('ws://localhost:8765'); await new Promise((r) => tl.on('open', r)); tl.send(JSON.stringify({ role: 'dash' }));
tl.on('message', (m) => { const d = JSON.parse(m); if (d.type !== 'tlm') return; kmh = d.speed * 3.6; st.n++; st.abs += d.abs.on; st.tc += d.tc.on; st.lim += d.eng.lim; st.maxKmh = Math.max(st.maxKmh, d.speed * 3.6); st.modes.add(d.mode); });
const fault = (ecu, kind, ms) => tl.send(JSON.stringify({ type: 'fault', ecu, kind, ms }));
// ---- menus ----
await ev(`document.getElementById('game').contentWindow.focus()`); await key('keyDown', 'Enter'); await key('keyUp', 'Enter'); await sleep(1500);
const clickBtn = (label) => ev(`(()=>{const b=[...${GD}.querySelectorAll('button,.af-btn')].find(e=>e.textContent.trim().toUpperCase()===${JSON.stringify(label)});if(b){b.click();return true}return false})()`);
const clickText = (label) => ev(`(()=>{const L=${JSON.stringify(label)};const c=[...${GD}.querySelectorAll('*')].filter(e=>e.textContent.trim().toUpperCase().startsWith(L)&&e.offsetParent).sort((a,b)=>a.textContent.length-b.textContent.length)[0];if(c){c.click();return c.tagName+':'+c.textContent.trim().slice(0,30)}return null})()`);
// real mouse click on the TIME TRIAL menu card (synthetic el.click() did not trigger it)
let tt = null;
for (let i = 0; i < 20 && !tt; i++) {
  tt = await ev(`(()=>{const e=[...${GD}.querySelectorAll('.af-mainitem')].find(x=>x.textContent.trim().toUpperCase().includes('TIME TRIAL'));if(!e)return null;const q=e.getBoundingClientRect();return [q.x+q.width/2,q.y+q.height/2]})()`);
  if (!tt) await sleep(700);
}
if (tt && tt[0] === 0) await ev(`(()=>{const e=[...${GD}.querySelectorAll('.af-mainitem')].find(x=>x.textContent.trim().toUpperCase().includes('TIME TRIAL'));for(const t of ['mouseover','mousedown','mouseup','click'])e.dispatchEvent(new MouseEvent(t,{bubbles:true,cancelable:true,view:window}))})()`);
else if (tt) for (const type of ['mouseMoved', 'mousePressed', 'mouseReleased']) { await send('Input.dispatchMouseEvent', { type, x: tt[0], y: tt[1], button: 'left', clickCount: 1 }); await sleep(150); }
log('mode click:', tt, await ev(`${GD}.body.innerText.slice(0,200).replace(/\\n/g,' | ')`));
await sleep(1200); for (let i = 0; i < 20 && !(await clickBtn('START SESSION')); i++) await sleep(700);
let started = false;
for (let i = 0; i < 40 && !started; i++) {
  await sleep(1000);
  const r = await ev(`(()=>{const b=[...${GD}.querySelectorAll('button,.af-btn')].find(e=>/^START (RACE|RUN|LAP|TRIAL)/.test(e.textContent.trim().toUpperCase())&&e.offsetParent);if(!b)return null;const q=b.getBoundingClientRect();return [q.x+q.width/2,q.y+q.height/2]})()`);
  if (!r) continue;
  for (const type of ['mouseMoved', 'mousePressed', 'mouseReleased']) await send('Input.dispatchMouseEvent', { type, x: r[0], y: r[1], button: 'left', clickCount: 1 });
  await sleep(2000); started = !(await ev(`${GD}.body.innerText.includes('STARTING GRID')`));
}
log('race started:', started); if (!started) { br.kill(); process.exit(2); }
await sleep(12000);                                         // intro / countdown (not recorded)
// ---- record gameplay ----
await send('Page.startScreencast', { format: 'jpeg', quality: 88, maxWidth: 1920, maxHeight: 1080, everyNthFrame: 1 });
const T0 = Date.now(); let f1 = false, f2 = false; log('recording');
await ev(`document.getElementById('game').contentWindow.focus()`);
const over = () => Date.now() - T0 > 40000;
setTimeout(() => { fault(1, 1, 0); log('fault: kill ABS ECU'); }, 4000);
setTimeout(() => { fault(0, 2, 150); log('fault: stall ENGINE ECU'); }, 16000);
const keepAlive = setInterval(() => send('Page.bringToFront'), 3000);
const until = async (k, cond, maxMs) => { await key('keyDown', k); const t = Date.now(); while (Date.now() - t < maxMs && !cond() && !over()) await sleep(60); await key('keyUp', k); };
// no steering is automated: accelerate to ~130 km/h on the straight, brake hard (never into reverse), repeat
while (!over()) {
  await until('ArrowUp', () => kmh >= 120, 6000);
  await until('ArrowDown', () => kmh <= 6, 4500); await sleep(400);
}
clearInterval(keepAlive);
await send('Page.stopScreencast'); tl.close(); cdp.close(); br.kill();
log('check:', JSON.stringify({ ...st, modes: [...st.modes] }));
let list = ''; for (let i = 0; i < frames.length; i++) { const dur = i + 1 < frames.length ? Math.max(0.001, frames[i + 1] - frames[i]) : 0.5; list += `file '${path.join(dir, `f${String(i).padStart(6, '0')}.jpg`).replace(/\\/g, '/')}'\nduration ${dur.toFixed(4)}\n`; }
fs.writeFileSync(path.join(dir, 'list.txt'), list);
execFileSync(FFMPEG, ['-y', '-f', 'concat', '-safe', '0', '-i', path.join(dir, 'list.txt'), '-vf', 'fps=30,scale=1920:1080,format=yuv420p', '-c:v', 'libx264', '-crf', '20', '-preset', 'medium', out], { stdio: 'ignore' });
log('gameplay ->', out, frames.length, 'frames'); process.exit(0);

// End-to-end check with the REAL game: headless Edge/Chrome, starts a quick race, holds throttle then brakes,
// while a dashboard client counts ABS/TC activations coming back from the QNX ECUs.
// Usage: node tests/drive_game_cdp.mjs   (stack must be running: bridge on :8080/:8765)
import { createRequire } from 'node:module';
import { spawn } from 'node:child_process';
const require = createRequire(new URL('../bridge/package.json', import.meta.url));
const WebSocket = require('ws');
const EDGE = process.env.BROWSER ?? 'C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe';
const PROF = process.env.TEMP + '\\apex-cdp-prof';
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
const br = spawn(EDGE, ['--headless=new', '--remote-debugging-port=9333', '--user-data-dir=' + PROF, '--window-size=800,450',
  '--use-angle=swiftshader', '--enable-unsafe-swiftshader', '--ignore-gpu-blocklist', '--autoplay-policy=no-user-gesture-required', 'about:blank'], { stdio: 'ignore' });
let targets;
for (let i = 0; i < 40; i++) { try { targets = await (await fetch('http://127.0.0.1:9333/json')).json(); if (targets.find((t) => t.type === 'page')) break; } catch {} await sleep(300); }
const page = targets.find((t) => t.type === 'page');
const cdp = new WebSocket(page.webSocketDebuggerUrl);
await new Promise((r) => cdp.on('open', r));
let id = 0; const pend = new Map();
cdp.on('message', (m) => { const d = JSON.parse(m); if (d.id && pend.has(d.id)) { pend.get(d.id)(d); pend.delete(d.id); } });
const send = (method, params = {}) => new Promise((r) => { const i = ++id; pend.set(i, r); cdp.send(JSON.stringify({ id: i, method, params })); });
const ev = async (expr) => (await send('Runtime.evaluate', { expression: expr, returnByValue: true })).result?.result?.value;
const key = (type, code, key) => send('Input.dispatchKeyEvent', { type, code, key, windowsVirtualKeyCode: key === 'ArrowUp' ? 38 : key === 'ArrowDown' ? 40 : 13 });
const click = (label) => ev(`(()=>{const b=[...document.querySelectorAll('button,.af-btn')].find(e=>e.textContent.trim().toUpperCase()===${JSON.stringify(label)});if(b){b.click();return true}return false})()`);

// dashboard-side listener
const st = { tlm: 0, abs: 0, tc: 0, lim: 0, maxKmh: 0, minBrakeScale: 1, minThrScale: 1, modes: new Set(), rtt: [] };
const dash = new WebSocket('ws://localhost:8765');
dash.on('open', () => dash.send(JSON.stringify({ role: 'dash' })));
dash.on('message', (m) => { const d = JSON.parse(m); if (d.type === 'link' && d.rttAvg) st.rtt.push(d.rttAvg); if (d.type !== 'tlm') return;
  st.tlm++; if (d.abs.on) st.abs++; if (d.tc.on) st.tc++; if (d.eng.lim) st.lim++; st.maxKmh = Math.max(st.maxKmh, d.speed * 3.6);
  st.minBrakeScale = Math.min(st.minBrakeScale, d.abs.scale); st.minThrScale = Math.min(st.minThrScale, d.tc.scale); st.modes.add(d.mode); });

await send('Page.enable'); await send('Page.navigate', { url: 'http://localhost:8080/game/' });
await sleep(6000);
console.log('title? ', await ev('document.body.innerText.slice(0,80)'));
await key('keyDown', 'Enter', 'Enter'); await key('keyUp', 'Enter', 'Enter'); await sleep(1500);
await ev(`document.body.dispatchEvent(new MouseEvent('click',{bubbles:true}))`);
console.log('menu click QUICK RACE:', await click('QUICK RACE')); await sleep(1500);
console.log('click START SESSION:', await click('START SESSION'));
for (let i = 0; i < 60; i++) {
  await sleep(1000);
  const r = await ev(`(()=>{const b=[...document.querySelectorAll('button,.af-btn')].find(e=>e.textContent.trim().toUpperCase()==='START RACE'&&e.offsetParent);if(!b)return null;const q=b.getBoundingClientRect();return [q.x+q.width/2,q.y+q.height/2]})()`);
  if (!r) continue;
  for (const type of ['mouseMoved', 'mousePressed', 'mouseReleased']) await send('Input.dispatchMouseEvent', { type, x: r[0], y: r[1], button: 'left', clickCount: 1 });
  console.log('mouse-click START RACE at', r.map(Math.round));
  await sleep(2000);
  if (!(await ev(`document.body.innerText.includes('STARTING GRID')`))) break;
}
await sleep(45000);                                  // lights-out procedure
console.log('driving: full throttle 12 s');
await key('keyDown', 'ArrowUp', 'ArrowUp'); await sleep(12000);
await send('Page.captureScreenshot', {}).then((r) => import('node:fs').then((fs) => fs.writeFileSync(process.env.TEMP + '\\apex-ingame-drive.png', Buffer.from(r.result.data, 'base64'))));
console.log('braking hard 5 s');
await key('keyUp', 'ArrowUp', 'ArrowUp'); await key('keyDown', 'ArrowDown', 'ArrowDown'); await sleep(5000); await key('keyUp', 'ArrowDown', 'ArrowDown');
await send('Page.captureScreenshot', {}).then((r) => import('node:fs').then((fs) => fs.writeFileSync(process.env.TEMP + '\\apex-ingame.png', Buffer.from(r.result.data, 'base64'))));
console.log(JSON.stringify({ ...st, modes: [...st.modes], rtt: st.rtt.length ? st.rtt.reduce((a, b) => a + b) / st.rtt.length : null }, null, 1));
br.kill(); dash.close(); cdp.close(); process.exit(0);

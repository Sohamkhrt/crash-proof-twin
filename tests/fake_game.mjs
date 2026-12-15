// Stand-in for the game: connects to the bridge as a "game" and plays a scripted drive (throttle, brake with wheel lock).
// Usage: node tests/fake_game.mjs [seconds]   (needs bridge/node_modules)
import { createRequire } from 'node:module';
const require = createRequire(new URL('../bridge/package.json', import.meta.url));
const WebSocket = require('ws');
const dur = Number(process.argv[2] ?? 20) * 1000;
const ws = new WebSocket('ws://localhost:8765');
let speed = 5, act = { throttleScale: 1, brakeScale: 1 }, n = 0;
ws.on('message', (m) => { act = JSON.parse(m); });
ws.on('open', () => {
  ws.send(JSON.stringify({ role: 'game' }));
  const t0 = Date.now();
  const iv = setInterval(() => {
    const t = (Date.now() - t0) / 1000;
    if (t * 1000 > dur) { clearInterval(iv); ws.close(); return; }
    const ph = t % 14;
    const thr = ph < 7 ? 1 : 0, brk = ph >= 7 && ph < 11 ? 1 : 0;
    speed = Math.max(0, Math.min(85, speed + (thr * act.throttleScale * 30 - brk * act.brakeScale * 38) / 120));
    const lock = brk * act.brakeScale > 0.5 && speed > 3 ? 0.55 : 1, spin = 1 + (thr * act.throttleScale > 0.5 && speed < 60 ? 0.3 : 0);
    const r = speed / 0.33;
    const gear = Math.min(8, 1 + Math.floor(speed / 11));
    ws.send(JSON.stringify({ n: n++, speed, throttle: thr * act.throttleScale, brake: brk * act.brakeScale, steer: Math.sin(t) * 0.1, gear, rpm: 5000 + (speed % 11) * 900, wheel: [r * lock, r * lock, r * spin, r * spin] }));
  }, 1000 / 120);
});

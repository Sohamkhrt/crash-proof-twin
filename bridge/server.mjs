// SPDX-License-Identifier: Apache-2.0
// Bridge: browser game  <-ws->  this process  <-udp->  ECUs on QNX (QEMU VM).
//   game  -> ws :8765 {state JSON}   -> udp 127.0.0.1:5005 (forwarded by QEMU into the VM, vif)
//   VM    -> udp :5007 actuator packet -> ws game   (also measures closed-loop round-trip time)
//   VM    -> udp :5006 gateway telemetry JSON -> ws dashboards
//   dash  -> ws {type:'fault'} -> udp control packet -> supervisor fault injection
import dgram from 'node:dgram';
import http from 'node:http';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { WebSocketServer } from 'ws';

const here = path.dirname(fileURLToPath(import.meta.url));
const DASH_DIR = path.join(here, '..', 'dashboard');
const GAME_DIR = path.join(here, '..', 'game', 'dist');
const VM_HOST = process.env.QNX_HOST ?? '127.0.0.1';
const HTTP_PORT = Number(process.env.DASH_PORT ?? 8080);
const WS_PORT = 8765;
const MAGIC_STATE = 0x31455341, MAGIC_CTRL = 0x31435341, MAGIC_ACT = 0x31415341;

// ---------- static dashboard ----------
const MIME = { '.html': 'text/html', '.js': 'text/javascript', '.css': 'text/css', '.svg': 'image/svg+xml', '.png': 'image/png', '.json': 'application/json', '.ico': 'image/x-icon' };
http.createServer((req, res) => {
  const url = new URL(req.url, 'http://x');
  const inGame = url.pathname.startsWith('/game/');
  const root = inGame ? GAME_DIR : DASH_DIR;
  let rel = inGame ? url.pathname.slice(6) || 'index.html' : url.pathname === '/' ? 'index.html' : url.pathname;
  if (rel.endsWith('/')) rel += 'index.html';
  let p = path.normalize(path.join(root, rel));
  if (!p.startsWith(root)) { res.writeHead(403).end(); return; }
  fs.readFile(p, (err, data) => {
    if (err) { res.writeHead(404).end('not found'); return; }
    res.writeHead(200, { 'Content-Type': MIME[path.extname(p)] ?? 'application/octet-stream', 'Cache-Control': 'no-store' }).end(data);
  });
}).listen(HTTP_PORT, '0.0.0.0', () => console.log(`dashboard  http://localhost:${HTTP_PORT}`));

// ---------- websocket hub ----------
const wss = new WebSocketServer({ port: WS_PORT, host: '0.0.0.0' });
const games = new Set(), dashes = new Set();
wss.on('connection', (ws) => {
  let role = null;
  ws.on('message', (raw) => {
    let m; try { m = JSON.parse(raw.toString()); } catch { return; }
    if (!role) {
      role = m.role === 'dash' ? 'dash' : 'game';
      (role === 'dash' ? dashes : games).add(ws);
      if (m.role === 'dash') return;
      if (m.role === 'game') return;   // explicit hello
    }
    if (role === 'game') onGameState(m);
    else if (role === 'dash' && m.type === 'fault') sendFault(m.ecu | 0, m.kind | 0, m.ms | 0);
  });
  ws.on('close', () => { games.delete(ws); dashes.delete(ws); });
  ws.on('error', () => {});
});
console.log(`ecu bridge ws://localhost:${WS_PORT}`);

// ---------- udp to/from the VM ----------
const tx = dgram.createSocket('udp4');
const sentAt = new Float64Array(4096);
const rtt = { n: 0, sum: 0, max: 0, last: 0, win: [] };
let stateCount = 0, actCount = 0, lastActAt = 0, lastTlmAt = 0;

function onGameState(m) {
  if (!m.wheel) return;
  const b = Buffer.allocUnsafe(48);
  b.writeUInt32LE(MAGIC_STATE, 0); b.writeUInt32LE(m.n >>> 0, 4);
  [m.speed, m.throttle, m.brake, m.steer, m.rpm, m.gear, ...m.wheel].forEach((v, i) => b.writeFloatLE(v ?? 0, 8 + 4 * i));
  sentAt[(m.n >>> 0) & 4095] = performance.now();
  stateCount++;
  tx.send(b, 5005, VM_HOST);
}

function sendFault(ecu, kind, ms) {
  const b = Buffer.alloc(16);
  b.writeUInt32LE(MAGIC_CTRL, 0); b.writeUInt32LE(kind, 4); b.writeUInt32LE(ecu, 8); b.writeUInt32LE(ms || 60, 12);
  tx.send(b, 5005, VM_HOST);
}

const act = dgram.createSocket('udp4');
act.bind(5007, () => {});
act.on('message', (b) => {
  if (b.length < 20 || b.readUInt32LE(0) !== MAGIC_ACT) return;
  const seq = b.readUInt32LE(4);
  const t = performance.now();
  const dt = t - sentAt[seq & 4095];
  if (dt >= 0 && dt < 1000) { rtt.sum += dt; rtt.n++; rtt.last = dt; if (dt > rtt.max) rtt.max = dt; }
  actCount++; lastActAt = t;
  const msg = JSON.stringify({
    n: seq, throttleScale: b.readFloatLE(8), brakeScale: b.readFloatLE(12),
    absActive: !!b[16], tcActive: !!b[17],
  });
  for (const g of games) if (g.readyState === 1) g.send(msg);
});

const tlm = dgram.createSocket('udp4');
tlm.bind(5006, () => {});
tlm.on('message', (b) => {
  lastTlmAt = performance.now();
  const msg = '{"type":"tlm",' + b.toString().slice(1);
  for (const d of dashes) if (d.readyState === 1) d.send(msg);
});

// link status for the dashboard (4 Hz)
let prevState = 0, prevAct = 0, prevT = performance.now();
setInterval(() => {
  const t = performance.now(), dtS = (t - prevT) / 1000;
  const msg = JSON.stringify({
    type: 'link', game: games.size > 0, vm: t - lastTlmAt < 600, act: t - lastActAt < 400,
    stateHz: Math.round((stateCount - prevState) / dtS), actHz: Math.round((actCount - prevAct) / dtS),
    rttAvg: rtt.n ? +(rtt.sum / rtt.n).toFixed(2) : 0, rttMax: +rtt.max.toFixed(2), rttLast: +rtt.last.toFixed(2),
  });
  prevState = stateCount; prevAct = actCount; prevT = t; rtt.n = 0; rtt.sum = 0; rtt.max = 0;
  for (const d of dashes) if (d.readyState === 1) d.send(msg);
}, 250);

import { createRequire } from 'node:module';
const require = createRequire(new URL('../bridge/package.json', import.meta.url));
const WebSocket = require('ws');
const t = (await (await fetch('http://127.0.0.1:9334/json')).json()).find((x) => x.type === 'page');
const c = new WebSocket(t.webSocketDebuggerUrl); await new Promise((r) => c.on('open', r));
let i = 0; const p = new Map(); c.on('message', (m) => { const d = JSON.parse(m); if (p.has(d.id)) { p.get(d.id)(d); p.delete(d.id); } });
const ev = (e) => new Promise((r) => { const n = ++i; p.set(n, r); c.send(JSON.stringify({ id: n, method: 'Runtime.evaluate', params: { expression: e, returnByValue: true } })); });
const r = await ev(`(()=>{try{const d=document.getElementById('dash').contentDocument.getElementById('game').contentDocument;const t=d.body.innerText;return JSON.stringify({grid:t.includes('STARTING GRID'),menu:t.includes('CHOOSE YOUR'),hud:/LAP\\s*\\d|KM\\/H/.test(t),head:t.slice(0,100)})}catch(e){return 'ERR '+e.message}})()`);
console.log(r.result?.result?.value); c.close(); process.exit(0);

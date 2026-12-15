// SPDX-License-Identifier: Apache-2.0
// Deterministic renderer for dashboard/film.html: steps render(t) frame by frame in headless Edge/Chrome and encodes an mp4.
// Usage:
//   node tools/render_film.mjs video <out.mp4> [start=0] [end=DUR] [fps=30]
//   node tools/render_film.mjs stills <outDir> t1,t2,...           (PNG previews)
//   node tools/render_film.mjs cues <out.json>                       (scene table + sound cues for film_audio.mjs)
// Env: BROWSER (default Edge), FFMPEG (default: imageio-ffmpeg / ffmpeg on PATH), REPO (repo URL shown on the end card)
import { createRequire } from 'node:module';
import { spawn, execFileSync } from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';
import os from 'node:os';
import { pathToFileURL, fileURLToPath } from 'node:url';

const require = createRequire(new URL('../bridge/package.json', import.meta.url));
const WebSocket = require('ws');
const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const [mode, outArg, ...rest] = process.argv.slice(2);
const BROWSER = process.env.BROWSER ?? 'C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe';
const FFMPEG = process.env.FFMPEG ?? (() => { try { return execFileSync('python', ['-c', 'import imageio_ffmpeg;print(imageio_ffmpeg.get_ffmpeg_exe())']).toString().trim(); } catch { return 'ffmpeg'; } })();
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

// 1) gameplay frames for the film (from the real recording)
const cache = path.join(root, 'dashboard', '.film-cache', 'g');
if (mode !== 'cues' && !fs.existsSync(path.join(cache, '00001.jpg'))) {
  fs.mkdirSync(cache, { recursive: true });
  console.log('extracting gameplay frames…');
  execFileSync(FFMPEG, ['-v', 'error', '-y', '-i', path.join(root, 'docs', 'gameplay2.mp4'), '-t', '30', '-vf', 'fps=30', '-q:v', '2', path.join(cache, '%05d.jpg')]);
}

// 2) headless browser
const tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'apex-film-'));
const port = 9500 + Math.floor(Math.random() * 400);
const br = spawn(BROWSER, ['--headless=new', '--disable-gpu', '--force-color-profile=srgb', `--remote-debugging-port=${port}`, `--user-data-dir=${path.join(tmp, 'prof')}`,
  '--allow-file-access-from-files', '--window-size=1920,1080', '--hide-scrollbars', 'about:blank'], { stdio: 'ignore' });
let tg; for (let i = 0; i < 150; i++) { try { tg = await (await fetch(`http://127.0.0.1:${port}/json`)).json(); if (tg.find((t) => t.type === 'page')) break; } catch {} await sleep(300); }
const cdp = new WebSocket(tg.find((t) => t.type === 'page').webSocketDebuggerUrl); await new Promise((r) => cdp.on('open', r));
let id = 0; const pend = new Map(); cdp.on('message', (m) => { const d = JSON.parse(m); if (d.id && pend.has(d.id)) { pend.get(d.id)(d); pend.delete(d.id); } });
const send = (method, params = {}) => new Promise((r) => { const i = ++id; pend.set(i, r); cdp.send(JSON.stringify({ id: i, method, params })); });
const ev = async (expression) => { const r = await send('Runtime.evaluate', { expression, awaitPromise: true, returnByValue: true }); if (r.result?.exceptionDetails) throw new Error(JSON.stringify(r.result.exceptionDetails).slice(0, 600)); return r.result?.result?.value; };
await send('Page.enable');
await send('Emulation.setDeviceMetricsOverride', { width: 1920, height: 1080, deviceScaleFactor: 1, mobile: false });
const url = pathToFileURL(path.join(root, 'dashboard', 'film.html')).href + '?still' + (process.env.REPO ? '&repo=' + encodeURIComponent(process.env.REPO) : '');
await send('Page.navigate', { url }); await sleep(2000);
await ev('document.fonts.ready.then(() => true)');
if ((await ev('typeof render')) !== 'function') { console.error('render() missing'); process.exit(3); }
const film = await ev('JSON.stringify(window.FILM)'); const FILM = JSON.parse(film);
const shot = async (fmt) => Buffer.from((await send('Page.captureScreenshot', fmt === 'png' ? { format: 'png' } : { format: 'jpeg', quality: 94 })).result.data, 'base64');

try {
  if (mode === 'cues') {
    fs.writeFileSync(path.resolve(outArg), JSON.stringify(FILM, null, 1)); console.log('cues ->', outArg);
  } else if (mode === 'stills') {
    const dir = path.resolve(outArg); fs.mkdirSync(dir, { recursive: true });
    for (const t of rest[0].split(',').map(Number)) { await ev(`render(${t})`); await sleep(30); fs.writeFileSync(path.join(dir, `t${t.toFixed(2).padStart(7, '0')}.png`), await shot('png')); }
    console.log('stills ->', dir);
  } else {
    const t0 = Number(rest[0] ?? 0), t1 = Number(rest[1] ?? FILM.DUR), fps = Number(rest[2] ?? 30);
    const frames = path.join(tmp, 'f'); fs.mkdirSync(frames);
    const n = Math.round((t1 - t0) * fps);
    for (let f = 0; f < n; f++) {
      await ev(`render(${(t0 + f / fps).toFixed(4)})`);
      fs.writeFileSync(path.join(frames, `f${String(f).padStart(6, '0')}.jpg`), await shot('jpg'));
      if (f % 300 === 0) console.log('frame', f, '/', n);
    }
    execFileSync(FFMPEG, ['-v', 'error', '-y', '-framerate', String(fps), '-i', path.join(frames, 'f%06d.jpg'), '-vf', 'scale=out_color_matrix=bt709:out_range=tv', '-c:v', 'libx264', '-crf', '15', '-preset', 'slow',
      '-pix_fmt', 'yuv420p', '-colorspace', 'bt709', '-color_primaries', 'bt709', '-color_trc', 'bt709', '-movflags', '+faststart', path.resolve(outArg)]);
    console.log('rendered ->', outArg, n, 'frames');
  }
} finally { cdp.close(); br.kill(); try { fs.rmSync(tmp, { recursive: true, force: true }); } catch {} }
process.exit(0);

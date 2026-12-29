// Headless check of the page: loads it in jsdom, gives it a mock websocket, feeds JSON like the sender does, reports errors.
const { JSDOM, VirtualConsole } = require('jsdom');
const fs = require('fs');
const file = process.argv[2];
const html = fs.readFileSync(file, 'utf8');
const errors = [];
const vc = new VirtualConsole();
vc.on('jsdomError', e => errors.push('jsdomError: ' + (e.detail && e.detail.message || e.message).slice(0, 200)));
vc.on('error', (...a) => errors.push('console.error: ' + a.join(' ').slice(0, 200)));
const sockets = [];
const dom = new JSDOM(html, {
  url: 'http://192.168.5.1/', runScripts: 'dangerously', pretendToBeVisual: true, virtualConsole: vc,
  beforeParse(w) {
    // jsdom quirk: a global `var x;` whose name equals an element id picks up the element. Browsers give undefined. Pre-define those.
    const ids = new Set([...html.matchAll(/\sid=["']?([A-Za-z_]\w*)/g)].map(m => m[1]));
    for (const m of html.matchAll(/^\s*(?:var|let)\s+([A-Za-z_]\w*)\s*(?:;|,)/gm)) if (ids.has(m[1])) Object.defineProperty(w, m[1], { value: undefined, writable: true, configurable: true });
    const ctx = new Proxy(function () {}, { get: (t, k) => k === 'canvas' ? {} : (k === 'measureText' ? () => ({ width: 10 }) : (k === 'createLinearGradient' || k === 'createRadialGradient' ? () => ({ addColorStop() {} }) : () => ctx)), set: () => true, apply: () => ctx });
    w.HTMLCanvasElement.prototype.getContext = () => ctx;
    w.HTMLCanvasElement.prototype.toDataURL = () => '';
    class WS { constructor(u) { this.url = u; this.readyState = 0; this.sent = []; sockets.push(this); }
      send(m) { this.sent.push(m); } close() { this.readyState = 3; this.onclose && this.onclose({}); } }
    WS.prototype.OPEN = 1; WS.prototype.CLOSED = 3; WS.CONNECTING = 0; WS.OPEN = 1; WS.CLOSING = 2; WS.CLOSED = 3;
    w.WebSocket = WS;
    w.scrollTo = () => {}; w.alert = () => {}; w.confirm = () => true;
    w.addEventListener('error', e => errors.push('window.onerror: ' + e.message + ' ' + String(e.error && e.error.stack).split('\n').slice(0,6).join(' | ')));
    w.addEventListener('unhandledrejection', e => errors.push('unhandledrejection: ' + e.reason));
    w.matchMedia = w.matchMedia || (() => ({ matches: false, addListener() {}, addEventListener() {} }));
  }
});
const w = dom.window;
const txt = id => { const e = w.document.getElementById(id); return e ? e.textContent.trim().replace(/\s+/g, ' ').slice(0, 80) : '(missing)'; };
const vis = id => { const e = w.document.getElementById(id); return e ? (e.hidden || e.classList.contains('hidden') || e.style.display === 'none' ? 'hidden' : 'shown') : '(missing)'; };
(async () => {
  await new Promise(r => setTimeout(r, 300));
  try { w.dispatchEvent(new w.Event('pageshow')); } catch (e) { errors.push('pageshow: ' + e.message); }
  await new Promise(r => setTimeout(r, 1500));
  console.log('sockets opened:', sockets.map(s => s.url));
  const s = sockets[sockets.length - 1];
  if (s) {
    s.readyState = 1; try { s.onopen && s.onopen({}); } catch (e) { errors.push('onopen: ' + e.message); }
    await new Promise(r => setTimeout(r, 300));
    console.log('sent after open:', s.sent);
    const frames = JSON.parse(fs.readFileSync(process.argv[3] || 'frames.json', 'utf8'));
    for (const f of frames) { try { s.onmessage && s.onmessage({ data: JSON.stringify(f) }); } catch (e) { errors.push('onmessage ' + JSON.stringify(f).slice(0, 40) + ': ' + e.message); } }
    await new Promise(r => setTimeout(r, 1500));
  }
  console.log('noJSON:', vis('noJSON'), '| tempgauges:', vis('tempgauges'));
  for (const id of ['topBarText', 'topBarText2', 'DataText', 'ClientText', 'HdrSysName', 'PageTitle', 'textPumpGauge']) console.log(id.padEnd(14), txt(id));
  console.log('errors (' + errors.length + '):'); [...new Set(errors)].slice(0, 25).forEach(e => console.log('  ' + e));
  process.exit(0);
})();

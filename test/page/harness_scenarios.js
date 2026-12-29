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

const shown = id => { const e = w.document.getElementById(id); return e ? (e.style.display || '(css)') : '(missing)'; };
const rows = () => ['Page','LoRa','Wifi','AB','Heater'].map(k => k + '=' + txt('val' + k) + '/' + (w.document.getElementById('dot' + k).style.background || '?')).join(' | ');
const bar = () => (w.document.getElementById('divThermostatText').style.background || w.document.getElementById('divThermostatText').style.backgroundColor || '?');
const stg = (name) => console.log('--', name, '| Home:', shown('HomePage'), 'Link:', shown('LinkPage'), '| bar:', bar(), '| top:', txt('ClientText'), '|', rows());
const send = (s, o) => s.onmessage({ data: JSON.stringify(o) });
(async () => {
  const wait = ms => new Promise(r => setTimeout(r, ms));
  await wait(300);
  stg('initial (before any socket event)');
  const s = sockets[sockets.length - 1];
  s.readyState = 1; s.onopen({});
  await wait(100);
  stg('socket open, no data');
  send(s, { LoRaSF: 7, LoRaBW: 125, LoRaFreq: '869.525', LoRaPower: 10, LoRaCR: 5, LinkLoRa: 1, LinkAge: 0, LinkRSSI: -74, LinkSNR: 9.5, LinkFrames: 120, LinkBad: 1, LinkDropped: 2, LinkSync: 0, LinkResyncs: 3 });
  await wait(100);
  stg('link keys only (still no heater data)');
  console.log('SF', txt('valSF'), '| BW', txt('valBW'), '| Freq', txt('valFreq'), '| Power', txt('valPower'), '| CR', txt('valCR'), '| RSSI', txt('valRSSI'), '| SNR', txt('valSNR'), '| Age', txt('valAge'), '| Host', txt('valHost'), '| Path', txt('valPath'));
  const frames = JSON.parse(fs.readFileSync('frames.json', 'utf8'));
  for (const f of frames) send(s, f);
  send(s, { LinkAB: 1, LinkWiFi: 1 });
  await wait(300);
  stg('heater data arrived');
  w.dispMenu('LinkPage'); await wait(50); stg('user opens Link page from Home');
  w.document.getElementById('selHomePage').click && w.document.getElementById('selHomePage').click(); await wait(50); stg('menu: Home');
  send(s, { LinkLoRa: 0, LinkAge: 190 }); await wait(50); w.dispMenu('LinkPage'); stg('LoRa lost');
  send(s, { LinkAB: 0, LinkLoRa: 1 }); await wait(50); stg('LoRa back, AB down');
  s.close(); await wait(100); stg('page socket closed');
  console.log('topBarText:', txt('topBarText'), '| DataText:', txt('DataText'));
  console.log('errors (' + errors.length + '):'); [...new Set(errors)].slice(0, 25).forEach(e => console.log('  ' + e));
  process.exit(0);
})();

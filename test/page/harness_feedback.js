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
// Step 7 page items: receiver-decided low-battery popup, command feedback toast, stale-values banner.
const el = id => w.document.getElementById(id);
const shown = e => !!e && e.style.display !== 'none' && e.style.display !== '' ;   // the page shows things with an inline display value, which overrides the .hidden class
const sleep = ms => new Promise(r => setTimeout(r, ms));
let fails = 0;
const check = (name, ok, extra) => { if (!ok) fails++; console.log((ok ? 'ok   ' : 'FAIL ') + name + (ok ? '' : '  ' + (extra || ''))); };
(async () => {
  await sleep(300);
  try { w.dispatchEvent(new w.Event('pageshow')); } catch (e) { errors.push('pageshow: ' + e.message); }
  await sleep(1200);
  const s = sockets[sockets.length - 1];
  s.readyState = 1; s.onopen && s.onopen({});
  const send = o => s.onmessage({ data: JSON.stringify(o) });
  // heater data, supply sagging below cutoff+0.5 as it does at start-up, but no LowBatt from the receiver
  send({ LoRaSF: 7, LinkLoRa: 1, LinkAge: 0, LinkAB: 1, LinkWiFi: 1, RunState: 9, RunString: 'Heating glow plug', ErrorState: 1, ErrorString: 'E-00: OK',
         TempCurrent: 6.8, Temp1Current: 6.8, TempDesired: 19, InputVoltage: 11.8, LowVoltCutout: 11.5, TempMode: 0, Thermostat: 1, ThermMin: 3, ThermMax: 34.5, ThermStep: 1, TempMin: 8, TempMax: 35, SysVer: '1.2.3' });
  await sleep(300);
  check('popup NOT shown from the raw voltage dip', !shown(el('showLowBatteryPopup')), el('showLowBatteryPopup').className);
  send({ LowBatt: 1 }); await sleep(100);
  check('popup shown when the receiver says LowBatt=1', shown(el('showLowBatteryPopup')), el('showLowBatteryPopup').className + '|' + el('showLowBatteryPopup').style.display);
  send({ LowBatt: 0 }); await sleep(100);
  check('popup hidden again on LowBatt=0', !shown(el('showLowBatteryPopup')));

  const toast = () => { const t = el('cmdToast'); return t && t.style.display !== 'none' ? t.textContent : ''; };
  send({ CmdKind: 2, CmdValue: 195, CmdState: 1, CmdSeq: 1 }); await sleep(50);
  check('toast: sending temperature', toast() === 'Set 19.5\u00B0C: sending...', toast());
  send({ CmdKind: 2, CmdValue: 195, CmdState: 2, CmdSeq: 2 }); await sleep(50);
  check('toast: acked', /received by the receiver/.test(toast()), toast());
  send({ CmdKind: 2, CmdValue: 195, CmdState: 2, CmdSeq: 2 }); await sleep(50);   // same seq again: ignored
  send({ CmdKind: 1, CmdValue: 1, CmdState: 4, CmdSeq: 3 }); await sleep(50);
  check('toast: start unconfirmed', /^Start: no answer/.test(toast()) && el('cmdToast').style.background.indexOf('192') >= 0, toast() + ' ' + el('cmdToast').style.background);
  send({ CmdKind: 1, CmdValue: 0, CmdState: 5, CmdSeq: 4 }); await sleep(50);
  check('toast: stop not confirmed by heater', /^Stop: heater did not confirm/.test(toast()), toast());

  check('no stale banner while the link is healthy', !shown(el('staleBanner')));
  send({ LinkLoRa: 0, LinkAge: 190 }); await sleep(1200);
  w.dispMenu('HomePage'); await sleep(1200);
  check('banner: LoRa lost', shown(el('staleBanner')) && /LoRa link lost/.test(el('staleBanner').textContent), el('staleBanner') && el('staleBanner').textContent);
  send({ LinkLoRa: 1, LinkAge: 0, LinkAB: 0 }); await sleep(1200);
  check('banner: heater offline', shown(el('staleBanner')) && /Heater offline/.test(el('staleBanner').textContent), el('staleBanner').textContent);
  send({ LinkAB: 1, LinkAge: 120 }); await sleep(1200);
  check('banner: amber when only the age is high', shown(el('staleBanner')) && /No update for/.test(el('staleBanner').textContent), el('staleBanner').textContent);
  send({ LinkAge: 5 }); await sleep(1200);
  check('banner gone when fresh again', !shown(el('staleBanner')));

  s.readyState = 3; s.onclose && s.onclose({});            // sender unreachable
  await sleep(100);
  w.sendJSONobject({ RunState: 1 });
  check('toast: not sent when disconnected', /Not sent/.test(toast()), toast());
  console.log('errors (' + errors.length + '):'); [...new Set(errors)].slice(0, 10).forEach(e => console.log('  ' + e));
  const real = errors.filter(e => !/Socket not open JSON Tx not sent/.test(e));   // that one is the expected message of the last check
  process.exit(fails || real.length ? 1 : 0);
})();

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
// Step 7b slice 1: the Settings page shows what the sender holds, sends valid changes, refuses bad input, shows the radio limits check.
const el = id => w.document.getElementById(id);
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
  const inp = k => w.document.querySelector('[data-key="' + k + '"]');
  const toast = () => { const t = el('cmdToast'); return t && t.style.display !== 'none' ? t.textContent : ''; };
  send({ LoRaSF: 7, LinkLoRa: 1, LinkAge: 0, LinkAB: 1, RunState: 5, ErrorState: 1, TempCurrent: 6.8, TempDesired: 19, TempMode: 0, SysVer: '1.2.3',
         SetSessionS: 30, SetApIdleMin: 5, SetLedPct: 16, SetLongPressMs: 1500, SetConfirmS: 5, SetEventLog: 1,
         RlOk: 1, RlText: 'Within UK limits', RlAirtime: 98, RlFramesHour: 3673 });
  await sleep(200);
  w.dispMenu('SettingsPage'); await sleep(200);
  check('settings page is shown', el('SettingsPage').style.display === 'block', el('SettingsPage').style.display);
  check('home page hidden', el('HomePage').style.display === 'none', el('HomePage').style.display);
  check('values from the sender fill the inputs', inp('SetSessionS').value === '30' && inp('SetApIdleMin').value === '5' && inp('SetLedPct').value === '16' && inp('SetLongPressMs').value === '1500' && inp('SetConfirmS').value === '5', ['SetSessionS', 'SetApIdleMin', 'SetLedPct'].map(k => inp(k).value).join(','));
  check('log checkbox checked', inp('SetEventLog').checked === true);
  check('radio limits shown', el('rlText').textContent === 'Within UK limits' && el('rlAir').textContent === '98 ms' && el('rlFrames').textContent === '3673', el('rlText').textContent + '|' + el('rlAir').textContent + '|' + el('rlFrames').textContent);
  check('radio dot green', /46|2e9e44/i.test(el('rlDot').style.background), el('rlDot').style.background);

  s.sent.length = 0;
  inp('SetLedPct').value = '30'; inp('SetLedPct').onchange && inp('SetLedPct').onchange(); inp('SetLedPct').dispatchEvent(new w.Event('change'));
  await sleep(100);
  check('valid change is sent once as a flat key', s.sent.filter(m => m.indexOf('SetLedPct') >= 0).length >= 1 && s.sent.some(m => JSON.parse(m).SetLedPct === 30), JSON.stringify(s.sent));
  send({ SetLedPct: 30 }); await sleep(100);
  check('toast after the sender echoes it', /Saved in the sender/.test(toast()), toast());

  s.sent.length = 0;
  inp('SetSessionS').value = '5'; inp('SetSessionS').dispatchEvent(new w.Event('change')); await sleep(100);
  check('too small is refused on the page, nothing sent', s.sent.length === 0 && /whole number from 10 to 600/.test(toast()), JSON.stringify(s.sent) + ' ' + toast());
  check('input goes back to the sender value', inp('SetSessionS').value === '30', inp('SetSessionS').value);
  inp('SetSessionS').value = '45.5'; inp('SetSessionS').dispatchEvent(new w.Event('change')); await sleep(100);
  check('fraction refused', s.sent.length === 0);
  inp('SetApIdleMin').value = ''; inp('SetApIdleMin').dispatchEvent(new w.Event('change')); await sleep(100);
  check('empty refused', s.sent.length === 0);
  inp('SetApIdleMin').value = '0'; inp('SetApIdleMin').dispatchEvent(new w.Event('change')); await sleep(100);
  check('zero is a valid value (access point never switches off)', s.sent.some(m => JSON.parse(m).SetApIdleMin === 0), JSON.stringify(s.sent));

  s.sent.length = 0;
  inp('SetEventLog').checked = false; inp('SetEventLog').dispatchEvent(new w.Event('change')); await sleep(100);
  check('checkbox sends 0', s.sent.some(m => JSON.parse(m).SetEventLog === 0), JSON.stringify(s.sent));

  s.sent.length = 0; w.confirm = () => false; w.restoreDefaults(); await sleep(50);
  check('restore defaults: cancelled sends nothing', s.sent.length === 0);
  w.confirm = () => true; w.restoreDefaults(); await sleep(50);
  check('restore defaults sends SetDefaults 1', s.sent.some(m => JSON.parse(m).SetDefaults === 1), JSON.stringify(s.sent));

  send({ RlOk: 0, RlText: 'Outside 869.4-869.65 MHz' }); await sleep(100);
  check('illegal radio shown in red', /221, 51, 51|d33/i.test(el('rlDot').style.background) && el('rlText').textContent.indexOf('Outside') === 0, el('rlDot').style.background + ' ' + el('rlText').textContent);

  w.dispMenu('Next'); await sleep(100);
  check('Next from Settings goes round to Home', w.currentMenu === 'HomePage', w.currentMenu);
  w.dispMenu('Prev'); await sleep(100);
  check('Prev from Home goes to Settings', w.currentMenu === 'SettingsPage', w.currentMenu);
  check('menu has the Settings entry', !!el('selSettingsPage'));
  const click = e => e.dispatchEvent(new w.MouseEvent('click', { bubbles: true }));
  w.dispMenu('HomePage'); await sleep(100);
  check('menu closed at first', el('myLinks').style.display !== 'block', el('myLinks').style.display);
  click(el('menu')); await sleep(50);
  check('hamburger opens the menu', el('myLinks').style.display === 'block', el('myLinks').style.display);
  click(el('selSettingsPage')); await sleep(100);
  check('menu entry opens Settings and the menu closes', w.currentMenu === 'SettingsPage' && el('myLinks').style.display !== 'block', w.currentMenu + ' ' + el('myLinks').style.display);
  click(el('menu')); await sleep(50); click(el('selLinkPage')); await sleep(100);
  check('menu entry opens Link status', w.currentMenu === 'LinkPage', w.currentMenu);
  click(el('menu')); await sleep(50); click(el('selHomePage')); await sleep(100);
  check('menu entry opens Home', w.currentMenu === 'HomePage', w.currentMenu);
  click(el('menu')); await sleep(50); click(el('HomePage')); await sleep(50);
  check('click elsewhere closes the menu', el('myLinks').style.display !== 'block', el('myLinks').style.display);
  // commands log
  w.dispMenu('HomePage'); await sleep(50); s.sent.length = 0;
  w.dispMenu('SettingsPage'); await sleep(100);
  check('showing Settings asks the sender for the log', s.sent.some(m => JSON.parse(m).LogQuery === 1), JSON.stringify(s.sent));
  send({ LogN: 3, Log: '20,2,-35,3,4;4,1,1,1,1;3,4,1,5,0' }); await sleep(100);
  const rows = () => [...w.document.querySelectorAll('#logList .logrow')].map(r => r.textContent);
  check('log shows three rows, newest first', rows().length === 3 && /^\+20s/.test(rows()[0]) && /^\+3s/.test(rows()[2]), JSON.stringify(rows()));
  check('log row text: temperature, no ACK, tries', /Set -3\.5\u00B0C/.test(rows()[0]) && /NO ACK x4/.test(rows()[0]), rows()[0]);
  check('log row text: start acked', /Start/.test(rows()[1]) && /ACK x1/.test(rows()[1]), rows()[1]);
  check('log row text: access point on, started', /Access point on/.test(rows()[2]) && /started/.test(rows()[2]) && !/ x/.test(rows()[2]), rows()[2]);
  check('failed results are marked', w.document.querySelectorAll('#logList .logrow .bad').length === 1);
  send({ LogN: 0, Log: '' }); await sleep(100);
  check('empty log message', rows().length === 1 && /No commands logged yet/.test(rows()[0]), JSON.stringify(rows()));
  send({ SetEventLog: 0 }); send({ LogN: 0, Log: '' }); await sleep(100);
  check('log switched off message', /switched off/.test(rows()[0]), JSON.stringify(rows()));
  send({ SetEventLog: 1 });
  const toast2 = () => { const t = el('cmdToast'); return t && t.style.display !== 'none' ? t.textContent : ''; };
  // radio section
  w.dispMenu('SettingsPage'); await sleep(50);
  send({ LoRaSF: 9, LoRaBW: 125, LoRaFreq: 869.525, LoRaPower: 14, LoRaCR: 5 }); await sleep(100);
  const iv = id => el(id).value;
  check('radio inputs show what the radio is on', iv('inRadioSF') === '9' && iv('inRadioBW') === '125' && iv('inRadioPower') === '14' && iv('inRadioFreq') === '869525' && iv('inRadioCR') === '5',
        ['inRadioSF', 'inRadioBW', 'inRadioPower', 'inRadioFreq', 'inRadioCR'].map(iv).join(','));
  check('current radio settings are allowed', el('rcCheck').textContent === 'Allowed' && el('rcBoth').disabled === false, el('rcCheck').textContent);
  const edit = (id, v) => { el(id).value = v; el(id).dispatchEvent(new w.Event('input')); };
  edit('inRadioPower', '20'); await sleep(50);
  check('power 20 refused on the page', /Power must be 2 to 17/.test(el('rcCheck').textContent) && el('rcBoth').disabled === true && el('rcLocal').disabled === true, el('rcCheck').textContent);
  check('radio defaults stays available', el('rcDefaults').disabled === false);
  edit('inRadioPower', '14'); edit('inRadioFreq', '869650'); await sleep(50);
  check('frequency at the band edge with 125 kHz is outside', /Outside 869\.4-869\.65/.test(el('rcCheck').textContent), el('rcCheck').textContent);
  edit('inRadioBW', '250'); edit('inRadioFreq', '869525'); await sleep(50);
  check('250 kHz centred in the band is allowed', el('rcCheck').textContent === 'Allowed', el('rcCheck').textContent);
  edit('inRadioFreq', '869526'); await sleep(50);
  check('250 kHz off centre does not fit', /Outside/.test(el('rcCheck').textContent), el('rcCheck').textContent);
  edit('inRadioFreq', '869525'); edit('inRadioBW', '125'); edit('inRadioSF', '11'); await sleep(50);
  check('SF 11 allowed', el('rcCheck').textContent === 'Allowed');
  edit('inRadioSF', '13'); await sleep(20);
  check('SF 13 is not an option and not allowed', el('inRadioSF').value !== '13');
  edit('inRadioSF', '11');
  s.sent.length = 0; w.confirm = () => false; w.radioApply(1); await sleep(50);
  check('cancelled radio change sends nothing', s.sent.length === 0);
  w.confirm = () => true; w.radioApply(1); await sleep(50);
  const rm = s.sent.map(m => JSON.parse(m)).find(o => o.RadioApply !== undefined);
  check('radio change sends all six keys in one message', rm && rm.RadioApply === 1 && rm.RadioSF === 11 && rm.RadioBW === 125 && rm.RadioFreq === 869525 && rm.RadioPower === 14 && rm.RadioCR === 5, JSON.stringify(s.sent));
  check('page shows proposing and locks the buttons', /Sending the proposal/.test(el('rcStatus').textContent) && el('rcBoth').disabled === true && el('rcDefaults').disabled === true, el('rcStatus').textContent);
  send({ RadioCfgState: 3, RadioCfgWhy: 0 }); await sleep(50);
  check('state 3 text', /Waiting for the receiver to confirm/.test(el('rcStatus').textContent), el('rcStatus').textContent);
  send({ LoRaSF: 11 }); send({ RadioCfgState: 4, RadioCfgWhy: 0 }); await sleep(100);
  check('done: message, toast, buttons free again', /both ends are on the new settings/.test(el('rcStatus').textContent) && /Radio change done/.test(toast2()) && el('rcBoth').disabled === false, el('rcStatus').textContent + ' | ' + toast2());
  check('fields follow the live radio after a change', iv('inRadioSF') === '11', iv('inRadioSF'));
  send({ RadioCfgState: 5, RadioCfgWhy: 1 }); await sleep(50);
  check('failure: no answer', /did not answer/.test(el('rcStatus').textContent) && /bad/.test(el('rcStatus').className), el('rcStatus').textContent);
  send({ RadioCfgState: 5, RadioCfgWhy: 3 }); await sleep(50);
  check('failure: reverted advice mentions This sender only', /This sender only/.test(el('rcStatus').textContent), el('rcStatus').textContent);
  s.sent.length = 0; w.radioApply(2); await sleep(50);
  check('local apply sends RadioApply 2', s.sent.map(m => JSON.parse(m)).some(o => o.RadioApply === 2), JSON.stringify(s.sent));
  s.sent.length = 0; w.radioDefaults(); await sleep(50);
  check('radio defaults sends RadioDefaults 1', s.sent.some(m => JSON.parse(m).RadioDefaults === 1), JSON.stringify(s.sent));
  send({ RadioCfgState: 7, RadioCfgWhy: 0 }); await sleep(50);
  check('defaults message mentions the receiver', /receiver too/.test(el('rcStatus').textContent), el('rcStatus').textContent);
  send({ RadioCfgState: 0, RadioCfgWhy: 0 }); await sleep(50);
  send({ CmdKind: 2, CmdValue: 195, CmdState: 7, CmdSeq: 950 }); await sleep(60);
  check('toast: heater command ignored during a radio change', /ignored while the radio settings are being changed/.test(toast2()), toast2());
  // setup mode
  const real = id => { const e = el(id); return e && typeof e === 'object' ? e : null; };   // the harness returns a stub function for ids that do not exist
  check('no setup banner in normal mode', !real('setupBanner') || real('setupBanner').style.display === 'none');
  w.dispMenu('HomePage'); await sleep(100);
  send({ SetupMode: 1 }); await sleep(150);
  check('setup mode opens the Settings page by itself', w.currentMenu === 'SettingsPage', w.currentMenu);
  check('setup banner shown', !!el('setupBanner') && el('setupBanner').style.display === 'block' && /Setup mode/.test(el('setupBanner').textContent));
  w.dispMenu('HomePage'); await sleep(1300);
  check('stale banner stays hidden in setup mode', !real('staleBanner') || real('staleBanner').style.display === 'none');
  check('setup banner stays on every page', el('setupBanner').style.display === 'block');
  send({ CmdKind: 1, CmdValue: 1, CmdState: 6, CmdSeq: 900 }); await sleep(60);
  check('toast: heater command ignored in setup mode', /Start: ignored, the sender is in setup mode/.test(toast2()), toast2());
  console.log('errors (' + errors.length + '):'); [...new Set(errors)].slice(0, 10).forEach(e => console.log('  ' + e));
  process.exit(fails || errors.length ? 1 : 0);
})();

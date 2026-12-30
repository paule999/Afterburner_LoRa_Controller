//@@ shim
/* A removed page's elements no longer exist, but shared code still writes to them. Hand back a harmless stand-in instead of null. */
(function () {
  var real = document.getElementById.bind(document);
  var nul = new Proxy(function () {}, {
    get: function (t, k) {
      if (k === 'value' || k === 'innerHTML' || k === 'textContent' || k === 'className' || k === 'id') return '';
      if (k === 'checked' || k === 'disabled' || k === 'hidden') return false;
      if (k === 'offsetWidth' || k === 'offsetHeight' || k === 'clientWidth' || k === 'clientHeight' || k === 'scrollHeight' || k === 'selectedIndex' || k === 'length') return 0;
      if (k === 'style') return new Proxy({}, { get: function () { return ''; }, set: function () { return true; } });
      if (k === 'classList') return { add: function () {}, remove: function () {}, toggle: function () {}, contains: function () { return false; } };
      if (k === 'getBoundingClientRect') return function () { return { left: 0, top: 0, right: 0, bottom: 0, width: 0, height: 0 }; };
      if (k === 'getContext') return function () { return null; };
      if (k === Symbol.toPrimitive) return function () { return ''; };
      return nul;
    },
    set: function () { return true; },
    apply: function () { return nul; }
  });
  document.getElementById = function (id) { return real(id) || nul; };
})();
//@@ dispMenu
function dispMenu(menu) {
  if (menu === "Next" || menu === "Prev") menu = menuPages[(menuPages.indexOf(currentMenu) + (menu === "Next" ? 1 : menuPages.length - 1)) % menuPages.length];
  if (menu.substr(0, 3) === "sel") menu = menu.substr(3);
  if (menuPages.indexOf(menu) < 0) menu = "HomePage";
  Keyboard.close();
  displayNone([menuPages, 'myLinks']);
  if (menu === "LinkPage" || menu === "SettingsPage") displayBlock(menu); else displayGrid(menu);
  curMenuIdx = menuPages.indexOf(menu);
  displayBlock('divPageTitle', curMenuIdx > 0);
  _('pages').style.marginTop = curMenuIdx == 0 ? '-2rem' : '0';
  _('PageTitle').innerHTML = menuTitles[curMenuIdx];
  currentMenu = menu;
  resizeScreen();
  if (menu === "LinkPage") renderLink();
  if (menu === "SettingsPage") { renderSettings(); logRequest(); radioRender(); }
}
//@@ createTimepickers
function createTimepickers() {}   // the timer pages are gone
//@@ divsHide
function divsHide() { // no connection yet: show the link-status page instead of the (empty) home page
  if (!TESTING) {
    displayNone(["HomePage"]);
    protected = false;
    enableProtected2();
  }
  dispMenu("LinkPage");
}
//@@ socketInit
function socketInit() {
  var port = window.location.port === "" ? 80 : parseInt(window.location.port);
  afterburnerIp = "ws://" + window.location.hostname + ":" + port + (useWsURI ? "/ws" : "");
  pageSock = 'connecting';
  scaleText('ClientText', linkSummary());
  _('topBarText').innerHTML = "";
  _('topBarText2').innerHTML = "";
  scaleText('DataText', "Connecting to " + afterburnerIp + "...");
  if (window.socketTimer) { window.clearInterval(window.socketTimer); window.socketTimer = 0; }
  if (Socket) { try { Socket.onclose = null; Socket.close(); } catch (e) {} }
  socketOpening = true;
  Socket = new WebSocket(afterburnerIp);
  Socket.onopen = function () { onSocketOpen(); };
  Socket.onmessage = function (event) {
    try { decodeJSON('Socket', event.data); } catch (e) { console.error("decodeJSON failed:", e); }
  };
  Socket.onerror = function () {};
  Socket.onclose = function () {
    pageSock = 'closed';
    dataSeen = false;
    if (socketOpening) useWsURI = !useWsURI;      // the sender answers both "/" and "/ws"; try the other one next time
    socketOpening = false;
    scaleText('topBarText', 'Please wait....');
    _('topBarText2').innerHTML = "";
    scaleText('DataText', "Retrying " + afterburnerIp + "...");
    dispMenu('LinkPage');
    if (!window.socketTimer) window.socketTimer = setInterval(function () { socketInit(); }, 3000);
  };
  renderLink();
}
//@@ onSocketOpen
function onSocketOpen() {
  if (window.socketTimer) { window.clearInterval(window.socketTimer); window.socketTimer = 0; }
  pageSock = 'open';
  scaleText('DataText', "Connected, waiting for heater data...");
  refreshJSON();
  try { var d = new Date(); sendJSONobject({ PhoneTime: d.getHours() * 3600 + d.getMinutes() * 60 + d.getSeconds() }); } catch (e) {}   // the sender shows the phone's time of day
  if (socketOpening && lsTest()) window.localStorage.setItem("socketpath", useWsURI ? "true" : "false");
  socketOpening = false;
  renderLink();
}
//@@ initComms
function initComms() {
  if (Socket) { try { Socket.onclose = null; Socket.close(); } catch (e) {} Socket = null; }
  MQTTon = false;
  socketInit();
}
//@@ buttonCommMode
function buttonCommMode(mode, init) {
  MQTTClient.Enabled = 0;
  MQTTon = false;
  UserPIN = 1688;
  useWsURI = true;
  if (lsTest() == true) {
    lsLoad("UserPIN", 1688);
    useWsURI = window.localStorage["socketpath"] != 'false';
  }
  initComms();
}
//@@ testHTTPsource
function testHTTPsource() {
  return false;
}
//@@ sendJSONobject
function sendJSONobject(obj, silent) {
  var text = JSON.stringify(obj);
  if (Socket && Socket.readyState === Socket.OPEN) {
    Socket.send(text);
    if (silent == undefined || silent) console.log("JSON Tx:", text);
  } else {
    console.error("Socket not open JSON Tx not sent!");
    if (typeof showToast === 'function') showToast('Not sent: no connection to the sender', 'bad', 6000);
  }
}
//@@ checkIfLowVoltage
function checkIfLowVoltage() {   // the receiver decides (held 10 s, 0.2 V hysteresis, ignores the start-up dip); the page only shows the result
  if (window.lowBatt == 1) displayInlineBlock('showLowBatteryPopup'); else displayNone('showLowBatteryPopup');
}
//@@ linkpage
/* ---- link-status page ---- */
var pageSock = 'connecting', dataSeen = false, linkInfo = {};

var linkAgeAt = 0;      // when LinkAge last arrived, so the age keeps counting while the page is disconnected

function fmtAge(s) {
  s = Math.max(0, Math.round(s));
  if (s < 60) return s + ' s';
  if (s < 3600) return Math.floor(s / 60) + ' min';
  return Math.floor(s / 3600) + ' h ' + Math.floor((s % 3600) / 60) + ' min';
}
function dataAge() {      // seconds since the sender last heard the receiver, as far as this page knows
  if (linkInfo.LinkAge === undefined) return undefined;
  return linkInfo.LinkAge + (Date.now() - linkAgeAt) / 1000;
}
function linkOK() {       // everything between the page and the heater is working
  return pageSock === 'open' && linkInfo.LinkLoRa != 0 && linkInfo.LinkAB != 0;
}
function linkSummary() {
  var age = dataAge(), ageTxt = age === undefined ? '' : ', ' + (age < 5 ? 'now' : fmtAge(age) + ' old');
  if (pageSock !== 'open') return 'Link: no connection to sender' + (age === undefined ? '' : ', values ' + fmtAge(age) + ' old');
  if (linkInfo.LinkLoRa === undefined) return 'Link: waiting for sender';
  if (linkInfo.LinkLoRa != 1) return 'Link: LoRa lost, values ' + fmtAge(age) + ' old';
  if (linkInfo.LinkAB == 0) return 'Link: heater offline' + ageTxt;
  if (linkInfo.LinkData === 0) return 'Link: LoRa OK, no heater data yet';
  return 'Link: LoRa OK' + (linkInfo.LinkRSSI !== undefined ? ' ' + linkInfo.LinkRSSI + ' dBm' : '') + ageTxt;
}

var LINK_KEYS = ['LoRaSF', 'LoRaBW', 'LoRaFreq', 'LoRaPower', 'LoRaCR', 'LinkLoRa', 'LinkAge', 'LinkRSSI', 'LinkSNR', 'LinkFrames', 'LinkBad',
                 'LinkDropped', 'LinkSync', 'LinkResyncs', 'LinkAB', 'LinkWiFi', 'LinkData'];

function lnkRow(id, colour, text) {
  var d = document.getElementById('dot' + id), v = document.getElementById('val' + id);
  if (d) d.style.background = colour;
  if (v) v.textContent = text;
}
function lnkVal(id, v, unit) {
  var e = document.getElementById('val' + id);
  if (e) e.textContent = (v === undefined || v === null) ? '-' : v + (unit || '');
}

function renderLink() {
  scaleText('ClientText', linkSummary());
  setBGcolor('divThermostatText', linkOK() ? '#8080ff' : '#ff8080');       // purple = all connected, red = something in the chain is down
  var G = '#2e9e44', R = '#d33', A = '#e0a800', N = '#888', L = linkInfo;
  if (pageSock === 'open') lnkRow('Page', G, 'Connected');
  else if (pageSock === 'connecting') lnkRow('Page', A, 'Connecting...');
  else lnkRow('Page', R, 'Disconnected, retrying');

  var lora = L.LinkLoRa;
  if (pageSock !== 'open' || lora === undefined) lnkRow('LoRa', N, pageSock === 'open' ? 'Waiting for the sender...' : 'Unknown');
  else if (L.LinkSync == 1) lnkRow('LoRa', A, 'Resyncing counters...');
  else if (lora == 1) lnkRow('LoRa', G, 'OK');
  else lnkRow('LoRa', R, 'No signal' + (L.LinkAge !== undefined ? ' for ' + L.LinkAge + ' s' : ''));

  var viaLora = pageSock === 'open' && lora == 1;
  function remote(id, v, okText, badText) {
    if (!viaLora || v === undefined) lnkRow(id, N, 'Unknown');
    else if (v == 1) lnkRow(id, G, okText);
    else lnkRow(id, R, badText);
  }
  remote('Wifi', L.LinkWiFi, 'Connected', 'Not connected');
  remote('AB', L.LinkAB, 'Connected', 'Not connected');
  if (dataSeen) { var ag = dataAge(); lnkRow('Heater', viaLora ? G : A, (viaLora ? 'Receiving' : 'Last known values') + (ag === undefined ? '' : ', ' + (ag < 5 ? 'now' : fmtAge(ag) + ' old'))); }
  else lnkRow('Heater', A, 'Waiting for data');

  lnkVal('SF', L.LoRaSF); lnkVal('BW', L.LoRaBW, ' kHz'); lnkVal('Freq', L.LoRaFreq, ' MHz'); lnkVal('Power', L.LoRaPower, ' dBm');
  lnkVal('CR', L.LoRaCR === undefined ? undefined : '4/' + L.LoRaCR);
  lnkVal('Age', dataAge() === undefined ? undefined : (dataAge() < 5 ? 'now' : fmtAge(dataAge()) + ' ago'));
  lnkVal('RSSI', L.LinkRSSI, ' dBm'); lnkVal('SNR', L.LinkSNR, ' dB');
  lnkVal('Frames', L.LinkFrames); lnkVal('Bad', L.LinkBad); lnkVal('Dropped', L.LinkDropped); lnkVal('Resyncs', L.LinkResyncs);
  lnkVal('Host', window.location.host);
  lnkVal('Path', typeof afterburnerIp === 'string' ? (afterburnerIp.indexOf('/ws') > 0 ? '/ws' : '/') : undefined);
}

function decodeJSON(source, message) {
  var obj = null;
  try { obj = JSON.parse(message); } catch (e) {}
  if (obj) for (var i = 0; i < LINK_KEYS.length; i++) if (obj[LINK_KEYS[i]] !== undefined) linkInfo[LINK_KEYS[i]] = obj[LINK_KEYS[i]];
  if (obj && obj.LinkAge !== undefined) linkAgeAt = Date.now();
  decodeJSON_orig(source, message);
  if (obj) settingsFromSender(obj);
  if (obj && obj.Log !== undefined) logFromSender(obj);
  if (obj && obj.SetupMode !== undefined) setupModeFromSender(obj.SetupMode);
  if (obj) radioFromSender(obj);
  if (obj && obj.LowBatt !== undefined) { window.lowBatt = obj.LowBatt; checkIfLowVoltage(); }
  if (obj && obj.CmdSeq !== undefined && obj.CmdSeq !== lastCmdSeq) { lastCmdSeq = obj.CmdSeq; cmdFeedback(obj.CmdKind, obj.CmdValue, obj.CmdState); }
  if (!dataSeen && obj && obj.RunState !== undefined) {   // first heater data: leave the status page for the home page
    dataSeen = true;
    if (currentMenu === 'LinkPage') dispMenu('HomePage');
  }
  renderLink();
}
setInterval(renderLink, 1000);

/* ---- command feedback: a short message under the controls, from the sender's CmdKind/CmdValue/CmdState/CmdSeq ---- */
var lastCmdSeq = -1, toastTimer = 0;
function showToast(text, tone, ms) {
  var t = document.getElementById('cmdToast');
  if (!t || !t.dataset || t.dataset.real !== '1') {
    t = document.createElement('div'); t.id = 'cmdToast'; t.dataset.real = '1';
    t.style.cssText = 'position:fixed;left:50%;transform:translateX(-50%);bottom:calc(14px + env(safe-area-inset-bottom,0px));z-index:50;max-width:92%;padding:.55em 1em;border-radius:1.2em;font-size:1.1em;color:#fff;text-align:center;box-shadow:0 2px 8px rgba(0,0,0,.4);display:none';
    document.body.appendChild(t);
  }
  t.textContent = text;
  t.style.background = tone === 'bad' ? '#c0392b' : (tone === 'ok' ? '#2e9e44' : '#555');
  t.style.display = 'block';
  if (toastTimer) clearTimeout(toastTimer);
  toastTimer = setTimeout(function () { t.style.display = 'none'; toastTimer = 0; }, ms || 4000);
}
function cmdName(kind, value) {
  if (kind == 1) return value == 1 ? 'Start' : 'Stop';
  var f = (typeof json === 'object' && json.TempMode == 1);
  var v = value / 10; if (f) v = v * 9 / 5 + 32;
  return 'Set ' + (Math.round(v * 10) / 10) + (f ? '\u00B0F' : '\u00B0C');
}
function cmdFeedback(kind, value, state) {
  var n = cmdName(kind, value);
  if (state == 1) showToast(n + ': sending...', 'info', 12000);
  else if (state == 2) showToast(n + ': received by the receiver', 'ok', 3000);
  else if (state == 3) showToast(n + ': refused by the receiver', 'bad', 8000);
  else if (state == 4) showToast(n + ': no answer, check the values before pressing again', 'bad', 9000);
  else if (state == 5) showToast(n + ': heater did not confirm it', 'bad', 9000);
  else if (state == 6) showToast(n + ': ignored, the sender is in setup mode', 'bad', 6000);
  else if (state == 7) showToast(n + ': ignored while the radio settings are being changed', 'bad', 6000);
}

/* ---- stale-values banner on the home page ---- */
function staleText() {
  if (!dataSeen) return '';
  var age = dataAge(), a = age === undefined ? '' : ' Values are ' + fmtAge(age) + ' old.';
  if (pageSock !== 'open') return { t: 'No connection to the sender.' + a, red: true };
  if (linkInfo.LinkLoRa === undefined) return '';
  if (linkInfo.LinkLoRa != 1) return { t: 'LoRa link lost.' + a, red: true };
  if (linkInfo.LinkAB == 0) return { t: 'Heater offline (the receiver cannot reach it).' + a, red: true };
  if (linkInfo.LinkData === 0) return { t: 'The receiver has no heater data. Values are out of date.', red: true };
  if (age !== undefined && age >= 100) return { t: 'No update for ' + fmtAge(age) + '. Values may be out of date.', red: false };
  return '';
}
function renderStale() {
  var b = document.getElementById('staleBanner');
  if (!b || !b.dataset || b.dataset.real !== '1') {
    b = document.createElement('div'); b.id = 'staleBanner'; b.dataset.real = '1';
    b.style.cssText = 'position:fixed;left:0;right:0;top:0;z-index:40;padding:calc(.3em + env(safe-area-inset-top,0px)) .6em .3em;font-size:.95em;color:#fff;text-align:center;display:none';
    b.onclick = function () { dispMenu('LinkPage'); };
    document.body.appendChild(b);
  }
  var st = (currentMenu === 'HomePage' && !setupMode) ? staleText() : '';
  if (!st) { b.style.display = 'none'; return; }
  b.textContent = st.t; b.style.background = st.red ? '#c0392b' : '#b8860b'; b.style.display = 'block';
}
setInterval(renderStale, 1000);

/* ---- Settings page: the sender keeps the values (in flash) and echoes them; the page only shows them and sends changes ---- */
var SET_KEYS = ['SetSessionS', 'SetApIdleMin', 'SetLedPct', 'SetLongPressMs', 'SetConfirmS', 'SetEventLog'];
var setVals = {}, rlInfo = {}, setSentAt = 0;
function settingInput(key) { return document.querySelector('[data-key="' + key + '"]'); }
function applySettingValue(key) {
  var el = settingInput(key), v = setVals[key];
  if (!el || v === undefined) return;
  if (el.type === 'checkbox') el.checked = v == 1;
  else if (document.activeElement !== el) el.value = v;
}
function settingsFromSender(o) {
  var changed = false;
  for (var i = 0; i < SET_KEYS.length; i++) if (o[SET_KEYS[i]] !== undefined) { setVals[SET_KEYS[i]] = o[SET_KEYS[i]]; applySettingValue(SET_KEYS[i]); changed = true; }
  if (changed && setSentAt && Date.now() - setSentAt < 4000) { setSentAt = 0; showToast('Saved in the sender', 'ok', 1800); }
  var rl = false;
  ['RlOk', 'RlText', 'RlAirtime', 'RlFramesHour'].forEach(function (k) { if (o[k] !== undefined) { rlInfo[k] = o[k]; rl = true; } });
  if (changed || rl) renderSettings();
}
function renderSettings() {
  var T = function (id, t) { var e = document.getElementById(id); if (e && e.dataset) e.textContent = t; };
  if (rlInfo.RlText !== undefined) {
    T('rlText', rlInfo.RlText);
    var d = document.getElementById('rlDot'); if (d && d.style) d.style.background = rlInfo.RlOk == 1 ? '#2e9e44' : '#d33';
  }
  if (rlInfo.RlAirtime !== undefined) T('rlAir', rlInfo.RlAirtime + ' ms');
  if (rlInfo.RlFramesHour !== undefined) T('rlFrames', rlInfo.RlFramesHour);
  for (var i = 0; i < SET_KEYS.length; i++) applySettingValue(SET_KEYS[i]);
}
function settingChanged(el) {
  var key = el.dataset.key, v = el.type === 'checkbox' ? (el.checked ? 1 : 0) : Number(el.value);
  if (el.type !== 'checkbox') {
    var mn = Number(el.min), mx = Number(el.max);
    if (el.value === '' || !isFinite(v) || v !== Math.floor(v) || v < mn || v > mx) {
      showToast('Enter a whole number from ' + mn + ' to ' + mx, 'bad', 4000);
      el.value = setVals[key] !== undefined ? setVals[key] : '';
      return;
    }
  }
  var o = {}; o[key] = v;
  setSentAt = Date.now();
  sendJSONobject(o);
}
function restoreDefaults() {
  if (!window.confirm('Restore all sender settings to their defaults?')) return;
  setSentAt = Date.now();
  sendJSONobject({ SetDefaults: 1 });
}

/* ---- the hamburger (top bar) opens the drop-down menu: Home / Link status / Settings; any other click closes it ---- */
window.addEventListener('click', function (e) {
  var id = e && e.target ? e.target.id : '';
  if (id === 'menu') funcNavLinks(); else hideMenu();
});

/* ---- setup mode (sender started by a double reset, ENTER held at power-up, or a boot loop): open Settings, show a banner ---- */
var setupMode = 0;
function setupModeFromSender(v) {
  if (v == 1 && !setupMode) { setupMode = 1; dispMenu('SettingsPage'); }
  renderSetupBanner();
}
function renderSetupBanner() {
  var b = document.getElementById('setupBanner');
  if (!b || !b.dataset || b.dataset.real !== '1') {
    b = document.createElement('div'); b.id = 'setupBanner'; b.dataset.real = '1';
    b.style.cssText = 'position:fixed;left:0;right:0;top:0;z-index:45;padding:calc(.35em + env(safe-area-inset-top,0px)) .6em .35em;font-size:.95em;color:#fff;text-align:center;background:#7a2fd0;display:none';
    b.textContent = 'Setup mode: heater controls are off. Press RESET on the sender to leave.';
    document.body.appendChild(b);
  }
  b.style.display = setupMode ? 'block' : 'none';
}

/* ---- commands log on the Settings page: asked for when the page is shown and every 5 s while it is; the sender answers this page only ---- */
var LOG_RES = ['queued', 'ACK', 'refused', 'NO ACK', 'no heater echo', 'started', 'done'];
var logAsked = 0;
function logRequest() { if (pageSock === 'open') { logAsked = Date.now(); sendJSONobject({ LogQuery: 1 }); } }
function logWhat(k, v) {
  if (k == 1 || k == 2) return cmdName(k, v);
  if (k == 3) return 'Resync';
  if (k == 4) return 'Access point ' + (v ? 'on' : 'off');
  return '?';
}
function logFromSender(o) {
  var box = document.getElementById('logList');
  if (!box || !box.dataset) return;
  box.textContent = '';
  var rows = o.Log === '' ? [] : String(o.Log).split(';');
  if (!rows.length) {
    var d = document.createElement('div'); d.className = 'logrow';
    d.textContent = setVals.SetEventLog == 0 ? 'The commands log is switched off.' : 'No commands logged yet.';
    box.appendChild(d); return;
  }
  rows.forEach(function (r) {
    var f = r.split(','); if (f.length < 5) return;
    var res = Number(f[3]), bad = (res === 2 || res === 3 || res === 4);
    var row = document.createElement('div'); row.className = 'logrow';
    var t = document.createElement('span'); t.className = 'lt'; t.textContent = '+' + f[0] + 's';
    var w = document.createElement('span'); w.className = 'lw'; w.textContent = logWhat(Number(f[1]), Number(f[2]));
    var x = document.createElement('span'); x.className = 'lr' + (bad ? ' bad' : '');
    x.textContent = (LOG_RES[res] || '?') + (Number(f[4]) > 0 ? ' x' + f[4] : '');
    row.appendChild(t); row.appendChild(w); row.appendChild(x); box.appendChild(row);
  });
}
setInterval(function () { if (currentMenu === 'SettingsPage') logRequest(); }, 5000);

/* ---- Radio section on the Settings page: the sender checks and does everything; the page collects the values and shows the progress ---- */
var rcState = 0, rcWhy = 0, rcDirty = false, rcFilled = false;
var RC_TEXT = {
  1: 'Sending the proposal to the receiver...',
  2: 'The receiver agreed. Switching in a moment...',
  3: 'Switched. Waiting for the receiver to confirm...',
  4: 'Done: both ends are on the new settings and have saved them.',
  6: 'Applied on this sender only. The receiver was not changed.',
  7: 'Radio defaults restored on this sender. Restore them on the receiver too (key D on its serial port, or hold its button while it starts to enter setup mode, then Radio defaults).'
};
var RC_WHY = {
  1: 'The receiver did not answer. Nothing changed.',
  2: 'The receiver refused these settings. Nothing changed.',
  3: "Not confirmed, so this sender went back to the old settings. If the link does not return within a minute the receiver may have kept the new settings: apply them here with 'This sender only'.",
  4: 'The receiver is busy with another change. Try again later.',
  5: 'These settings are not allowed. Nothing changed.',
  6: 'A change is already running, or wait about a minute after a failed attempt.'
};
function rcEl(id) { var e = document.getElementById(id); return e && e.dataset !== undefined && e.tagName ? e : null; }
function radioDraftValues() {
  var g = function (id) { var e = rcEl(id); return e ? Number(e.value) : NaN; };
  return { sf: g('inRadioSF'), bw: g('inRadioBW'), power: g('inRadioPower'), freq: g('inRadioFreq'), cr: g('inRadioCR') };
}
// Same rules as the sender and receiver (ab_radio): module abilities, then the UK band and e.r.p. The sender checks again.
function radioCheck(v) {
  var whole = function (x) { return isFinite(x) && x === Math.floor(x); };
  if (!whole(v.sf) || v.sf < 7 || v.sf > 12) return 'Spreading factor must be 7 to 12';
  if (v.bw !== 125 && v.bw !== 250) return 'Bandwidth must be 125 or 250 kHz';
  if (!whole(v.cr) || v.cr < 5 || v.cr > 8) return 'Coding rate must be 4/5 to 4/8';
  if (!whole(v.power) || v.power < 2 || v.power > 17) return 'Power must be 2 to 17 dBm';
  if (!whole(v.freq)) return 'Frequency must be a whole number of kHz';
  var half = v.bw / 2;
  if (v.freq - half < 869400 || v.freq + half > 869650) return 'Outside 869.4-869.65 MHz';
  if (v.power - 2.2 > 27) return 'Over 500 mW e.r.p.';
  return '';
}
function radioFromSender(o) {
  var changedLive = false;
  ['LoRaSF', 'LoRaBW', 'LoRaFreq', 'LoRaPower', 'LoRaCR'].forEach(function (k) { if (o[k] !== undefined) changedLive = true; });
  if (o.RadioCfgState !== undefined) {
    var prev = rcState;
    rcState = Number(o.RadioCfgState); rcWhy = Number(o.RadioCfgWhy || 0);
    if (rcState === 4 && prev !== 4) showToast('Radio change done', 'ok', 3000);
    if (rcState === 5 && prev !== 5) showToast('Radio change failed', 'bad', 5000);
    if (rcState === 4 || rcState === 6 || rcState === 7) { rcDirty = false; rcFilled = false; }   // show what the radio is on now
  }
  if (changedLive || o.RadioCfgState !== undefined) radioRender();
}
function radioRender() {
  var L = linkInfo || {};
  if (!rcFilled && L.LoRaSF !== undefined && L.LoRaFreq !== undefined && !rcDirty) {
    var set = function (id, v) { var e = rcEl(id); if (e && v !== undefined) e.value = v; };
    set('inRadioSF', L.LoRaSF); set('inRadioBW', L.LoRaBW); set('inRadioPower', L.LoRaPower); set('inRadioCR', L.LoRaCR);
    set('inRadioFreq', Math.round(Number(L.LoRaFreq) * 1000));
    rcFilled = true;
  }
  var chk = radioCheck(radioDraftValues());
  var t = rcEl('rcCheck'); if (t) t.textContent = chk === '' ? 'Allowed' : chk;
  var d = rcEl('rcDot'); if (d && d.style) d.style.background = chk === '' ? '#2e9e44' : '#d33';
  var st = rcEl('rcStatus');
  if (st && st.style) {
    var txt = rcState === 5 ? (RC_WHY[rcWhy] || 'Failed.') : (RC_TEXT[rcState] || '');
    st.textContent = txt; st.style.display = txt ? 'block' : 'none';
    st.className = 'rcstatus' + (rcState === 5 ? ' bad' : (rcState === 4 || rcState === 6 || rcState === 7) ? ' ok' : '');
  }
  var busy = rcState >= 1 && rcState <= 3;
  ['rcBoth', 'rcLocal', 'rcDefaults'].forEach(function (id) { var b = rcEl(id); if (b) b.disabled = busy || (id !== 'rcDefaults' && chk !== ''); });
}
function radioDraftChanged() { rcDirty = true; radioRender(); }
function radioSend(apply) {
  var v = radioDraftValues();
  setSentAt = 0;
  sendJSONobject({ RadioFreq: v.freq, RadioBW: v.bw, RadioSF: v.sf, RadioCR: v.cr, RadioPower: v.power, RadioApply: apply });
}
function radioApply(mode) {
  var v = radioDraftValues(), chk = radioCheck(v);
  if (chk !== '') { showToast(chk, 'bad', 4000); return; }
  var msg = mode === 1
    ? 'Change the radio on both the sender and the receiver? The sender stays awake for up to a minute and heater controls are paused. If the receiver does not confirm, both go back by themselves.'
    : 'Apply these radio settings on this sender ONLY? Use this only to recover when the two ends differ. The receiver will not be changed, so the link will stop if it is on other settings.';
  if (!window.confirm(msg)) return;
  rcState = 1; rcWhy = 0; radioRender();
  radioSend(mode);
}
function radioDefaults() {
  if (!window.confirm('Restore the compile-time radio defaults on this sender only? The receiver has to be restored too (key D on its serial port, or hold its button while it starts to enter setup mode, then Radio defaults).')) return;
  sendJSONobject({ RadioDefaults: 1 });
}

/* ---- resync button on the Settings page: the sender runs the counter handshake with the receiver (LinkSync) and counts it (LinkResyncs) ---- */
function resyncNow() {
  if (!window.confirm('Ask the receiver for a fresh counter handshake now? Use this when the link shows "connecting" or "no signal" while both ends are powered; commands cannot get through until the counters agree.')) return;
  sendJSONobject({ Resync: 1 });
  showToast('Resync asked for, watch the link status', 'info', 5000);
}
function resyncRender() {
  if (currentMenu !== 'SettingsPage') return;
  var e = document.getElementById('syncState');
  if (!e || !e.dataset) return;
  var L = linkInfo || {};
  if (L.LinkSync == 1) e.textContent = 'Resyncing counters...';
  else if (L.LinkResyncs !== undefined) e.textContent = 'Counter resyncs since the sender woke: ' + L.LinkResyncs;
  else e.textContent = '-';
}
setInterval(resyncRender, 1000);

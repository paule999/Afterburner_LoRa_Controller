// The receiver's own setup page (tools/rx_setup_page.html) against a mocked receiver: shows what the receiver holds, saves valid values,
// refuses bad input before sending, and the three buttons.
const fs = require('fs');
const { JSDOM } = require('jsdom');
const html = fs.readFileSync(process.argv[2] || '../../tools/rx_setup_page.html', 'utf8');
let state = { fw: 'rx_live', setup: 0, wifi: 'Afterburner', wsHost: '192.168.4.1', wsPort: 80, wsPath: '/ws', holdoffS: 35, oledSleepS: 60, abLink: 'wifi', serBaud: 115200, serRx: 15, serTx: 16,
              sf: 9, bw: 125, freq: 869525, power: 14, cr: 5, rlOk: 1, rlText: 'Within UK limits', airtime: 308, clients: 1 };
const calls = []; let refuse = false; const confirms = []; let confirmAnswer = true;
const sleep = ms => new Promise(r => setTimeout(r, ms));
let fails = 0;
const check = (name, ok, extra) => { if (!ok) fails++; console.log((ok ? 'ok   ' : 'FAIL ') + name + (ok ? '' : '  ' + (extra || ''))); };
const dom = new JSDOM(html, { runScripts: 'dangerously', pretendToBeVisual: true, beforeParse(w) {
  w.confirm = m => { confirms.push(m); return confirmAnswer; };
  w.fetch = (url, opt) => {
    opt = opt || {}; calls.push({ url, method: opt.method || 'GET', body: opt.body || '' });
    const json = o => Promise.resolve({ ok: true, json: () => Promise.resolve(o) });
    if (url === '/api/state') return json(state);
    if (url === '/api/set') {
      if (refuse) return json({ ok: 0, error: 'invalid' });
      const p = new URLSearchParams(opt.body); const v = p.get('value'); const k = p.get('key');
      state[k] = (k === 'wsHost' || k === 'wsPath' || k === 'abLink') ? v : Number(v); return json({ ok: 1 });
    }
    return json({ ok: 1 });
  };
} });
const w = dom.window, d = w.document, $ = id => d.getElementById(id);
const ch = (id, v) => { $(id).value = v; $(id).dispatchEvent(new w.Event('change')); };
const sets = () => calls.filter(c => c.url === '/api/set').map(c => Object.fromEntries(new URLSearchParams(c.body)));
const msg = () => $('msg').style.display === 'block' ? $('msg').textContent : '';
(async () => {
  await sleep(100);
  check('normal mode keeps the page in live-operation mode', /keeps running/.test($('banner').textContent) && $('bLeave').textContent === 'Restart receiver');
  check('fields show what the receiver holds', $('wsHost').value === '192.168.4.1' && $('wsPort').value === '80' && $('wsPath').value === '/ws' && $('holdoffS').value === '35' && $('oledSleepS').value === '60',
        ['wsHost', 'wsPort', 'wsPath', 'holdoffS', 'oledSleepS'].map(k => $(k).value).join(','));
  check('Afterburner WiFi name shown', $('wifi').textContent === 'Afterburner');
  check('radio line shows live radio and airtime', /SF9, 125 kHz, 869525 kHz, 14 dBm, coding 4\/5, longest frame 308 ms/.test($('radio').textContent), $('radio').textContent);
  check('radio check shown with a green dot', $('rl').textContent === 'Within UK limits' && /ok/.test($('dot').style.background), $('rl').textContent + ' ' + $('dot').style.background);
  check('WiFi method shows the websocket rows and hides the serial rows', $('wsRows').style.display === '' && $('serRows').style.display === 'none' && $('abLink').value === 'wifi');
  calls.length = 0;
  ch('abLink', 'serial'); await sleep(60);
  check('choosing serial posts abLink=serial', sets().length === 1 && sets()[0].key === 'abLink' && sets()[0].value === 'serial', JSON.stringify(sets()));
  check('serial method hides websocket rows, shows baud and pins', $('wsRows').style.display === 'none' && $('serRows').style.display === '' && $('serBaud').value === '115200' && $('serRx').textContent === '15' && $('serTx').textContent === '16',
        $('wsRows').style.display + ' ' + $('serRows').style.display + ' ' + $('serBaud').value + ' ' + $('serRx').textContent + '/' + $('serTx').textContent);
  calls.length = 0;
  ch('serBaud', '57600'); await sleep(60);
  check('baud rate is posted', sets().length === 1 && sets()[0].key === 'serBaud' && sets()[0].value === '57600' && state.serBaud === 57600, JSON.stringify(sets()));
  calls.length = 0; $('serBaud').value = '12345'; $('serBaud').dispatchEvent(new w.Event('change')); await sleep(30);
  check('a baud rate that is not offered is refused on the page', sets().length === 0 && /baud/i.test(msg()), msg());
  calls.length = 0; ch('abLink', 'wifi'); await sleep(60);
  check('switching back to WiFi shows the websocket rows again', state.abLink === 'wifi' && $('wsRows').style.display === '' && $('serRows').style.display === 'none');
  calls.length = 0;
  ch('wsPort', '81'); await sleep(60);
  check('valid port is posted as key and value', sets().length === 1 && sets()[0].key === 'wsPort' && sets()[0].value === '81', JSON.stringify(sets()));
  check('"Saved" message and the state is reloaded', msg() === 'Saved' && calls.some(c => c.url === '/api/state'), msg());
  calls.length = 0;
  ch('wsPort', '81'); await sleep(40);
  check('unchanged value sends nothing', sets().length === 0);
  for (const [id, bad, text] of [['wsPort', '70000', /Port must be/], ['wsPort', '0', /Port must be/], ['wsPort', '8 0', /Port must be/], ['wsHost', 'bad host', /Address:/], ['wsHost', 'a..b', /Address:/],
                                 ['wsHost', '', /Address:/], ['wsPath', 'ws', /Path must start/], ['wsPath', '/a b', /Path must start/], ['wsPath', '/../x', /Path must start/],
                                 ['holdoffS', '4', /Wait must be/], ['holdoffS', '301', /Wait must be/], ['oledSleepS', '3601', /OLED time/], ['oledSleepS', '-1', /OLED time/]]) {
    calls.length = 0; const before = state[id]; ch(id, bad); await sleep(30);
    check('refused on the page: ' + id + ' = "' + bad + '"', sets().length === 0 && text.test(msg()) && $(id).value === String(before), id + ' ' + msg() + ' ' + $(id).value);
  }
  calls.length = 0;
  ch('wsHost', 'afterburner.local'); await sleep(40); ch('wsPath', '/socket'); await sleep(40); ch('holdoffS', '60'); await sleep(40); ch('oledSleepS', '0'); await sleep(60);
  check('host, path, wait and OLED time are all posted', sets().length === 4 && sets().map(s => s.key + '=' + s.value).join(',') === 'wsHost=afterburner.local,wsPath=/socket,holdoffS=60,oledSleepS=0', JSON.stringify(sets()));
  check('zero OLED time is a valid value', state.oledSleepS === 0);
  refuse = true; calls.length = 0; ch('wsPort', '82'); await sleep(60);
  check('a refusal from the receiver is shown and the field goes back', /refused/.test(msg()) && $('wsPort').value === '81', msg() + ' ' + $('wsPort').value);
  refuse = false;
  calls.length = 0; confirmAnswer = false; $('bDefaults').click(); $('bRadio').click(); $('bLeave').click(); await sleep(40);
  check('cancelled buttons send nothing', calls.filter(c => c.method === 'POST').length === 0 && confirms.length === 3 && confirms[2] === 'Restart the receiver now?');
  confirmAnswer = true; calls.length = 0; $('bDefaults').click(); await sleep(40);
  check('restore defaults posts /api/defaults', calls.some(c => c.url === '/api/defaults' && c.method === 'POST'));
  calls.length = 0; $('bRadio').click(); await sleep(40);
  check('radio defaults posts /api/radiodefaults', calls.some(c => c.url === '/api/radiodefaults' && c.method === 'POST'));
  calls.length = 0; $('bLeave').click(); await sleep(40);
  check('leave posts /api/restart and says so', calls.some(c => c.url === '/api/restart' && c.method === 'POST') && /Restarting/.test(msg()), msg());
  state.setup = 1; state.rlOk = 0; state.rlText = 'Invalid radio settings'; await sleep(5100);
  check('setup mode explains how to return to normal', /not connected/.test($('banner').textContent) && $('bLeave').textContent === 'Leave setup mode' && /restarts the receiver/.test($('modeNote').textContent));
  console.log(fails ? fails + ' FAILED' : 'all ok');
  process.exit(fails ? 1 : 0);
})();

#!/usr/bin/env python3
"""Build the slim sender page from the original Afterburner index.html.

    python tools/slim_page.py page/index.original.html page/index.html

Keeps the home page (gauges, start/stop, temperature, popups) and drops every other page, MQTT and the old connection
logic. Adds a link-status page (LoRa settings, link health, connection states) that is shown while waiting for heater
data and can be opened at any time from the menu or by tapping the status text at the top.
Rebuild with this script whenever page/index.original.html changes; do not edit page/index.html by hand.
"""
import re, sys

src, dst = sys.argv[1], sys.argv[2]
s = open(src, encoding='utf-8').read().replace('\r\n', '\n')
orig_len = len(s)

REMOVE_CSS = {'comms.css', 'GPIO.css', 'timers.css', 'thermostat.css', 'environmental.css', 'altfuel.css', 'syssettings.css', 'events.css', 'vScreen.css'}
REMOVE_JS = {'timepicker.js', 'paho-mqtt-min.js', 'mqtt.js', 'timers.js', 'altfuel.js', 'cyclic.js', 'environmental.js', 'GPIO.js', 'WebOptions.js', 'vScreen.js', 'events.js', 'thermostat.js'}

removed_js = {}   # name -> source, used to find what the kept code still calls

def drop_blocks(text, tag, remove, keep_log):
    def f(m):
        h = re.search(r'Included from ([^\n*]+)', m.group(1))
        name = h.group(1).strip() if h else None
        if name in remove:
            if tag == 'script': removed_js[name] = m.group(1)
            return ''
        return m.group(0)
    return re.sub(r'[ \t]*<%s[^>]*>(.*?)</%s>[ \t]*\n?' % (tag, tag), f, text, flags=re.S)

s = drop_blocks(s, 'style', REMOVE_CSS, None)
s = drop_blocks(s, 'script', REMOVE_JS, None)
# the old page pulled the MQTT client from the internet; the sender has no internet
s = re.sub(r'[ \t]*<script[^>]*unpkg\.com/mqtt[^>]*></script>[ \t]*\n?', '', s)
s = re.sub(r'[ \t]*<!--MQTT javascript library[^\n]*\n', '', s)
s = re.sub(r'[ \t]*<!-- <script[^>]*mqttws31[^\n]*\n', '', s)

# ---- body: drop every page except home; drop the MQTT popups; replace the menu
a = s.index('<!-- ***** Included from thermostat.html')
vs = s.index('<!-- ***** Included from vScreen.html')
b = s.index('<!-- ***** END INCLUDE ***** -->', vs) + len('<!-- ***** END INCLUDE ***** -->')
LINKPAGE = open(__file__.replace('slim_page.py', 'link_page.html'), encoding='utf-8').read()
SETTINGSPAGE = open(__file__.replace('slim_page.py', 'settings_page.html'), encoding='utf-8').read()
s = s[:a] + LINKPAGE + SETTINGSPAGE + s[b:]

a = s.index('<div id="divMQTTStartWarning"')
a = s.rfind('\n', 0, a) + 1
a = s.rfind('<!--', 0, a) if s.rfind('<!--', 0, a) > s.rfind('</div>', 0, a) else a
b = s.index('<!-- KEYBOARD POPUP -->')
s = s[:a] + s[b:]

s = re.sub(r'<div class="menu">.*?</div>\s*</div>\s*\n(\s*<div class=\'allContent\'>)',
           '<div class="menu">\n          <a onclick="dispMenu(id)" class="menu" id="selHomePage"> Home <br></a>\n'
           '          <a onclick="dispMenu(id)" class="menu" id="selLinkPage"> Link status <br></a>\n'
           '          <a onclick="dispMenu(id)" class="menu" id="selSettingsPage"> Settings <br></a>\n        </div>\n    </div>\n\n\\1', s, count=1, flags=re.S)
s = s.replace('onclick="onMQTTUI_TopicSelect(-1)"', '')
# delayed start/stop and fuel reset are not wanted: remove their popups, buttons and triggers
a = s.index('<div id="divDelayStart"'); b = s.index('<!-- FROST STARTED ON/OFF POPUP -->')
s = s[:a] + s[b:]
a = s.index('<!-- RESET FUEL POPUP -->'); b = s.index('<!-- Start warning POPUP -->')
s = s[:a] + s[b:]
s, n1 = re.subn(r'[ \t]*<button id="buttonDelayedStopStart"[^\n]*</button>\n', '', s)
s, n2 = re.subn(r'[ \t]*<button id="delayKill2"[^\n]*</button>\n', '', s)
if n1 != 1 or n2 != 1: raise SystemExit('delayed start buttons not found')
s = s.replace(' onclick="clickFuelText()"', '')
s = s.replace(" onclick=\"dispMenu('ThermostatPage')\"", '')
old_line = '  clientTxt += MQTTon ? " MQTT @<wbr>" + MQTTClient.Host : "Websocket @<wbr>" + WebServerIP;'
if old_line not in s: raise SystemExit('top bar line not found')
s = s.replace(old_line, '  clientTxt += linkSummary();')
s = s.replace("onclick=\"dispMenu('CommsSettingsPage')\"", "onclick=\"dispMenu('LinkPage')\"")
s = s.replace("onclick=\"dispMenu('SystemSettingsPage')\"", "onclick=\"dispMenu('LinkPage')\"")
s = re.sub(r'<div id="noJSON"[^\n]*\n', '<div id="noJSON" style="grid-column:1/3;font-size:1.6em"><br><br><br><p>Waiting for heater data...</p></div>\n', s, count=1)

# ---- script: replace whole functions (they all end with a closing brace in column 0)
def replace_function(text, name, new):
    """Replace a top-level function: it runs from its 'function' line to the last closing brace before the next top-level declaration."""
    m = re.search(r'^function\s+%s\s*\(' % name, text, re.M)
    if not m: raise SystemExit('function not found: ' + name)
    nxt = re.search(r'^(?:async\s+function|function|var|let|const|class)\b', text[m.end():], re.M)
    stop = m.end() + nxt.start() if nxt else len(text)
    seg = text[m.start():stop]
    close = seg.rstrip().rfind('}')
    if close < 0: raise SystemExit('no closing brace: ' + name)
    return text[:m.start()] + new.strip('\n') + '\n' + text[m.start() + close + 1:]

JS = open(__file__.replace('slim_page.py', 'slim_page.js'), encoding='utf-8').read()
fns = dict(re.findall(r'^//@@ (\w+)\n(.*?)(?=^//@@ |\Z)', JS, re.M | re.S))
for name in ['dispMenu', 'socketInit', 'onSocketOpen', 'initComms', 'buttonCommMode', 'testHTTPsource', 'sendJSONobject', 'divsHide', 'createTimepickers', 'checkIfLowVoltage']:
    s = replace_function(s, name, fns[name])
s = s.replace("  createTimepickers(1);\n  createFrostpickers(0.5);\n", "")
s = s.replace('dispMenu("HomePage");\n  showClocks(0);', 'dispMenu("LinkPage");\n  showClocks(0);')
# ThermStep may never arrive (the sender's receiver only forwards config it actually got). Undefined would double the
# setting step on every press (0.5 * undefined = NaN, 0.5 * 2 = 1.0): treat it as 0.5 C unless the heater says otherwise.
n_step = s.count('temperatureStep *= json.ThermStep;')
if n_step != 2: raise SystemExit('ThermStep uses found: %d' % n_step)
s = s.replace('temperatureStep *= json.ThermStep;', 'temperatureStep *= json.ThermStep == 2 ? 2 : 1;')
s = re.sub(r"const menuPages = \[.*?\];\s*const menuTitles = \[.*?\];",
           "const menuPages = ['HomePage', 'LinkPage', 'SettingsPage'];\nconst menuTitles = ['', 'Link status', 'Settings'];", s, count=1, flags=re.S)
# the message handler: link keys first, then the original code
s = s.replace('function decodeJSON(source, message ) {', 'function decodeJSON_orig(source, message ) {', 1)

# ---- find what the kept code still references from removed modules and stub it
def decls(txt):
    out = []
    for m in re.finditer(r'^\s{0,4}(?:async\s+)?function\s+(\w+)', txt, re.M): out.append(('f', m.group(1)))
    for m in re.finditer(r'^\s{0,4}(?:var|let|const)\s+(\w+)', txt, re.M): out.append(('v', m.group(1)))
    return out
kept = s
stubs_f, stubs_v = [], []
for name, code in removed_js.items():
    if name == 'paho-mqtt-min.js': continue
    for kind, n in decls(code):
        if len(n) < 4 or n in ('this', 'name', 'list', 'show', 'count', 'index', 'value', 'state', 'height', 'width', 'delay', 'digits', 'change', 'scale', 'days', 'idx', 'str', 'txt', 'size'): continue
        if re.search(r'^\s{0,4}(?:async\s+)?function\s+%s\b|^\s{0,4}(?:var|let|const)\s+%s\b' % (n, n), kept, re.M): continue    # still declared by kept code
        if re.search(r'\b%s\b' % re.escape(n), kept):
            (stubs_f if kind == 'f' else stubs_v).append(n)
STUBS = '/* stand-ins for code that lived in the removed pages (never needed for the home page) */\n' + \
        ''.join('function %s() {}\n' % n for n in sorted(set(stubs_f))) + \
        ''.join('var %s = [];\n' % n for n in sorted(set(stubs_v)) if re.match(r'^(GP\w+|SensorNameKeys|Timers)$', n))   # other matches are just common words
SHIM = fns['shim']
first = re.search(r'<script>\s*\n\s*/\*{10,}\s*\n\s*Included from vars\.js', s)
s = s[:first.start()] + '<script>\n' + SHIM + STUBS + '</script>\n' + s[first.start():]
# new code goes last
last = s.rindex('</script>')
s = s[:last] + '\n' + fns['linkpage'] + '\n' + s[last:]

s = s.replace('<title>', '<title>', 1)
open(dst, 'w', encoding='utf-8', newline='\n').write(s)
print('%s: %d -> %d bytes; stubbed %d functions, %d variables' % (dst, orig_len, len(s.encode('utf-8')), len(set(stubs_f)), len(set(stubs_v))))

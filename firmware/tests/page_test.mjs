// Test of the cloud page (web/index.html) on a PC, with no browser: it reads the page's <testable> block and checks
// the texts of the two languages, the language choice, what the page shows in each state of devui.js, the elapsed time,
// the geometry of the chart and of the ruler, the field each rejection points to, and that no color is written by hand.
//   node page_test.mjs
import { readFileSync, readdirSync } from 'node:fs';

const html = readFileSync(new URL('../web/index.html', import.meta.url), 'utf8');
const block = html.match(/\/\/ <testable>[^\n]*\n([\s\S]*?)\/\/ <\/testable>/);
let failures = 0;
const check = (ok, what) => {
  console.log(`${ok ? 'ok  ' : 'FAIL'} ${what}`);
  if (!ok) failures++;
};
check(block !== null, 'the page has the <testable> block');
if (!block) process.exit(1);
const { TEXT, pickLang, fmt, situation, freshAfter, status, blocked, clockOf, duration, when, summary, limitsOf, scaleOf, placeLabels,
  rulerOf, rejectField } = new Function(`${block[1]}; return { TEXT, pickLang, fmt, situation, freshAfter, status, blocked, clockOf,
  duration, when, summary, limitsOf, scaleOf, placeLabels, rulerOf, rejectField };`)();
const same = (a, b) => JSON.stringify(a) === JSON.stringify(b);
const { en, pt } = TEXT;

// the two languages have the same texts, of the same kind
const shape = (o) => Object.fromEntries(Object.entries(o).map(([k, v]) => [k, typeof v === 'object' ? shape(v) : typeof v]));
check(same(shape(en), shape(pt)), 'English and Portuguese have the same keys, of the same kind');
check(Object.values(en).every((v) => v !== '') && Object.values(pt).every((v) => v !== ''), 'no empty text');
check(en.decimal === '.' && pt.decimal === ',', 'the decimal mark of each language');
// every text the page asks for exists, and every text is used
{
  const keys = [...html.matchAll(/data-t(?:-aria|-title)?="([A-Za-z0-9]+)"/g)].map((m) => m[1]);
  check(keys.length > 10 && keys.every((k) => typeof en[k] === 'string'), 'every data-t key of the page has a text');
  const code = html.slice(html.indexOf('const pickLang'));
  const asked = [...code.matchAll(/\bL\.([A-Za-z0-9]+)/g)].map((m) => m[1]);
  const unknown = asked.filter((k) => !(k in en));
  check(asked.length > 40 && unknown.length === 0, `every L.key of the script has a text ${unknown}`);
  const rest = html.slice(0, html.indexOf('const TEXT')) + code + (/\$\{k\}Enabled/.test(code) ? ' coolEnabled heatEnabled' : '');
  const unused = Object.keys(en).filter((k) => !new RegExp(`\\b${k}\\b`).test(rest));
  check(unused.length === 0, `no text is left over ${unused}`);
}

// the language choice: the account's tag; anything but Portuguese is English
check(pickLang('pt-BR') === 'pt' && pickLang('pt') === 'pt' && pickLang('PT_pt') === 'pt', 'pt tags are Portuguese');
check(pickLang('en-US') === 'en' && pickLang('fr') === 'en' && pickLang('ptx') === 'en', 'the others are English');
check(pickLang(null) === 'en' && pickLang(undefined) === 'en' && pickLang('') === 'en', 'no tag is English');
check(/pickLang\(u && typeof u\.locale === 'string' \? u\.locale : navigator\.language\)/.test(html) &&
  /dev\.on\('user', user\)/.test(html), 'the language comes from dev.user.locale, live, with the browser as fallback');

// the numbers
check(fmt(en, 24.44) === '24.4' && fmt(pt, 24) === '24,0' && fmt(pt, -18.4) === '−18,4' && fmt(en, -0.04) === '0.0',
  'the numbers: one decimal, the mark of the language, a true minus, never -0.0');

// the board answering: the reading is of now, for up to 15 s without a new state
check(same(situation(en, 'online', 2, null), { live: true, note: '', say: '' }), 'online with the state: live');
check(situation(en, 'online', 15, null).live && !situation(en, 'online', 16, null).live, '16 s with no news: no longer live');
check(situation(en, 'online', 16, null).note === '', 'no news from the board: no box, only the look of the last known state');
// the box at the top is only for what is about the tab; the board offline has none (ThingFace's own bar says it)
check(same(situation(pt, 'offline', 40, null), { live: false, note: '', say: pt.boardOffline }), 'offline: no box');
check([en, pt].every((L) => !/disconnected|offline|desconectada/i.test(L.boardOffline + L.cannotSave)),
  'offline: ThingFace\'s bar says that the board is offline, and the page does not repeat it');
check(situation(en, 'reconnecting', null, null).note === en.noCloud, 'reconnecting: the box about the cloud');
check(situation(en, 'closed', null, 'revoked').note === 'Session closed (revoked).' &&
  situation(pt, 'closed', null, 'revoked').note === 'Sessão encerrada (revoked).', 'closed: the box, with the reason');
// with no state at all, a sentence in the place of the temperature
check(situation(en, 'connecting', null, null).say === 'Connecting to the cloud…' && situation(en, 'connecting', null, null).note === '',
  'connecting: only the sentence');
check(situation(en, 'online', null, null, 3).say === 'Waiting for the board…' && !situation(en, 'online', null, null, 3).live,
  'online with no state: waiting for the board');
check(situation(en, 'online', null, null, 16).say === 'The board is not answering.' &&
  situation(pt, 'online', null, null, 16).say === 'A placa não está respondendo.', '16 s online with no answer: it says so');
check(blocked(pt, 'online', false, null, 16) === pt.notAnswering && blocked(pt, 'online', true, null, 16) === '',
  'the same next to Save, and nothing once the board answers');
check([en, pt].every((L) => !/connected,|conectada,/i.test(L.awaiting + L.notAnswering)),
  'a board that has just lost its power is still online: no text says it is connected');
check(/x\.code === 'NOT_FOUND' \? ''/.test(html) && /show\(\$\('last'\), ok \|\| !!e\)/.test(html),
  'no table yet is not an error, and nothing known of the board hides the empty chart');
// why Save is off
check(blocked(pt, 'online', true, null) === '' && blocked(pt, 'online', false, null) === pt.awaiting &&
  blocked(pt, 'offline', false, null) === 'Não dá para salvar agora.' &&
  blocked(pt, 'reconnecting', false, null) === pt.noCloud && blocked(pt, 'closed', false, 'x') === pt.closed('x') &&
  blocked(pt, 'connecting', true, null) === pt.connecting, 'the reason Save is off, in each state');

// a kept state (the cloud's lastKnown, or one from before a drop) is not the board's answer of now
{
  const old = { cool: {}, heat: {} };
  const now = 10_000_000, twoHoursAgo = now - 2 * 3600 * 1000;
  // the tab opens with a lastKnown from 2 h ago and the board online, which has not answered yet
  check(same(status(en, 'online', old, false, twoHoursAgo, now, null), { live: false, note: '', say: en.awaiting }),
    'an old lastKnown and the board online without answering: not live');
  check(status(en, 'online', old, true, now - 3000, now, null).live, 'a fresh state: live');
  check(!status(en, 'online', old, true, now - 20000, now, null).live, 'a fresh state stopped for 20 s: not live');
  check(status(en, 'online', old, true, now + 5000, now, null).live, 'a clock set back: still live');
  // online -> offline -> online: the state from before the drop is no longer fresh
  let f = freshAfter(true, 'online');
  check(f === true, 'online with the state: fresh');
  f = freshAfter(f, 'offline');
  check(f === false, 'the board dropped: the state is no longer fresh');
  f = freshAfter(f, 'online');
  check(f === false && status(en, 'online', old, f, now - 1000, now, null).say === en.awaiting,
    'the board is back and has not answered yet: waiting for its answer');
  check(freshAfter(true, 'reconnecting') === false && freshAfter(true, 'closed') === false,
    'the tab without the cloud, or closed: the state is no longer fresh');
  // a state that arrives before the WELCOME (the tab still "connecting") counts when the WELCOME comes
  check(freshAfter(freshAfter(true, 'connecting'), 'online') === true, 'a state from before the WELCOME stays fresh');
}
check(/put\(\$\('note'\), st\.note\)/.test(html) && /const put = \(el, text\) => \{ if \(el\.textContent !== text\) el\.textContent = text; \};/.test(html),
  'the box goes by textContent');
check(!/html\([^\n]*(?:reset_|e\.ip|closeReason|refusal|st\.)/.test(html) && !/innerHTML = (?!text;)/.test(html),
  'nothing that comes from outside goes by innerHTML');

// the elapsed time, by the days of the account's time zone
{
  const at = (s) => Date.parse(s), tz = 'America/Sao_Paulo', now = at('2026-12-24T14:32:00-03:00');
  const pt_ = (t, clock, n = now) => when(pt, t, n, 'pt-BR', tz, clock), en_ = (t, clock) => when(en, t, now, 'en', tz, clock);
  const min20 = now - 20 * 60e3;
  check(pt_(min20) === 'há 20 min' && en_(min20) === '20 min ago', 'today: 20 min ago');
  check(pt_(min20, true) === 'há 20 min, às 14:12' && en_(min20, true) === '20 min ago, at 14:12', 'today, with the clock');
  check(pt_(now - 30e3) === 'há menos de 1 min' && pt_(now + 9e3) === 'há menos de 1 min', 'just now, or a clock ahead');
  check(pt_(at('2026-12-24T09:30:00-03:00')) === 'há 5 h 2 min', 'hours');
  check(pt_(at('2026-12-23T14:12:00-03:00')) === 'ontem às 14:12' && en_(at('2026-12-23T14:12:00-03:00')) === 'yesterday at 14:12', 'yesterday');
  check(pt_(at('2026-12-23T23:50:00-03:00'), false, at('2026-12-24T00:10:00-03:00')) === 'ontem às 23:50', 'yesterday, 20 minutes ago');
  check(pt_(at('2026-12-22T08:05:00-03:00')) === '22/12 às 08:05' && en_(at('2026-12-22T08:05:00-03:00')) === 'Dec 22 at 08:05', 'before yesterday: the date');
  check(pt_(at('2025-12-22T08:05:00-03:00')) === '22/12/2025 às 08:05', 'another year: with the year');
  check(when(pt, min20, now, 'pt-BR', 'Asia/Tokyo', true) === 'há 20 min, às 02:12', 'the clock is of the account\'s time zone');
  check(clockOf(en, at('2026-12-24T00:05:00-03:00'), 'en-US', tz) === '00:05', 'midnight is 00, on 24 hours');
  check(/\d\d:\d\d$/.test(when(pt, min20, now, null, null, true)) && /\d\d:\d\d$/.test(when(en, min20, now, 'x y', 'No/Where', true)),
    'no locale or time zone, or an unknown one: the browser\'s');
  check(duration(en, 85) === '1 min' && duration(en, 3720) === '1 h 2 min' && duration(en, 6 * 86400 + 4 * 3600) === '6 d 4 h', 'the uptime');
}

// the sentence under the temperature
{
  const c = (o) => ({ enabled: true, relay: false, state: 'off', on_at: 27, off_at: 25, ...o });
  const s = (cool, heat, o) => summary({ temperature: 26, sensor: 'ok', cool: c(cool), heat: c(heat), ...o });
  check(same(s({ relay: true }), ['cool', 'coolingTo', 25]) && same(s({}, { relay: true, off_at: 24 }), ['heat', 'heatingTo', 24]), 'cooling, heating');
  check(s({ state: 'waiting' })[1] === 'waitingToCool' && s({}, { state: 'waiting' })[1] === 'waitingToHeat', 'waiting is not "nothing on"');
  check(s({ state: 'waiting' }, { relay: true })[1] === 'heatingTo', 'one waiting for the other: the one that is on');
  check(s()[1] === 'between' && s({ enabled: false }, { enabled: false })[1] === 'bothDisabled' && s({ enabled: false })[1] === 'between', 'nothing on');
  check(s({ relay: true }, {}, { sensor: 'fault', temperature: null })[1] === 'noReading' && s({}, {}, { temperature: null })[1] === 'readingSensor', 'no reading');
}

// the chart of the last hour: the records of the temperature table through dev.db, filtered by the cloud's time (ts)
check(/table = dev\.db\.table\('temperature'\);/.test(html) && /table\.find\(\{ filter: \{ ts: \{ gte: since \} \}/.test(html) &&
  html.indexOf('id="chart"') < html.indexOf('id="relays"'), 'the chart reads the table and sits above the relays');
{
  const cool = { enabled: true, on_at: 27, off_at: 25 }, heat = { enabled: true, on_at: 22, off_at: 24 };
  const keysOf = (c, h) => limitsOf(c, h).map((l) => l.key).join();
  check(keysOf(cool, heat) === 'coolOnAt,coolOffAt,heatOffAt,heatOnAt', 'the limits from the highest to the lowest');
  check(keysOf({ ...cool, on_at: 25.5 }, { ...heat, off_at: 25.01 }) === 'coolOnAt,bothOffAt,heatOnAt', 'both turning off together: one label');
  check(keysOf(cool, { ...heat, enabled: false, off_at: 25 }) === 'coolOnAt,coolOffAt' && keysOf({ ...cool, enabled: false }, heat) === 'heatOffAt,heatOnAt' &&
    keysOf({ ...cool, enabled: false }, { ...heat, enabled: false }) === '', 'only the enabled controls');
  check(same(scaleOf([26.4, 27, 22]), { lo: 21, hi: 28 }) && same(scaleOf([-18, -25]), { lo: -26, hi: -17 }), 'the scale: 1 °C to spare on each side');
  const near = (a, b) => a.length === b.length && a.every((v, i) => Math.abs(v - b[i]) < 0.06);
  check(near(placeLabels([24, 72, 96, 144], 168), [24, 72, 96, 144]), 'labels with room stay on their lines');
  check(near(placeLabels([30.54, 45.81, 137.5], 168), [29.2, 47.2, 137.5]), 'two close labels: each gives way by half, as in the design');
  const crowd = [[80, 81, 82, 83], [1, 2, 3, 4], [165, 166, 167, 168], [10, 27, 44, 160], [84, 84, 84, 84]].map((y) => placeLabels(y, 168));
  check(crowd.every((p) => p.every((v, i) => v >= -1e-9 && v <= 168 + 1e-9 && (i === 0 || v - p[i - 1] >= 18 - 1e-9))),
    'crowded labels: at least 18 px apart, in order and inside the chart');
  check(same(placeLabels([], 168), []), 'no labels');
}
// the ruler of the settings
{
  const r = rulerOf({ cool: [27, 25], heat: [22, 24] }, 26.4), near = (a, b) => Math.abs(a - b) < 0.01;
  check(near(r.lanes.heat.left, 2 / 9 * 100) && near(r.lanes.heat.width, 2 / 9 * 100) && near(r.lanes.cool.left, 5 / 9 * 100) && near(r.mark, 6.4 / 9 * 100),
    'the ruler spares 2 °C on each side');
  check(r.lanes.cool.low === 25 && r.lanes.cool.high === 27, 'the lane goes from the lowest to the highest, in any order');
  check(near(rulerOf({ cool: [40, 20] }, null).lanes.cool.left, 5 / 30 * 100) && rulerOf({ cool: [40, 20] }, null).mark === null, 'or 25% of the interval; no reading, no mark');
  const h = rulerOf({ cool: [27, 25], heat: [22, 25.5] }, 26.4);
  const at = (places, width) => Math.max(...places.map(([pct, px]) => (pct / 100) * width + px));
  check(near(at(h.lanes.heat.highLeft, 260), (h.mark / 100) * 260 + 8), 'a number that would be under the mark goes 8 px past it');
  check(r.lanes.heat.highLeft.length === 1 && r.lanes.heat.highLeft[0][1] === 6 && r.lanes.cool.lowRight.length === 1 && r.lanes.cool.lowRight[0][1] === 6,
    'the others stay 6 px from their band');
  // the mark just inside a limit, on a phone and on a wide screen: past the mark and off the band
  check([230, 620, 1118].every((w) => [[26.9, 'highLeft'], [25.1, 'lowRight']].every(([t, side]) => {
    const x = rulerOf({ cool: [27, 25], heat: [22, 24] }, t), b = x.lanes.cool;
    const edge = side === 'highLeft' ? b.left + b.width : 100 - b.left, mark = side === 'highLeft' ? x.mark : 100 - x.mark;
    return at(b[side], w) >= (edge / 100) * w + 6 - 1e-9 && at(b[side], w) >= (mark / 100) * w + 8 - 1e-9;
  })), 'the mark just inside a limit: its number stays off the band and off the mark');
  check(/css = \(places\) => `max\(/.test(html), 'the page takes the furthest of the places');
  const long = rulerOf({ cool: [-17, -19.5], heat: [-25, -22] }, -18.4);
  check((long.lanes.heat.left / 100) * 230 >= 42 && ((100 - long.lanes.cool.left - long.lanes.cool.width) / 100) * 230 >= 42,
    'long numbers (−25.0) have room at the ends of the lane on a phone');
}
// each rejection code -> its field
{
  const v = { c_on: '27.0', c_off: '25.0', c_min_off: '180', h_on: '22.0', h_off: '24.0', h_min_off: '10' };
  const at = { cool_range: 'c_on', cool_order: 'c_on', heat_range: 'h_on', heat_order: 'h_on', overlap: 'h_off', both_on_fault: 'h_fail' };
  check(Object.entries(at).every(([code, field]) => rejectField(code, v) === field), 'each rejection code points to its field');
  check(rejectField('min_off', { ...v, c_min_off: '3601' }) === 'c_min_off' && rejectField('min_off', { ...v, h_min_off: '3601' }) === 'h_min_off', 'min_off: the one above 3600');
  check(rejectField('number', { ...v, h_on: '' }) === 'h_on' && rejectField('number', { ...v, c_min_off: '1.5' }) === 'c_min_off' &&
    rejectField('number', { ...v, h_min_off: '-1' }) === 'h_min_off', 'number: the empty or invalid one');
  check(['invalid', undefined, 'constructor', 'new_code'].every((c) => rejectField(c, v) === ''), 'the others mark no field');
  const settings = readFileSync(new URL('../src/settings.h', import.meta.url), 'utf8');
  const codes = [...settings.matchAll(/return "([a-z_]+)";/g)].map((m) => m[1]).filter((c) => c !== 'ok');
  check(codes.length >= 8 && codes.every((c) => c in en.reject), 'every code of the firmware has a text');
}
// the theme on mounting, from the portal's fragment (#theme=), in a script in the <head> before the CSS
{
  const head = html.slice(0, html.indexOf('</head>')), first = head.slice(0, head.indexOf('<link'));
  check(/location\.hash/.test(first) && /theme=\(dark\|light\)/.test(first) && /dataset\.theme = m\[1\]/.test(first),
    'the theme of the fragment before the CSS');
  const source = first.match(/var m = \/(.*)\/\.exec/)[1];
  const read = (h) => { const m = new RegExp(source).exec(h); return m ? m[1] : null; };
  check(read('#theme=dark') === 'dark' && read('#t=abc&theme=light') === 'light' && read('#theme=blue') === null &&
    read('#xtheme=dark') === null, 'the reading of #theme= takes only dark|light, alone or after &');
  const links = [...html.matchAll(/<link rel="stylesheet" href="([^"]+)">/g)].map((m) => m[1]);
  check(same(links, ['fonts', 'tokens', 'ui'].map((n) => `/_devui/lib/thingface-ui@1/thingface-${n}.css`)) && head.lastIndexOf('<link') < head.indexOf('<style>'),
    'the three ThingFace files, in order, before the page\'s own CSS');
  check(!/(?:src|href|url)\s*[=(]\s*["']?https?:/.test(html), 'nothing is loaded from outside the cloud');
}
// no color written by hand: only --tf-* variables (currentColor and the system's own names are not a choice of color)
{
  const text = html.replace(/<!--[\s\S]*?-->/g, '').replace(/\/\*[\s\S]*?\*\//g, '');
  const loose = [...text.matchAll(/#[0-9a-f]{3,8}\b(?!-)|\b(?:rgb|hsl|hwb|lab|lch|oklab|oklch|color)a?\(/gi)].map((m) => m[0]);
  check(loose.length === 0, `no color code in the page ${loose}`);
  const named = [...text.matchAll(/(?:^|[\s;"'{-])(?:color|background|fill|stroke|border(?:-\w+)*|box-shadow|outline)\s*[:=]\s*["']?([^;}"'\n]*)/g)]
    .flatMap((m) => m[1].replace(/var\([^)]*\)/g, '').match(/\b(?:white|black|gr[ae]y|silver|red|green|blue|navy|teal|orange|amber|yellow|purple|pink|brown|cyan)\b/gi) || []);
  check(named.length === 0, `no color by name ${named}`);
  const used = new Set([...text.matchAll(/var\((--[\w-]+)/g)].map((m) => m[1]));
  check(used.size > 15 && [...used].every((v) => v.startsWith('--tf-') || v === '--pad'), 'every variable is a ThingFace one');
}
// the phone's keyboard: a decimal keypad has no minus sign on the iPhone
{
  const num = html.match(/const num = [^\n]+/)[0];
  check(!/inputmode="decimal"/i.test(html) && /unit === '°C' \? '' : ' inputmode="numeric"'/.test(num), 'the temperature fields ask for no decimal keypad');
}
// the range of the temperatures is the same in the firmware (src/control.h), in the fields and in the messages
{
  const control = readFileSync(new URL('../src/control.h', import.meta.url), 'utf8');
  const lim = (n) => Number(control.match(new RegExp(`TEMP_${n} = (-?[\\d.]+)f`))[1]);
  const [min, max] = [lim('MIN'), lim('MAX')];
  check(html.includes(`'turnsOnAt', '0.1', ${min}, ${max}, '°C'`) && html.includes(`'turnsOffAt', '0.1', ${min}, ${max}, '°C'`),
    `the temperature fields go from ${min} to ${max}, as in the firmware`);
  check(['cool_range', 'heat_range'].every((k) => en.reject[k].includes(`from ${min} to ${max} °C`) &&
    pt.reject[k].includes(`de ${min} a ${max} °C`)), 'the rejection messages say the same range');
}
// the wiring that keeps old values from being saved and keeps what is being typed
{
  const has = (...lines) => lines.every((l) => html.includes(l));
  check(has('if (fromBoard) fresh = true;', 'arrived(k.data, k.at, false);') && (html.match(/\bfresh = /g) || []).length === 3,
    'only a state from the board opens the settings: not the one the cloud keeps');
  check(has("dev.on('state', () => {\n  render();\n  if (!live) kept();\n});", 'if (!k || k.at <= keptAt) return;', 'keptAt = dev.lastKnown.at;'),
    'back from a drop, a newer state kept by the cloud is shown, at its own time');
  check(has('if (!e || saving || (!force && changed())) return;'), 'a state that arrives does not touch what is being typed');
  check(has('dirty = changed();', 'const off = saving || !!why || !can || !dirty;'), 'Save needs a change, the board, the permission and no save under way');
  check(has(".checked || opened === p);", 'if (refusal.field) opened = refusal.field[0];', "refusal = null; opened = '';"),
    'a rejection in a disabled control keeps its fields open while they are being fixed');
}
// the request carries the fields the firmware reads (src/settings.h)
check(/for \(const p of \['c', 'h'\]\)/.test(html) && /\['on', 'off', 'min_off'\]/.test(html) &&
  html.includes("request[p + '_enabled'] = f[p + '_enabled'].checked;") && html.includes("request[p + '_fail'] = f[p + '_fail'].checked;") &&
  html.includes('request[`${p}_${n}`] = f[`${p}_${n}`].value;'), 'the settings request has the firmware\'s fields');

// no Wi-Fi credentials in the firmware: whoever has the binary could read them (WiFi.begin only with
// the saved network: with no argument, or old_network, which improv_packet() read from the core)
for (const f of readdirSync(new URL('../src/', import.meta.url))) {
  const src = readFileSync(new URL(`../src/${f}`, import.meta.url), 'utf8');
  check(!/secrets/i.test(f) && !/WIFI_(SSID|PASS)|secrets\.h|WiFi\.begin\(\s*(?!\)|old_network\.c_str\(\))/.test(src), `no Wi-Fi credentials in src/${f}`);
}

console.log(`${failures ? 'FAILED' : 'PASSED'}: ${failures} failure(s)`);
process.exit(failures ? 1 : 0);

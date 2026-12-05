// Test of the cloud page (web/index.html) on a PC, with no browser: it reads the page's <testable> block and checks
// the texts of the two languages, the language choice and what the top of the page says in each state of devui.js.
//   node page_test.mjs
import { readFileSync } from 'node:fs';

const html = readFileSync(new URL('../web/index.html', import.meta.url), 'utf8');
const block = html.match(/\/\/ <testable>[^\n]*\n([\s\S]*?)\/\/ <\/testable>/);
let failures = 0;
const check = (ok, what) => {
  console.log(`${ok ? 'ok  ' : 'FAIL'} ${what}`);
  if (!ok) failures++;
};
check(block !== null, 'the page has the <testable> block');
if (!block) process.exit(1);
const { TEXT, pickLang, situation, freshAfter, status } =
  new Function(`${block[1]}; return { TEXT, pickLang, situation, freshAfter, status };`)();
const same = (a, b) => JSON.stringify(a) === JSON.stringify(b);
const { en, pt } = TEXT;

// the two languages have the same texts, of the same kind
const shape = (o) => Object.fromEntries(Object.entries(o).map(([k, v]) => [k, typeof v === 'object' ? shape(v) : typeof v]));
check(same(shape(en), shape(pt)), 'English and Portuguese have the same keys, of the same kind');
check(Object.values(en).every((v) => v !== '') && Object.values(pt).every((v) => v !== ''), 'no empty text');
check(en.decimal === '.' && pt.decimal === ',', 'the decimal mark of each language');
// every data-t key used in the page exists
const keys = [...html.matchAll(/data-t(?:-aria|-title)?="([A-Za-z]+)"/g)].map((m) => m[1]);
check(keys.length > 10 && keys.every((k) => typeof en[k] === 'string'), 'every data-t key of the page has a text');

// the language choice: the account's tag; anything but Portuguese is English
check(pickLang('pt-BR') === 'pt' && pickLang('pt') === 'pt' && pickLang('PT_pt') === 'pt', 'pt tags are Portuguese');
check(pickLang('en-US') === 'en' && pickLang('fr') === 'en' && pickLang('ptx') === 'en', 'the others are English');
check(pickLang(null) === 'en' && pickLang(undefined) === 'en' && pickLang('') === 'en', 'no tag is English');
check(/pickLang\(u && typeof u\.locale === 'string' \? u\.locale : navigator\.language\)/.test(html) &&
  /dev\.on\('user', user\)/.test(html), 'the language comes from dev.user.locale, live, with the browser as fallback');

// the tab has not reached the cloud yet: "connecting…" (and only here)
check(same(situation(en, 'connecting', null, null), { alert: 'connecting…', summary: 'Connecting to the cloud…' }),
  'connecting: connecting…');
// the cloud says the board is connected, but it has not sent the state yet (~19 s on the ESP8266)
const waiting = situation(en, 'online', null, null);
check(waiting.alert === 'board connected, waiting for its answer…' && waiting.summary === 'Board connected, waiting for its answer…',
  'online with no state: board connected, waiting for its answer');
// with the state
check(same(situation(en, 'online', 2, null), { alert: '', summary: null }), 'online with the state: no alert');
check(same(situation(en, 'online', 15, null), { alert: '', summary: null }), 'online, 15 s with no news: still no alert');
check(situation(en, 'online', 16, null).alert === 'no news from the board for 16 s', 'online, 16 s with no news: it warns');
// the board out of the cloud: not "connecting" nor "trying again" (the board dropped, not the tab)
const off = situation(en, 'offline', null, null);
check(off.alert === 'board disconnected' && /disconnected/.test(off.summary) && !/connecting|trying/.test(off.alert),
  'offline: board disconnected');
check(situation(en, 'offline', 40, null).alert === 'board disconnected', 'offline with an old state: board disconnected');
check(situation(en, 'reconnecting', null, null).alert === 'no connection to the cloud, trying again',
  'reconnecting: the tab without the cloud');
check(same(situation(en, 'closed', null, 'revoked'), { alert: 'session closed (revoked)', summary: 'Session closed.' }),
  'closed: session closed, with the reason');
// the same in Portuguese
check(situation(pt, 'online', 16, null).alert === 'sem notícias da placa há 16 s' &&
  situation(pt, 'offline', null, null).alert === 'placa desconectada' &&
  situation(pt, 'closed', null, 'revoked').alert === 'sessão encerrada (revoked)', 'the alerts in Portuguese');

// a kept state (the cloud's lastKnown, or one from before a drop) is not the board's answer of now
{
  const old = { cool: {}, heat: {} };
  const now = 10_000_000, twoHoursAgo = now - 2 * 3600 * 1000;
  // the tab opens with a lastKnown from 2 h ago and the board online, which has not answered yet
  check(status(en, 'online', old, false, twoHoursAgo, now, null).alert === 'board connected, waiting for its answer…',
    'an old lastKnown and the board online without answering: waiting for its answer, not "no news for 7200 s"');
  check(status(en, 'online', old, true, now - 3000, now, null).alert === '', 'a fresh state: no alert');
  check(status(en, 'online', old, true, now - 20000, now, null).alert === 'no news from the board for 20 s',
    'a fresh state stopped for 20 s: no news');
  check(status(en, 'offline', old, false, now, now, null).alert === 'board disconnected', 'board disconnected: the alert');
  check(status(en, 'reconnecting', null, false, 0, now, null).alert === 'no connection to the cloud, trying again',
    'the tab without the cloud: the alert');
  // online -> offline -> online: the state from before the drop is no longer fresh
  let f = freshAfter(true, 'online');
  check(f === true, 'online with the state: fresh');
  f = freshAfter(f, 'offline');
  check(f === false, 'the board dropped: the state is no longer fresh');
  f = freshAfter(f, 'online');
  check(f === false && status(en, 'online', old, f, now - 40000, now, null).alert === 'board connected, waiting for its answer…',
    'the board is back and has not answered yet: waiting for its answer');
  check(freshAfter(true, 'reconnecting') === false && freshAfter(true, 'closed') === false,
    'the tab without the cloud, or closed: the state is no longer fresh');
  // a state that arrives before the WELCOME (the tab still "connecting") counts when the WELCOME comes
  check(freshAfter(freshAfter(true, 'connecting'), 'online') === true, 'a state from before the WELCOME stays fresh');
}
check(/\$\('alert'\)\.textContent = st\.alert;/.test(html) && !/\$\('alert'\)\.innerHTML/.test(html), 'the alert goes by textContent');
// the chart of the last hour: the records of the temperature table through dev.db, filtered by the cloud's time (ts)
check(/dev\.db\.table\('temperature'\)\.find\(\{ filter: \{ ts: \{ gte: since \} \}/.test(html) &&
  html.indexOf('id="chart"') < html.indexOf('id="relays"'), 'the chart reads the table and sits above the relays');
// the theme on mounting, from the portal's fragment (#theme=), in a script in the <head> before the CSS
{
  const head = html.slice(0, html.indexOf('<style>'));
  check(/location\.hash/.test(head) && /theme=\(dark\|light\)/.test(head) && /dataset\.theme = t/.test(head),
    'the theme of the fragment before the CSS');
  const read = (h) => { const m = /(?:^#|&)theme=(dark|light)(?:&|$)/.exec(h); return m ? m[1] : null; };
  check(read('#theme=dark') === 'dark' && read('#t=abc&theme=light') === 'light' && read('#theme=blue') === null &&
    read('#xtheme=dark') === null, 'the reading of #theme= takes only dark|light, alone or after &');
}
// the request carries the fields the firmware reads (src/settings.h)
check(/for \(const p of \['c', 'h'\]\)/.test(html) && /\['on', 'off', 'min_off'\]/.test(html) &&
  /request\[p \+ '_enabled'\]/.test(html) && /request\[p \+ '_fail'\]/.test(html), 'the settings request has the firmware\'s fields');

console.log(`${failures ? 'FAILED' : 'PASSED'}: ${failures} failure(s)`);
process.exit(failures ? 1 : 0);

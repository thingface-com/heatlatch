// The simulated board of page_contract.py (devui-sim): FORMAT=json talks like the firmware up to 0.5.0, FORMAT=contract like 0.6.0.
import contract from '../web/heatlatch_contract.js';
export default function (device) {
  const json = process.env.FORMAT === 'json';
  const born = Date.now();
  let coolWaitsUntil = 0;
  const side = (o) => ({ enabled: true, on_at: 27, off_at: 25, min_off_s: 60, on_if_sensor_fails: false, state: 'off', relay: false, wait_s: 0, ...o });
  const st = { temperature: 26.44, sensor: 'ok', sensor_errors: 0, cool: side(), heat: side({ on_at: 22, off_at: 24 }), wifi_rssi: -61, ip: '192.0.2.7',
    uptime_s: 0, reset_reason: 'Power On', reset_detail: '', heap: 18000 };
  const now = () => ({ ...st, uptime_s: 3720 + Math.floor((Date.now() - born) / 1000),
    cool: { ...st.cool, wait_s: Math.max(0, Math.ceil((coolWaitsUntil - Date.now()) / 1000)) } });
  const c = json ? null : device.contract(contract);
  const send = (to) => { if (json) device.send(now(), { state: true, ...to }); };
  if (c) { c.publish(now()); setInterval(() => c.publish(now()), 100); } else setInterval(send, 5000);
  device.on('open', (s) => send({ session: s.session }));
  device.on('message', (m, meta) => {
    if (!meta.request) return undefined;
    // the test's own requests, through the page's connection to the board: a scene
    if (+m.h_on === 10) { st.temperature = null; st.sensor = 'fault'; } else { st.temperature = 26.44; st.sensor = 'ok'; }
    if (m.c_enabled && m.h_enabled && +m.h_off > +m.c_off) return { r: 'overlap' };
    for (const [k, p] of [['cool', 'c'], ['heat', 'h']]) {
      Object.assign(st[k], { enabled: m[p + '_enabled'], on_at: +m[p + '_on'], off_at: +m[p + '_off'], min_off_s: +m[p + '_min_off'], on_if_sensor_fails: m[p + '_fail'] });
    }
    const wants = st.temperature !== null && st.temperature >= st.cool.on_at;
    st.cool.relay = false;
    st.cool.state = wants ? 'waiting' : 'off';
    coolWaitsUntil = wants ? Date.now() + 40_000 : 0;
    send();
    return { r: 'ok' };
  });
}

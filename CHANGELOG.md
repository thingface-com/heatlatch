# Changelog

## 0.7.2

- **The network received through the cable is saved with the right signal limit.** Since 0.5.0, sending the Wi-Fi over the cable could
  save, together with the network, a signal limit that was never set. If it ended up above the real signal, the board stopped finding its own
  network after a restart. Seen when the network was sent with the Wi-Fi portal already open.
- A board already saved with a wrong limit fixes itself: 8 s without the network after starting, it tries again with no limit.
- **A disabled control no longer blocks saving the other one.** The rules between cool and heat (heating turns off no higher than where
  cooling turns off; only one of them turns on if the sensor fails) now apply only with both enabled. Enabling the second one checks them again.
- The settings page served by the board hides the fields of a disabled control, as the one from the cloud already did.
- The word beside the switch of each control follows it, on both pages: *enabled* or *disabled*. It always said *enabled*.
- Going back to 0.7.1 or earlier with a pair that only this version accepts puts the settings back to the factory ones, with both disabled.

## 0.7.1

- Built with the ThingFace SDK 1.32.2: the owner's time zone and language stay in the board's flash. Up to 0.7.0 they came again from the
  cloud at every start. The control of the temperature does not depend on them.

## 0.7.0

- **History in the cloud** (version 2 of the contract): the temperature and the two relays, one sample a minute, kept for 30 days.
  The board sends them in packets of up to 5 minutes and holds almost 2 hours of them while it has no cloud. They show up where the
  product has the history turned on; without it, everything works as in 0.6.0.
- The `cloud` serial command shows the state of the history: samples waiting, lost and refused.

## 0.6.1

- **`GET /state` no longer resets the board.** A request answered at the very moment the board got the owner's preferences from
  the cloud, right after connecting, ran out of stack. The relays turned off for the few seconds of the restart. Earlier versions with the
  cloud have the same flaw.
- The `cloud` serial command shows the lowest free stack since the boot.
- Built with the ThingFace SDK 1.32.1, which fixes its side of the same flaw.

## 0.6.0

- **The state goes to the cloud in binary, by a contract** (`firmware/contract/heatlatch.v1.json`): only what changed, at most
  141 B for a whole state, against about 450 B of the JSON. The page reads both formats, so boards on earlier versions keep
  working with it.
- `GET /state`, the settings requests and the `temperature` table are unchanged.
- With the page closed, the board sends no state, as before.
- Built with the ThingFace SDK 1.32.0.

## 0.5.0

- **The Wi-Fi portal has one password per board**, drawn on the first boot and kept in flash (it was `heatlatch` on every
  board). The `wifi` serial command and the settings page the board serves show it. A board updated from an earlier version
  gets its own password in the update; the saved network and the settings stay.
- **Wi-Fi through the USB cable, from the browser** (Improv Serial, in the cloud build): the ThingFace installer gives the
  network and pairs the board, with no portal password to look for. If the new network does not connect, the board goes
  back to the one it had.
- **The portal no longer flashes firmware, erases the network or restarts the board.** WiFiManager offers it all, with no password
  of its own, to anyone who reaches the portal; those routes now answer 403.
- **The local pages come back when the internet drops in the middle of an update.** They stayed off until the download ended.
- **With the board offline, the cloud page no longer repeats** what the ThingFace bar above it already says. The settings stay
  disabled, and the last reading stays with its time.

## 0.4.4

- **Steady readings of the DS18B20.** The timing-critical part of the OneWire library ran from the flash of the ESP8266, and
  a cache miss in the middle of a bit made the reading fail. It depended on where each build put the code: on a real
  board, 0.4.3 lost the sensor for seconds at a time. That code now runs from IRAM (`firmware/onewire_iram.py`).
- `GET /state` has `sensor_errors`, the bad readings since the boot: a number that grows points to the cable or the sensor.

## 0.4.3

- **The board no longer resets during an update when its local pages are being used.** The local pages are off while a new
  version downloads, for about a minute. The relays, the serial console and the cloud page keep working.

## 0.4.2

- **A change made just before an update restarts the board is no longer lost.** Changes go to flash 5 s after the last one,
  and the restart into a new release did not wait for that.
- `firmware/tables.json`: the declaration of the `temperature` table, ready for `devui tables push`.

## 0.4.1

- **Temperatures from -50 to 120 °C** (they went from 0 to 100), from a freezer to a dryer. The configuration saved by an earlier version stays valid.
- **A load held at exactly 85.0 °C is no longer taken for a sensor failure.** 85.0 is also what the DS18B20 returns when it
  restarts, so it now counts only when the last reading was within 2 °C of it.
- **A new look, ThingFace's**, light and dark, on the cloud page and on the pages the board serves. The cloud page takes
  the colors, the font and the pieces from the cloud (`thingface-ui@1`), so their adjustments arrive with no release here;
  the board carries its own copy, because it cannot count on the internet.
- **A new layout.** The temperature, what the thermostat is doing and the bands of both controls come first, in one card;
  the relays and the board's details come after. On a wide screen the cloud page uses two columns.
- **Old readings no longer look current.** With the board disconnected, or silent for more than 15 s, the cloud page dims
  the temperature and says when the last reading was. With the board disconnected, the settings are disabled.
- **A rejected setting is marked on its field**, on the cloud page, with the reason next to it.
- "Waiting to cool" and "Waiting to heat" while the minimum off time holds a relay (it said nothing was on).
- **Removed: `src/secrets.h`.** The Wi-Fi network and password it held went into the binary, where anyone could read them.
  The network is now only set in the portal; a board that already has one saved keeps it.
- ThingFace SDK 1.30.0 (it was 1.13.0). From this version on, a paired board must keep the same project key: see
  [`firmware/CLOUD.md`](firmware/CLOUD.md#build).

A product that serves its interface from the cloud needs the new `web/` published for the new page to show up. The state
and the settings requests are the same as in 0.4.0.

## 0.4.0

The first version in this repository. The firmware was developed privately up to 0.3.x under Portuguese names, and this
version renames everything to English, **including the protocol**: a 0.3.x board and the page or client that talks to it
have to be updated together. The configuration saved in flash by 0.3.x is still read.

| | 0.3.x | 0.4.0 |
|---|---|---|
| State route | `GET /temperatura` | `GET /state` |
| Settings route | `POST /ajuste`, fields `e_*` and `a_*` | `POST /settings`, fields `c_*` and `h_*` |
| State fields | `temperatura`, `esfriar`, `aquecer`, `ligado_s`, `reinicio`, `reinicio_detalhe` | `temperature`, `cool`, `heat`, `uptime_s`, `reset_reason`, `reset_detail` |
| Fields of a control | `ativo`, `liga`, `desliga`, `espera_s`, `liga_na_falha`, `estado`, `rele`, `resta_s` | `enabled`, `on_at`, `off_at`, `min_off_s`, `on_if_sensor_fails`, `state`, `relay`, `wait_s` |
| Cloud table | `temperatura`: `valor`, `momento`, `aquecendo`, `resfriando` | `temperature`: `value`, `time`, `heating`, `cooling` |
| Host name, mDNS and portal network | `termostato-rack` | `heatlatch` |
| Serial console | Portuguese commands | `status`, `config`, `wifi`, `portal`, `cloud`, `help`, `cool ...`, `heat ...` |

- The pages are in English and Portuguese, following the language of the ThingFace account.
- The board (KiCad), its fabrication files and the 3D-printable enclosure, with labels in English.

# HeatLatch firmware

Thermostat firmware for the [HeatLatch board](../hardware/README.md) (ESP-12F, 2 relays, DS18B20, no display), built
with PlatformIO and the Arduino core for the ESP8266. It reads the temperature from a DS18B20 and runs **two
independent controls**: **relay 1 cools** and **relay 2 heats**, each with its own on/off temperatures. The state is
shown on the serial console and in the browser, and the settings are changed in the browser, on the serial console or
with the board's button.

Optionally, the same firmware brings the dashboard and the settings to the [ThingFace](https://thingface.com) cloud,
so the thermostat can be watched and adjusted from outside the local network: see [CLOUD.md](CLOUD.md).

## Wiring

The full pinout, including the boot pins, is in [`../hardware/firmware_pinout.md`](../hardware/firmware_pinout.md).

| Part | Connector | GPIO | In the firmware |
|---|---|---|---|
| DS18B20 | J3 (1 = GND, 2 = DQ, 3 = 3.3 V) | 5 | 4.7 kΩ pull-up on the board |
| Relay 1 | J4 (NO/COM/NC) | 13 | **cool**; turns on with a **high** level (`RELAY_ACTIVE_LOW = false`) |
| Relay 2 | J5 (NO/COM/NC) | 12 | **heat**; same |
| FLASH button | SW2 | 0 | adjustment and the Wi-Fi portal |
| ESP-12F blue LED | — | 2 | Wi-Fi status |

The board also has two dry-contact inputs (J6, GPIO14 and GPIO16). This firmware does not use them.

## How it works

Each relay has its own control, configured separately:

| Field | Cool (relay 1) | Heat (relay 2) |
|---|---|---|
| **enabled** | when disabled, the relay stays off | same |
| **turns on at / turns off at** (°C) | on at `>= on`, off at `<= off`; needs **on > off** | on at `<= on`, off at `>= off`; needs **on < off** |
| **minimum off time** (s) | time off before it may turn on again (protects a compressor or a motor), 0 to 3600 | same |
| **turn on if the sensor fails** | with no sensor reading, turn on (ticked) or off | same; both ticked is rejected when both are enabled |
| factory default | **disabled**, on at 28.0, off at 27.0, 60 s | **disabled**, on at 24.0, off at 25.0, 10 s |

- Between the two temperatures the relay stays as it is (hysteresis). Each pair: from -50 to 120 °C, 0.2 to 10 °C apart.
  (The DS18B20 is accurate to ±0.5 °C from -10 to 85 °C, and less accurate outside that.)
- **The two are never on together:** heating must turn off no higher than the temperature where cooling turns off
  (`heat.off_at <= cool.off_at`); a configuration that breaks this is rejected, and in the code a relay that is on
  also locks the other one out. The rule applies only with both enabled; enabling the second one checks it again, so a
  conflict cannot come in that way.
- **Turning off is immediate; turning on again respects the minimum off time**, counted from that relay's last
  turn-off and also from boot (after a short power cut, the compressor does not restart right away).
- **Sensor missing** (-127) or the power-on reading (exactly 85.0, when the last reading was not within 2 °C of it) three
  times in a row: the temperature is reported as a fault and each relay goes right away to its "turn on if the sensor
  fails" setting (from the factory, both turn off).
- The state of each relay is `disabled`, `on`, `off` or `waiting` (it wants to turn on, but the minimum off time or the
  other relay holds it).
- **Changing the settings:** in the browser (`/config`, below), on the serial console or with the button. Everything
  goes to flash 5 s after the last change and is restored at the next boot.

### Serial console (115200 baud)

`status`, `config`, `wifi`, `portal`, `cloud`, `help` and, for each control:

```
cool|heat on <C> | off <C> | enabled yes|no | minoff <s> | fail on|off
```

For example `cool on 28` or `heat enabled yes`. An invalid value is rejected and the console says why. Each command
changes one value and the result has to be valid by itself, so a large change (from 28 °C to -18 °C, say) takes several
steps here; the settings page sends all the values at once.

The console prints the state every 5 s and at every change, on a single line:

```
temperature=26.44 cool=off[28.0>27.0] heat=disabled[24.0<25.0] wifi=MyNetwork ip=192.168.1.50 rssi=-61 heap=42072 up=1825s
```

At boot it prints `reset reason: ...` (`Power On`, `External System` = the RESET button or the end of flashing,
`Hardware Watchdog`, `Software Watchdog`, `Exception`). After an exception or a watchdog reset, the state also carries
`reset_detail` (`exccause=.. epc1=0x.. excvaddr=0x..`): `epc1` can be decoded with `addr2line` and the `firmware.elf`
of the same build.

### FLASH button

On release:

- short press: the four temperatures go up by 0.5 °C;
- long press (≥ 0.8 s): the four go down by 0.5 °C;
- held for **5 s** (the blue LED lights up): opens the Wi-Fi portal, without touching the temperatures.

## Wi-Fi and the portal (WiFiManager)

- The network is kept in the ESP's flash. With no saved network the board opens the **portal** right away; with a
  saved network that stays unreachable for **90 s**, it opens the portal for **3 min** and then tries the network again
  (and so on). The portal can also be opened from the browser (`/config` → **Change Wi-Fi network**), with the
  `portal` serial command or by holding FLASH for 5 s.
- Without the network for **8 s**, the board tries it once more with no signal limit, once per boot. Versions 0.5.0 to 0.7.1 could save, with the
  network received through the cable, a limit above the real signal: such a board takes about 11 s to connect at every start. Sending
  the network again saves the right one. A board without the problem connects as before.
- **Through the cable, from the browser** (the `heatlatch-cloud` build): with the board on a USB-serial adapter, the
  ThingFace installer (or any page that speaks [Improv Serial](https://www.improv-wifi.com/serial/)) lists the networks,
  sends the chosen one and opens the pairing link. It shares the port with the serial console: a packet is told apart
  from what is typed, never becomes a command, and its password is never printed. If the network does not connect in
  20 s, the board goes back to the one it had, which stays in flash until the new one connects. The relays stay as they are during those seconds.
- **The portal password is one per board:** 12 letters and digits (no 0, o, 1, l, i), drawn by the hardware random
  generator on the first boot and kept in flash. The serial console prints it in the `wifi` command and when the portal
  opens, and `/config` shows it. Write it down (on the enclosure, for example): with the network down, the pages that
  show it are out of reach and only the serial console has it. A new one is drawn after an `--erase-all`, and on the
  way back from a version before 0.5.0 where some setting was changed.
- In the portal: connect a phone to the network **`heatlatch`**, with the board's password. The setup page opens by
  itself (or at `http://192.168.4.1/`). Pick your network (2.4 GHz only), type its password and save. While a phone is
  connected to it, the portal does not close on the timeout.
- The thermostat keeps controlling the relays with the portal open, pausing only for a few seconds while it tests the
  chosen network.
- **Blue LED:** fast blink = portal open; slow blink = searching for the network; off = connected; solid while FLASH is
  held = release to open the portal.
- The portal neither flashes firmware nor erases the network: WiFiManager always registers `/update`, `/u` (an update
  with no password), `/erase`, `/restart` and `/close`; the firmware registers the same routes first, answering 403.
- The network is only ever set in the portal or through the cable: no Wi-Fi credentials are compiled into the firmware, where anyone with
  the binary could read them.

The name of the portal's network is the constant `NETWORK_NAME` in [`src/main.cpp`](src/main.cpp).

## HTTP

On the network the board answers as **`heatlatch`** (`http://heatlatch.local/` through mDNS, or the DHCP address the
serial console prints), **with no password**: anyone on the local network can see the state and change the settings.
Keep it on a network you trust.

| Route | Response |
|---|---|
| `GET /` | the **dashboard**: the temperature with a sentence about what is happening ("Cooling down to 25.0 °C", "Waiting to cool"), the settings icon in the corner, and the ruler, with one lane per ENABLED control (its band and its two temperatures) and the current temperature marked across them; the relays (state, temperatures and, when there is something to explain, a note such as "Turns on in 95 s"); and the board (Wi-Fi, uptime, the IP, the last reset and free memory). With both controls disabled, a button to the settings takes the place of the relays; with the sensor failed, a warning comes first. Reloads every 5 s |
| `GET /config` | the **settings** page: the fields of both controls, with the same validation as the serial console, with a switch for each on/off choice (a disabled control shows only its own switch), and the **Change Wi-Fi network** button. It does not reload by itself, so as not to wipe what is being typed. A successful save goes back to the dashboard; a rejection stays here, with the reason at the top and the saved values back in the fields |
| `POST /settings` | both controls at once: `c_enabled`, `c_on`, `c_off`, `c_min_off`, `c_fail` (cool) and `h_*` (heat); an unticked checkbox is not sent; a decimal comma is accepted. Redirects to `/` when saved, or to `/config?r=<code>` with the reason |
| `POST /portal` | opens the Wi-Fi portal for 3 min. With the board on the network, the portal shows up **at the same address** (reload the page in a few seconds) and also on the `heatlatch` network |
| `GET /state` | the state as JSON (below) |

While the portal is open, port 80 belongs to it: the thermostat's pages are back when it closes.

### `GET /state`

```json
{
  "temperature": 26.44,
  "sensor": "ok",
  "sensor_errors": 0,
  "cool": {"enabled": true, "on_at": 28.0, "off_at": 27.0, "min_off_s": 60, "on_if_sensor_fails": false,
           "state": "off", "relay": false, "wait_s": 0},
  "heat": {"enabled": false, "on_at": 24.0, "off_at": 25.0, "min_off_s": 10, "on_if_sensor_fails": false,
           "state": "disabled", "relay": false, "wait_s": 0},
  "wifi_rssi": -61,
  "ip": "192.168.1.50",
  "uptime_s": 3600,
  "reset_reason": "Power On",
  "reset_detail": "",
  "heap": 42072
}
```

- `sensor_errors` counts the bad readings since the boot (there is one reading every 0.8 s). It should stay still: a
  number that grows points to the cable or the sensor.
- With no valid reading, `temperature` is `null` and `sensor` is `"reading"` (at boot) or `"fault"`.
- `state` is `disabled`, `on`, `off` or `waiting`; `relay` is what is on the pin.
- `wait_s`: seconds until the minimum off time allows the relay to turn on again (since its last turn-off or the
  boot); 0 with the relay on or the time already served.

Rejection codes (`/config?r=` and the cloud reply): `cool_range`, `cool_order`, `heat_range`, `heat_order`, `min_off`,
`overlap`, `both_on_fault`, `number` (some field is not a number) and, from the cloud only, `invalid` (the request is
not the expected object).

## Language

The pages are in **English** and **Portuguese**:

- the page served from the cloud follows the language of the ThingFace account of whoever opened it
  (`dev.user.locale`), and the browser's language when the account has none;
- the pages served by the board follow the language of the board's **owner** account in ThingFace, which the cloud
  sends to the board and the board keeps in flash; a board that has never had an owner (or a build without the cloud)
  follows the browser's `Accept-Language`.

Anything other than Portuguese is shown in English. The serial console is always in English. The texts live next to
the code that uses them: the `TR(english, portuguese)` macro in [`src/main.cpp`](src/main.cpp) and the `TEXT` table in
[`web/index.html`](web/index.html). **A change to the interface goes in both pages.**

## Look of the local pages

The pages the board serves use the ThingFace colors and pieces (the `--tf-*` variables and the `tf-*` classes of
`thingface-ui`), so they match the cloud page. The board cannot count on the internet, so it carries its own copy of
what it uses, in [`src/page_style.h`](src/page_style.h): no script, no external file, the system font, and the light
or dark theme of the system (`prefers-color-scheme`). The cloud page follows the theme chosen in ThingFace. The
product's name shows only in the browser tab.

The CSS, the icons and the fixed texts stay in flash (`PROGMEM`/`PSTR`) and each page (9 to 13 KB) is sent in chunks
of up to 1 KB (the `Page` class in `main.cpp`): the ESP8266 does not have the RAM to build a whole page at once. With no
script in the page, the ruler is calculated on the board. Text in flash can only be read through the
`_P` functions; a plain read is an exception on the ESP8266.

## Build, flash and test

```sh
python -m pip install --user platformio      # once
python -m platformio run                     # build
python -m platformio device monitor --port <port>
```

Flashing goes through **J2** on the board (1 = GND, 2 = RXD, 3 = TXD) with a **3.3 V** USB-serial adapter: the
adapter's TX to RXD, RX to TXD, GND to GND. The board is powered through J1 (5 V). J2 has no DTR/RTS, so:

1. hold **FLASH**, press and release **RESET**, release FLASH (flash mode);
2. `python -m platformio run -t upload --upload-port <port>`;
3. press **RESET** at the end to run the new firmware.

To avoid depending on the timing between entering flash mode and running the command, `esptool` can be left waiting
for the board:

```sh
python -m platformio pkg exec -p tool-esptoolpy -- esptool.py --chip esp8266 --port <port> \
  --baud 460800 --before no_reset --after no_reset --connect-attempts 0 \
  write_flash --flash_size 4MB 0x0 .pio/build/heatlatch/firmware.bin
```

With `--erase-all` before the `0x0`, the whole flash is erased: the saved network, the settings and the
portal password are gone (the board is back to the factory defaults, both controls disabled, draws another password and
opens the portal to join a Wi-Fi network). With the cloud build, it also has to be paired again.

Any FTDI, CH340 or CP2102 adapter works. Old or cloned **PL2303HXA** adapters show up on Windows, but recent Prolific
drivers refuse to open the port.

### Tests on a PC

The relay decision, the validation of the settings, the button and the language choice are in `src/control.h`,
`src/settings.h` and `src/i18n.h`, free of Arduino, and are tested on a PC with any C++17
compiler; the cloud page has its own tests, with Node.js (the last one also needs Chrome, Playwright for Python and a checkout of
`thingface-js`, for its simulator; it opens the page against a simulated board, in each of the two formats of the state):

```sh
cd tests
c++ -std=c++17 -I../src control_test.cpp -o control_test && ./control_test
c++ -std=c++17 -I../src settings_test.cpp -o settings_test && ./settings_test
node page_test.mjs
python page_contract.py <thingface-js> contract
python page_contract.py <thingface-js> json
```

## Source layout

| File | What it holds |
|---|---|
| `src/main.cpp` | pins, sensor, relays, button, Wi-Fi and portal, the local pages, the serial console |
| `src/page_style.h` | the style sheet and the icons of the local pages |
| `src/control.h` | the decision logic: hysteresis, validation, the interlock, the minimum off time |
| `src/settings.h` | the settings fields (form and cloud JSON) → a candidate configuration |
| `src/i18n.h` | the language choice |
| `src/portal_password.h` | the password of the Wi-Fi portal, one per board |
| `src/serial_packet.h` | tells Improv's packets from what is typed on the serial console |
| `src/cloud.cpp`, `src/cloud.h` | the ThingFace cloud: the state, settings requests, records, OTA |
| `contract/`, `src/heatlatch_contract.h` | the binary contract of the state, and the header made from it |
| `web/index.html` | the page served from the cloud |
| `cloud_pio.py` | the build step that packs the ThingFace library (the `heatlatch-cloud` env) |
| `onewire_iram.py` | the build step that puts the timing of the DS18B20 in IRAM |
| `tests/` | the tests that run on a PC |

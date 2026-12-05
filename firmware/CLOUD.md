# HeatLatch on the ThingFace cloud

The same firmware, with the dashboard and the settings also available **from outside the local network**: the board
opens an outbound WSS connection to the ThingFace cloud, the cloud serves the page on a subdomain behind a login and
only relays the messages between the page and the board. The local HTTP (`/`, `/config`, `/state`), the serial console
and the button stay as they are. Without the `heatlatch-cloud` env, none of this goes into the firmware.

## How it works

- **The page:** [`web/index.html`](web/index.html), a single page with the firmware's two screens (dashboard and
  settings), the same CSS, the same texts and the same ruler, plus the chart of the last hour. It uses the cloud's
  `devui.js` (`/_devui/v1.js`).
- **Where the page lives:** by default in the cloud (`custom_heatlatch_ui = cloud`): the page is published to the
  product with `devui publish` and the firmware carries no interface. With `custom_heatlatch_ui = firmware` the build
  embeds `web/` in the firmware (`devui_bundle.h`); a product that serves its interface from the cloud refuses a board
  that announces an embedded one.
- **When it starts:** the SDK starts the first time the board joins the network (not in `setup()`), outside the
  portal. If `DevUI.begin` is refused, it is tried again every 30 s. If the Wi-Fi drops, the SDK reconnects by itself.
- **The Wi-Fi portal does not go to the cloud.** When the portal opens (FLASH for 5 s, the serial console, the local
  `/config` or 90 s with no network), the SDK is stopped first (`cloud_pause`): the portal needs the memory and may
  block `loop()` for up to ~20 s while it tests a network. When the portal closes and the network is up, the SDK
  starts again. Meanwhile the cloud page shows the board as disconnected; the relays stay under control.
- **The loop:** the SDK runs by itself, in a recurrent function of the core (after each `loop()` and inside
  `delay()`/`yield()`). What belongs to the thermostat runs in `cloud_update()`, at the end of `loop()`, after the
  relays. The SDK's callbacks only copy the request or the event into small slots (2 requests of up to 384 B, 8
  events) and the loop handles them. A message that is not a request is counted and dropped in the callback, without
  taking a request's slot. The `cloud` serial command shows the state, the heap and the **longest interval between two
  `loop()`** since the last query (what the relays waited), plus the longest step of the cloud code itself.
- **Writing:** the cloud never writes the configuration directly. A request goes through `heatlatch_apply_settings`
  (`main.cpp`): `config_from_json` → `config_from_fields` (`src/settings.h`, the same function as `POST /settings`) →
  `config_apply` → `config_validate`.

## Messages (JSON as text, each well under 1 KB)

| Direction | When | Content |
|---|---|---|
| board → tabs | to a tab that opens (only to it); with a tab open, at every change of relay, sensor or configuration (at most once every 300 ms) and every 5 s; **with no tab open, nothing** | the same JSON as `GET /state`, flagged as state (`DEVUI_STATE`) |
| page → board | Save, as a request | `{"c_enabled":true,"c_on":"28.0","c_off":"27.0","c_min_off":"60","c_fail":false,"h_enabled":...}`: the fields of `POST /settings`, with the checkboxes as `true`/`false` and the numbers as the text typed (empty and garbage are rejected by the same rule; a decimal comma is accepted) |
| board → page | the reply to the request | `{"r":"ok"}` or a rejection code: `cool_range`, `cool_order`, `heat_range`, `heat_order`, `min_off`, `overlap`, `both_on_fault`, `number`; and `invalid` when the text is not the expected object |
| board → cloud | every 5 min, with the cloud online | one record in the product's `temperature` table (`dbInsert`, `device` scope) |
| page → cloud | on opening and every 5 min | the last hour of the `temperature` table (`dev.db`), for the chart |

A send refused by the SDK (queue full, quota) goes again in 1 s or at `TX_READY`, always with the current state. A
request from before a disconnection, or older than 10 s, gets no reply (the page has already reported a `TIMEOUT`). A
read-only account does not get the Save button.

## The `temperature` table

The board writes one record every 5 minutes while the cloud is online:

```json
{"value": 27.38, "time": {"$date": "2026-01-15T19:20:00Z"}, "heating": false, "cooling": true}
```

- Create a table named **`temperature`** in your product's database, with the fields `value` (number), `time` (date),
  `heating` and `cooling` (booleans), writable by the device (see the ThingFace SDK's database documentation).
- With no sensor reading, no clock (the SDK sets it from the server's time on connecting) or no cloud, that record is
  skipped. The SDK's offline queue is not used, to save RAM.
- The `cloud` serial command counts the records written and refused, and a refusal is printed on the console.
- The cloud page draws the chart of the last hour from this table: the temperature of the last 60 minutes, the value at
  each peak and valley, and the on/off temperatures of each enabled control as dashed lines. The local page has no
  chart: the board only inserts into the table and keeps no history.

## The connection alert

The top of the cloud page shows an **alert**, in amber, only when something is not right; with the board answering
through the cloud, there is nothing. The texts come from the `situation` function in the page's `<testable>` block,
checked by `tests/page_test.mjs`:

| State of `devui.js` | Alert | Summary, while there is no state from the board |
|---|---|---|
| `connecting` (the tab has not reached the cloud yet) | connecting… | Connecting to the cloud… |
| `online` with no state of this connection (the cloud says the board is connected; it has not answered yet) | board connected, waiting for its answer… | Board connected, waiting for its answer… |
| `online` with the state | nothing (or "no news from the board for N s" after 15 s) | the temperature's |
| `offline` (the board is out of the cloud) | board disconnected | The board is disconnected from the cloud. Waiting for it to come back… |
| `reconnecting` (the tab is without the cloud) | no connection to the cloud, trying again | No connection to the cloud, trying again… |
| `closed` | session closed (reason) | Session closed. |

The state kept by the cloud (`lastKnown`), or one from before the board or the tab dropped, fills the dashboard but
does not count as an answer: the board is still "waiting for its answer" until a new state arrives.

## What is not on the cloud page

- the Wi-Fi portal and changing the network (the page says how to do it on the local network);
- mDNS and the local HTTP, which stay on the local network only.

## Build

You need the ThingFace SDK (see [thingface.com](https://thingface.com)) and, to bind the board to a product, the
product's keys from the ThingFace portal.

```sh
cp platformio_local.ini.example platformio_local.ini     # then set the SDK path and your product's keys
python -m platformio run -e heatlatch-cloud
```

- `platformio.ini`: the `heatlatch-cloud` env extends `heatlatch` with `-D HEATLATCH_CLOUD`, `lib_ldf_mode = chain+`
  and the pre-script `cloud_pio.py`. `python -m platformio run` without `-e` still builds only `heatlatch`.
- `cloud_pio.py` writes to `.pio/cloud` (ignored by git): the ThingFace library packed from the SDK
  (`tools/pack_arduino.py`) and, with `custom_heatlatch_ui = firmware`, the page's `devui_bundle.h`
  (`tools/devui_pack.py --arduino`). `pack_arduino.py` needs `cmake` (on the PATH or in `CMAKE`).
- `platformio_local.ini` (not in git) holds what belongs to your machine and your product:

  | Option | Environment variable | What it is |
  |---|---|---|
  | `custom_thingface_sdk` | `THINGFACE_SDK` | the SDK checkout |
  | `custom_thingface_lib` | `THINGFACE_LIB` | an already packed library, instead of packing from the SDK |
  | `custom_thingface_project_key` | `THINGFACE_PROJECT_KEY` | the product's project key (`pk_...`); without it the board is a standalone device |
  | `custom_thingface_fw_key` | `THINGFACE_FW_KEY` | the product's firmware **public** key (64 hex digits, Product > Firmware > Firmware key); without it the firmware is built with no OTA and the build says so |
  | `custom_thingface_endpoint`, `custom_thingface_roots` | `THINGFACE_ENDPOINT`, `THINGFACE_ROOTS` | a test endpoint and its root certificates (PEM); they go together |
  | `custom_cloud_flags` | — | extra compiler flags for this machine only |

- **ThingFace SDK 1.13.0 or later.** The signed HELLO transcript is built in `DEVUI_CONN_TXBUF` (768 B here). An
  earlier SDK also needs `-D DEVUI_CONN_SCRATCH=768u`, and uses about 10 KB more RAM while online.
- **160 MHz** in the cloud env (`board_build.f_cpu = 160000000L`; `heatlatch` stays at 80 MHz). Opening each
  connection has one BearSSL call that cannot be split and holds `loop()` (the relays) for about 1 s at 160 MHz and 2 s
  at 80 MHz. The trade-off is the ESP's consumption and heat at 160 MHz against twice the wait on each reconnection.

At the first boot the board creates its key and prints the pairing code on the serial console; use it to claim the
board in the ThingFace portal.

## Publishing the interface

With `custom_heatlatch_ui = cloud`, publish `web/` to the product whenever it changes. Keep the publishing key outside
the repository and never pass it on the command line:

```sh
python -B <sdk>/tools/devui.py publish web --project-key <pk_...> --key-file <path to your publishing key> \
  --version <custom_heatlatch_version>
```

## Updates over the cloud (OTA)

- `DevUIOta` is compiled in when the build has the product's firmware public key (`custom_thingface_fw_key`).
- An offer is accepted at any time (downloading does not touch the relays); the restart waits for both relays to be
  off, for up to 2 hours (after that it restarts anyway). The boot already protects the compressor: the minimum off
  time counts from boot. The `cloud` serial command shows the version and the OTA phase.
- **The ESP8266 does not roll back to the previous image by itself:** every release must keep the cloud and `DevUIOta`
  working, otherwise only the cable fixes it (see "ESP8266" in the SDK's OTA documentation). A board that has never had
  an OTA-capable firmware gets its first one over the cable. After flashing over the cable, press RESET without FLASH
  (the updater refuses a board that was left in flash mode).
- **Publishing a release:** raise `custom_heatlatch_version`, build, keep the `.bin` and the `.elf` of the release (the
  `.elf` decodes the `epc1` of an exception with `addr2line`), then:

  ```sh
  python -B <sdk>/tools/devui.py firmware publish <firmware.bin> --chip esp8266 --version <X.Y.Z> ...
  python -B <sdk>/tools/devui.py firmware flash-pack --release <N> --part app:0x0 ...   # the package for flashing over the cable
  python -B <sdk>/tools/devui.py firmware rollout --release <N> --device <pilot device id> ...
  python -B <sdk>/tools/devui.py firmware rollout --release <N> --product ...
  ```

  On the ESP8266 a release goes to a pilot board first and to the whole product afterwards. See the SDK's CLI
  documentation for the remaining options.

## Memory and timing

Reference figures from a bench ESP8266EX (the heap and OTA figures with SDK 1.13.0, the cloud online and no tab open).
Free memory varies by about 1.5 KB from one moment to the next, so compare builds only by interleaving them:

| What | Measured |
|---|---|
| free heap, online | about 17 KB (largest block about 16 KB) |
| lowest free heap during an OTA download | about 9.7 KB |
| longest `loop()` interval when a connection opens | about 1.0 s at 160 MHz (the BearSSL call) |
| longest `loop()` interval online | 23 to 62 ms, with 1 or 4 tabs |
| longest `loop()` interval during an OTA download | 72 to 92 ms |
| a settings request, from the click to the reply | about 180 ms when valid (including the write to flash), about 70 ms when rejected |
| a tab opening, until its first state | 0.4 to 1.3 s |

Notes for whoever changes the code:

- On the local pages, every large text from flash must go out in pieces: with the cloud online there is no free block
  large enough for a whole page, and a growing `String` fails silently and drops part of it.
- With the portal open, **every access to the board's IP** (port 80, which belongs to WiFiManager) renews the portal's
  3-minute timeout: a monitor polling `/state` keeps it open, and the board out of the cloud.
- The language of the owner's account arrives with the `DEVUI_EV_PREFS` event; the firmware keeps it in its own flash
  record, so the local pages follow it with no cloud too (see "Language" in the README).

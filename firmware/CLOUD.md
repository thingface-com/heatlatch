# HeatLatch on the ThingFace cloud

The same firmware, with the dashboard and the settings also available **from outside the local network**: the board
opens an outbound WSS connection to the ThingFace cloud, the cloud serves the page on a subdomain behind a login and
only relays the messages between the page and the board. The local HTTP (`/`, `/config`, `/state`), the serial console
and the button stay as they are. Without the `heatlatch-cloud` env, none of this goes into the firmware.

## How it works

- **The page:** [`web/index.html`](web/index.html), a single page with the firmware's two screens (dashboard and
  settings), plus the chart of the last hour. It uses the cloud's `devui.js` (`/_devui/v1.js`) and ThingFace's look
  (see "The look").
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
- **The state** goes by a binary contract (the newest version in [`contract/`](contract)): the firmware fills a struct at every
  loop (`heatlatch_state_fill`, `main.cpp`) and the SDK sends only what changed. See "The contract".
- **Writing:** the cloud never writes the configuration directly. A request goes through `heatlatch_apply_settings`
  (`main.cpp`): `config_from_json` → `config_from_fields` (`src/settings.h`, the same function as `POST /settings`) →
  `config_apply` → `config_validate`.

## Messages (JSON as text, but for the state)

| Direction | When | Content |
|---|---|---|
| board → tabs | the whole state to a tab that opens and once a minute; a change of relay, sensor status or configuration right away, and of the rest every 5 s; with nothing changed, a sign of life every 10 s; **with no tab open, nothing** | the fields of `GET /state`, in binary, by the contract |
| page → board | Save, as a request | `{"c_enabled":true,"c_on":"28.0","c_off":"27.0","c_min_off":"60","c_fail":false,"h_enabled":...}`: the fields of `POST /settings`, with the checkboxes as `true`/`false` and the numbers as the text typed (empty and garbage are rejected by the same rule; a decimal comma is accepted) |
| board → page | the reply to the request | `{"r":"ok"}` or a rejection code: `cool_range`, `cool_order`, `heat_range`, `heat_order`, `min_off`, `overlap`, `both_on_fault`, `number`; and `invalid` when the text is not the expected object |
| board → cloud | every 5 min, with the cloud online | one record in the product's `temperature` table (`dbInsert`, `device` scope) |
| page → cloud | on opening and every 5 min | the last hour of the `temperature` table (`dev.db`), for the chart |

A request from before a disconnection, or older than 10 s, gets no reply (the page has already reported a `TIMEOUT`). A
read-only account sees the settings disabled, with a note, and does not get the Save button.

On the settings page, a rejection marks the field it is about and moves the focus to it; `invalid`, an unknown code or
no answer goes in the bar next to Save. The page does not check the rules by itself: the board decides.

## The contract

The newest file in `contract/` says which values the board sends, their types and their pace. A whole state takes at most 141 B
of values, against about 450 B of the JSON it replaced (0.5.0 and earlier). Two files are made from it:
`src/heatlatch_contract.h`, the struct the firmware fills, and `web/heatlatch_contract.js`, what the page reads it with.

- **The names are the ones of `GET /state`**, so the page handles both formats with the same code: the boards on 0.5.0 or
  earlier still send the JSON.
- **To change a field**, copy the newest file with the next `version` in its name and inside it, keep the old ones and generate again with
  all of them. A registered version never changes, and a page without the version of a board cannot read it. The build
  stops if the generated files are not the ones the contracts give.

  ```sh
  python -B <sdk>/tools/devui.py contract gen contract/*.json --c src/heatlatch_contract.h --js web/heatlatch_contract.js
  ```
- **Register the version** in the product before a firmware with it reaches the boards:

  ```sh
  python -B <sdk>/tools/devui.py contract push contract/heatlatch.v2.json --project-key <pk_...> --key-file <path to your publishing key>
  ```
- **The state the cloud keeps is the last whole one**, up to a minute old: a board that loses its power right after a change may show, on
  a reloaded page, the values from before it (with their time).
- **The history** (version 2, 0.7.0): `temperature`, `cool.relay` and `heat.relay`, one sample a minute, kept for 30 days.
  ThingFace's own *History* screen draws it; the product needs the history turned on.
  - **Who sees it:** the people of the owner's account and the guests invited as administrators. The other guests do not.
  - **On the way:** in packets of up to 5 minutes, or right away with the page open.
  - **Without the cloud:** 512 B of RAM hold 112 samples not yet confirmed, 1 h 52 min; past that, the oldest are lost. A power
    cut loses the ones in memory. The firmware hands the state to the SDK at every loop, with the Wi-Fi portal open too: that is what
    keeps the samples coming while the SDK is stopped.
- The chart of the page still comes from the `temperature` table, below.
- Webhooks and the event stream do not count as a tab open: with the page closed, the board sends no state.

## The `temperature` table

The board writes one record every 5 minutes while the cloud is online:

```json
{"value": 27.38, "time": {"$date": "2026-01-15T19:20:00Z"}, "heating": false, "cooling": true}
```

- Your product has to declare the **`temperature`** table: [`tables.json`](tables.json) has it. The push replaces the
  whole list, and a table left out is removed with its records: if the product already has other tables, start from
  `tables get` and add this one.

  ```sh
  python -B <sdk>/tools/devui.py tables push tables.json --project-key <pk_...> --key-file <path to your publishing key>
  ```
- With no sensor reading, no clock (the SDK sets it from the server's time on connecting) or no cloud, that record is
  skipped. The SDK's offline queue is not used, to save RAM.
- The `cloud` serial command counts the records written and refused, and a refusal is printed on the console.
- The cloud page draws the chart of the last hour from this table: the temperature of the last 60 minutes, the value at
  the pointer, the finger or the arrow keys, and the band of each enabled control between its on and off temperatures.
  After the last reading, with the board disconnected or the sensor failing, the rest of the hour is shown as no data.
  The local page has no chart: the board only inserts into the table and keeps no history.

## The look

The page follows [ThingFace's appearance guide](https://github.com/thingface-com/thingface-sdk/blob/main/docs/en/aparencia.md):

- **The CSS comes from the cloud**, not from the firmware: three links in the `<head>` to
  `/_devui/lib/thingface-ui@1/` (`thingface-fonts.css`, `thingface-tokens.css`, `thingface-ui.css`). `@1` is the newest
  version 1, so an adjustment of a color arrives without publishing the page again.
- **Those files exist only on a page served by the cloud.** With `custom_heatlatch_ui = firmware` the links still work:
  the page travels inside the firmware, but it is the cloud that serves it. The board's own pages (`/`, `/config`) are
  another interface, in `src/main.cpp`, and do not use the links. If the files fail to load, the page is plain, but it
  can be read and used.
- **Colors:** only the `--tf-*` variables; no color is written by hand (`tests/page_test.mjs` checks it). The page's own
  CSS (`hl-*`) has only what `thingface-ui` lacks: the large number, the chart, the ruler and the Save bar.
- **Typeface:** IBM Plex Sans, in up to 3 weights of 22 to 25 KB each, which the browser may download again each time the
  page opens. To use the system's typeface instead, remove the `thingface-fonts.css` link.
- **Theme:** the one chosen in ThingFace: from the `#theme=` of the address before the first paint, then live through
  `dev.on('user')`. With neither, the system's.
- **Language, dates and times:** the account's language and time zone (`dev.user.locale`, `dev.user.timeZone`), live too.
  Changing them does not touch what is being typed.

## What the page shows in each state

The page has no product name and no online/offline badge: ThingFace's own bar shows both. The logic is in the
`situation` and `blocked` functions of the page's `<testable>` block, checked by `tests/page_test.mjs`:

| State | Dashboard | Settings |
|---|---|---|
| `online`, with a state from up to 15 s ago | the reading, live | enabled |
| `online`, with no new state for more than 15 s | the last known state | enabled |
| `offline` (the board is out of the cloud) | the last known state, with no alert | disabled, with the reason next to Save |
| `reconnecting` (this tab is without the cloud) | a note, and the last known state | disabled, with the reason |
| `closed` | a note with the reason, and the last known state | disabled, with the reason |
| `connecting`, or `online` before the board's first answer | the last known state, if the cloud kept one; otherwise a sentence in the place of the temperature, which after 15 s says that the board is not answering | disabled, with the reason |

- **The last known state** is the number dimmed, "Last reading, 20 min ago" (or the day and time, from yesterday
  back), the relays under "Last known state" and the part of the chart with no data.
- **Reloading the page with the board off** shows the last known state only if the cloud keeps it: turn on *Keep the last
  state* in the product's settings. A board that has just lost its power stays `online` until the cloud misses it.
- **Alerts:** a red one when the sensor fails ("No sensor reading"), with the time of the last good reading, and a green
  one for 10 s after saving ("Settings saved.").
- The state kept by the cloud (`lastKnown`), or one from before the board or the tab dropped, does not count as an
  answer: the settings stay disabled until a new state arrives, so nobody saves over values that may be old.

## What is not on the cloud page

- the Wi-Fi portal and changing the network (the page says how to do it on the local network);
- mDNS and the local HTTP, which stay on the local network only.

## Build

You need the [ThingFace SDK](https://github.com/thingface-com/thingface-sdk), version 1.32.2, and, to bind the board to
a product, the product's keys from the ThingFace portal.

```sh
git clone --branch v1.32.2 https://github.com/thingface-com/thingface-sdk.git     # anywhere on your machine
cp platformio_local.ini.example platformio_local.ini     # then set the SDK path and your product's keys
python -m platformio run -e heatlatch-cloud
```

To flash it, put the board in flash mode (hold FLASH, press and release RESET, release FLASH), run the line below and
press RESET at the end. Without `-e heatlatch-cloud`, the upload takes the build with no cloud; with `esptool`, as in the
[README](README.md#build-flash-and-test), the file is `.pio/build/heatlatch-cloud/firmware.bin`.

```sh
python -m platformio run -e heatlatch-cloud -t upload --upload-port <port>
```

- `platformio.ini`: the `heatlatch-cloud` env extends `heatlatch` with `-D HEATLATCH_CLOUD`, `lib_ldf_mode = chain+`
  and the pre-script `cloud_pio.py`. `python -m platformio run` without `-e` still builds only `heatlatch`.
- `cloud_pio.py` writes to `.pio/cloud` (ignored by git): the ThingFace library packed from the SDK
  (`tools/pack_arduino.py`) and, with `custom_heatlatch_ui = firmware`, the page's `devui_bundle.h`
  (`tools/devui_pack.py --arduino`). Use a git clone of the SDK, not a source
  archive: the library's build date comes from the commit. `cmake` is optional.
- `platformio_local.ini` (not in git) holds what belongs to your machine and your product:

  | Option | Environment variable | What it is |
  |---|---|---|
  | `custom_thingface_sdk` | `THINGFACE_SDK` | the SDK checkout |
  | `custom_thingface_lib` | `THINGFACE_LIB` | an already packed library, instead of packing from the SDK |
  | `custom_thingface_project_key` | `THINGFACE_PROJECT_KEY` | the product's project key (`pk_...`); without it the board is a standalone device |
  | `custom_thingface_fw_key` | `THINGFACE_FW_KEY` | the product's firmware **public** key (64 hex digits, Product > Firmware > Firmware key); without it the firmware is built with no OTA and the build says so |
  | `custom_thingface_endpoint`, `custom_thingface_roots` | `THINGFACE_ENDPOINT`, `THINGFACE_ROOTS` | a test endpoint and its root certificates (PEM); they go together |
  | `custom_cloud_flags` | — | extra compiler flags for this machine only |

- **ThingFace SDK 1.32.2** is the version this firmware is built with. 1.32.0 is the first with the binary contract; 1.32.1 applies the
  owner's time zone outside the sketch's `yield()`, where it could run out of stack; 1.32.2 keeps the time zone and the language
  in flash.
- **The SDK's buffers:** `DEVUI_CONN_TXQ` is 512 B, for messages of up to 502 B (the contract asks for 166 B, and the record of the
  `temperature` table takes under 300 B). `DEVUI_CONN_TXBUF` is 768 B: it also holds the signed HELLO transcript, at most 444 B in
  this firmware (521 B with the interface embedded).
- **Keep the same project key on a paired board.** The SDK remembers the project key in the board's flash (the first
  boot with this SDK only stores it). A firmware flashed later with another key, or with none, makes the board leave its
  ThingFace account, restart and come back with a new identity, to be paired again.
- **160 MHz** in the cloud env (`board_build.f_cpu = 160000000L`; `heatlatch` stays at 80 MHz). Opening each
  connection has one BearSSL call that cannot be split and holds `loop()` (the relays) for about 1 s at 160 MHz and 2 s
  at 80 MHz. The trade-off is the ESP's consumption and heat at 160 MHz against twice the wait on each reconnection.

### Pairing the board

The first time the board reaches the cloud, right after it joins the Wi-Fi network, it creates its key and prints a
pairing code and a link on the serial console, valid for 10 minutes. Open the link, or type the code in ThingFace, to
claim the board.

With the board on a USB-serial adapter, the ThingFace installer does it all from the browser: it gives the board the
Wi-Fi and opens the pairing link (Improv Serial, see "Wi-Fi and the portal" in the [README](README.md)).

### Trying it without a product

Without `custom_thingface_project_key` and `custom_thingface_fw_key` the board is a standalone device: no product, no
updates over the cloud. Set `custom_heatlatch_ui = firmware` as well, so that the page travels in the firmware. It is a
way to try a change to the page on a bench board without publishing it to the boards of a product.

The cloud asks the board for an embedded page when the board connects. Right after pairing, ThingFace may still say that
the device has not sent an interface: restart the board and it is sent on the new connection.

## Publishing the interface

With `custom_heatlatch_ui = cloud`, publish `web/` to the product whenever it changes. Keep the publishing key outside
the repository and never pass it on the command line:

```sh
python -B <sdk>/tools/devui.py publish web --project-key <pk_...> --key-file <path to your publishing key> \
  --version <custom_heatlatch_version>
```

The page and the firmware have to speak the same protocol. When a new page needs a new firmware, publish it with
`--min-firmware <X.Y.Z>`: the boards on an older firmware keep the page they had and get the new one as they update.
(The option came after the SDK 1.30.0.)

## Updates over the cloud (OTA)

- `DevUIOta` is compiled in when the build has the product's firmware public key (`custom_thingface_fw_key`).
- While a release downloads, for about a minute, and the cloud is online, the board does not serve its local pages (`/`, `/config`, `/state`):
  serving them during the download could freeze the board until its watchdog reset it.
- An offer is accepted at any time (downloading does not touch the relays); the restart waits for both relays to be
  off, for up to 2 hours (after that it restarts anyway). The boot already protects the compressor: the minimum off
  time counts from boot. A change of the settings still waiting to be saved is saved before the restart. The `cloud`
  serial command shows the version and the OTA phase.
- **The ESP8266 does not roll back to the previous image by itself:** every release must keep the cloud and `DevUIOta`
  working, otherwise only the cable fixes it (see "ESP8266" in the SDK's OTA documentation). A board that has never had
  an OTA-capable firmware gets its first one over the cable. After flashing over the cable, press RESET without FLASH
  (the updater refuses a board that was left in flash mode).
- **Publishing a release:** step by step, from the bench to the community, in [RELEASING.md](RELEASING.md).

## Memory and timing

Figures from a bench ESP8266EX, with no sensor and no relays. Free memory varies by about 1.5 KB from one moment to the
next, so compare builds only by interleaving them.

With **0.4.1 and SDK 1.30.0**, the page embedded and no OTA (a build with OTA has about 2.8 KB less free):

| What | Measured |
|---|---|
| free heap, online with no tab open | 17 to 19.5 KB (largest block 18 KB) |
| lowest free heap seen, while pairing | 12.3 KB |
| from the restart to the cloud, with the network saved | about 5 s |
| longest `loop()` interval, the connection included | 786 ms |
| a local page (10 to 13 KB), with the cloud online | 0.1 to 0.3 s |

With **0.5.0** (OTA on, the page in the cloud), on the bench and on a board with a sensor:

| What | Measured |
|---|---|
| free heap, online | 15 to 16.5 KB (on the bench, 16.1 to 16.5 KB, with the largest block 15.8 to 16.2 KB) |
| an update over the cloud, from the offer to the new version running | 75 to 85 s |
| a wrong Wi-Fi password over the cable, until the board is back on its network | 27 s |
| bad readings of the DS18B20 | none in 71 min (one reading every 0.8 s) |

With **0.6.0** (the contract, SDK 1.32.0) against 0.5.0, on the same bench board, with a simulated sensor:

| What | 0.6.0 | 0.5.0 |
|---|---|---|
| free heap, online with no tab | 16.1 to 16.6 KB (largest block 15.6 to 15.8 KB) | 16.3 to 16.9 KB (15.5 to 16.2 KB) |
| free heap with the page open | 16.0 to 16.2 KB with 1 tab, 16.2 KB with 4 (largest block 13.4 to 16.0 KB) | 15.9 to 16.2 KB with 1 tab (14.4 to 14.8 KB) |
| lowest free heap while a connection opens | 6.6 to 7.4 KB | 6.7 to 7.5 KB |
| the same, right after an update with `GET /state` requested without a pause | 6.0 KB | 6.2 KB |
| Wi-Fi out for 8 s | back by itself, 4 of 4 | 3 of 3 |
| an update over the cloud, from the offer to the page live again | 38 to 40 s | 41 s (back from 0.6.0) |

With **0.7.0** (the history) against 0.6.1, SDK 1.32.1, three updates of each in turns, with the page open and `GET /state` requested without a
pause, the worst case known:

| What | 0.7.0 | 0.6.1 |
|---|---|---|
| lowest free heap since the boot | 5.1, 5.5 and 5.6 KB | 7.2, 4.9 and 7.3 KB |
| free heap with the page open | 15.6 to 15.7 KB | 14.6 to 16.0 KB |
| lowest free stack, of 4 KB | 1.3 to 1.4 KB | 1.4 KB |

Without the network for 18 min, 0.7.0 delivered every sample afterwards, one a minute: 21 of 21 since the boot.

With **0.7.2** against 0.7.1, both with SDK 1.32.2, measured in the same way:

| What | 0.7.2 | 0.7.1 |
|---|---|---|
| lowest free heap since the boot | 4.5, 4.5 and 5.5 KB | 4.6, 4.6 and 5.5 KB |
| lowest free stack, of 4 KB | 1.4 KB | 1.4 KB |
| Wi-Fi back after a reset | 0.6 s; 11.3 s with a wrong signal limit in flash | 0.6 s; never with a wrong limit |

Both are under the 5,000 B that [RELEASING.md](RELEASING.md#3-on-a-bench-board) asks for, with no restart seen in the six updates: win some memory back before
adding anything that uses more of it. Without the network for 18 min, 0.7.2 delivered 20 samples of 20.

With **SDK 1.13.0 or earlier**, not measured again since:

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

- **The stack is 4 KB, and the SDK runs on top of yours.** While a local page is being sent, the core's `yield()` runs the SDK over
  whatever the handler has on the stack. `GET /state` kept 992 B there and the board reset (fixed in 0.6.1). Keep large texts out
  of the stack in anything that sends or waits; `-fstack-usage` lists each function, and the `cloud` serial command shows
  the lowest free stack since the boot.
- `WiFi.disconnect()` erases the saved network from flash. To only drop the connection, `wifi_station_disconnect()`.
- On the local pages, every large text from flash must go out in pieces: with the cloud online there is no free block
  large enough for a whole page, and a growing `String` fails silently and drops part of it.
- With the portal open, **every access to the board's IP** (port 80, which belongs to WiFiManager) renews the portal's
  3-minute timeout: a monitor polling `/state` keeps it open, and the board out of the cloud.
- The language of the owner's account arrives with the `DEVUI_EV_PREFS` event; the firmware keeps it in its own flash
  record, so the local pages follow it with no cloud too (see "Language" in the README).

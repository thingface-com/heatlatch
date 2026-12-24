# HeatLatch

An open, general-purpose thermostat, from -50 to 120 °C: an ESP8266 board with a DS18B20 temperature sensor and two
relays, one that **cools** and one that **heats**, each with its own on/off temperatures. It is configured from a browser, on the local network
or, optionally, from anywhere through the [ThingFace](https://thingface.com) cloud.

- Two independent controls with hysteresis, a minimum off time (to protect a compressor or a motor) and an interlock:
  the two relays are never on together.
- A defined behaviour when the sensor fails, per relay.
- A dashboard and a settings page served by the board itself, in English and Portuguese, with no internet needed.
- Wi-Fi setup from a phone through a captive portal or, in the cloud build, from a browser through the USB-serial
  adapter.
- Optional ThingFace cloud: the same dashboard from outside the network, a chart of the last hour, firmware updates
  over the air.
- A single-sided board made to be fabricated at home, and a 3D-printable enclosure.

## What is in this repository

| Folder | Contents |
|---|---|
| [`firmware/`](firmware/README.md) | the firmware (PlatformIO, Arduino core for the ESP8266), the page served from the cloud and the tests. The cloud part is described in [`firmware/CLOUD.md`](firmware/CLOUD.md), and how a version is released in [`firmware/RELEASING.md`](firmware/RELEASING.md) |
| [`hardware/`](hardware/README.md) | the board (KiCad), the fabrication files and the 3D-printable enclosure |

## Install from the browser

With a board at hand and a USB-serial adapter, there is nothing to build: open
[HeatLatch in the ThingFace community](https://app.thingface.com/comunidade/n6yuk2pdbv5yu6iqhvlhrvfavi) in Chrome or
Edge on a computer, sign in and press **Install**. It erases the board, flashes the cloud version, asks for the Wi-Fi and
pairs the board with your account.

The HeatLatch board has no automatic reset (its J2 has only GND, RX and TX;
[wiring](firmware/README.md#build-flash-and-test)), so two steps are by hand:

1. before connecting, enter flash mode: hold **FLASH**, press and release **RESET**, release FLASH;
2. when the page says that the firmware was flashed, press **RESET** alone, so that the board starts and the page can ask
   for the Wi-Fi. If it says that the board did not answer, press RESET and then **Try again**.

## Quick start

To build it yourself:

1. Build the board: [`hardware/README.md`](hardware/README.md).
2. Build and flash the firmware: [`firmware/README.md`](firmware/README.md).

   ```sh
   cd firmware
   python -m platformio run
   python -m platformio run -t upload --upload-port <port>
   ```

3. Open the serial console, `python -m platformio device monitor --port <port>`, and type `wifi` and Enter: it shows the
   password of the board's own `heatlatch` network, different on each board. Connect a phone to that network, pick yours, and open `http://heatlatch.local/` to enable and adjust the two controls.

To use it from outside your network too, build the `heatlatch-cloud` env and pair the board:
[`firmware/CLOUD.md`](firmware/CLOUD.md). Any ESP8266 module with 4 MB of flash is enough to try the firmware, with no
sensor and no relays: it reports a sensor failure and both controls start disabled.

What changed in each version is in [`CHANGELOG.md`](CHANGELOG.md).

## Safety

The relays on this board can switch mains voltage. Mains wiring can kill and can start fires: if you are not qualified
to work on it, have someone who is do it. Use this project at your own risk: it comes with no warranty (see the
license), and a thermostat that fails must not be the only thing standing between your installation and damage.

## License

[MIT](LICENSE). The style sheet of the local pages, [`firmware/src/page_style.h`](firmware/src/page_style.h), carries parts
of ThingFace's `thingface-ui`, under the [Apache License 2.0](LICENSES/Apache-2.0.txt).

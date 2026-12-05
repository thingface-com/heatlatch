# HeatLatch board pinout for the firmware

The source is `board/circuit.py`.

Module: ESP-12F (ESP8266, 4 MB). In PlatformIO, `board = esp12e` or `nodemcuv2` (the `D*` names below are the
NodeMCU ones; in the firmware, prefer the GPIO number).

## Pins in use

| Function | GPIO | NodeMCU | ESP-12F pad | Mode in the firmware | Level |
|---|---|---|---|---|---|
| DS18B20 (DQ) | 5 | D1 | 20 | OneWire | 4.7 kΩ pull-up on the board; sensor powered from 3.3 V (not parasitic) |
| Relay 1 (J4): cool | 13 | D7 | 7 | `OUTPUT` | **HIGH = on** (MMBT2222A NPN, base through 1 kΩ, 10 kΩ pull-down) |
| Relay 2 (J5): heat | 12 | D6 | 6 | `OUTPUT` | **HIGH = on** (likewise) |
| Input 1 (J6 pins 1-2) | 14 | D5 | 5 | `INPUT` | open switch = HIGH, closed = LOW |
| Input 2 (J6 pins 3-4) | 16 | D0 | 4 | `INPUT` | likewise; **no interrupt and no internal pull-up**: poll it |
| FLASH button (SW2) | 0 | D3 | 18 | `INPUT` or `INPUT_PULLUP` | pressed = LOW (10 kΩ pull-up on the board) |
| Serial (J2) | 1 TX / 3 RX | TX / RX | 22 / 21 | `Serial` | J2: 1 = GND, 2 = RXD, 3 = TXD (3.3 V adapter) |

- **Relays:** active high. At boot both GPIOs are inputs and the 10 kΩ pull-down keeps the relay off until
  `pinMode(..., OUTPUT)`. Write `LOW` before `pinMode` so there is no pulse.
- **Inputs:** the board already has a 10 kΩ pull-up to 3.3 V, 100 nF to GND (a ~1 ms filter) and 1 kΩ in series
  to the GPIO. Use a plain `INPUT` (GPIO16 only has `INPUT_PULLDOWN_16`, which must **not** be used here). A
  software debounce of 20 to 50 ms is enough. Dry contacts only.
- **FLASH button:** it is also the boot pin: holding it during reset enters flash mode. In the firmware, use it
  only after boot.
- **RESET (SW1):** goes to the module's RST; it does not go through a GPIO.

## Boot pins (do not use as I/O)

| GPIO | On the board | Notes |
|---|---|---|
| 0 | 10 kΩ pull-up (R4) + FLASH button | HIGH at boot = run the firmware |
| 2 | 10 kΩ pull-up (R5) | must be HIGH at boot. On the ESP-12F it is also the module's blue LED (lit when LOW); it can be used as a status LED after boot |
| 15 | 10 kΩ pull-down (R6) | must be LOW at boot |
| EN / RST | 10 kΩ pull-up + 1 µF / 100 nF | power-on delay (~10 ms / ~1 ms) |

## Not connected

- **GPIO4** and the **ADC (A0)**: free, but with no track or pad on the board (only by soldering a wire to the
  module).
- GPIO6 to 11 (CS0, MISO, MOSI, SCLK, GPIO9, GPIO10): internal flash, never use them.

## What the board does not have

- **No I2C display.** GPIO12 and GPIO14, the usual I2C pins on ESP8266 relay boards with an OLED, are **relay 2**
  and **input 1** here: do not start `Wire` or scan the I2C bus on this board (it would toggle GPIO12 and relay 2
  would chatter).
- No USB: flash through J2 with a 3.3 V USB-serial adapter (adapter TX → RXD, RX → TXD), with the board powered
  from J1 (5 V). Flash mode: hold FLASH, press and release RESET, release FLASH.
- The relay LEDs (D3 and D5) light up in hardware together with the coil; the power LED (D1) is wired straight to
  3.3 V. None of them goes through a GPIO.

## Constants for the firmware

```cpp
// --- HeatLatch board pins (hardware/) ---
static const uint8_t SENSOR_PIN     = 5;   // D1, DS18B20; 4.7k pull-up on the board
static const uint8_t RELAY1_PIN     = 13;  // D7, J4: cool
static const uint8_t RELAY2_PIN     = 12;  // D6, J5: heat
static const uint8_t INPUT1_PIN     = 14;  // D5, J6 pins 1-2; closed = LOW
static const uint8_t INPUT2_PIN     = 16;  // D0, J6 pins 3-4; closed = LOW; no interrupt
static const uint8_t BUTTON_PIN     = 0;   // FLASH; pressed = LOW
static const uint8_t MODULE_LED_PIN = 2;   // blue LED of the ESP-12F, lit when LOW (boot pin)
static const bool RELAY_ACTIVE_LOW  = false;  // NPN: HIGH switches the relay on
```

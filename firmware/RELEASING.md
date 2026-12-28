# Releasing a version

For whoever maintains a ThingFace product with this firmware. Two things make it worth following every step:

- **The ESP8266 has no automatic rollback.** A release that starts but does not reach the cloud can only be fixed with a
  cable, on every board that took it.
- **With the product open to the community, a rollout to the product reaches other people's boards**, and their owners can only
  put it off.

`devui` below is `python -B <sdk>/tools/devui.py`, `pk_...` is the product's project key and `KEY` is a file with a
publishing key (console: product, *Publish keys*), never in the repository.

## What needs what

| Change | How it reaches the boards |
|---|---|
| the cloud page (`web/`) | `devui publish web`: every board gets it at once, whatever its firmware |
| the pages the board serves (`src/main.cpp`, `src/page_style.h`) and everything else in `src/` | a new release of the firmware |
| the contract of the state (`contract/`) | `devui contract push`, then the page, then the firmware ([CLOUD.md](CLOUD.md#the-contract)) |
| the `temperature` table (`tables.json`) | `devui tables push` ([CLOUD.md](CLOUD.md#the-temperature-table)) |

A text or a screen that exists in both interfaces has to be changed in both.

## 1. Before the build

1. Raise `custom_heatlatch_version` in `platformio.ini` and write the [changelog](../CHANGELOG.md).
2. Run the tests ([README](README.md#tests-on-a-pc)).
3. Build both envs, `heatlatch` and `heatlatch-cloud`. The second must say `OTA on`; without the product's keys in
   `platformio_local.ini`, it makes a paired board leave its account ([CLOUD.md](CLOUD.md#build)).

Keep, in every release: the cloud connection, `DevUIOta`, and the records in flash with their markers (`src/main.cpp`), or
the installed boards lose their settings.

## 2. Look inside the binary

- Search the `.bin` for your own Wi-Fi name and password: it must have neither. Releases from before this repository had
  both, which is why the firmware no longer takes a network from the build.
- `OneWire::reset`, `read_bit` and `write_bit` must be in IRAM (addresses `0x401.....`). In the flash (`0x402.....`), the
  sensor fails now and then, depending on where each build puts the code:

  ```sh
  ~/.platformio/packages/toolchain-xtensa/bin/xtensa-lx106-elf-nm -C .pio/build/heatlatch-cloud/firmware.elf | grep OneWire::
  ```

- Keep the `.bin` and the `.elf` of each release: the `.elf` turns the address of a crash into a line (`xtensa-lx106-elf-addr2line`,
  in the same folder).

## 3. On a bench board

- [ ] a board with the previous version, flashed over **without erasing**: the same device, owner, settings, Wi-Fi and
      portal password;
- [ ] `wifi`, `cloud` and `status` on the serial console: online, with free memory close to the previous version's;
- [ ] Wi-Fi through the cable: the right password connects; a wrong one goes back to the network it had, without opening the
      portal; a reset in the middle keeps the network it had;
- [ ] the portal, opened from `/config`: `/update`, `/u`, `/erase`, `/restart` and `/close` answer 403;
- [ ] saving on the cloud page: accepted, and rejected with the field marked;
- [ ] the update from the previous version (step 5), then again with `GET /state` requested without a pause: one restart
      only, the update's own;
- [ ] with a sensor connected: `sensor_errors` in `GET /state` stays at 0 for some minutes;
- [ ] with the relays connected: each one turns on and off at its temperatures, and never both at once.

## 4. Publish

```sh
devui publish web --project-key pk_... --key-file KEY --version X.Y.Z
devui firmware publish .pio/build/heatlatch-cloud/firmware.bin --chip esp8266 --version X.Y.Z --notes-file notes.txt --project-key pk_... --key-file KEY
devui firmware flash-pack --release N --part app:0x0 --project-key pk_... --key-file KEY
```

- With a new version of the contract, `devui contract push` comes before all of them.
- The first line only when `web/` changed. The page has to work with the versions still installed; when it cannot, publish
  it with `--min-firmware` ([CLOUD.md](CLOUD.md#publishing-the-interface)).
- The second creates release `N`. It installs nothing.
- The third lets a browser flash it over the cable. The community installation needs it.

## 5. Roll out

A pilot board first, always; the product after it:

```sh
devui firmware rollout --release N --device <device id> --project-key pk_... --key-file KEY
devui firmware status --project-key pk_... --key-file KEY
devui firmware rollout --release N --product --project-key pk_... --key-file KEY
```

- The board must end as `applied`. It takes about 80 s; with a relay on, the restart waits for it to turn off, for up to
  2 hours.
- The rollout to the product, once completed, makes the release the **current** one: a board that connects later gets it.
- Without `--no-phases`, the rollout goes in phases. Use the phases when there are other people's boards.

## 6. The community project

In the product's *Community* tab of the console, which asks for the second factor:

- **Install release:** it is chosen by hand. A new release does not become it by itself, so new installations keep the
  old one until you change it.
- **Public card:** in English and Portuguese. Review *How to set up the Wi-Fi* when that changes.
- **Test it as a visitor would:** open the page of the project, install over the cable on a bench board (it erases the
  whole board), give it the Wi-Fi in the browser and pair it.

If the installer says that the board did not enter flash mode, reload the page before touching the board: a tab left open
since before an update of ThingFace shows that message too.

## Deleting a release

Console, *Firmware* tab, menu of the release, *Delete release*: its files leave the cloud for good and its record stays in
the history. It is refused for the current release, the install one, one in an open rollout and one that a board still
uses. It does not reach what was already downloaded: if a release carried a secret, change the secret.

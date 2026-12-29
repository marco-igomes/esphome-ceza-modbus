# Ceza pellet stove controller for ESPHome: stoves, inserts and hydro stoves, local control over Modbus

[![CI](https://github.com/marco-igomes/esphome-ceza-modbus/actions/workflows/ci.yml/badge.svg)](https://github.com/marco-igomes/esphome-ceza-modbus/actions/workflows/ci.yml)
[![Checks](https://github.com/marco-igomes/esphome-ceza-modbus/actions/workflows/checks.yml/badge.svg)](https://github.com/marco-igomes/esphome-ceza-modbus/actions/workflows/checks.yml)
[![ESPHome 2026.11.3 or newer](https://img.shields.io/badge/ESPHome-2026.11.3%2B-000000?logo=esphome)](https://esphome.io/)
[![ESP32, ESP-IDF](https://img.shields.io/badge/board-ESP32%2C%20ESP--IDF-3a72b0)](docs/wiring.md)
[![Local only, no cloud](https://img.shields.io/badge/cloud-none-3a72b0)](docs/safety.md)
[![License: PolyForm Noncommercial 1.0.0](https://img.shields.io/badge/license-PolyForm%20Noncommercial%201.0.0-lightgrey)](LICENSE)

This is ESPHome firmware for pellet appliances that have a Ceza controller. That means pellet stoves, fireplace
inserts and hydro (water) stoves. In this project, "stove" stands for any of them.

An ESP32 board plugs into the stove's controller and talks to it over Modbus RTU. That is the wired protocol the
controller speaks.

The board then shows the stove to any ESPHome client. You get readings, controls and a thermostat. Clients include
Home Assistant and any app or tool that uses ESPHome's native API.

Everything runs on your own network, with no cloud. The ESP32 board replaces the Ceza Wi-Fi board and the "My Stove
Remote" app.

```
any ESPHome client
(Home Assistant, native API apps)
        │
        │  Wi-Fi, native API
        ▼
ESP32 board
        │
        │  Modbus RTU, 5 V
        ▼
stove controller (Ceza)
```

> **Warning.** This firmware sends commands to a heating appliance that burns fuel. It is an independent project.
> It is not made or endorsed by Ceza or any stove maker. It was measured on one stove only. Use it at your own
> risk. Keep the stove's own safety devices working. Read [Safety](docs/safety.md) first.

## Which stoves

This firmware fits stoves whose controller board is made by Ceza s.r.l. The board is marked CEZA. Such a stove
often has a Ceza Wi-Fi board and uses the "My Stove Remote" app.

The Ceza controller is one board for several kinds of appliance, air and hydro. This firmware was measured on an
air pellet insert. Hydro stoves use the same codes, but they were not tested. See
[What was measured](docs/measured.md#not-tested) for what that means.

Some brands that use a Ceza controller:

- Solzaima
- Red Pod
- Stanley (SOLIS pellet stoves)

This project is not made, endorsed or supported by Ceza, Solzaima, Red Pod or Stanley. Their names are trademarks
of their owners. They appear here only so you can tell whether your stove may fit.

To check your stove, look for CEZA on the controller board. You can also look for it on the Wi-Fi board and in its
app. Then compare your stove with [the stove it was measured on](docs/measured.md#the-stove-it-was-measured-on).

## What you need

- A pellet stove with a Ceza controller.
- An ESP32 board with Wi-Fi, and a USB cable: it installs the first firmware, and it powers the board unless you use [power from the stove](docs/wiring.md#power-from-the-stove). See [Wiring](docs/wiring.md#the-pins-of-each-board) for the pins of each board, and [What was measured](docs/measured.md#not-tested) for what ran on a stove.
- Three resistors (two of 1 kΩ, one of 2 kΩ) and three wires. The stove's Ceza Wi-Fi board connects with four
  wires, at the header J4 of the stove's adapter board; the ESP32 board takes three of them. For a board with a
  Grove port: a Grove-to-DuPont cable and a soldering iron. See [Wiring](docs/wiring.md) for where they go.
- A meter, to check each wire before you connect anything.
- ESPHome 2026.11.3 or newer, with the ESP-IDF framework. The firmware is built and tested with ESP-IDF only, so
  `esphome config` refuses any other framework.

## Quick start

1. **Wire it.** Switch the stove off, let it cool, and unplug it from the mains. Then unplug the Ceza Wi-Fi board:
   two devices cannot share the same wires. Join the ESP32 board to the stove with three wires and three resistors.
   [Wiring](docs/wiring.md) shows how, and when to plug the stove in to measure the wires.
2. **Install it read-only.** Write the device file below, or copy the example for your board from
   [examples](examples/README.md). Put your Wi-Fi name, your Wi-Fi password and an API key in `secrets.yaml`. Plug
   the board into your computer with a USB cable and run `esphome run <your device file>`: the first install goes
   over USB. The steps are in [Setup](docs/setup.md#install).
3. **Compare.** Check the wires once more, then plug the stove in. Add the board to your ESPHome client with the API
   key. In Home Assistant, that is the ESPHome integration. Check that "Stove connected" is on. Check that the
   readings in your ESPHome client match the stove's own panel. See [Setup](docs/setup.md#compare-with-the-panel).
4. **Turn writes on.** Set `read_only: false` under `ceza_modbus:`, and list the controls you want. See
   [Entities](docs/entities.md#entity-keys). For the "Stove" switch and the thermostat, add:

   ```yaml
   switch:
     - platform: ceza_modbus
       stove:

   climate:
     - platform: ceza_modbus
   ```

   If you copied an example, these blocks are already there: only set `read_only: false`. Install again. Now the
   controls send commands to the stove. The board also turns "Stove" off by itself when the stove shows a new
   alarm: see `allow_stove_to_stay_on_during_alarm` in [Options](docs/options.md#the-hub-options).
5. **Test it.** Run [live tests](docs/live-tests.md) 1 to 6, 8, 12 and 13 (a) to (e) with the stove cold. The
   others start or stop the stove, need it burning, wait for an alarm, change the presets or the service count, cut
   the Wi-Fi, or need a clone of this repository or a restart button: they are for maintainers. The tests use six
   entities the device file below does not have: add the keys `stove_parameters_code` (`text_sensor:`),
   `stove_alarm` (`binary_sensor:`), `pellet_recipe` (`number:`), `clear_alarm` (`button:`), `pellet_loading` and
   `burner_cleaning` (`switch:`), or start from an example file. See [Entities](docs/entities.md#entity-keys).

This device file has only what steps 1 to 4 use: "Stove connected", the four values to compare with the panel,
the firmware code, the command result, the stove's limits and "Log stove values". It only reads: with `read_only`
at its default, `true`, the two numbers send nothing.
The `friendly_name:` names the device. The thermostat of step 4 is the device's main entity, so it needs that name.

```yaml
esphome:
  name: fireplace
  friendly_name: Fireplace

esp32:
  board: esp32dev
  framework:
    type: esp-idf

external_components:
  - source: github://marco-igomes/esphome-ceza-modbus@v0.2.1
    components: [ceza_modbus]

logger:

api:
  encryption:
    key: !secret api_encryption_key

ota:
  - platform: esphome
    encryption:

wifi:
  ssid: !secret wifi_ssid
  password: !secret wifi_password

time:
  - platform: sntp

uart:
  - tx_pin: GPIO17
    rx_pin: GPIO16
    baud_rate: 19200
    rx_buffer_size: 1024

ceza_modbus:

binary_sensor:
  - platform: ceza_modbus
    stove_connected:
    limits_from_stove:

text_sensor:
  - platform: ceza_modbus
    stove_state:
    stove_firmware_code:
    stove_last_command_result:
    stove_limits:

sensor:
  - platform: ceza_modbus
    room_temperature:

number:
  - platform: ceza_modbus
    target_temperature:
    power_level:

button:
  - platform: ceza_modbus
    log_stove_values:
```

This file is for a plain ESP32 board. For another board, take `board:` and the pins from the example for your
board: see [Wiring, The pins of each board](docs/wiring.md#the-pins-of-each-board).

[examples/m5stack-atom-lite.yaml](examples/m5stack-atom-lite.yaml) and
[examples/esp32-devkit.yaml](examples/esp32-devkit.yaml) list every entity and every option.

## What you get

- A thermostat. Set it to `heat` to start the stove. Set it to `off` to stop it.
- A "Clear alarm" button.
- A sensor or a control for every other reading and setting of the stove.

Your device file lists the entities it wants. [Entities](docs/entities.md) lists them all. The board refuses some
commands when they are not safe. [Safety](docs/safety.md#the-start-checks) explains when and why.

## Security and privacy

No cloud service is used. The API key also installs firmware, so keep `secrets.yaml` out of git and private. The
log can hold your IP address and Wi-Fi name: read it before you share it. After "Log stove values", it also holds
the stove's chrono programs (`Z311` to `Z426`): the times the stove runs, and the weekdays. Delete those lines before
you post a log. See [Safety](docs/safety.md#who-can-reach-it).

## Pages

| Page | What is in it |
| --- | --- |
| [Wiring](docs/wiring.md) | The wires, the resistors, the cable and the pins of each board |
| [Setup](docs/setup.md) | How to install, where the code comes from, how to compare with the panel, how the board gets the time |
| [Options](docs/options.md) | Every option of `ceza_modbus:`, with its default and range |
| [Troubleshooting](docs/troubleshooting.md) | Problems and their fixes, the texts with which `esphome config` refuses a device file, and the known limits |
| [Entities](docs/entities.md) | The entity keys, what your client shows, and the result of each command |
| [Safety](docs/safety.md) | The commands the firmware refuses, and what it does on each fault |
| [Live tests](docs/live-tests.md) | The tests to run on a real stove |
| [What was measured](docs/measured.md) | The stove it was measured on, and what has not run on a real stove |
| [Examples](examples/README.md) | The two example device files and their secrets file |
| [Changelog](CHANGELOG.md) | What changed in each release, and under `Unreleased` what these pages describe that no release has yet |

Pages for maintainers, who change the code:

| Page | What is in it |
| --- | --- |
| [What is tested](docs/tested.md) | How each fact is known: what ran on a real stove, and the sources |
| [How it works](docs/how-it-works.md) | The layers of the component, how to add an entity, a kind of stove, a controller family or a board, and the tests |
| [Contributing](CONTRIBUTING.md) | How to change the code, test it and make a release |

## Help and contributing

- **Your stove.** Report it with the [**My stove** form][my-stove-form], even when it works. It asks for the
  firmware code (`D002`), the appliance type, and a table of readings, each next to what the stove's display shows.
  It also asks for the "Log stove values" log lines and, if you tried commands, a table of their results. Delete
  the chrono lines (`Z311` to `Z426`) from the log first. With your report, the code can join the list of known
  firmware codes. To change the code, see [Contributing](CONTRIBUTING.md).
- **A problem.** Read [Troubleshooting](docs/troubleshooting.md), then open a "Problem" issue.
- **A safety problem.** A way to send a command that the checks should refuse: report it privately. See
  [Security](SECURITY.md).

## Licence

This whole repository, the code, the register table, the documentation and the images, is under the
[PolyForm Noncommercial License 1.0.0](LICENSE). You may use it, change it and share it, but not for commercial
purposes.

- **Credit.** Whoever shares it, changed or not, must pass on the licence terms and the `Required Notice:` line at
  the top of `LICENSE`.
- **Commercial use.** This means use in a product or a service, free or paid. It includes the register table. It
  needs written permission, so ask first.
- **Contributions.** They are welcome. When you contribute, your contribution falls under this licence. The
  maintainer may also license it under other terms.
- **Built firmware.** The licence covers the source in this folder. A built firmware also contains ESPHome's C++
  code, which is under GPLv3. Whoever shares a built firmware must check both licences.

[my-stove-form]: https://github.com/marco-igomes/esphome-ceza-modbus/issues/new?template=my-stove.yml

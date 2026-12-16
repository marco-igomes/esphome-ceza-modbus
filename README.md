# Ceza stove on an ESP32 board, with ESPHome

> **Warning.** This firmware sends commands to a heating appliance that burns fuel. A wrong command can start
> the stove, clear a safety alarm (which relights it), or run its pellet feeder or fumes extractor.
>
> - It was measured on one stove only (see below). Another stove can keep a code elsewhere.
> - You are responsible for your stove, its installation and its safety. The stove's own safety devices must
>   be installed and working. This firmware never replaces them.
> - It starts read-only (`stove_read_only: 'true'`). Check each value against the stove's panel before you
>   turn writes on.
> - Unplug the Ceza Wi-Fi board first: two masters on one wire break both.
> - On every fault (link lost, Wi-Fi lost, reboot) the board is passive: it sends no command, and the stove runs
>   under its own controller and its own alarms. It never stops the stove by itself.
> - "Pellet loading" and "Burner cleaning" run the pellet feeder or the fumes extractor until you turn them
>   off. Nothing stops them by itself. Turn them off yourself, or from the stove's panel.
> - What the firmware does on each fault, and what it relies on: [Safety](docs/safety.md).

An ESP32 board that talks to a pellet stove's Ceza controller directly, over Modbus RTU, and shows the stove
to a client on ESPHome's native API, such as Home Assistant: readings, controls and one thermostat. No cloud,
and no Ceza Wi-Fi board. (A time from `platform: sntp` asks internet time servers: [Setup](docs/setup.md).)

```
client, such as Home Assistant ──Wi-Fi, native API──▶ ESP32 board ──Modbus RTU, 5 V──▶ stove controller (Ceza)
```

The board takes the place of the stove's Ceza Wi-Fi board on the same four wires. It asks the stove for its
registers about once a second, writes a setting when you change one, and reads it back to confirm.

## Read this first

- **Independent project.** Not made, checked or endorsed by Ceza or by any stove maker. "Ceza" is used only
  to say what this works with.
- **It controls a heating appliance.** It can start a fire, stop one and change how it burns. A wrong
  register on another stove could change a setting you did not mean to change. Use it at your own risk.
  Keep the stove's own panel within reach: it always works, with or without this board.
- **Measured on one stove.** Every register address here was found by listening to one stove. See
  [What is tested](docs/tested.md).
- **Start in read-only.** `stove_read_only` is `'true'` unless the device file sets it: the board then only
  reads, and writes nothing.
- **Unknown firmware, no writes.** While the stove's firmware code (`D002`) is not one the table was measured
  on, every write is refused: "not sent: unknown controller firmware". `stove_allow_unknown_firmware: 'true'`
  lifts this, once the readings match the panel.

## What you get

| Entity | Does |
| --- | --- |
| Thermostat, mode `off` | stops the stove |
| Thermostat, mode `heat`, preset `none` | starts the stove in automatic mode: it follows the target temperature; with "Room thermostat" on, the thermostat terminal instead (Ceza's manual; not seen live) |
| Thermostat, mode `heat`, preset `PL1` to `PL5` | starts the stove in manual mode, at that power level |
| "Clear alarm and start" | clears the stove's alarm, then starts it. The only way to clear an alarm |
| Sensors, numbers, switches, selects | every other reading and setting: [Entities](docs/entities.md) |

A target temperature never changes the mode. A start is refused while an alarm is present.

## The stove it was measured on

Compare yours with this list before you trust a register.

| | |
| --- | --- |
| Kind | air pellet insert: it heats room air and has no water circuit |
| Power | 9 kW |
| Power levels | 5, and an automatic mode that follows a target temperature |
| Room fan | one, with 5 levels and an automatic level |
| What the stove measures | room temperature, fumes temperature, fumes extractor speed, combustion airflow |
| Firmware code, `D002` | `480611_06` |
| Parameters code, `D011` | `30300001` |
| Controller board | label `FSECZ110P0`; the print on the board ends in `Z110V1` |
| Adapter board in the stove | label `FSECZ051P0`, print `ECSWMZ051V4`: a THERM. terminal, an RJ socket and a four-pin header, J4 |
| Ceza Wi-Fi board it had | `ECSWCZ102V3` |

The firmware code (`D002`) says where the controller keeps each value, and the parameters code (`D011`) which
factory values it holds: both assumed from one stove. A stove that reads the same two codes likely keeps every
value in the same place. With other codes, some values may sit elsewhere: start read-only and compare each
reading with the stove's panel.

What each part depends on:

| Part | Holds | Depends on |
| --- | --- | --- |
| `core/` | the checks, the commands and the thermostat | the Ceza protocol, not the kind of stove (measured on one stove) |
| `tables/` | where each value is kept | the controller board and its program, `D002` |
| `stoves/air-pellet-insert.yaml` | the entities and their ranges: 5 power levels, fan levels 1 to 6, target 5 to 40 °C; the register table it reads by default (`stove_register_table`) | the kind of stove: its type and model |
| `tests/fixtures/` | recorded values, such as the feeder, extractor and fan settings of each power level | the factory values of a 9 kW stove, `D011` |

No code here is tied to 9 kW; only the recorded values are. A stove of another power holds other factory
values, which the board reads and logs but does not use. The ranges of the stove file are written by hand: set
them from what "Log stove values" logs ([Setup](docs/setup.md#settings-of-a-device-file)).

## Boards

| Board | File | Sends on | Receives on | While the stove does not answer |
| --- | --- | --- | --- | --- |
| M5Stack Atom Lite | `boards/m5stack-atom-lite.yaml` | G26 | G32 | its LED blinks yellow, with `boards/m5stack-atom-lite-led.yaml` |
| M5StickC Plus | `boards/m5stickc-plus.yaml` | G32 | G33 | its red LED is lit; its screen stays dark |
| Plain ESP32 development board | `boards/esp32-devkit.yaml` | GPIO17 | GPIO16 | nothing shows on the board |

Every board also has a "Stove connected" entity. Another board is a file of eight lines:
see [Add a board](docs/how-it-works.md#add-a-board).

## Set it up

1. **Wire it.** Three resistors and four wires: [Wiring](docs/wiring.md).

   <img src="docs/images/cable-j4-to-grove.svg" alt="The cable from the stove's adapter board to the board's Grove port" width="520">

2. **Install it, read-only.** Copy this folder and the example, and start with `stove_read_only: 'true'`:
   [Setup](docs/setup.md).
3. **Compare.** The readings a client such as Home Assistant shows must equal what the stove's panel shows.
4. **Turn writes on.** Only then set `stove_read_only: 'false'`.

## Test it

On a computer, with a C++17 compiler and Python 3: `make -C tests`. It runs the unit tests and three checks,
and sends nothing to a stove. The tests on a real stove are yours to run: [Safety](docs/safety.md#live-tests).
What ran on a real stove: [What is tested](docs/tested.md).

## Known limits

- Measured on one stove, one controller firmware (`D002` = `480611_06`). Most write commands have not run on
  a real stove.
- No maximum run time for "Pellet loading" and "Burner cleaning". They last until turned off.
- No automatic stop on any fault. The board is passive by design.
- Switches, the select and the thermostat keep their last state while the stove is not reached: ESPHome cannot
  show them as unknown.
- One stove per board.
- The chrono programs are read, but no entity shows or sets them. The clock the board sends the stove comes only from Home Assistant's time. The stove
  confirms it, but the date and time on its panel do not follow it (seen live 2026-12-14): set them on the
  panel.
- ESP-IDF framework only. ESPHome 2026.11.3 or newer.
- Serial settings are fixed: 19200 baud, 8N1.

## Pages

| Page | What is in it |
| --- | --- |
| [Wiring](docs/wiring.md) | The four wires, the resistors, the cable, the pins of each board |
| [Setup](docs/setup.md) | Install, the first start, the settings of a device file, what the board sends to the stove |
| [Entities](docs/entities.md) | What a client shows, and what to know before you press things |
| [Safety](docs/safety.md) | What the firmware does on each fault, what it relies on, who can reach it, the live tests |
| [How it works](docs/how-it-works.md) | The layers, the protocol, how to add a stove or a board, the board's timings and limits, the tests |
| [What is tested](docs/tested.md) | What ran on a real stove, and what did not |
| [Examples](examples/README.md) | The example device file and its secrets file |

## Licence

[CC BY-NC-SA 4.0](LICENSE). Use it, change it and share it, with credit and under the same licence. Not for
commercial use.

- Credit: the name in `LICENSE` and a link to this repository.
- Commercial use, as part of a product or a service, free or paid, the register table included, needs
  written permission. Ask first.
- Contributions are welcome. By contributing you agree that your contribution is under this licence, and
  that the maintainer may also license it under other terms.
- The licence covers the source in this folder. A built firmware also contains ESPHome's C++, which is under
  GPLv3: whoever shares a built firmware must check both licences.


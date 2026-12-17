# Ceza stove on an ESP32 board, with ESPHome

An ESP32 board that talks to a pellet stove's Ceza controller directly, over Modbus RTU, and shows the stove to a
client on ESPHome's native API, such as Home Assistant: readings, controls and one thermostat. No cloud, and no
Ceza Wi-Fi board.

```
client, such as Home Assistant ──Wi-Fi, native API──▶ ESP32 board ──Modbus RTU, 5 V──▶ stove controller (Ceza)
```

The board takes the place of the stove's Ceza Wi-Fi board on three of its four wires. It asks the stove for its
registers about once a second, writes a setting when you change one, and reads it back to confirm.

> **Warning.** This firmware sends commands to a heating appliance that burns fuel. A wrong command can start the
> stove, clear a safety alarm (which relights it), or run its pellet feeder or fumes extractor.
>
> - Independent project: not made, checked or endorsed by Ceza or by any stove maker. "Ceza" says only what this
>   works with. Use it at your own risk.
> - You are responsible for your stove, its installation and its safety. The stove's own safety devices must be
>   installed and working. This firmware never replaces them. Keep the stove's own panel within reach.
> - It was measured on one stove only. Not run on a real stove: the writable codes no entity sends, most refusals
>   of [the start checks](docs/safety.md#the-start-checks), and the thermostat's heat, off, target and fan modes
>   ([What is tested](docs/tested.md)). Another stove can keep a code elsewhere.
> - Compile it ([live test 1](docs/live-tests.md)) before you trust it: the code may differ from the builds of
>   [What is tested](docs/tested.md).
> - It starts read-only. Check each value against the stove's panel before you turn writes on.
> - Unplug the Ceza Wi-Fi board first: two masters on one wire break both.
> - On every fault (link lost, Wi-Fi lost, reboot) the board is passive: it sends no command, and the stove runs
>   under its own controller and its own alarms. It never stops the stove by itself.
> - "Pellet loading" and "Burner cleaning" run the pellet feeder or the fumes extractor. The board has no time
>   limit on them: turn them off here or from the stove's panel.
> - "Eco stop" off can relight the stove: the stove's own logic, with no start command from the board.
> - The board does not write back a change made on the panel.
> - What the firmware does on each fault, and what it relies on: [Safety](docs/safety.md).

## What you need

- A pellet stove with a Ceza controller, and its manual. Compare it with
  [the stove it was measured on](docs/tested.md#the-stove-it-was-measured-on).
- An ESP32 board with Wi-Fi (not Ethernet only): [Wiring](docs/wiring.md#the-pins-of-each-board) lists the tested
  boards. Another board is a file of a few lines: [Add a board](docs/how-it-works.md#add-a-board).
- Three resistors and three wires: [Wiring](docs/wiring.md).
- ESPHome 2026.11.3 or newer, with the ESP-IDF framework.

## What you get

| Entity | Does |
| --- | --- |
| Thermostat, mode `off` | stops the stove |
| Thermostat, mode `heat`, preset `none` | starts the stove in automatic mode: it follows the target temperature; with "Room thermostat" on, the thermostat terminal instead |
| Thermostat, mode `heat`, a preset `PL1` up to the highest power level (`stove_highest_power_level`) | starts the stove in manual mode, at that power level |
| "Clear alarm" | clears the stove's alarm and sends nothing after it: [Safety](docs/safety.md#clear-alarm) |
| Sensors, numbers, switches, selects | every other reading and setting: [Entities](docs/entities.md) |

When a command is refused, and why: [Safety](docs/safety.md#the-start-checks). Each result:
[Entities](docs/entities.md#command-results).

## Set it up

1. **Wire it.** Unplug the Ceza Wi-Fi board, then connect three wires with three resistors; the power wire stays
   unconnected: [Wiring](docs/wiring.md). Check: with nothing connected, ground to power reads about 25 V.
2. **Install it, read-only.** Copy this folder and the example, and keep `stove_read_only: "true"`:
   [Setup](docs/setup.md#install). Check: ESPHome shows the device online, and the log over USB shows "master
   started, read only" at boot (it is logged before Wi-Fi is up, so a log over Wi-Fi does not show it).
3. **Compare.** "Stove connected" is on, and the readings a client shows equal what the stove's panel shows:
   [Setup](docs/setup.md#compare-with-the-panel).
4. **Turn writes on.** Only then set `stove_read_only: "false"` and install again. On a firmware code the table
   does not list: [Setup](docs/setup.md#a-firmware-code-the-table-does-not-list).
5. **Test it.** Run the [live tests](docs/live-tests.md).

## Options

In the device file, as `substitutions:`:

| Option | Default | Meaning |
| --- | --- | --- |
| `ceza_modbus_path` | `ceza-modbus` | This folder, from the device file's folder |
| `stove_read_only` | `"true"` | nothing is ever written to the stove; `"false"`: the controls send commands |
| `stove_allow_unknown_firmware` | `"false"` | `"true"`: writes go out whatever the stove's firmware code (`D002`) reads. While it is not one the table lists, every write is refused: "not sent: unknown controller firmware". Lift this only once the readings match the panel |
| `send_board_info_to_stove` | `"false"` | `"true"`: the board's IP address, Wi-Fi name, Wi-Fi signal and the clock are sent, as a Ceza Wi-Fi board does. The clock is in the board's time zone ([Setup](docs/setup.md#the-boards-time)) |
| `time_id` | `device_time`, set by the bus package | The id of the device file's `time:` entry ([Setup](docs/setup.md#the-boards-time)) |
| `stove_register_table` | `ceza-ph2-registers.h`, set by the stove file | The register table, a file of `tables/`. Set another only for a controller of another family ([Add a register table](docs/how-it-works.md#add-a-register-table)) |
| `stove_uart_tx_pin`, `stove_uart_rx_pin` | set by the board file | The pin that sends and the pin that receives. A device file may override them |
| `status_led_when_connected_script` | `device_script_turn_off_status_led` (turns the LED off), set by `boards/m5stack-atom-lite.yaml` | The id of the script that sets the LED once Wi-Fi is up and the stove answers. The board has turned the LED on with no effect: the script sets its colour or turns it off. On a change in the device file (such as a sensor's `on_value`), call the board file's `device_script_show_when_connected` to set the LED again: it runs the script only in that state |

The example device file also sets `name` and `friendly_name`. The serial settings are fixed: 19200 baud, 8N1.

The options below are set in the stove file `stoves/air-pellet-insert.yaml`. Change them only if your stove's own
limits differ ("Log stove values" logs the limits; the ranges of the stove file are written by hand), and change
them in a copy of the stove file, not in the device file: a device file's substitution would win over the stove
file's (ESPHome), but the thermostat's presets and fan modes are listed by hand beside them
(`tests/check-climate-lists.py`). The thermostat's presets and fan modes take one digit: power and room fan levels
1 to 9. Its fan modes are the room fan's levels below the automatic level.

| Option | Default | Meaning |
| --- | --- | --- |
| `stove_room_fan_automatic_level` | `"6"` | `E601`: the room fan level that means automatic |
| `stove_highest_power_level` | `"5"` | `E600`: the highest power level |
| `stove_target_temperature_min`, `stove_target_temperature_max` | `"5"`, `"40"` | `E001`: the target temperature limits, °C |
| `stove_steps_min`, `stove_steps_max` | `"-10"`, `"10"` | `E615` to `E618`: the limits of the combustion air offset and the pellet recipe, in steps |
| `stove_service_interval_max_hours` | `"50000"` | `C101`: the upper limit of the service interval, hours |

Some limits of the stove file are numbers, not options: power level and room fan level from 1, "Hours since
service" 0 to 65535, "Service interval" in steps of 100. Whatever an entity allows, the board also checks each
setting against the limits the stove gives, and refuses a value outside them ("not sent: outside the stove's
limits").

## Troubleshooting

| Symptom | Fix |
| --- | --- |
| "Stove connected" stays off | Check ground and the three resistors, then swap the two data wires: [Wiring](docs/wiring.md#the-cable-for-a-board-with-a-grove-port). Unplug the Ceza Wi-Fi board |
| Every write ends "not sent: unknown controller firmware" | The firmware code is not in the table: [Setup](docs/setup.md#a-firmware-code-the-table-does-not-list) |
| Every write ends "not sent: the board is set to read only" | Set `stove_read_only: "false"` once the readings match the panel |
| A command ends "not sent: …" or "not confirmed …" | Look it up in [Command results](docs/entities.md#command-results) |
| Sensors read `unknown` | The board does not reach the stove, or has not read the value yet: [Safety, Faults](docs/safety.md#faults) |
| ESPHome says `Couldn't find ID 'device_time'` or `ID device_time redefined!` (the id `time_id` names) | Give one `time:` entry with the id `time_id` names (default `device_time`): [Setup](docs/setup.md#the-boards-time) |
| The panel's date and time do not follow the board's clock | Set them on the panel: [Entities](docs/entities.md#chrono-programs-and-the-clock) |
| The build fails on a board with Ethernet | The bus package reads the board's Wi-Fi: use a board with Wi-Fi |

## Known limits

- Measured on one stove, one controller firmware (`D002` = `480611_06`). What has not run on a real stove, no
  time limit on "Pellet loading" and "Burner cleaning", no automatic stop on any fault: the
  [warning](#ceza-stove-on-an-esp32-board-with-esphome) at the top.
- Switches, the select and the thermostat keep their last state while the stove is not reached: ESPHome cannot
  show them as unknown.
- One stove per board.
- The chrono programs are read, but no entity shows or sets them.
- The date and time on the stove's panel do not follow the clock the board sends:
  [Entities](docs/entities.md#chrono-programs-and-the-clock).
- A time from `platform: sntp` asks internet time servers: [Setup](docs/setup.md#the-boards-time).
- Wi-Fi boards only: the bus package reads the board's Wi-Fi, so a board on Ethernet does not build.
- ESP-IDF framework only. ESPHome 2026.11.3 or newer.

## Pages

| Reader | Page | What is in it |
| --- | --- | --- |
| Person who installs it | [Wiring](docs/wiring.md) | The four wires, the resistors, the cable, the pins of each board |
| Person who installs it | [Setup](docs/setup.md) | Install, comparing with the panel, a firmware code the table does not list, the board's time, what the board sends to the stove |
| Person who installs it | [Live tests](docs/live-tests.md) | The tests to run on a real stove |
| Person who installs it | [Examples](examples/README.md) | The example device file and its secrets file |
| User | [Entities](docs/entities.md) | What a client shows, what to know before you press things, the command results |
| Person who installs and uses it | [Safety](docs/safety.md) | What the firmware refuses, what it does on each fault, what it relies on, who can reach it |
| Maintainer | [How it works](docs/how-it-works.md) | The layers, the data flow, where each rule lives, how to add a stove or a board, the tests |
| Maintainer | [What is tested](docs/tested.md) | What ran on a real stove, what did not, the sources |

## Licence

[CC BY-NC-SA 4.0](LICENSE). Use it, change it and share it, with credit and under the same licence. Not for
commercial use.

- Credit: the name in `LICENSE` and a link to this repository.
- Commercial use, as part of a product or a service, free or paid, the register table included, needs written
  permission. Ask first.
- Contributions are welcome. By contributing you agree that your contribution is under this licence, and that the
  maintainer may also license it under other terms.
- The licence covers the source in this folder. A built firmware also contains ESPHome's C++, which is under
  GPLv3: whoever shares a built firmware must check both licences.


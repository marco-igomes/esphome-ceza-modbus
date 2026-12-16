# Setup

Read [Safety](safety.md) first. Then wire the board: [Wiring](wiring.md).

## Install

1. Copy this folder into your ESPHome config folder as `ceza-modbus/`.
2. Copy `examples/fireplace.yaml` beside that folder and change, in the copy:
   - `ceza_modbus_path: ceza-modbus`
   - the `!include` lines, to `ceza-modbus/stoves/…` and `ceza-modbus/boards/…`
   - the board line, to your board. `board_led` goes with the Atom Lite only: remove it for another board
3. Put your Wi-Fi name, Wi-Fi password and an API key in your `secrets.yaml`.
   `examples/secrets.example.yaml` lists them. Make the key with `openssl rand -base64 32`. OTA uploads are
   encrypted with the same key: ESPHome refuses an OTA key that differs from the API key.
4. Keep `stove_read_only: 'true'` and install.

Your config folder then holds:

```
your ESPHome config folder
  ├── fireplace.yaml       your device file, from examples/fireplace.yaml
  ├── secrets.yaml
  └── ceza-modbus/         this folder
```

## The first start

1. Watch the log. "Stove connected" turns on when the stove answers.
2. If it stays off: check ground, then swap the two data wires. See [Wiring](wiring.md).
3. Compare the readings with the stove's own panel: state, room temperature, target temperature, power
   level.
4. Check "Stove firmware code". On a code the table was not measured on, every write is refused.
5. Press "Log stove values". The log then lists every code of the table with the value your stove holds, and
   the limits of its settings. A code that holds a private value (the IP address and the Wi-Fi name of the
   board info, the technical menu's password) logs "not logged: private".
6. Only when the readings are right, set `stove_read_only: 'false'` and install again. On another firmware
   code, also `stove_allow_unknown_firmware: 'true'`.

## Settings of a device file

| Substitution | Default | Meaning |
| --- | --- | --- |
| `ceza_modbus_path` | `ceza-modbus` | This folder, from the device file's folder |
| `stove_read_only` | `'true'` | nothing is ever written to the stove; `'false'`: the controls send commands |
| `send_board_info_to_stove` | `'false'` | `'true'`: the board's IP address, Wi-Fi name, Wi-Fi signal and the clock are sent, as a Ceza Wi-Fi board does. The clock is in the board's time zone (below) |
| `stove_allow_unknown_firmware` | `'false'` | `'true'`: writes go out whatever the stove's firmware code (`D002`) reads |
| `stove_register_table` | `ceza-ph2-registers.h`, set by the stove file | The register table, a file of `tables/`. Set another only for a controller of another family ([Add a kind of stove](how-it-works.md#add-a-kind-of-stove)) |
| `stove_uart_tx_pin`, `stove_uart_rx_pin` | set by the board file | The pin that sends and the pin that receives. A device file may override them |

Set by the stove file `stoves/air-pellet-insert.yaml`. Change them only if your stove's own limits differ:
"Log stove values" logs the limits. A device file's substitution wins over the stove file's (ESPHome), but
change these in a copy of the stove file, not in the device file: the thermostat's presets and fan modes are
listed by hand beside them (`tests/check-climate-lists.py`). The thermostat's presets and fan modes take one
digit: power and room fan levels 1 to 9. Its fan modes are the room fan's levels below the automatic level.

Some limits of the stove file are numbers, not substitutions: power level and room fan level from 1, "Hours
since service" 0 to 65535, "Service interval" in steps of 100. Whatever an entity allows, the board also
checks each setting against the limits the stove gives, and refuses a value outside them ("not sent: outside
the stove's limits").

| Substitution | Default | Meaning |
| --- | --- | --- |
| `stove_room_fan_automatic_level` | `'6'` | `E601`: the room fan level that means automatic |
| `stove_highest_power_level` | `'5'` | `E600`: the highest power level |
| `stove_target_temperature_min`, `stove_target_temperature_max` | `'5'`, `'40'` | `E001`: the target temperature limits, °C |
| `stove_steps_min`, `stove_steps_max` | `'-10'`, `'10'` | `E615` to `E618`: the limits of the combustion air offset and the pellet recipe, in steps |
| `stove_service_interval_max_hours` | `'50000'` | `C101`: the upper limit of the service interval, hours |

The example device file also sets `name` and `friendly_name`.

No file of this folder defines the board's time: the device file gives one `time:` entry with
`id: device_time_homeassistant`. Give it once: ESPHome stops on a second one with the same id.

- `examples/fireplace.yaml` gives `platform: homeassistant`: the time comes from Home Assistant over the native
  API.
- Any ESPHome time platform with `now()` works under that id: see
  [ESPHome's time platforms](https://esphome.io/components/time/). Without Home Assistant on the native API,
  use one of them. Read from ESPHome's source (2026.11.3), not built: only the example's platform was
  compiled. `platform: sntp` asks internet time servers unless its `servers:` are set.
- Without a valid time the board sends no clock, and "Current on time" is unknown while the stove is on.

The time zone is the board's:

| The `time:` entry | Time zone |
| --- | --- |
| has a `timezone:` | that zone |
| `platform: homeassistant`, no `timezone:`, Home Assistant 2026.3.0 or newer | Home Assistant's |
| anything else | the zone of the computer that built the firmware |

## What the board sends to the stove

With `stove_read_only: 'true'`: only reads.

Otherwise, like a Ceza Wi-Fi board:

- With `send_board_info_to_stove: 'true'`, when the stove starts answering and every 15 minutes: its IP
  address, Wi-Fi name, Wi-Fi signal, the clock (in the board's time zone:
  [Settings of a device file](#settings-of-a-device-file)), and one state value. They wait for Wi-Fi and, like
  every write, for a known firmware code. The clock also waits for the board to have a valid time: when that
  comes after the first send, the clock goes alone as soon as it comes, then with the rest every 15 minutes.
  With `'false'` (the default) none of them is sent.
- Each clock write is logged: at INFO "clock write <date and time> confirmed" once the stove confirmed it, at
  WARNING "clock write <date and time> not confirmed: <why>" otherwise. After a confirmed one, an INFO line lists
  input registers 0x006E to 0x0072 from the next poll that reads them, unless the link goes down first. On
  firmware `480611_06` the stove confirms the clock write, but the date and time on its panel do not follow it
  (seen live 2026-12-14): set them on the panel. Input registers 0x0070 and 0x0071, a clock in the controller, do
  not follow it either (seen live 2026-12-14 and 2026-12-15). What the stove uses it for is not known: the board
  sends it because a Ceza Wi-Fi board does. See [Safety](safety.md#what-can-start-the-stove).
- A command, when you change a control in a client, such as Home Assistant.

A restart of the board sends no command. Switches and the thermostat do not restore a saved state.


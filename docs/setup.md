# Setup

Read [Safety](safety.md) first. Then wire the board: [Wiring](wiring.md).

## Install

1. Copy this folder into your ESPHome config folder as `ceza-modbus/`.
2. Copy `examples/fireplace.yaml` beside that folder and change, in the copy:
   - `ceza_modbus_path: ceza-modbus`
   - the `!include` lines, to `ceza-modbus/stoves/…` and `ceza-modbus/boards/…`
   - the board line, to your board. `board_led` goes with the Atom Lite only: remove it for another board
3. Put your Wi-Fi name, Wi-Fi password, an API key and an OTA key in your `secrets.yaml`.
   `examples/secrets.example.yaml` lists the keys. Make each key with `openssl rand -base64 32`, a new one for
   each.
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
   the limits of its settings.
6. Only when the readings are right, set `stove_read_only: 'false'` and install again. On another firmware
   code, also `stove_allow_unknown_firmware: 'true'`.

## Settings of a device file

| Substitution | Default | Meaning |
| --- | --- | --- |
| `ceza_modbus_path` | `ceza-modbus` | This folder, from the device file's folder |
| `stove_read_only` | `'true'` | nothing is ever written to the stove; `'false'`: the controls send commands |
| `send_board_info_to_stove` | `'false'` | `'true'`: the board's IP address, Wi-Fi name, Wi-Fi signal and the clock are sent, as a Ceza Wi-Fi board does. The clock follows Home Assistant's time zone |
| `stove_allow_unknown_firmware` | `'false'` | `'true'`: writes go out whatever the stove's firmware code (`D002`) reads |
| `stove_uart_tx_pin`, `stove_uart_rx_pin` | set by the board file | The pin that sends and the pin that receives. A device file may override them |

Set by the stove file `stoves/air-pellet-insert.yaml`. Change them only if your stove's own limits differ:
"Log stove values" logs the limits. Change them in a copy of the stove file, not in the device file: the
thermostat's presets and fan modes are listed by hand beside them (`tests/check-climate-lists.py`).

| Substitution | Default | Meaning |
| --- | --- | --- |
| `stove_room_fan_automatic_level` | `'6'` | `E601`: the room fan level that means automatic |
| `stove_highest_power_level` | `'5'` | `E600`: the highest power level |
| `stove_target_temperature_min`, `stove_target_temperature_max` | `'5'`, `'40'` | `E001`: the target temperature limits, °C |
| `stove_steps_min`, `stove_steps_max` | `'-10'`, `'10'` | `E615` to `E618`: the limits of the combustion air offset and the pellet recipe, in steps |
| `stove_service_interval_max_hours` | `'50000'` | `C101`: the upper limit of the service interval, hours |

The example device file also sets `name` and `friendly_name`.

The board takes its time from Home Assistant, in Home Assistant's time zone. The package defines no clock: the
device file gives `time: - platform: homeassistant` with `id: device_time_homeassistant`, as
`examples/fireplace.yaml` does. Give it once: ESPHome stops on a second one with the same id.

## What the board sends to the stove

With `stove_read_only: 'true'`: only reads.

Otherwise, like a Ceza Wi-Fi board:

- With `send_board_info_to_stove: 'true'`, when the stove starts answering and every 15 minutes: its IP
  address, Wi-Fi name, Wi-Fi signal, the clock (in Home Assistant's time zone), and one state value. They wait
  for Wi-Fi and, like every write, for a known firmware code. The clock also waits for Home Assistant's time:
  when that comes after the first send, the clock goes alone as soon as it comes, then with the rest every 15
  minutes. With `'false'` (the default) none of them is sent.
- Each clock write is logged: at INFO "stove clock set to <date and time>" once the stove confirmed it, at
  WARNING "stove clock not set to <date and time>: <why>" otherwise. After a confirmed one, an INFO line lists
  input registers 0x006E to 0x0072. On firmware `480611_06` the stove confirms the clock, but the date and time
  on its panel do not follow it (seen live 2026-12-14): set them on the panel. See
  [Safety](safety.md#what-can-start-the-stove).
- A command, when you change a control in Home Assistant.

A restart of the board sends no command. Switches and the thermostat do not restore a saved state.


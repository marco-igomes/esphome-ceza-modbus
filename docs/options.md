# Options

This page is for the person who installs the firmware. It lists every option of `ceza_modbus:` in the device file.
See [Setup](setup.md) for the steps, and [Entities](entities.md) for the entity keys.

## The hub options

```yaml
ceza_modbus:
  id: device_ceza_modbus
  read_only: true
  allow_unknown_firmware: false
  send_board_info: false
  highest_power_level: 5
  room_fan_automatic_level: 6
  target_temperature_min: 5
  target_temperature_max: 40
  steps_min: -10
  steps_max: 10
  service_interval_max_hours: 50000
```

`ceza_modbus:` with nothing under it is valid. It reads the stove and writes nothing, with every default below.
A device file has one `ceza_modbus:`, because one board serves one stove.

| Option | Default | Range | Meaning |
| --- | --- | --- | --- |
| `id` | made by ESPHome | | The name other parts of the file use for the component. The examples use `device_ceza_modbus`. |
| `read_only` | `true` | `true` or `false` | `true`: the board never writes to the stove. `false`: the controls send commands. |
| `allow_unknown_firmware` | `false` | `true` or `false` | `true`: writes go out whatever firmware code (`D002`) the stove reads. See the note below this table. |
| `send_board_info` | `false` | `true` or `false` | `true`: the board sends its IP address, Wi-Fi name, Wi-Fi signal and the clock, as a Ceza Wi-Fi board does. The clock uses the board's time zone. See [Setup](setup.md#the-boards-time). |
| `uart_id` | the file's `uart:` entry | a `uart:` entry | The line to the stove. Set it when the file has more than one `uart:` entry. See the note below this table. |
| `time_id` | the file's `time:` entry | a `time:` entry | The board's clock. Set it when the file has two `time:` entries. See [Setup](setup.md#the-boards-time). |
| `highest_power_level` | `5` | whole number, 1 to 9 | `E600`: the highest power level. |
| `room_fan_automatic_level` | `6` | whole number, 2 to 10 | `E601`: the room fan level that means automatic. |
| `target_temperature_min`, `target_temperature_max` | `5`, `40` | whole numbers, min below max | `E001`: the limits of the target temperature, in °C. They are the range of the number and of the thermostat. The thermostat does not send a target outside them. |
| `steps_min`, `steps_max` | `-10`, `10` | whole numbers, min below max | `E615` to `E618`: the limits of the combustion air offset and of the pellet recipe, in steps. |
| `service_interval_max_hours` | `50000` | whole number, 0 or more | `C101`: the upper limit of the service interval, in hours. |

About `allow_unknown_firmware`:

- While the stove's firmware code is not in the table, the board refuses every write. The result is "not sent:
  unknown controller firmware".
- Set `true` only once the readings match the panel.

About `uart_id`:

- The `uart:` entry must have `tx_pin` and `rx_pin`, `baud_rate: 19200` and an `rx_buffer_size` of at least 1024.
  Its data bits, parity and stop bits must be 8, `NONE` and 1, which are ESPHome's defaults. The serial settings are
  the stove's. The pins depend on the board: see [Wiring](wiring.md#the-pins-of-each-board).
- ESPHome refuses the file at validate when one is wrong. See
  [Troubleshooting](troubleshooting.md#esphome-config-refuses-the-device-file).

The seven limits at the end of the table are the limits of the air pellet insert the firmware was measured on. Change
them only if your stove's own limits differ. "Log stove values" logs the stove's limits.

- The numbers' ranges, and the thermostat's range, presets and fan modes, come from these options. They are not set
  per entity.
- The thermostat's presets and fan modes take one digit. Power levels and room fan levels run from 1 to 9. The
  thermostat's fan modes are the room fan's levels below the automatic level.
- Some limits are plain numbers, not options:
  - Power level and room fan level start at 1.
  - "Hours since service" runs from 0 to 65535.
  - "Service interval" moves in steps of 100.
  - Every other step is 1.
- The board also checks each setting against the limits the stove gives. This holds whatever an entity allows. The
  board refuses a value outside those limits. The result is "not sent: outside the stove's limits".

No key picks the kind of stove or the controller family, and no key names a register table. The firmware has one of
each.

## Options of an entity key

A key under `platform: ceza_modbus` takes the options its ESPHome platform has, such as `name:` and `id:`. These
are refused, with the text in [Troubleshooting](troubleshooting.md#esphome-config-refuses-the-device-file):

| Key | Refused option | Why |
| --- | --- | --- |
| a switch | `restore_mode`, `initial_state`, `restore_state` | A stove switch sends no command at boot. |
| a switch | `inverted` | With `inverted: true`, ESPHome swaps on and off, so "off" would send the "on" command: a start, for "Stove". |
| a number | `min_value`, `max_value`, `step` | The hub options above set each range. |
| the thermostat | `restore_mode` | The thermostat restores nothing. |

Not options of the component: the board's pins and chip (`esp32:`, `uart:`), the Wi-Fi, the native API with its key,
OTA, and the clock source. They are ESPHome's own, set in the device file as the
[examples](../examples/README.md) show. The board's own parts, such as the Atom Lite's LED, are plain ESPHome code in
the example.

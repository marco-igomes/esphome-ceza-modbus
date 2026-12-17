# Options

This page is for the person who installs the firmware. It lists every option of the device file and of the stove
file. See [Setup](setup.md) for the steps.

## Device file options

Set these in the device file, under `substitutions:`.

| Option | Default | Meaning |
| --- | --- | --- |
| `ceza_modbus_path` | `ceza-modbus` | The path of this folder, from the device file's folder. |
| `stove_read_only` | `"true"` | `"true"`: the board never writes to the stove. `"false"`: the controls send commands. |
| `stove_allow_unknown_firmware` | `"false"` | `"true"`: writes go out whatever firmware code (`D002`) the stove reads. See the note below this table. |
| `send_board_info_to_stove` | `"false"` | `"true"`: the board sends its IP address, Wi-Fi name, Wi-Fi signal and the clock, as a Ceza Wi-Fi board does. The clock uses the board's time zone. See [Setup](setup.md#the-boards-time). |
| `time_id` | `device_time`, set by the bus package | The id of the device file's `time:` entry. See [Setup](setup.md#the-boards-time). |
| `stove_register_table` | `ceza-ph2-registers.h`, set by the stove file | The register table, a file of `tables/`. Set another one only for a controller of another family. See [Add a register table](how-it-works.md#add-a-register-table). |
| `stove_uart_tx_pin`, `stove_uart_rx_pin` | set by the board file | The pin that sends and the pin that receives. Your device file may override them. |
| `status_led_when_connected_script` | `device_script_turn_off_status_led`, set by `boards/m5stack-atom-lite.yaml` | The id of the script that sets the LED once Wi-Fi is up and the stove answers. See the note below this table. |

About `stove_allow_unknown_firmware`:

- While the stove's firmware code is not in the table, the board refuses every write. The result is "not sent:
  unknown controller firmware".
- Set `"true"` only once the readings match the panel.

About `status_led_when_connected_script`:

- The default script turns the LED off.
- A script can also turn the LED on in a colour of its choice.
- Say a change in your device file should set the LED again, such as a sensor's `on_value`. Then call the board
  file's `device_script_show_when_connected`. It runs the script only in that state.

The example device file also sets `name` and `friendly_name`. The serial settings are fixed: 19200 baud, 8N1.

## Stove file options

Set these in the stove file `stoves/air-pellet-insert.yaml`. Change them in a copy of the stove file, not in the
device file. Change them only if your stove's own limits differ. "Log stove values" logs the stove's limits. The
ranges in the stove file are written by hand.

Why not the device file? A substitution in the device file would win over the stove file's. That is ESPHome's
package rule. But the thermostat's presets and fan modes are listed by hand in the stove file. They would not follow
the substitution. The test `tests/check-climate-lists.py` checks this.

The thermostat's presets and fan modes take one digit. Power levels and room fan levels run from 1 to 9. The
thermostat's fan modes are the room fan's levels below the automatic level.

| Option | Default | Meaning |
| --- | --- | --- |
| `stove_room_fan_automatic_level` | `"6"` | `E601`: the room fan level that means automatic. |
| `stove_highest_power_level` | `"5"` | `E600`: the highest power level. |
| `stove_target_temperature_min`, `stove_target_temperature_max` | `"5"`, `"40"` | `E001`: the limits of the target temperature, in °C. |
| `stove_steps_min`, `stove_steps_max` | `"-10"`, `"10"` | `E615` to `E618`: the limits of the combustion air offset and of the pellet recipe, in steps. |
| `stove_service_interval_max_hours` | `"50000"` | `C101`: the upper limit of the service interval, in hours. |

Some limits of the stove file are plain numbers, not options:

- Power level and room fan level start at 1.
- "Hours since service" runs from 0 to 65535.
- "Service interval" moves in steps of 100.

The board also checks each setting against the limits the stove gives. This holds whatever an entity allows. The
board refuses a value outside those limits. The result is "not sent: outside the stove's limits".

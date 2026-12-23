# Troubleshooting

This page is for the person who installs and uses the firmware. It lists symptoms and their fixes, the texts with
which `esphome config` refuses a device file, and the known limits.

## Problems

| Symptom | Fix |
| --- | --- |
| "Stove connected" stays off | Check ground and the three resistors. Then swap the two data wires. See [Wiring](wiring.md#if-the-stove-does-not-answer). Also unplug the Ceza Wi-Fi board. |
| Every write ends "not sent: unknown controller firmware" | The firmware code is not in the table. See [Setup](setup.md#a-firmware-code-the-table-does-not-list). |
| Every write ends "not sent: the board is set to read only" | Set `read_only: false` once the readings match the panel. |
| A command ends "not sent: …" or "not confirmed …" | Look the result up in [Command results](entities.md#command-results). |
| Sensors read `unknown` | The board does not reach the stove, or has not read the value yet. See [Safety, Faults](safety.md#faults). |
| The thermostat or a number whose range comes from the stove is missing, and the log says "the stove gave no limits in 10 s" | The board restarts once when it gets them, if they hold a usable range. After a restart by software, such as a flash over the air, it says "restart the board to get the thermostat and the numbers" instead: restart it by hand. See [Options](options.md#the-stoves-limits). |
| The thermostat or a number whose range comes from the stove is missing, and the log says "stove limits of `<code>` not used" | The stove gives no usable range for that code. See [Options](options.md#the-stoves-limits). |
| The thermostat is missing, and the log says "the thermostat is not available" | One of its three ranges is not usable, or its levels do not fit one digit. See [Options](options.md#the-stoves-limits). |
| A command ends "not sent: the stove's limits changed, restart the board" | The stove gives other limits than at this boot. Restart the board. See [Options](options.md#the-stoves-limits). |
| An entity is missing in the client | The device file does not list its key. See [Entities](entities.md#entity-keys). |
| No client shows the link to the stove, or a command result | The device file lists neither `stove_connected` nor `stove_last_command_result`. See [Entities](entities.md#entity-keys). |
| The board's clock is not the one you meant | The device file has two `time:` entries. Set `time_id` under `ceza_modbus:`. See [Setup](setup.md#the-boards-time). |
| The panel's date and time do not follow the board's clock | Set them on the panel. See [Entities](entities.md#chrono-programs-and-the-clock). |
| `esphome config` or a build stops with a text of the next section | Follow the fix of that text. |
| A build that fetches the component with `github://` fails | The repository is private: use the long form of `external_components:`. See [How it works](how-it-works.md#build-from-a-private-repository), a page for maintainers. |

## ESPHome config refuses the device file

`esphome config` and every build check the file before they build anything. These texts are the component's own
refusals, or ESPHome's text for a missing part. A refused file builds no firmware.

| Text | Fix |
| --- | --- |
| `[highest_power_level] is an invalid option for [ceza_modbus].` (also `room_fan_automatic_level`, `target_temperature_min`, `target_temperature_max`, `steps_min`, `steps_max`, `service_interval_max_hours`) | Remove the line: since v0.2.0 the board reads these limits from the stove. See [Options](options.md#the-stoves-limits). |
| `Component ceza_modbus requires baud rate 19200 for the uart referenced by uart_id.` | Set `baud_rate: 19200` in the `uart:` entry. |
| `Component ceza_modbus requires parity NONE for the uart referenced by uart_id.`, or `requires 8 data bits`, or `requires 1 stop bits` | Leave the parity, data bits and stop bits of the `uart:` entry at ESPHome's defaults, or set them to `NONE`, 8 and 1. |
| `Component ceza_modbus requires uart referenced by uart_id to declare a tx_pin` (or `a rx_pin`) | Set both `tx_pin` and `rx_pin` in the `uart:` entry. |
| `ceza_modbus needs rx_buffer_size of at least 1024 on its uart.` | Set `rx_buffer_size: 1024` in the `uart:` entry. |
| `Component ceza_modbus requires component uart.` | Add the `uart:` block. |
| `Component ceza_modbus requires component time.` | Add a `time:` entry. See [Setup](setup.md#the-boards-time). |
| `Component ceza_modbus requires component wifi.` | Add `wifi:`. The component reads the board's Wi-Fi. A board with Ethernet only is not supported. A file with `time: platform: sntp` or `api:` and no `wifi:` first gets `Component time.sntp requires component network.` or `Component api requires component network.` |
| `This component requires at least ESPHome version 2026.11.3.` | Update ESPHome. |
| `This feature is only available on [<Platform.ESP32: 'esp32'>].` | Use an ESP32 board. |
| ``This component needs the ESP-IDF framework: set `framework: type: esp-idf`.`` | Set `framework: type: esp-idf` under `esp32:`. |
| `Platform missing. You must include one of the available platform keys: …` | Add the `esp32:` block with your board. The component sets no board and no framework. |
| `a stove switch sends no command at boot: remove restore_mode.` (also `remove initial_state.`, `remove restore_state.`) | Remove that key from the switch. |
| `Inverted is not supported for this platform!.` (under a switch, with `inverted: true` or `inverted: false`) | Remove `inverted:` from the switch. With it, "off" would send the "on" command: a start, for "Stove". |
| `[min_value] is an invalid option for [target_temperature].` (also `max_value`, `step`, and the other numbers) | Remove the key. The stove's limits set every range. See [Options](options.md#the-stoves-limits). |
| `[restore_mode] is an invalid option for [climate.ceza_modbus].` | Remove the key. The thermostat restores nothing. |
| `[stove_type] is an invalid option for [ceza_modbus]. Please check the indentation.` (also `controller_family`, `register_table`) | Remove the key. The firmware has one controller family, and no key picks it. The board reads the stove's limits itself. |
| `Name cannot be None when esphome->friendly_name is not set!.` | The thermostat's default name makes it the device's main entity. Set `friendly_name:` under `esphome:`, or give the thermostat a `name:`. |

## Known limits

- The firmware was measured on one stove with one controller firmware (`D002` = `480611_06`). Three limits follow:
  - Part of the firmware has not run on a real stove.
  - "Pellet loading" and "Burner cleaning" have no time limit.
  - No fault stops the stove by itself.

  See [Safety, Before you use it](safety.md#before-you-use-it).
- The switches, the select and the thermostat keep their last state while the board cannot reach the stove.
  ESPHome cannot show them as unknown.
- One board serves one stove.
- The board reads the chrono programs, but no entity shows or sets them.
- The date and time on the stove's panel do not follow the clock the board sends. See
  [Entities](entities.md#chrono-programs-and-the-clock).
- Only boards with Wi-Fi work. The component reads the board's Wi-Fi, so a board on Ethernet is refused.
- Only the ESP-IDF framework and ESPHome 2026.11.3 or newer work. See
  [What you need](../README.md#what-you-need).

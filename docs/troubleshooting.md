# Troubleshooting

This page is for the person who installs and uses the firmware. It lists symptoms and their fixes. Then it lists
the known limits.

## Troubleshooting

| Symptom | Fix |
| --- | --- |
| "Stove connected" stays off | Check ground and the three resistors. Then swap the two data wires. See [Wiring](wiring.md#the-cable-for-a-board-with-a-grove-port). Also unplug the Ceza Wi-Fi board. |
| Every write ends "not sent: unknown controller firmware" | The firmware code is not in the table. See [Setup](setup.md#a-firmware-code-the-table-does-not-list). |
| Every write ends "not sent: the board is set to read only" | Set `stove_read_only: "false"` once the readings match the panel. |
| A command ends "not sent: …" or "not confirmed …" | Look the result up in [Command results](entities.md#command-results). |
| Sensors read `unknown` | The board does not reach the stove, or has not read the value yet. See [Safety, Faults](safety.md#faults). |
| ESPHome says `Couldn't find ID 'device_time'` or `ID device_time redefined!` | Give the device file one `time:` entry. Its id is the one `time_id` names, `device_time` by default. See [Setup](setup.md#the-boards-time). |
| The panel's date and time do not follow the board's clock | Set them on the panel. See [Entities](entities.md#chrono-programs-and-the-clock). |
| The build fails on a board with Ethernet | The bus package reads the board's Wi-Fi. Use a board with Wi-Fi. |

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
- Only boards with Wi-Fi work. The bus package reads the board's Wi-Fi, so a board on Ethernet does not build.
- Only the ESP-IDF framework works. It needs ESPHome 2026.11.3 or newer.

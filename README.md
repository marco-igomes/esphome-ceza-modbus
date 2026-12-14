# Ceza stove on an ESP32 board, with ESPHome

An ESP32 board that talks to a pellet stove's Ceza controller directly, over Modbus RTU, and shows the stove
in Home Assistant: readings, controls and one thermostat. No cloud, and no Ceza Wi-Fi board.

```
Home Assistant ──Wi-Fi──▶ ESP32 board ──Modbus RTU, 5 V──▶ stove controller (Ceza)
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
- **Start in read-only.** Set `stove_read_only: 'true'` for the first start on any stove. The board then
  only reads, and writes nothing.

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

The two codes say which program and which factory values the controller holds. A stove that reads the same
two codes likely keeps every value in the same place. With other codes, some values may sit elsewhere: start
read-only and compare each reading with the stove's panel.

What each part depends on:

| Part | Holds | Depends on |
| --- | --- | --- |
| `tables/` | where each value is kept | the controller board and its program, `D002` |
| `stoves/air-pellet-insert.yaml` | the entities and their ranges: 5 power levels, fan levels 1 to 6, target 5 to 40 °C | the kind of stove |
| `tests/fixtures/` | recorded values, such as the feeder, extractor and fan settings of each power level | the factory values of a 9 kW stove, `D011` |

No code here is tied to 9 kW; only the recorded values are. A stove of another power holds other factory
values, which the board reads from the stove itself.

## Boards

| Board | File | Sends on | Receives on | While the stove does not answer |
| --- | --- | --- | --- | --- |
| M5Stack Atom Lite | `boards/m5stack-atom-lite.yaml` | G26 | G32 | its LED blinks yellow |
| M5StickC Plus | `boards/m5stickc-plus.yaml` | G32 | G33 | its red LED is lit; its screen stays dark |
| Plain ESP32 development board | `boards/esp32-devkit.yaml` | GPIO17 | GPIO16 | nothing shows on the board |

Every board also has a "Stove connected" entity in Home Assistant. Another board is a file of eight lines:
see [Add a board](docs/how-it-works.md#add-a-board).

## Set it up

1. **Wire it.** Three resistors and four wires: [Wiring](docs/wiring.md).

   <img src="docs/images/cable-j4-to-grove.svg" alt="The cable from the stove's adapter board to the board's Grove port" width="520">

2. **Install it, read-only.** Copy this folder and the example, and start with `stove_read_only: 'true'`:
   [Setup](docs/setup.md).
3. **Compare.** The readings in Home Assistant must equal what the stove's panel shows.
4. **Turn writes on.** Only then set `stove_read_only: 'false'`.

## Pages

| Page | What is in it |
| --- | --- |
| [Wiring](docs/wiring.md) | The four wires, the resistors, the cable, the pins of each board |
| [Setup](docs/setup.md) | Install, the first start, the settings of a device file, what the board sends to the stove |
| [Entities](docs/entities.md) | What shows in Home Assistant, and what to know before you press things |
| [How it works](docs/how-it-works.md) | The layers, the protocol, how to add a stove or a board, the tests |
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

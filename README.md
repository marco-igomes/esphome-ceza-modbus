# Ceza stove on an ESP32 board, with ESPHome

An ESP32 board that talks to a pellet stove's Ceza controller directly, over Modbus RTU, and shows the stove
in Home Assistant: readings, controls and one thermostat. No cloud, and no Ceza Wi-Fi board.

```
Home Assistant ──Wi-Fi──▶ ESP32 board ──Modbus RTU, 5 V──▶ stove controller (Ceza)
```

The board takes the place of the stove's Ceza Wi-Fi board on the same plug. It asks the stove for its
registers about once a second, writes a setting when you change one, and reads it back to confirm.

## Read this first

- **Independent project.** Not made, checked or endorsed by Ceza or by any stove maker. "Ceza" and the stove
  names are used only to say what this works with.
- **It controls a heating appliance.** It can start a fire, stop one and change how it burns. A wrong
  register on another stove model could change a setting you did not mean to change. Use it at your own
  risk. Keep the stove's own panel within reach: it always works, with or without this board.
- **Measured on one stove.** Every register address here was found by listening to one stove. See
  [What is tested and what is not](#what-is-tested-and-what-is-not).
- **Start in read-only.** Set `stove_read_only: 'true'` for the first start on any stove. The board then
  only reads, and writes nothing.

## Supported

| Stove | Controller table | Status |
| --- | --- | --- |
| Air pellet insert, 9 kW | `tables/ceza-ph2-registers.h` | the stove everything was measured on |

| Board | File | Sends on | Receives on |
| --- | --- | --- | --- |
| M5StickC Plus | `boards/m5stickc-plus.yaml` | G32 | G33 |
| M5Stack Atom Lite | `boards/m5stack-atom-lite.yaml` | G26 | G32 |
| Plain ESP32 development board | `boards/esp32-devkit.yaml` | GPIO17 | GPIO16 |

## How it is built

Five layers. A new stove model or a new board adds one file to the last layers and changes nothing below.

```
device file            picks one stove file and one board file
  ├── stoves/          one file per stove model: its entities and their names
  │     ├── tables/    one file per controller family: where each Ceza code is kept (data only)
  │     └── core/
  │           ├── stove/   the stove by Ceza code: read a code, send a command, confirm it
  │           └── bus/     the Modbus master: frames, pacing, polling, writes with read-back
  └── boards/          one file per board: chip, UART pins, and what only that board has
```

| Layer | Files | Knows |
| --- | --- | --- |
| Bus | `core/bus/` | Modbus RTU, Ceza's own functions, pacing. No Ceza code, no stove model. |
| Stove | `core/stove/` | Ceza codes, commands and their results, states and alarms. No register address. |
| Table | `tables/` | Code → register, type, scale, bit. Data only. |
| Stove model | `stoves/` | The entities of one stove model. |
| Board | `boards/` | Board type, framework, pins. |

`core/` is plain C++ with no ESPHome in it (the two `*-esphome.h` files and `ceza-stove-climate.h` aside), so
it builds and runs on a computer. That is how the tests run.

## Wiring

The stove's Ceza Wi-Fi board hangs on a four-wire plug. This board uses the same four wires. **Unplug the
Ceza Wi-Fi board first:** two boards cannot both ask on the same wires.

| Wire | Colour on the measured stove | Carries |
| --- | --- | --- |
| Power | black | about 25 V DC |
| Ground | yellow | ground |
| Requests | grey | board → stove, 5 V logic |
| Answers | blue | stove → board, 5 V logic |

Check each wire with a meter before you connect anything: colours can differ on another stove.

The link is plain 5 V serial (19200 baud, 8 data bits, no parity, 1 stop bit). It is **not** RS-485: do not
use an RS-485 adapter.

```
stove                              board
answers  (5 V) ──[1 kΩ]──┬────────▶ receive pin
                         └─[2 kΩ]── ground
requests (5 V) ◀──[1 kΩ]─────────── send pin
ground         ──────────────────── GND
power  (25 V)  ──[step-down to 5 V]── 5 V in      (or power the board by USB: never both)
```

Parts, for any of the three boards:

- Three resistors: 1 kΩ in series on each data wire, and 2 kΩ from the receive pin to ground (two 1 kΩ in
  series also do). The measured stove pulls the requests wire up to 5 V itself, so the board only has to
  pull it low.
- Keep the 1 kΩ on the requests wire. With the send pin connected straight to the wire, the stove did not
  answer in the test. The reason is not known.
- A 3.3 V ↔ 5 V level shifter in place of the resistors should also work. It is not tested.
- A step-down converter from the power wire to 5 V, rated for at least 30 V in, if the stove powers the
  board. Never power the board from USB and from the stove at the same time.
- Ground is always connected, also when USB powers the board.

Per board:

- **M5StickC Plus.** Grove port: G32 (yellow) sends, G33 (white) receives, plus ground. The header at the
  top also works: set `stove_uart_tx_pin: GPIO25` (the pin marked G36) and `stove_uart_rx_pin: GPIO26` in
  the device file. The screen stays dark; the red LED is lit while the stove does not answer.
- **M5Stack Atom Lite.** Grove port: G26 (yellow) sends, G32 (white) receives, plus 5 V and ground.

A Grove cable's colours are not the stove's. On the measured stove black is 25 V and yellow is ground; on
a Grove cable black is ground and yellow is a data wire. Connect by what each wire carries, never by colour.
- **Plain ESP32 board.** GPIO17 sends, GPIO16 receives, 5 V on the VIN or 5V pin.

## Install

1. Copy this folder into your ESPHome config folder as `ceza-modbus/`.
2. Copy `examples/fireplace.yaml` beside that folder and change, in the copy:
   - `ceza_modbus_path: ceza-modbus`
   - the two `!include` lines to `ceza-modbus/stoves/…` and `ceza-modbus/boards/…`
   - the board line, to your board
3. Put your Wi-Fi name, Wi-Fi password and an API key in your `secrets.yaml`
   (`examples/secrets.example.yaml` lists the keys).
4. Keep `stove_read_only: 'true'`, install, and watch the log.
5. Check that "Stove connected" turns on and that the readings equal what the stove's own panel shows.
6. Only then set `stove_read_only: 'false'` and install again.

Substitutions a device file can set:

| Substitution | Default | Meaning |
| --- | --- | --- |
| `ceza_modbus_path` | `ceza-modbus` | This folder, from the device file's folder |
| `timezone` | `Etc/UTC` | Sets the local time sent to the stove's clock |
| `stove_read_only` | `'false'` | `'true'`: nothing is ever written to the stove |
| `stove_sends_board_info` | `'true'` | `'false'`: the board's network values and the clock are not sent |

## What the board sends to the stove

With `stove_read_only: 'true'`: only reads.

Otherwise, like a Ceza Wi-Fi board:

- When the stove starts answering, and every 15 minutes: its IP address, Wi-Fi name, Wi-Fi signal, the clock,
  and one state value. `stove_sends_board_info: 'false'` turns this off.
- A command, when you change a control in Home Assistant.

A restart of the board sends no command. Switches and the thermostat do not restore a saved state.

## Entities of the air pellet insert

| Kind | Entities |
| --- | --- |
| Thermostat | off / heat (manual) / auto, target temperature, fan mode, presets PL1 to PL5 |
| Sensors | room temperature, fumes temperature, fumes extractor speed and target speed, pellet consumption, pellet feeder ratio, room fan speed, combustion airflow, operating hours, hours since and until service, current on time, combustion air offset and pellet recipe as percent |
| State | stove state, logic state code, execution state code, alarm code, alarm message, stove alarm, service due |
| Numbers | target temperature, power level, room fan level, combustion air offset, pellet recipe, hours since service, service interval |
| Switches | stove, eco stop, room thermostat, pellet loading, burner cleaning |
| Other | stove mode (manual / automatic), clear alarm, reset service time |
| Diagnostics | stove connected, request count, failed request count, commands sent count, last command result, dump stove statuses |

Good to know before you press things:

- **Clear alarm starts the stove.** After an alarm is cleared the stove lights again by itself.
- **Eco stop with the room thermostat on stops the fire at once** when nothing is wired to the stove's
  thermostat terminal.
- Setting a target temperature on the thermostat switches the stove to automatic mode. Choosing a preset
  switches it to manual mode.
- Pellet loading and burner cleaning start only with the stove off.
- "Stove last command result" says how each command ended: `confirmed`, or why not.

## Add a stove model

1. Copy `stoves/air-pellet-insert.yaml` to a file named after the model.
2. Keep, remove or add entities. An entity names a Ceza code as text: `ceza_modbus::get_number_if_connected("D508")`,
   `ceza_modbus::send_command("E001", x)`.
3. Keep the refresh list at the end in step with the entities (`tests/check_refresh_list.py` checks it).
4. Start read-only and compare every reading with the stove's panel. Press "Dump stove statuses" to log
   every code of the table with the value your stove holds.

If the stove has another controller family, its codes may sit in other registers. Then it needs its own
table: a new file in `tables/` with the same shape as `ceza-ph2-registers.h`, listed in the stove file's
`includes`. Nothing in `core/` changes.

## Add a board

Copy `boards/esp32-devkit.yaml` and set the board type and the two pins:

```yaml
substitutions:
  stove_uart_tx_pin: GPIO17
  stove_uart_rx_pin: GPIO16

esp32:
  board: esp32dev
  framework:
    type: esp-idf
```

Keep the ESP-IDF framework. The code does not compile with the Arduino framework: Arduino defines `INPUT`,
a name this code uses.

Anything only that board has (a screen, a power chip, an LED) goes in the same file.

## The protocol, in short

Modbus RTU, stove address 1. Standard functions 0x03 (read settings), 0x04 (read readings) and 0x10 (write
settings), and three of Ceza's own:

| Function | Does |
| --- | --- |
| 0x41 | gives the minimum, maximum and step of each setting |
| 0x42 | clears the alarm |
| 0x43 | pellet loading, fumes extractor, set the clock, read and write the six timer programs |

A Ceza code is a letter and three digits, such as `E001`. The table maps each code to a register. The code
ids are Ceza's; the short names in this project's comments are our own.

Each row of the table says how sure it is:

| Certainty | Rows | Meaning |
| --- | --- | --- |
| confirmed | 464 | seen changing with the code, or only one register fits |
| likely | 50 | fits by value or time, not proven |
| order assumed | 30 | a group of codes fits a group of registers; the order inside the group is assumed |

## What is tested and what is not

Tested:

- 161 tests on a computer: frames and checksums against recorded frames, the master's pacing and writes,
  the table's shape, every kind of command, and a replay of three recorded poll rounds of the stove (fire
  on, alarm, off) that checks the value of every code of the table.
- The firmware compiles for the three boards.
- One M5StickC Plus read a real stove through the resistors above, on its Grove port and on its header, in
  read-only, with the stove off: about 500 requests in one minute, none failed. State, room temperature,
  target temperature and power level matched the stove's display. That test had two 1 kΩ in series as the
  2 kΩ. With one 2 kΩ, on the Grove port: 538 requests in one minute, none failed.
- The same board, on its header, wrote one setting: the target temperature one degree up and back. The
  stove accepted both, the read-back confirmed both, and the stove's display showed the new value.
- One M5Stack Atom Lite on an Atomic PortABC base read the same stove through a soldered cable with the
  three resistors, on the base's Port C (G22 sends on the yellow wire, G19 receives on the white wire,
  both pins set in the device file), in read-only: about 530 requests in one minute, none failed.
  It then wrote the target temperature one degree up and back: the stove accepted both, the read-back
  confirmed both, and the stove's display showed the new value.
  It then started the stove: the stove accepted the command, reported "igniting" and ran its fumes
  extractor, and reading went on with no failed request.

Not tested:

- **Every write but the target temperature and the start.** Each other command (the stop included), the
  board's network values and the clock are built from recorded frames and have not run on hardware.
- Reading for more than a few minutes, and reading through a whole burn.
- The M5Stack Atom Lite on its own Grove port (the pins of `boards/m5stack-atom-lite.yaml`), and the plain
  ESP32 board on a stove.
- What the stove does when no Ceza Wi-Fi board writes its values for a long time.
- Any other stove model, and any stove that heats water. Its codes are in the table, read from a stove with
  no water circuit.
- The M5StickC Plus backlight switch-off.

## Tests

```bash
make -C tests
```

Needs a C++17 compiler and Python 3. It builds and runs the six test programs, then two checks:

- `check_private_data.py` fails when a file here holds an IP address, a MAC address, an e-mail address, a
  written-out Wi-Fi name or key, or a fixture frame with a private value. Run it before you publish a fork.
- `check_refresh_list.py` fails when a stove file's refresh list misses a polled entity.

The fixtures in `tests/fixtures/` are cut from recordings of one stove. The board's IP address and the
technical menu's password were replaced.

## Licence

[CC BY-NC-SA 4.0](LICENSE). Use it, change it and share it, with credit and under the same licence. Not for
commercial use.

- Credit: the name in `LICENSE` and a link to this repository.
- Commercial use, as part of a product or a service, free or paid, the register table included, needs
  written permission. Ask first.
- Contributions are welcome. By contributing you agree that your contribution is under this licence, and
  that the maintainer may also license it under other terms.

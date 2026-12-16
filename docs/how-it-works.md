# How it works

## The layers

Five layers. A new kind of stove or a new board adds one file to the last layers and changes nothing below.

```
device file            picks one stove file and one board file
  ├── stoves/          one file per kind of stove: its entities and their names
  │     ├── tables/    one file per controller family: where each Ceza code is kept (data only)
  │     └── core/
  │           ├── stove/   the stove by Ceza code: read a code, send a command, confirm it
  │           └── bus/     the Modbus master: frames, pacing, polling, writes with read-back
  └── boards/          one file per board: chip and UART pins, and what only that board has
```

| Layer | Files | Holds | Never holds |
| --- | --- | --- | --- |
| Bus | `core/bus/` | Modbus RTU, Ceza's own functions, pacing, the link. Whether a write may go it gets as one yes or no from the layer above | a Ceza code, a register address |
| Stove | `core/stove/` | Ceza codes, commands and their checks, results, states and alarms, the thermostat: the same for every stove | a register address, a value of one stove |
| Table | `tables/` | code → register, type, scale, bit, and the values of one controller family. Data only | logic, a value of one stove |
| Kind of stove | `stoves/` | what one type and model has: its entities, their names and their ranges. YAML only | a rule about a command, C++ |
| Board | `boards/` | board type, framework, pins, the board's own parts | a command, a Ceza code |

The type of a stove (air or water) and its model are values its controller holds, such as the stove type
(`C000`), the number of power levels (`C003`) and of fans (`C002`), and hydro on or off (`F700`). These four
meanings come from Ceza's code list, not checked on a stove. They are not another program. So the checks, the
commands and the thermostat in `core/` are meant to be the same for every stove, and a stove file only says which entities a stove has, in which ranges, and which register table it
reads by default (`stove_register_table`). Only one stove was measured ([What is tested](tested.md)): on
another one this is not proven.

`core/` is plain C++ with no ESPHome in it (the two `*-esphome.h` files and `ceza-stove-climate.h` aside), so
it builds and runs on a computer. That is how the tests run.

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

## Add a kind of stove

1. Copy `stoves/air-pellet-insert.yaml` to a file named after the kind of stove.
2. Keep, remove or add entities. An entity names a Ceza code as text:
   `ceza_modbus::get_number_if_connected("D508")`, `ceza_modbus::send_command("E001", x)`.
3. Keep the refresh list at the end in step with the entities (`tests/check_refresh_list.py` checks it).
4. Start read-only and compare every reading with the stove's panel. Press "Dump stove statuses" to log
   every code of the table with the value your stove holds.

If the stove has another controller family, its codes may sit in other registers. Then it needs its own
table: a new file in `tables/` with the same shape as `ceza-ph2-registers.h`, listed in the stove file's
`includes`. Nothing in `core/` changes.

## Add a board

Copy `boards/esp32-devkit.yaml` and set the board type and the two pins. Pick pins that are free on your
board. The board files here were built only for classic ESP32 boards (not S2, S3, C3 or C6):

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

Anything only that board has (a screen, a power chip, an LED) goes in the same file, as
`boards/m5stickc-plus.yaml` does.

## Tests

```bash
make -C tests
```

Needs a C++17 compiler and Python 3. It builds and runs the six test programs, then two checks:

- `check_private_data.py` fails when a file here holds an IP address, a MAC address, an e-mail address, a
  written-out Wi-Fi name or key, or a fixture frame with a private value. Run it before you publish a fork.
- `check_refresh_list.py` fails when a stove file's refresh list misses a polled entity.

The fixtures in `tests/fixtures/` are cut from recordings of one stove. The board's IP address, the technical
menu's password and the brand and model names the stove holds were replaced.

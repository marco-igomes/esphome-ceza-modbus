# How it works

For a maintainer: what the code does not show by itself. The code, its comments and `tests/` hold the rest.

## The layers

A new kind of stove or a new board adds one file to the last layers and changes nothing below. The arrows show
what includes what.

```
device file ──┬──▶ stoves/<stove>.yaml  one file per kind of stove: its entities and their names
              │      ├──▶ tables/       one file per controller family: where each Ceza code is kept (data only)
              │      ├──▶ core/stove/   the stove by Ceza code: read a code, send a command, confirm it
              │      └──▶ core/bus/     the Modbus master: frames, pacing, polling, writes with read-back
              └──▶ boards/<board>.yaml  one file per board: chip and UART pins, and what only that board has
```

| Layer | Files | Holds | Never holds |
| --- | --- | --- | --- |
| Bus | `core/bus/` | Modbus RTU, Ceza's own functions, pacing, the link. Whether a write may go it gets as one yes or no from the layer above | a Ceza code, a register address |
| Stove | `core/stove/` | Ceza codes, commands and their checks, results, states and alarms, the thermostat: the same for every stove | a register address, a value of one stove |
| Table | `tables/` | code → register, type, scale, bit, and the values of one controller family. Data only | logic, a value of one stove |
| Kind of stove | `stoves/` | what one type and model has: its entities, their names, their ranges and its default register table. YAML only | a rule about a command, C++ |
| Board | `boards/` | board type, framework, pins, the board's own parts | a command, a Ceza code |

- A layer uses only the layers under it. A lower layer gets what it needs from above as a value handed in
  (`BusProfile`, `StoveProfile`, `CodeTable`, a function argument, a substitution).
- The type of a stove (air or water) and its model are values its controller holds: the stove type (`C000`), the
  number of power levels (`C003`) and of fans (`C002`), hydro on or off (`F700`). They are not another program,
  so the checks, the commands and the thermostat in `core/` are meant to be the same for every stove. Only one
  stove was read ([What is tested](tested.md)).
- No code here is tied to 9 kW; only the recorded values in `tests/fixtures/` are. A stove of another power holds
  other factory values, which the board reads and logs but does not use.
- `core/` is plain C++ with no ESPHome in it (the `*-esphome.h` files and `ceza-stove-climate.h` aside), so it
  builds and runs on a computer. That is how the tests run.

| Part | Depends on |
| --- | --- |
| `core/` | the Ceza protocol, not the kind of stove (measured on one stove) |
| `tables/` | the controller board and its program, `D002` |
| `stoves/air-pellet-insert.yaml` | the kind of stove: its type and model |
| `tests/fixtures/` | the factory values of a 9 kW stove, `D011` |

## The data flow

### One poll

```
interval 10 ms ──▶ loop_bus ──▶ Bus: next request of the round (0x03 / 0x04 on a POLL_BLOCKS block)
                                 └── answer ──▶ register image, block marked fresh
interval 50 ms ──▶ loop_stove ──▶ Stove::loop: ends the commands the stove reported, or did not in time
entity update ──▶ Stove::get_number_if_connected("D508") ──▶ table row ──▶ register image ──▶ value
```

A block not answered for `Bus::stale_block_ms` reads nothing. The stove's readings are one block (the input
registers: firmware code, alarm, logic state, stove state). What a client sees then: [Safety](safety.md#faults).

### One command

```
switch "Stove" on ──▶ send_start ──▶ Stove::send: its checks, in this order (Where each rule lives)
                       └── Bus::write_register_bits ──▶ queued
                             ├── at its turn the bus asks again (Bus::is_write_allowed, set by Stove):
                             │     no  ──▶ "controller firmware unread or unknown"
                             │     yes ──▶ 0x03 read ──▶ bit already set? "already set"
                             │               └── else 0x10 write ──▶ read-back ──▶ confirmed, or why not
                             └── every branch ──▶ "Stove last command result" and the log
```

### The order of requests

- The master sends one request at a time, and paces its requests as a Ceza Wi-Fi board does.
- A command's requests go before those of the poll round, one after the other: nothing goes between them.
- After a request with no valid answer, the next request is the poll of the readings block (0x04). No other
  request has that function and size, so an answer that comes late lands in that poll and fails it, instead of
  passing for a command's answer. Commands wait for that poll, except "Stove" off and the thermostat's off
  (`F000` = 0), which go first.
- When the readings block was last read, and last polled, more than `Bus::input_block_max_age_ms` ago, one poll
  of it goes before the next command, "Stove" off included.
- At link-up the board asks for the limits of every block of settings (0x41). Each poll round asks again for one
  block the stove has not given yet, in turn.
- An answer more than about 1.4 s late, after the stove already answered a later request, can still pass for
  another request's answer.

## Where each rule lives

The rules themselves are in the code; [Safety](safety.md) says what a user sees.

| Rule | File and function |
| --- | --- |
| The order of a command's checks | `Stove::send`, `core/stove/ceza-stove.h` |
| Writable code, read only, link up, firmware code read and known | `Stove::is_sendable`, `Stove::is_write_allowed` (set on `Bus` as the wire's own refusal) |
| Alarm and stove state read recently enough for a start | `Stove::is_start_state_fresh`, `Stove::start_state_max_age_ms` |
| No start with an alarm | `Stove::is_free_of_alarm` |
| No start during or just after a motor run; no motor run around a stove start | `Stove::is_free_of_motor_run` |
| The same start not repeated | `Stove::is_rate_limited`, `Stove::start_rate_limit_ms` |
| A stop is never refused by a start check | `Stove::is_stove_stop` and the order in `Stove::send` |
| How a motor run shows on, and the wait of "Burner cleaning" | `Stove::is_motor_run_shown_on` |
| Which commands are start-type | `START_COMMANDS`, `core/stove/ceza-stove.h` |
| The wait for a command's turn, how many wait, the wire's own refusals | `Bus` members `command_max_age_ms`, `max_waiting_writes`; `core/bus/ceza-bus.h` |
| The result texts | `command_result_to_string`, beside `CommandResult`, `core/stove/ceza-stove.h` |
| The frames of functions 0x41 to 0x43 (limits, clear alarm, motor runs, the clock, the six chrono programs) | `core/bus/ceza-functions.h` |
| Every wait and limit of the board (values and meaning) | the members with a default in `Bus` and `Stove`; the `interval:` entries of `core/bus/ceza-bus.yaml` (10 ms bus loop) and `core/stove/ceza-stove.yaml` (50 ms stove loop, 1 s on time); `REFRESH_INTERVAL_MS` in `core/stove/ceza-stove-esphome.h` |
| No switch or thermostat restores a state, no `api: actions:`, no web server, no MQTT, pellet loading and burner cleaning are `entity_category: config` | `tests/check-stove-safety.py` |
| Which code is kept where | `tables/ceza-ph2-registers.h` |

## Ceza codes

A Ceza code is a letter and three digits, such as `E001`. The table maps each code to a register. The code ids
are Ceza's; the short names in this project's comments are our own.

| Letter | Kind |
| --- | --- |
| C | configuration |
| D | readings and states, such as `D012` the alarm and `D009` the stove state |
| E | settings with a range, such as `E001` the target temperature |
| F | on/off settings, such as `F000` the stove on or off |
| H, L, P | the parameters of each level the stove runs through: shutdown and cleaning, ignition, power |
| Z | the chrono programs |

- "Ph2" is Ceza's name for the controller family of the table (`tables/ceza-ph2-registers.h`). Another family
  keeps its codes in other registers and gets a table of its own. That another family uses the same codes is not
  checked: no other family was read.
- The meanings of the codes are in the comments of the stove file and the table. There is no separate glossary.
- A code not in the table reads unknown and sends nothing ("not sent: the code cannot be written").
- A code is written as Ceza writes it: `F000`, `D012`. A value is `code` = value: `F000` = 1.
- A start is `F000` = 1. A start-type command is one that can light the stove or start a motor run: `F000` = 1,
  `D012` = 0, `F004` = 0, `F003` = 0, `D100` = 1, `D104` = 1 (`START_COMMANDS`). A motor run is pellet loading
  (`D100` = 1) or burner cleaning (`D104` = 1); the stove shows either as logic state (`D006`) 10.
- Each command ends with one result: [Command results](entities.md#command-results).
- The rows of the table not proven on the stove: [What is tested](tested.md#table-rows-not-proven).

## Add a kind of stove

1. Copy `stoves/air-pellet-insert.yaml` to a file named after the kind of stove.
2. Keep, remove or add entities. An entity names a Ceza code as text:
   `ceza_modbus::get_number_if_connected("D508")`, `ceza_modbus::send_command("E001", x, "number Target
   temperature")`. The last argument names who sent the command, for the log. A stove file holds entities, names
   and ranges only. A rule about when a command may go belongs in `core/stove/`, for every stove.
3. Keep the refresh list at the end in step with the entities (`tests/check-refresh-list.py` checks it): it names
   every polled entity, so each shows a new value within a second. Each stove file keeps its own list. Keep also
   the thermostat's presets and fan modes in step with the substitutions (`tests/check-climate-lists.py`). A stove
   file with a climate entity lists `core/stove/ceza-stove-climate.h` in its own includes.
4. Start read-only and compare every reading with the stove's panel. Press "Log stove values" to log every code
   of the table with the value your stove holds.

If the stove has another controller family, its codes may sit in other registers. Then it needs its own table.
Nothing in `core/` changes.

1. Add a new file in `tables/` with the same shape as `ceza-ph2-registers.h`: its registers, its `STOVE_PROFILE`
   and the firmware codes it lists. Keep the rows sorted by code. Prove its `D002` row on the stove first: the
   firmware check reads it.
2. End it with `bus_profile()`, `code_table()` and `stove_profile()`, as `ceza-ph2-registers.h` does; their fields
   are in `struct BusProfile` (`core/bus/ceza-bus.h`) and `struct StoveProfile` (`core/stove/ceza-stove.h`).
3. Give it a file name no other include of the device uses: ESPHome copies an included file under its name only.
4. Name it in the substitution `stove_register_table`. A device includes one table only. A new stove file of that
   family sets its own default there; a device file sets it only to override, such as
   `stove_register_table: ceza-<family>-registers.h`.
5. Build the tests against it: `make -C tests TABLE=<file>`. They expect the Ph2 values, so they fail until that
   family's values are written into them.

A name that is not a file of `tables/` stops `esphome config`. A table of another family than the stove's shows
wrong readings, and by default refuses every write while the stove's `D002` is not in its firmware list.

## Add a board

Copy `boards/esp32-devkit.yaml` and set the board type and the two pins. Pick pins that are free on your board:

```yaml
substitutions:
  stove_uart_tx_pin: GPIO17
  stove_uart_rx_pin: GPIO16

esp32:
  board: esp32dev
  framework:
    type: esp-idf
```

- The board files were built only for classic ESP32 boards (not S2, S3, C3 or C6).
- Keep the ESP-IDF framework: it is the only one these files were built with, and the stove code reads NVS, which
  is ESP-IDF's.
- The bus package reads the board's Wi-Fi (`wifi_info`), so the board needs Wi-Fi.
- Anything only that board has (a screen, a power chip, an LED) goes in the same file, as
  `boards/m5stickc-plus.yaml` does. Each board file decides what its LED shows, if anything; the Atom Lite keeps
  its LED in a file of its own, `boards/m5stack-atom-lite-led.yaml`.
- Add the board's pins to the table in [Wiring](wiring.md#the-pins-of-each-board).

## Tests

From this folder, on a computer with a C++20 compiler and Python 3.9 or newer:

```bash
make -C tests
```

It builds and runs every test program, then every `check-*.py` script of the folder. It sends nothing to a stove.
One test program runs one test with its name, and lists its tests with `--list`, such as
`tests/build/ceza-stove-tests --list`. The tests on a real stove are yours to run: [Live tests](live-tests.md).

| Test program | Covers |
| --- | --- |
| `modbus-rtu-tests.cpp` | Modbus RTU frames and checksums, against recorded frames |
| `ceza-functions-tests.cpp` | Ceza's functions 0x41 to 0x43: limits, clear alarm, motor runs, the clock, chrono programs |
| `ceza-bus-tests.cpp` | the master: pacing, the poll round, the link, the register image, writes with read-back, the board info and the clock |
| `register-table-tests.cpp` | the table's shape and data |
| `ceza-stove-tests.cpp` | every kind of command with its checks and results, the starts, the motor runs, the link loss, the firmware check, the on time |
| `ceza-stove-climate-tests.cpp` | the thermostat's words and commands |
| `replay-tests.cpp` | the recorded poll rounds of the stove (fire on, alarm, off), the value of every code of the table |

| Check script | Fails when |
| --- | --- |
| `check-private-data.py` | a file here holds an IP address, a MAC address, an e-mail address, a Wi-Fi name, password, key (`api_encryption_key` included), token, PSK or user name written out in a YAML file (not in a `.md` file), a value in `examples/secrets.example.yaml` that is not a placeholder, or a fixture frame with a private value. Run it before you publish a fork. `.gitignore` keeps a `secrets.yaml` in this folder out of git |
| `check-refresh-list.py` | a stove file's refresh list misses a polled entity |
| `check-climate-lists.py` | a stove file's thermostat presets or fan modes do not match its substitutions |
| `check-stove-safety.py` | a YAML file's switch restores a state; its thermostat is not `NO_RESTORE`; a lambda starts the stove or sends `D012` another way than `send_start` and `send_clear_alarm`; a lambda calls a write of the bus (`write_registers`, `write_register_bits`, `clear_alarm`, `run_motor`, `write_chrono_program`) or `stove().send`; a lambda names the master's write check, read only, transmit, `allow_unknown_firmware` or a wait or limit of the bus or the stove (only `setup_bus` and `setup_stove` may, once each in their own `core/` package); a pellet loading or burner cleaning switch (the code as text or as its name in `codes::`) is not `entity_category: config`; or a YAML file here adds `api: actions:` (or `services:`), `web_server:` or `mqtt:` |

- The fixtures in `tests/fixtures/` are cut from recordings of one stove. The board's IP address, the technical
  menu's password and the brand and model names the stove holds were replaced.
- Loop timing: the stove tests that use `for_every_board_loop_timing` run the bus loop every 10 ms and the stove
  loop every 50 ms, as on the board, with the stove loop 10 to 50 ms after a bus loop, in both orders, and with
  the stove loop after the command held 0, 50 or 200 ms late. They show that a command taken just before the
  firmware code reads another code ends unsent, however the two loops line up. Two more tests run the same
  phases: a clear waiting through a link loss, with the stove loop held 0, 50, 200 or 1000 ms late
  (`a_clear_waiting_through_a_link_loss_starts_nothing_however_the_board_loops_line_up`), and the wait after a
  motor-run start, held 0, 50 or 200 ms late
  (`the_wait_after_a_motor_run_start_holds_until_10_s_after_its_frame_at_the_board_loop_timings`). None runs
  ESPHome's own scheduler, nor a stove loop held later than that. Most other tests run both loops every 5 ms.

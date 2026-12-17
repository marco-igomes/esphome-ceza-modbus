# How it works

This page is for a maintainer. It covers what the code does not show by itself. The code, its comments and
`tests/` hold the rest.

## The layers

A new kind of stove or a new board adds one file to the top layers. It changes nothing below them. In the drawing,
each arrow points from a file to the files it includes.

```
device file
   │
   ├──▶ stoves/<stove>.yaml
   │      │
   │      ├──▶ tables/
   │      ├──▶ core/stove/
   │      └──▶ core/bus/
   │
   └──▶ boards/<board>.yaml
```

- `stoves/<stove>.yaml`: one file per kind of stove: its entities and their names.
- `tables/`: one file per controller family: where each Ceza code is kept (data only).
- `core/stove/`: the stove by Ceza code: read a code, send a command, confirm it.
- `core/bus/`: the Modbus master: frames, pacing, polling, writes with read-back.
- `boards/<board>.yaml`: one file per board: chip and UART pins, and what only that board has.

| Layer | Files | Holds | Never holds |
| --- | --- | --- | --- |
| Bus | `core/bus/` | Modbus RTU, Ceza's own functions, pacing, the link. Whether a write may go it gets as one yes or no from the layer above | a Ceza code, a register address |
| Stove | `core/stove/` | Ceza codes, commands and their checks, results, states and alarms: the same for every stove | a register address, a value of one stove |
| ESPHome side of the bus | `core/bus/ceza-bus-esphome.h` | the board's one `bus()`, its loop and log lines; `setup_bus`, which the bus package calls once at boot with the UART and the options | a check that decides whether a command may go |
| ESPHome side of the stove | `core/stove/ceza-stove-esphome.h` | the board's one `stove()`, its loop and log lines, the on time kept in NVS, and the `get_` and `send_` helpers a lambda calls; `setup_stove`, which the stove package calls once at boot | a check that decides whether a command may go: every command goes through `Stove` |
| Thermostat | `core/stove/ceza-stove-climate.h` | the climate entity's presets, fan modes and action, and which commands one thermostat change sends | a check that decides whether a command may go |
| Table | `tables/` | code → register, type, scale, bit, and the values of one controller family, the controller board and its program, as its firmware code `D002` names them. Data only | logic, a value of one stove |
| Kind of stove | `stoves/` | what one type and model has: its entities, their names, their ranges and its default register table. YAML only | a rule about a command, C++ |
| Board | `boards/` | board type, framework, pins, the board's own parts | a command, a Ceza code |

- A layer uses only the layers under it. A lower layer gets what it needs from above as a value handed in. That
  value is a `BusProfile`, a `StoveProfile`, a `CodeTable`, a function argument or a substitution.
- The controller holds the type of a stove (air or water) and its model as values:
  - the stove type (`C000`);
  - the number of power levels (`C003`);
  - the number of fans (`C002`);
  - hydro on or off (`F700`).

  They are not another program. So the checks, the commands and the thermostat in `core/` are meant to be the same
  for every stove. See [What is tested](tested.md) for the stove they were read on.
- No code here is tied to 9 kW. Only the recorded values in `tests/fixtures/` are. They are the factory values of
  a 9 kW stove, as its parameters code `D011` names them. A stove of another power holds other factory values. The
  board reads and logs them but does not use them.
- `core/` is plain C++ with no ESPHome in it. The `*-esphome.h` files and `ceza-stove-climate.h` are the
  exceptions. So `core/` builds and runs on a computer. That is how the tests run.

## The data flow

### One poll

The board asks the stove for its registers about once a second.

```
interval 10 ms
   │
   ▼
loop_bus
   │
   ▼
Bus: next request of the round (0x03 / 0x04 on a POLL_BLOCKS block)
   └── answer ──▶ register image, block marked fresh

interval 50 ms
   │
   ▼
loop_stove
   │
   ▼
Stove::loop: ends the commands the stove reported, or did not in time

entity update
   │
   ▼
Stove::get_number_if_connected("D508")
   │
   ▼
table row
   │
   ▼
register image
   │
   ▼
value
```

A block reads nothing once the request of its last good read is `Bus::stale_block_ms` old. On the Ph2 table, the
stove's readings are one block. That block holds the input registers: firmware code, alarm, logic state and stove
state. See [Safety](safety.md#faults) for what a client sees then.

### One command

The board writes a setting when you change one, and reads it back to confirm.

```
switch "Stove" on
   │
   ▼
send_start
   │
   ▼
Stove::send: its checks, in this order (Where each rule lives)
   │
   ▼
Bus::write_register_bits ──▶ queued
   │
   ▼
at its turn the bus asks again (Bus::is_write_allowed, set by Stove):
   ├── no  ──▶ "controller firmware unread or unknown"
   └── yes ──▶ 0x03 read ──▶ bit already set? "already set"
                  └── else 0x10 write ──▶ read-back ──▶ confirmed, or why not

every branch ──▶ "Stove last command result" and the log
```

### The order of requests

- The master sends one request at a time. It paces its requests as a Ceza Wi-Fi board does. See
  [Sources](tested.md#sources) for the recordings.
- A command's requests go before those of the poll round, one after the other. Nothing goes between them.
- After a request with no valid answer, the next request is the poll of the input block (0x04). No other
  request has that function and size. So an answer that comes late lands in that poll and fails it. It cannot
  pass for a command's answer. Commands wait for that poll. "Stove" off and the thermostat's off (`F000` = 0) go
  first instead.
- When the input block was last polled more than `Bus::input_block_max_age_ms` ago, one poll of it goes before
  the next command. This holds for "Stove" off too.
- At link-up the board asks for the limits of every block of settings (0x41). Each poll round then asks again for
  one block the stove has not given yet, in turn.
- An answer more than about 1.4 s late can still pass for another request's answer. This happens when the stove
  already answered a later request.

## Where each rule lives

The rules themselves are in the code. See [Safety](safety.md) for what a user sees.

| Rule | File and function |
| --- | --- |
| The order of a command's checks | `Stove::send`, `core/stove/ceza-stove.h` |
| Writable code, read only, link up, firmware code read and known | `Stove::is_sendable`, `Stove::is_write_allowed` (set on `Bus` as the wire's own refusal) |
| Alarm and stove state read recently enough for a start | `Stove::is_start_state_fresh`, `Stove::is_start_state_read`, `Stove::start_state_max_age_ms` |
| No start with an alarm | `Stove::is_free_of_alarm` |
| No start during or just after a motor run; no motor run around a stove start | `Stove::is_free_of_motor_run` |
| The same start not repeated | `Stove::is_rate_limited`, `Stove::start_rate_limit_ms` |
| A stop is never refused by a start check | `is_start_command` (a stop is not start-type) and the order in `Stove::send` |
| How a motor run shows on, and the wait of "Burner cleaning" | `Stove::is_motor_run_shown_on` |
| Which commands are start-type | `START_COMMANDS`, `core/stove/ceza-stove.h` |
| The wait for a command's turn, how many wait, the wire's own refusals | `Bus` members `command_max_age_ms`, `max_waiting_writes`; `core/bus/ceza-bus.h` |
| The result texts | `command_result_to_string`, beside `CommandResult`, `core/stove/ceza-stove.h` |
| The frames of functions 0x41 to 0x43 (limits, clear alarm, motor runs, the clock, the six chrono programs) | `core/bus/ceza-functions.h` |
| Every wait and limit of the board (values and meaning) | the members with a default in `Bus` and `Stove`; the `interval:` entries of `core/bus/ceza-bus.yaml` (10 ms bus loop) and `core/stove/ceza-stove.yaml` (50 ms stove loop, 1 s on time); `REFRESH_INTERVAL_MS` in `core/stove/ceza-stove-esphome.h` |
| No switch or thermostat restores a state, no `api: actions:`, no web server, no MQTT, pellet loading and burner cleaning are `entity_category: config` | the stove file and the example device file; `tests/check-stove-safety.py` checks every YAML of the folder |
| Which code is kept where | `tables/ceza-ph2-registers.h` |
| The board's time: every package reads it through the substitution `time_id` | `core/bus/ceza-bus.yaml` (the default `device_time`); `tests/check-time-id.py` fails on any other way to read a time |

## Ceza codes

A Ceza code is a letter and three digits, such as `E001`. The table maps each code to a register. The code ids
are Ceza's. The names beside them in the comments of the stove file and the table are this project's.

| Letter | Kind |
| --- | --- |
| C | configuration |
| D | readings and states, such as `D012` the alarm and `D009` the stove state |
| E | settings with a range, such as `E001` the target temperature |
| F | on/off settings, such as `F000` the stove on or off |
| H, L, P | the parameters of each level the stove runs through: shutdown and cleaning, ignition, power |
| Z | the chrono programs |

- "Ph2" is Ceza's name for the controller family of the table (`tables/ceza-ph2-registers.h`). Another family
  keeps its codes in other registers and gets a table of its own. Nobody checked whether another family uses the
  same codes, because no other family was read.
- Most codes have no meaning written in this folder, because Ceza's own code list is not published. See
  [Sources](tested.md#sources).
- To add a code to a table, do these steps:
  1. Write its row with the fields the table's first comment names.
  2. Keep the rows sorted by code.
  3. Prove the row on the stove before an entity sends it. Read it only, against the stove's panel.

  The tests check the order and that its registers sit in a poll block.
- A code not in the table reads unknown and sends nothing ("not sent: the code cannot be written").
- A code is written as Ceza writes it, such as `F000` or `D012`. A value is written `code` = value, such as
  `F000` = 1.
- A start is `F000` = 1. A start-type command is one that can light the stove or start a motor run.
  `START_COMMANDS` lists them. See [Safety](safety.md#the-start-checks) for how they read to a user.
- A motor run is pellet loading (`D100` = 1) or burner cleaning (`D104` = 1). The stove shows either as logic
  state (`D006`) 10.
- Each command ends with one result. See [Command results](entities.md#command-results).
- See [What is tested](tested.md#table-rows-not-proven) for the rows of the table not proven on the stove.

## Add a kind of stove

1. Copy `stoves/air-pellet-insert.yaml` to a file named after the kind of stove.
2. Keep, remove or add entities. An entity names a Ceza code as text. For example:
   `ceza_modbus::get_number_if_connected("D508")` and `ceza_modbus::send_command("E001", x, "number Target
   temperature")`. The last argument names who sent the command, for the log.
   - A stove file holds entities, names and ranges only.
   - A rule about when a command may go belongs in `core/stove/`, for every stove.
   - The core packages read none of the stove file's substitutions. They need only the table it lists in its
     `includes:` (`stove_register_table`).
   - Its own entities and thermostat read its ranges and levels.
3. Keep the refresh list in step with the entities. `tests/check-refresh-list.py` checks it. The list is the
   `interval:` entry under "REFRESH" at the end of the stove file. Each stove file keeps its own list.
   - It runs every 20 ms and calls `update()` on every polled entity when `is_refresh_due()`.
   - It runs at once after a command's result. For a new reading, it runs at most once per
     `REFRESH_INTERVAL_MS` (1 s).
   - Keep the thermostat's presets and fan modes in step with the substitutions too.
     `tests/check-climate-lists.py` checks them.
   - A stove file with a climate entity lists `core/stove/ceza-stove-climate.h` in its own includes.
4. Start read-only and compare every reading with the stove's panel. Press "Log stove values" to log every code
   of the table with the value your stove holds.

## Add a register table

If the stove has another controller family, its codes may sit in other registers. Then it needs its own table.
Nothing in `core/` changes.

1. Add a new file in `tables/` with the same shape as `ceza-ph2-registers.h`. It holds its registers, its
   `StoveProfile` (`STOVE_PROFILE` there) and the firmware codes it lists. Keep the rows sorted by code.
   - Prove its `D002` row on the stove first, because the firmware check reads it.
   - Keep the firmware code, the alarm, the logic state, the stove state and the feeder bit (`D002`, `D012`,
     `D006`, `D009`, `D100`) in the first input block of `POLL_BLOCKS`.
   - Give no other input block that block's count. A read answer carries no address, so an answer of the same
     count would pass for that block's. The tests check both rules.
   - The firmware refuses a start asked more than `Stove::start_state_max_age_ms` after the request of that
     block's last read. So a round plus the block's answer time must stay under it.
   - Even then, the firmware can refuse a start asked right after the board info or a change of several values.
2. End it with `bus_profile()`, `code_table()` and `stove_profile()`, as `ceza-ph2-registers.h` does. Their fields
   are in `struct BusProfile` (`core/bus/ceza-bus.h`) and `struct StoveProfile` (`core/stove/ceza-stove.h`).
3. Give it a file name that no other include of the device uses. ESPHome copies an included file under its name
   only.
4. Name it in the substitution `stove_register_table`. A device includes one table only. A new stove file of that
   family sets its own default there. A device file sets it only to override, such as
   `stove_register_table: ceza-<family>-registers.h`.
5. Build the tests against it with `make -C tests TABLE=<file>`. They expect the Ph2 values, so they fail until
   you write that family's values into them. These are the places to change:
   - the recorded rounds and limits of `tests/fixtures/`;
   - the registers of the stand-in stove in `tests/test-support.h`;
   - the register constants of the test programs;
   - the frames the tests compare, written as hex.

A name that is not a file of `tables/` stops `esphome config`. A table of another family than the stove's shows
wrong readings. By default it also refuses every write while the stove's `D002` is not in its firmware list.

## Add a board

Copy `boards/esp32-devkit.yaml` and set the board type and the two pins. Pick pins that are free on your board.

- The board files were built only for classic ESP32 boards (not S2, S3, C3 or C6).
- Keep the ESP-IDF framework: it is the only one these files were built with.
- Anything only that board has, such as a screen, a power chip or an LED, goes in its board file. It can also go
  in a file of its own beside it.
- A board with an LED may show Wi-Fi and the stove link, as `boards/m5stack-atom-lite.yaml` does. Keep the LED
  `internal: true` so no client sees it. `tests/check-status-led.py` checks that file only. It does not check a
  copy for another board.
- Add the board's pins to the table in [Wiring](wiring.md#the-pins-of-each-board).

## Tests

From this folder, on a computer with a C++20 compiler and Python 3.9 or newer:

```bash
make -C tests
```

It builds and runs every test program. Then it runs every `check-*.py` script of the folder and their tests
(`checks-tests.py`). It sends nothing to a stove.

- One test program runs one test by its name. It lists its tests with `--list`, such as
  `tests/build/ceza-stove-tests --list`.
- The tests on a real stove are yours to run. See [Live tests](live-tests.md).
- Each test program and each check script says what it covers in its first lines.
- Run `check-private-data.py` before you publish a fork. It finds these:
  - IP, MAC and e-mail addresses, device numbers, keys and passwords written out in a `.yaml` file;
  - values in `examples/secrets.example.yaml` that are not placeholders;
  - private values in the fixtures.

  It does not find names of people, rooms or hosts, so read the files too. `.gitignore` keeps a `secrets.yaml` in
  this folder out of git.
- The fixtures in `tests/fixtures/` are cut from recordings of one stove. The board's IP address, the technical
  menu's password and the brand and model names the stove holds were replaced.
- Loop timing: the bench options `use_board_loop_timing` and `use_wire_speed` (`tests/test-support.h`) set the
  board's loop periods and the wire's speed. None runs ESPHome's own scheduler.

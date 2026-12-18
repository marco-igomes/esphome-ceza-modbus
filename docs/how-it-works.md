# How it works

This page is for a maintainer. It covers what the code does not show by itself. The code, its comments and
`tests/` hold the rest.

## The layers

The firmware is one ESPHome external component, `ceza_modbus`, in `components/ceza_modbus/`. A device file (yours,
or one of `examples/`) names the component, sets its options and lists the entities it wants. In the drawing, each
arrow points from a file to the files it uses.

```
device file                      options, entity keys, pins, Wi-Fi, time
   │
   ▼
<type>/                          entity folders: keys, names, one class each
   │
   ▼
the hub                          __init__.py, ceza-modbus.h/.cpp
   │      └──▶ stove_types.py   limits of each kind of stove
   ▼
ESPHome side                     ceza-bus-esphome.h, ceza-stove-esphome.h,
   │                             ceza-stove-climate.h
   │
   ├──▶ ceza-<family>-registers.h     table: where each code is kept
   ├──▶ ceza-stove.h, ceza-register-table.h    the stove by Ceza code
   └──▶ ceza-bus.h, ceza-functions.h, modbus-rtu.h    the Modbus master
```

The files are in `components/ceza_modbus/`:

| Layer | Files | Holds | Never holds |
| --- | --- | --- | --- |
| Bus | `modbus-rtu.h`, `ceza-functions.h`, `ceza-bus.h` | Modbus RTU, Ceza's own functions, pacing, the link. Whether a write may go it gets as one yes or no from the layer above | a Ceza code, a register address |
| Stove | `ceza-register-table.h`, `ceza-stove.h` | Ceza codes, commands and their checks, results, states and alarms: the same for every stove | a register address, a value of one stove |
| ESPHome side of the bus | `ceza-bus-esphome.h` | the board's one `bus()`, its loop and log lines; `setup_bus`, which the hub calls once at boot with the UART and the options | a check that decides whether a command may go |
| ESPHome side of the stove | `ceza-stove-esphome.h` | the board's one `stove()`, its loop and log lines, the on time kept in NVS, and the `get_` and `send_` helpers an entity class calls; `setup_stove`, which the hub calls once at boot | a check that decides whether a command may go: every command goes through `Stove` |
| Thermostat | `ceza-stove-climate.h` | the climate entity's presets, fan modes and action, what the thermostat shows (`read_climate_state`) and which commands one thermostat change sends | a check that decides whether a command may go |
| Table | `ceza-<family>-registers.h`; the name makes the family | code → register, type, scale, bit, and the values of one controller family, the controller board and its program, as its firmware code `D002` names them. Data only | logic, a value of one stove, the name of another table file |
| Kinds of stove | `stove_types.py` | Python data: for each kind, a whole number for each of the seven limits | a check that decides whether a command may go, a register address, a Ceza code, an entity key, an import of ESPHome |
| The hub | `__init__.py`, `ceza-modbus.h`, `ceza-modbus.cpp` | the options and their ranges, the checks of the `uart:` entry, the list of table files and the pick, the four loops, the board info read from Wi-Fi and the time | a value of one controller family (it stays in its table file) or of one kind of stove (it stays in `stove_types.py`), a check that decides whether a command may go, an entity id |
| Entities | `<type>/__init__.py`, `<type>/stove-<type>.h` and `.cpp` | Python: which entity keys exist, each key's Ceza code, its default name, unit, icon, class and category. C++: one class per entity type, which ties an entity to a helper of the ESPHome side, by Ceza code | a check that decides whether a command may go, a call of a bus write or of `Stove::send`, a register address, a restore of a state at boot, a board pin |
| Device file | `examples/` in this repository | `esp32:`, the `uart:` pins, Wi-Fi, API, OTA, the time, the hub's options, the entities it wants, the board's own parts (the LED) | a call that goes around the stove's checks (a bus write, `stove().send`), a `web_server:`, `mqtt:` or `api: actions:` |

- A layer uses only the layers under it. A lower layer gets what it needs from above as a value handed in. That
  value is a `BusProfile`, a `StoveProfile`, a `CodeTable`, a function argument or an option of `ceza_modbus:`.
- The entity folders are `sensor/`, `binary_sensor/`, `text_sensor/`, `number/`, `select/`, `switch/`, `button/` and
  `climate/`. The `__init__.py` of each holds one table of entity keys (`SENSORS`, `COUNTERS`, `BINARY_SENSORS`,
  `TEXT_SENSORS`, `NUMBERS`, `SELECTS`, `SWITCHES`, `BUTTONS`), plain data. The thermostat has no key.
- The hub starts the master and the stove in `setup()` and runs four loops. Each period is a constant in
  `ceza-modbus.h`:
  - "bus", 10 ms: `loop_bus`, with the board info.
  - "stove", 50 ms: `loop_stove`.
  - "on_time", 1 s: `update_on_time`.
  - "refresh", 20 ms: when `is_refresh_due()`, `update()` of every polled entity.
- A polled entity class derives from `RefreshedEntity`. Its constructor joins the hub's refresh, so a polled class
  cannot be made without it. The counter sensor is not polled that way.
- The controller holds the type of a stove (air or water) and its model as values:
  - the stove type (`C000`);
  - the number of power levels (`C003`);
  - the number of fans (`C002`);
  - hydro on or off (`F700`).

  They are not another program. So the checks, the commands and the thermostat are meant to be the same for every
  stove. See [What is tested](tested.md) for the stove they were read on.
- No code here is tied to 9 kW. Only the recorded values in `tests/fixtures/` are. They are the factory values of
  a 9 kW stove, as its parameters code `D011` names them. A stove of another power holds other factory values. The
  board reads and logs them but does not use them.
- The wire, stove and table headers are plain C++ with no ESPHome in them. The `*-esphome.h` files,
  `ceza-stove-climate.h`, the hub and the entity classes are the exceptions. So the plain files build and run on a
  computer. That is how the tests run.

## The data flow

### One poll

The board asks the stove for its registers about once a second.

```
hub interval 10 ms
   │
   ▼
loop_bus
   │
   ▼
Bus: next request of the round (0x03 / 0x04 on a POLL_BLOCKS block)
   └── answer ──▶ register image, block marked fresh

hub interval 50 ms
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

The rules themselves are in the code. See [Safety](safety.md) for what a user sees. Every path below is in
`components/ceza_modbus/`, except where a folder says otherwise.

| Rule | File and function |
| --- | --- |
| The order of a command's checks | `Stove::send`, `ceza-stove.h` |
| Writable code, read only, link up, firmware code read and known | `Stove::is_sendable`, `Stove::is_write_allowed` (set on `Bus` as the wire's own refusal) |
| Alarm and stove state read recently enough for a start | `Stove::is_start_state_fresh`, `Stove::is_start_state_read`, `Stove::start_state_max_age_ms` |
| No start with an alarm | `Stove::is_free_of_alarm` |
| No start during or just after a motor run; no motor run around a stove start | `Stove::is_free_of_motor_run` |
| The same start not repeated | `Stove::is_rate_limited`, `Stove::start_rate_limit_ms` |
| A stop is never refused by a start check | `is_start_command` (a stop is not start-type) and the order in `Stove::send` |
| How a motor run shows on, and the wait of "Burner cleaning" | `Stove::is_motor_run_shown_on` |
| Which commands are start-type | `START_COMMANDS`, `ceza-stove.h` |
| The wait for a command's turn, how many wait, the wire's own refusals | `Bus` members `command_max_age_ms`, `max_waiting_writes`; `ceza-bus.h` |
| The result texts | `command_result_to_string`, beside `CommandResult`, `ceza-stove.h` |
| The frames of functions 0x41 to 0x43 (limits, clear alarm, motor runs, the clock, the six chrono programs) | `ceza-functions.h` |
| Every wait and limit of the board (values and meaning) | the members with a default in `Bus` and `Stove`; the four loop periods in `ceza-modbus.h`; `REFRESH_INTERVAL_MS` in `ceza-stove-esphome.h` |
| No switch restores a state, and nothing is sent at boot | `switch/__init__.py` (refuses `restore_mode`, `initial_state` and `restore_state`; its default restore mode is `DISABLED`) and an empty `StoveSwitch::setup()`; the thermostat's schema has no restore key; `tests/check-stove-safety.py` checks each |
| No `api: actions:`, no web server, no MQTT in an example | `tests/check-stove-safety.py` reads `examples/*.yaml` |
| Pellet loading and burner cleaning are `entity_category: config` | their rows in `switch/__init__.py`; `tests/check-stove-safety.py` checks them |
| The hub's options, their defaults and ranges | `CONFIG_SCHEMA` in `__init__.py` |
| The line to the stove: 19200 baud, 8 data bits, no parity, 1 stop bit, both pins, the receive buffer | `FINAL_VALIDATE_SCHEMA` in `__init__.py` |
| The defaults of each kind of stove | `STOVE_TYPES` in `stove_types.py` |
| The table file the build holds | `CONTROLLER_FAMILIES`, `FILTER_SOURCE_FILES`, the define `CEZA_TABLE_HEADER`, in `__init__.py` |
| An entity key: its default name, Ceza code, unit, icon, class and category | the table of its type in `<type>/__init__.py` |
| The source text a command carries into the log | `set_source` in each `<type>/__init__.py`; the text is fixed per key |
| What the thermostat shows, and which presets and fan modes it has | `read_climate_state`, `ceza-stove-climate.h`; `climate/__init__.py` (from the hub's options) |
| Which entities update at a refresh | `RefreshedEntity`, `CezaModbus::setup()` |
| The board's time | the option `time_id` in `__init__.py`; `CezaModbus::read_timestamp` |
| Which code is kept where | `ceza-ph2-registers.h` |

## Ceza codes

A Ceza code is a letter and three digits, such as `E001`. The table maps each code to a register. The code ids
are Ceza's. The names beside them in the comments of the entity tables and the table file are this project's.

| Letter | Kind |
| --- | --- |
| C | configuration |
| D | readings and states, such as `D012` the alarm and `D009` the stove state |
| E | settings with a range, such as `E001` the target temperature |
| F | on/off settings, such as `F000` the stove on or off |
| H, L, P | the parameters of each level the stove runs through: shutdown and cleaning, ignition, power |
| Z | the chrono programs |

- "Ph2" is Ceza's name for the controller family of the table (`ceza-ph2-registers.h`). Another family keeps its
  codes in other registers and gets a table of its own. Nobody checked whether another family uses the same codes,
  because no other family was read.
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

## Add an entity

An entity key is one row in the table of its type, in `<type>/__init__.py`: its default name, the Ceza code it
reads, and its unit, icon, class and category. A row that reads a plain code, or writes one, needs no C++. A new
kind of reading needs a value in the type's enum (`SensorReading`, `Counter`, `BinaryReading`, `TextConversion` or
`ButtonAction`) and a branch in `<type>/stove-<type>.cpp`.

- A command entity sends through the same `send_*` helper as the others. A rule about when a command may go
  belongs in `ceza-stove.h`, for every stove.
- A polled entity derives from `RefreshedEntity`. `tests/check-stove-safety.py` fails on one that does not.
- The code's row must be in the table file first. See [Ceza codes](#ceza-codes).

## Add a kind of stove

A kind of stove is a set of the seven limits, and a list of the entities that apply. One entry holds the limits.
The entities still take work.

| Step | What | What one file does |
| --- | --- | --- |
| 1 | One entry in `stove_types.py`: the seven limits, as whole numbers | All of it. With two kinds, the key `stove_type` appears in `ceza_modbus:`. Left out, it is `air_pellet_insert`. Each limit the device file leaves out takes the kind's value, and a limit it writes wins. The ranges of [Options](options.md#the-hub-options) apply to the result. Another value is refused. A kind with a limit missing is refused |
| 2 | An entity the first kind lacks: a row in the table of its type, and the code's row in the table file when it is missing. See [Add an entity](#add-an-entity) | Nothing. This is work |
| 3 | An example device file that lists the entities that apply, and its name in the `example` list of `.github/workflows/ci.yml` | Nothing. This is work |
| 4 | [Options](options.md), [Entities](entities.md) and [What is tested](tested.md) | Nothing. This is work |

A kind does not say which entity keys apply. The device file lists them, and nobody knows another kind's list yet.

Then start read-only and compare every reading with the stove's panel. Press "Log stove values" to log every code
of the table with the value your stove holds.

## Add a controller family

If the stove has another controller family, its codes may sit in other registers. Then it needs its own table file.
Nothing else in the bus or the stove changes.

| Step | What | What one file does |
| --- | --- | --- |
| 1 | `ceza-<family>-registers.h` in the component's folder, with the same shape as `ceza-ph2-registers.h` (see below) | All of it. With two table files, the key `controller_family` appears in `ceza_modbus:`. Left out, it is `ph2`. Set, the build holds that family's table file and no other. Another value is refused. Upper case is read as lower case |
| 2 | The family's values in the tests: `make -C tests TABLE=<file>` | Nothing. This is the larger part. The tests expect the Ph2 values, so they fail until you write that family's values into them |
| 3 | An example device file with `controller_family: <family>`, and its name in the `example` list of `.github/workflows/ci.yml` | Nothing. This is work |
| 4 | [Options](options.md) (the key), [What is tested](tested.md) and [Safety](safety.md) | Nothing. This is work |
| 5 | The firmware codes (`D002`) and every row, proven on a real stove of that family | Nothing. This is work |

Step 1, the table file:

- It holds its registers, its `StoveProfile` (`STOVE_PROFILE` there) and the firmware codes it lists. Keep the rows
  sorted by code.
  - Prove its `D002` row on the stove first, because the firmware check reads it.
  - Keep the firmware code, the alarm, the logic state, the stove state and the feeder bit (`D002`, `D012`,
    `D006`, `D009`, `D100`) in the first input block of `POLL_BLOCKS`.
  - Give no other input block that block's count. A read answer carries no address, so an answer of the same
    count would pass for that block's. The tests check both rules.
  - The firmware refuses a start asked more than `Stove::start_state_max_age_ms` after the request of that
    block's last read. So a round plus the block's answer time must stay under it.
  - Even then, the firmware can refuse a start asked right after the board info or a change of several values.
- End it with `bus_profile()`, `code_table()` and `stove_profile()`, as `ceza-ph2-registers.h` does. Their fields
  are in `struct BusProfile` (`ceza-bus.h`) and `struct StoveProfile` (`ceza-stove.h`).
- The family name is the part of the file name between `ceza-` and `-registers.h`, in lower case.
- These are the places of the tests to change for step 2:
  - the recorded rounds and limits of `tests/fixtures/`;
  - the registers of the stand-in stove in `tests/test-support.h`;
  - the register constants of the test programs;
  - the frames the tests compare, written as hex.
- `tests/fixtures/ceza-made-up-registers.h` and `tests/second-table-tests.cpp` show a second table on the same
  `Bus` and `Stove`. `make -C tests config-tests ESPHOME=<esphome>` runs ESPHome on copies of the component with
  that table and a made-up kind of stove. It is not part of `make -C tests`.
- If the default family's file is renamed or gone, `esphome config` stops at load and names the file.

A family that is not the stove's shows wrong readings. By default it also refuses every write while the stove's
`D002` is not in its firmware list.

## Add a board

Copy `examples/esp32-devkit.yaml` as the device file of the board. Set `esp32: board:` and the two pins of `uart:`.
Pick pins that are free on your board. The component sets no board and no pin.

- The examples were built only for classic ESP32 boards (not S2, S3, C3 or C6).
- Keep the ESP-IDF framework: it is the only one the examples were built with.
- Anything only that board has, such as a screen, a power chip or an LED, goes in its device file.
- A board with an LED may show Wi-Fi and the stove link, as `examples/m5stack-atom-lite.yaml` does. Keep the LED
  `internal: true` so no client sees it. `tests/check-status-led.py` checks that file only. It does not check a
  copy for another board.
- Add the board's pins to the table in [Wiring](wiring.md#the-pins-of-each-board).
- Add its example to the `example` list of `.github/workflows/ci.yml`, so CI validates and builds it.

## Tests

From this folder, on a computer with a C++20 compiler and Python 3.9 or newer:

```bash
make -C tests
```

It builds and runs every test program. Then it runs every `check-*.py` script of the folder and their tests
(`checks-tests.py`). It sends nothing to a stove.

- One test program runs one test by its name. It lists its tests with `--list`, such as
  `tests/build/ceza-stove-tests --list`.
- `make -C tests config-tests ESPHOME=<esphome>` runs ESPHome itself on copies of the component. It checks the
  choice of the table file and of the kind of stove, and the refused keys of a switch. With `COMPILE=1` it also
  compiles a build with the made-up table. It needs ESPHome, so it is not part of `make -C tests`.
- Validate an example with ESPHome after you copy `examples/secrets.example.yaml` to `examples/secrets.yaml` and
  fill it in: `esphome config examples/m5stack-atom-lite.yaml`.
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

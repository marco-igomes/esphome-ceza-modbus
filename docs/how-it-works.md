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
   │
   ▼
ESPHome side                     ceza-bus-esphome.h, ceza-stove-esphome.h,
   │                             ceza-stove-climate.h
   │
   ├──▶ ceza-stove-limits.h           the stove's limits: check, pick, text; it calls ceza-stove.h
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
| Thermostat | `ceza-stove-climate.h` | the climate entity's presets, fan modes and action, what the thermostat shows (`read_climate_state`) and which commands one thermostat change sends, and the refusal of a target outside the range, a fan mode or a preset the stove's limits do not list, and of its ranged parts while `thermostat_limits_refusal` says why | any other check that decides whether a command may go |
| Table | `ceza-<family>-registers.h`; the name makes the family | code → register, type, scale, bit, and the values of one controller family, the controller board and its program, as its firmware code `D002` names them. Data only | logic, a value of one stove, the name of another table file |
| The stove's limits | `ceza-stove-limits.h` | plain C++ above the stove: the codes whose limits set the entities, the read of each, the choice at boot (`LimitsChooser`), whether a ranged command may go now (`limits_refusal`, `thermostat_limits_refusal`, `send_number`), and the texts of the limits and of their problems | an ESPHome header or call, a flash read or write, an entity id, a register address |
| The hub | `__init__.py`, `ceza-modbus.h`, `ceza-modbus.cpp` | the options, the checks of the `uart:` entry, the list of table files and the pick, the five loops, the wait for the stove's limits at boot, the board info read from Wi-Fi and the time | a value of one controller family (it stays in its table file) or of one stove (it comes from the stove), a check that decides whether a command may go, an entity id |
| Entities | `<type>/__init__.py`, `<type>/stove-<type>.h` and `.cpp` | Python: which entity keys exist, each key's Ceza code, its default name, unit, icon, class and category. C++: one class per entity type, which ties an entity to a helper of the ESPHome side, by Ceza code | a check that decides whether a command may go, a call of a bus write or of `Stove::send`, a register address, a restore of a state at boot, a board pin |
| Device file | `examples/` in this repository | `esp32:`, the `uart:` pins, Wi-Fi, API, OTA, the time, the hub's options, the entities it wants, the board's own parts (the LED) | a call that goes around the stove's checks (a bus write, `stove().send`), a `web_server:`, `mqtt:`, `zigbee:` or `api: actions:` |

- A layer uses only the layers under it. A lower layer gets what it needs from above as a value handed in. That
  value is a `BusProfile`, a `StoveProfile`, a `CodeTable`, a function argument or an option of `ceza_modbus:`.
- The entity folders are `sensor/`, `binary_sensor/`, `text_sensor/`, `number/`, `select/`, `switch/`, `button/` and
  `climate/`. The `__init__.py` of each holds one table of entity keys (`SENSORS`, `COUNTERS`, `BINARY_SENSORS`,
  `TEXT_SENSORS`, `NUMBERS`, `SELECTS`, `SWITCHES`, `BUTTONS`), plain data. The thermostat has no key.
- The hub starts the master and the stove in `setup()` and runs five loops. Each period is a constant in
  `ceza-modbus.h`:
  - "bus", 10 ms: `loop_bus`, with the board info.
  - "stove", 50 ms: `loop_stove`.
  - "on_time", 1 s: `update_on_time`.
  - "refresh", 20 ms: when `is_refresh_due()`, `update()` of every polled entity.
  - "limits", 100 ms: `update_limits`, only when the device file lists the thermostat or a number whose range comes
    from the stove.
- The hub publishes each command's result with `defer`, in the next loop, not inside the call that ended the
  command. An automation on "Stove last command result" then never runs inside a command.
- A polled entity class derives from `RefreshedEntity`. Its constructor joins the hub's refresh, so a polled class
  cannot be made without it. The counter sensor is not polled that way.
- The controller holds the kind of a stove (air or water) and its model as values:
  - hydro on or off (`F700`, "Hydro Enable");
  - the stove type (`C000`), and the model names in `C301` to `C308`;
  - the number of power levels (`C003`);
  - the number of fans (`C002`).

  They are not another program. So the checks, the commands and the thermostat are meant to be the same for every
  stove. See [What was measured](measured.md) for the stove they were read on.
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
Stove::loop: ends the commands the stove reported, or did not in time;
             then sends "Stove" off at a new alarm (turn_stove_off_at_new_alarm)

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

### What the entities show

Almost every entity shows one code as the stove holds it. The stove decides these, and the board adds nothing. The
table below is from one stove, firmware `480611_06` ([Tested](tested.md#on-a-real-stove)). For "Service due"
and the hours, see [Entities](entities.md#values-that-can-be-unknown-or-odd).

| Entity | Code | What the stove does with it |
| --- | --- | --- |
| "Stove" | `F000` | stays 1 after an alarm, until "Stove" off; "Clear alarm" with `F000` = 1 relights the stove at once. The board writes `F000` = 0 at a new alarm, unless `allow_stove_to_stay_on_during_alarm` is `true` |
| "Stove state" | `D009` | 5 (failure) while an alarm is present |
| "Stove alarm", "Stove alarm code" | `D012` | stays until "Clear alarm", also after "Stove" off |

The thermostat is the one entity the component builds from two codes. These mappings are the component's own
choice, in `read_climate_state` and `to_climate_action` (`ceza-stove-climate.h`):

```
F000 = 1 ──▶ mode heat          (also in failure: the stove is still switched on)
F000 = 0 ──▶ mode off

D009 = 2 igniting ──────┐
D009 = 3 on ────────────┴──▶ action heating
D009 = 4 extinguishing ────▶ action fan       (the flame is out, the fans clear the burner)
D009 = 1 off ───────────┐
D009 = 5 failure ───────┴──▶ action off
```

- Mode follows `F000`, so the card's off and heat buttons match what the stove holds. A press that leaves `F000` as
  it is writes nothing ("confirmed: already set").
- Home Assistant's climate entity has no error action. Off is the closest; "Stove alarm" and "Stove state" give the
  reason.

Other values:

- The three counts, "Stove command count", "Stove request count" and "Stove failed request count", are ESPHome
  sensor values, which hold whole numbers exactly up to 16,777,216. Past that, a count moves in steps of 2 or more.
  At about 530 requests a minute ([Tested](tested.md#on-a-real-stove)), "Stove request count" gets there after
  about three weeks without a restart.
- "Current on time": a run starts at the first read of igniting or on. A read of extinguishing with no run
  recorded starts none: a hot stove reads it after "Clear alarm" with "Stove" off, with no start.
- "Current on time": the run ends at the last read, taken every 1 s, that saw the stove burning (igniting, on or
  extinguishing), not at the first read of off or failure. A gap that ends with the stove off or in failure does
  not count: the run ends at the last burning read before it. The gap can be no link to the stove, a stale block
  of readings, a state the table does not list, or no valid time. A gap that ends with the stove still burning
  counts, since the run goes on from its start. After a board restart with no burning read since, the run ends at
  the first read of off or failure, the gap counted. What a user sees is in
  [Entities](entities.md#values-that-can-be-unknown-or-odd).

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
   │      └── "Stove" off before the 0x10 write goes out ──▶ "turned off before it was sent"
   ▼
at its turn, as a start (Bus::send):
   ├── the request of the last valid answer went out 2.5 s ago or more ──▶ "stopped answering"
   ├── the stove started answering again since it was asked for ──▶ "just started answering"
   └── else 0x03 read ──▶ bit already set? "already set"
          ├── its answer is the stove starting to answer again ──▶ "just started answering"
          └── else, at the 0x10 write's turn:
                 ├── Bus::is_write_allowed (set by Stove) says no ──▶ "controller firmware unread or unknown"
                 ├── the two start checks above ──▶ "stopped answering" or "just started answering"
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
  first instead, while the table keeps `F000` as one bit, as the Ceza table does.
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
| No start for 35 s after the stove started answering | `Stove::is_answering_long_enough`, `Stove::start_after_answering_start_ms`; the time from `Bus::answering_start_ms`, the 3 s gap from `Bus::answer_gap_ms` |
| A waiting start dropped once the stove started answering again, or 2.5 s after the request of its last valid answer went out | `Bus::send` and the read handler in `Bus::write_register_bits`, `ceza-bus.h`; the 2.5 s and the 3 s gap count from the send of the last valid answer's request (`Bus::finish_in_flight_request`); the start marked by `Stove::send_register_write`, `Stove::send_chrono_write`, `Bus::clear_alarm` and `Bus::run_motor` |
| Alarm and stove state read recently enough for a start, and the stove state one of its five values | `Stove::is_start_state_fresh`, `Stove::is_start_state_read`, `Stove::start_state_max_age_ms`, `is_known_state` |
| No start with an alarm | `Stove::is_free_of_alarm` |
| No start during or just after a motor run | `Stove::is_free_of_motor_run` |
| No motor run around a stove start | `Stove::is_motor_run_start_sendable` |
| The same start not repeated | `Stove::is_rate_limited`, `Stove::start_rate_limit_ms` |
| A stop is never refused by a start check | `is_start_command` (a stop is not start-type) and the order in `Stove::send` |
| A stop drops a "Stove" on whose write frame has not gone out | `Stove::send_register_write`, `ceza-stove.h`; `Bus::drop_unsent_bit_writes`, `Bus::finish_in_flight_request`, `ceza-bus.h` |
| "Stove" off once at a new alarm, and what a new alarm is | `Stove::turn_stove_off_at_new_alarm`, run at the end of `Stove::loop`; the option `Stove::allow_stove_to_stay_on_during_alarm`, set by `setup_stove`, `ceza-stove-esphome.h` |
| How a motor run shows on, and the wait of "Burner cleaning" | `Stove::is_motor_run_shown_on` |
| Which commands are start-type | `START_COMMANDS`, `ceza-stove.h` |
| A start-type code takes only 0 or 1, and no pair of settings writes one | `is_start_code`, in `Stove::send` and `Stove::send_command_pair`, `ceza-stove.h` |
| A start-type write goes out only as its own code | `is_written_with_the_function_of_its_code` and `writes_bits_of_another_start_code`, in `Stove::is_sendable`; `F000` = 1 only as one bit: `Stove::send`; `F000` = 0 as one bit goes out whatever else the table keeps in that bit: `Stove::is_sendable`, `ceza-stove.h` |
| The wait for a command's turn, how many wait, the wire's own refusals | `Bus` members `command_max_age_ms`, `max_waiting_writes`; twice as many for a stop: `Bus::accepts_write`; "Stove" off written as a register never expires: `Bus::drop_expired_writes`, `ceza-bus.h`, marked by `Stove::send_register_write` |
| The result texts | `command_result_to_string`, beside `CommandResult`, `ceza-stove.h` |
| The frames of functions 0x41 to 0x43 (limits, clear alarm, motor runs, the clock, the six chrono programs) | `ceza-functions.h` |
| Every wait and limit of the board (values and meaning) | the members with a default in `Bus` and `Stove`; the five loop periods in `ceza-modbus.h`; `REFRESH_INTERVAL_MS` in `ceza-stove-esphome.h` |
| No switch restores a state, and nothing is sent at boot | `switch/__init__.py` (refuses `restore_mode`, `initial_state` and `restore_state`; its default restore mode is `DISABLED`) and an empty `StoveSwitch::setup()`; the thermostat's schema has no restore key; `script/check-stove-safety.py` checks each |
| No way in without the API key in an example (list: [Who can reach it](safety.md#who-can-reach-it)) | the example device files; `script/check-stove-safety.py` checks them as written and as ESPHome loads them: the keys and lines it refuses are in the first lines of the script |
| No example sends a stove command by itself | the example device files; `script/check-stove-safety.py` checks them as written and as ESPHome loads them: what they may hold is in [The examples' safety check](#the-examples-safety-check) |
| Pellet loading and burner cleaning are `entity_category: config` | their rows in `switch/__init__.py`; `script/check-stove-safety.py` checks them |
| The hub's options and their defaults | `CONFIG_SCHEMA` in `__init__.py` |
| The line to the stove: 19200 baud, 8 data bits, no parity, 1 stop bit, both pins, the receive buffer | `FINAL_VALIDATE_SCHEMA` in `__init__.py` |
| The codes whose limits set the entities, the read of each, and whether a ranged command may go now | `LIMIT_CODES`, `read_limit`, `read_stove_limits`, `limits_refusal`, `thermostat_limits_refusal`, `send_number`, `ceza-stove-limits.h` |
| The wait for the stove's limits at boot (10 s), which entities are not available, and the one restart | `LIMITS_WAIT_MS`, `LimitsChooser`, `thermostat_limits_problem`, `ceza-stove-limits.h`; `Stove::is_idle`; `CezaModbus::can_proceed`, `CezaModbus::update_limits`; `apply_limits` of `StoveClimate` and `StoveNumber` |
| The table file the build holds | `CONTROLLER_FAMILIES`, `FILTER_SOURCE_FILES`, the define `CEZA_TABLE_HEADER`, in `__init__.py` |
| An entity key: its default name, Ceza code, unit, icon, class and category | the table of its type in `<type>/__init__.py` |
| The source text a command carries into the log | `set_source` in `number/`, `button/`, `switch/` and `select/` `__init__.py`, the text fixed per key; for the thermostat, the constant `CLIMATE_SOURCE` in `climate/stove-climate.cpp` |
| What the thermostat shows, and which presets and fan modes it has | `read_climate_state`, `ceza-stove-climate.h`; `StoveClimate::apply_limits` (from the stove's limits) |
| Which entities update at a refresh | `RefreshedEntity`, `CezaModbus::setup()` |
| The board's time | the option `time_id` in `__init__.py`; `CezaModbus::read_timestamp` |
| Which code is kept where | `ceza-ph2-registers.h` |

## Ceza codes

The table maps each code to a register. What a code is, its letter and the codes an owner meets are in
[Safety, The codes](safety.md#the-codes).

- "Ph2" is Ceza's name for the controller family of the table (`ceza-ph2-registers.h`). Another family keeps its
  codes in other registers and gets a table of its own. Whether another family uses the same codes is not known:
  no other family is read.
- Ceza's own code list is not published. See [Sources](tested.md#sources).
- To add a code to a table, do these steps:
  1. Write its row with the fields the table's first comment names.
  2. Keep the rows sorted by code.
  3. Prove the row on the stove before an entity sends it. Read it only, against the stove's panel.

  The tests check the order, that its registers sit in a poll block, and that the firmware does not refuse to write
  the row: see "A start-type write goes out only as its own code" in [Where each rule lives](#where-each-rule-lives).
- A code not in the table reads unknown and sends nothing ("not sent: the code cannot be written").
- Each command ends with one result. See [Command results](entities.md#command-results).
- See [What is tested](tested.md#table-rows-not-proven) for the rows of the table not proven on the stove.

## Add an entity

An entity key is one row in the table of its type, in `<type>/__init__.py`: its default name, the Ceza code it
reads, and its unit, icon, class and category. A row that reads a plain code, or writes one, needs no C++. A new
kind of reading needs a value in the type's enum (`SensorReading`, `Counter`, `BinaryReading`, `TextConversion` or
`ButtonAction`) and a branch in `<type>/stove-<type>.cpp`.

- A command entity sends through the same `send_*` helper as the others; a number whose range comes from the stove
  sends through `send_number` in `ceza-stove-limits.h`. A rule about when a command may go belongs in
  `ceza-stove.h`, for every stove; a rule about the stove's limits, in `ceza-stove-limits.h`.
- A polled entity derives from `RefreshedEntity`. `script/check-stove-safety.py` fails on one that does not.
- The code's row must be in the table file first. See [Ceza codes](#ceza-codes).

## Add a kind of stove

The board reads each stove's limits from the stove itself. See [Options](options.md#the-stoves-limits). No file
holds the limits of a kind of stove. A kind of stove still needs the entities that apply to it:

| Step | What |
| --- | --- |
| 1 | An entity the first kind lacks: a row in the table of its type, and the code's row in the table file when it is missing. See [Add an entity](#add-an-entity) and the rules for a number below |
| 2 | An example device file that lists the entities that apply, and its name in the `example` list of `.github/workflows/tests-and-builds.yml` |
| 3 | [Entities](entities.md) and [What is tested](tested.md) |

A number whose range comes from the stove:

- names its code in `range_code`, and the code goes in `LIMIT_CODES`;
- has its register in one of the family's `LIMIT_BLOCKS`;
- when the code's register is in no limit block, or the stove never answers the limits request of its block, the
  board reads no limits at all: every number whose range comes from the stove and the thermostat are not
  available, and no restart comes.

What a stove that gives no usable range does is in [Options, The stove's limits](options.md#the-stoves-limits).

Then start read-only and compare every reading with the stove's panel. Press "Log stove values" to log every code
of the table with the value your stove holds.

## Add a controller family

If the stove has another controller family, its codes may sit in other registers. Then it needs its own table file.
Nothing else in the bus or the stove changes.

| Step | What | What one file does |
| --- | --- | --- |
| 1 | `ceza-<family>-registers.h` in the component's folder, with the same shape as `ceza-ph2-registers.h` (see below) | All of it. With two table files, the key `controller_family` appears in `ceza_modbus:`. Left out, it is `ph2`. Set, the build holds that family's table file and no other. Another value is refused. Upper case is read as lower case |
| 2 | The family's values in the tests: `make -C tests TABLE=<file>` | Nothing. This is the larger part. The tests expect the Ph2 values, so they fail until you write that family's values into them |
| 3 | An example device file with `controller_family: <family>`, and its name in the `example` list of `.github/workflows/tests-and-builds.yml` | Nothing. This is work |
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
- The firmware refuses these writes (`not sent: the code cannot be written`):
  - a row of another code whose write as a register changes a bit of a start-type code;
  - a row of another code with the write method of `D012`, `D100` or `D104`;
  - `D012`, `D100` or `D104` with any write method but its own;
  - `F000` = 1, unless `F000` is one bit written as a register.

  One command is not refused: "Stove" off (`F000` = 0), when `F000` is one bit (bit 0 to 15) written as a register.
  It then changes that bit also when the table gives it to another start-type code, so check the row of `F000` first.

  The functions are in [Where each rule lives](#where-each-rule-lives), "A start-type write goes out only as its own
  code".
- A start-type code takes only 0 or 1, also when the table keeps it as a whole register.
- Keep the codes of `START_COMMANDS` (`ceza-stove.h`) out of the chrono programs. The tests check this.
- Keep each chrono row inside the six programs and the seven bytes of a program. Keep `E615` and `E616` as two whole
  registers, the second right after the first, and `E617` and `E618` the same way: one entity writes both in one
  write. Else the firmware refuses the write (`not sent: the code cannot be written`).
- End it with `bus_profile()`, `code_table()` and `stove_profile()`, as `ceza-ph2-registers.h` does. Their fields
  are in `struct BusProfile` (`ceza-bus.h`) and `struct StoveProfile` (`ceza-stove.h`).
- Write each table in a header as `inline constexpr`, so the program holds it once: `make -C tests checks` fails on
  one that is not.
- Fill in `board_info` of `struct BusProfile`, the registers the board info goes to. Keep no code of
  `START_COMMANDS` and no row the firmware writes in those registers. The tests check this.
- Check the file before step 2. These commands build the tests of the table alone and run four of them:

  ```bash
  make -C tests clean
  make -C tests build/register-table-tests TABLE=<file>
  tests/build/register-table-tests the_stove_writes_every_written_row_of_the_table
  tests/build/register-table-tests the_stove_power_code_is_one_bit_written_as_a_register
  tests/build/register-table-tests the_board_info_registers_hold_no_start_type_code_and_no_written_row
  tests/build/register-table-tests no_start_type_code_is_in_a_chrono_program
  ```

  The first test names the first row the firmware refuses to write. The second fails when `F000` is not one bit
  written as a register: the firmware then refuses `F000` = 1. When `F000` is a whole register, it also refuses
  `F000` = 0 until the stove's limits of that register are read. The third fails when `board_info` is not filled in,
  or names a register of a start-type code or of a row the firmware writes. The fourth fails when a start-type code
  is in a chrono program.
- The family name is the part of the file name between `ceza-` and `-registers.h`, in lower case.
- These are the places of the tests to change for step 2:
  - the recorded rounds and limits of `tests/fixtures/`;
  - the registers of the stand-in stove in `tests/fixtures/simulated-stove.h`;
  - the register constants of the test programs and of `tests/integration/integration-tests.py`;
  - the frames the tests compare, written as hex.
- `tests/fixtures/ceza-made-up-registers.h` and `tests/unit/second-table-tests.cpp` show a second table on the same
  `Bus` and `Stove`. `make -C tests config-tests ESPHOME=<esphome>` runs ESPHome on copies of the component with
  that table. It is not part of `make -C tests`.
- If the default family's file is renamed or gone, `esphome config` stops at load and names the file.

A family that is not the stove's shows wrong readings. By default it also refuses every write while the stove's
`D002` is not in its firmware list.

## Add a board

Make the device file of the board as [Wiring](wiring.md#the-pins-of-each-board) says for a board that is not listed.

- The examples are for classic ESP32 boards only (not S2, S3, C3 or C6).
- Keep the ESP-IDF framework: it is the only one the examples build with.
- Anything only that board has, such as a screen, a power chip or an LED, goes in its device file.
- A board with an LED may show Wi-Fi and the stove link, as `examples/m5stack-atom-lite.yaml` does. Keep the LED
  `internal: true` so no client sees it. `script/check-status-led.py` checks that file only. It does not check a
  copy for another board.
- Add the board's pins to the table in [Wiring](wiring.md#the-pins-of-each-board).
- Add its example to the `example` list of `.github/workflows/tests-and-builds.yml`, so CI validates and builds it.

## Tests

```text
script/            the check-*.py scripts, coverage-report.py, example-source.py, release.py, and the two scripts
                   of the CI workflow, what-changed.py and jobs-passed.py
tests/
├── Makefile       every command below
├── fixtures/      the recorded rounds and limits, the stand-in stove, the made-up table
├── unit/          the C++ test programs, and the stand-ins for ESPHome's headers in stubs/
├── config/        the config tests
├── integration/   the integration tests, their device files and their components
└── script/        the tests of the scripts of script/
```

From this folder, on a computer with a C++20 compiler, Python 3.9 or newer and, for the tests of the scripts, git 2.32
or newer:

```bash
make -C tests
```

It builds and runs every test program of `tests/unit/`. Then it runs every `check-*.py` script of `script/`, their
tests (`tests/script/checks-tests.py`), the tests of the release script (`tests/script/release-tests.py`) and the
tests of how the integration tests share their lanes (`tests/integration/runner-tests.py`). It
sends nothing to a stove. The tests of the examples' safety check
that need PyYAML run only in `make -C tests examples`: see
[The examples' safety check](#the-examples-safety-check).

- One test program runs one test by its name. It lists its tests with `--list`, such as
  `tests/build/ceza-stove-tests --list`.
- `make -C tests config-tests ESPHOME=<esphome>` runs ESPHome itself on copies of the component. What it checks is
  in the first lines of `tests/config/component-config-tests.py`. With `COMPILE=1` it also
  compiles a build with the made-up table. It needs ESPHome, so it is not part of `make -C tests`.
- `make -C tests integration-tests ESPHOME=<esphome> PYTHON=<python>` builds the component with ESPHome itself for
  its host platform (`host:`), with a fake stove on its UART, and runs a program for each test. Each test drives
  its program through the native API, as Home Assistant does: the entities, their commands and the device files'
  actions on the fake stove. The name of each test says what it checks; `tests/integration/integration-tests.py`
  says how it runs. It needs ESPHome and a C++ compiler, and PYTHON must be the Python that has ESPHome, so it is
  not part of `make -C tests`.
  - The device files are in `tests/integration/devices/`, the fake stove and the test clock in
    `tests/integration/components/`. The fake stove answers with the stand-in stove of
    `tests/fixtures/simulated-stove.h`, which the unit tests use too.
  - The host platform has no Wi-Fi and no NVS: the lines under `#ifdef USE_ESP32` run only on a board. CI compiles
    them in each example.
  - A control test builds the component again with the deferred publish of the command result taken out: the
    test of the deferred publish must fail on it.
  - `LANES=<count>` runs that many tests at once, 4 without it. A program's API port is set when it is built, so
    each lane has a build of its own, with its own port: the lanes are shared out between the device files by how
    many tests each has. Each test is reported under its name when it ends, and its log is in
    `tests/build/integration/logs/`. `LANES=1` runs the tests one after another: use it when a test fails only
    with others running.
- To validate an example with ESPHome, see step 3 of [Contributing](../CONTRIBUTING.md#change-the-code).
- `make -C tests coverage`, its options and its exclusions file: see
  [Contributing, Before you open a pull request](../CONTRIBUTING.md#before-you-open-a-pull-request).
- The tests on a real stove are yours to run. See [Live tests](live-tests.md).
- Each test program and each check script says what it covers in its first lines.
- Run `python3 script/check-private-data.py` before you publish a fork. Its first lines say what it finds. It does
  not find names of people, rooms or hosts, so read the files too. `.gitignore` keeps a `secrets.yaml` in this
  folder out of git.
- The check reads the files on disk, not the commits. In a git checkout, run it when `git status` shows nothing to
  commit: the files it reads are then the files of the last commit. It reads no earlier commit, and a push
  publishes those too. A value that an earlier commit holds stays in the history after a later commit removes it:
  change the value before you publish (a key, a password), or publish a history that never held it.
- The fixtures in `tests/fixtures/` are cut from recordings of one stove. The board's IP address, the technical
  menu's password and the brand and model names the stove holds are replaced.
- Loop timing: the bench options `use_board_loop_timing` and `use_wire_speed` (`tests/unit/test-support.h`) set the
  board's loop periods and the wire's speed. None runs ESPHome's own scheduler; the integration tests do.

### The examples' safety check

`script/check-stove-safety.py` lets the example device files hold only the top-level keys, the platforms, the
lambdas, and the actions and conditions with a dot in their name (such as `light.turn_on`) that its lists name.
ESPHome's own steps with no dot, such as `delay` and `if`, are on no list; what they hold is checked. The docstring
of the script and the comment over each list say the rest. Of device files it reads only the examples.

It reads each example as written, and as ESPHome loads it (`make -C tests examples`), so a substitution, a merge
key or a flow form does not hide a line. For the second read it parses the output of `esphome config` with PyYAML,
the library ESPHome prints it with, and judges each value whole, however many lines it takes. It stops with `not
YAML as esphome config prints it` on an output it cannot read that way. The tests of that read are
`tests/script/loaded-example-tests.py`; `make -C tests examples` runs them after the check, since they need PyYAML.
Three things are read as written only. The spaces before the first key: ESPHome's output starts every top-level
key at the start of its line. The release line: the copy ESPHome loads names your clone in its place, and there
`external_components:` may hold only that one local source. The `!include` tags and `!env_var`: ESPHome's output
shows the included part, not the tag, so the other rules read that part; a tag written in a form the check does
not follow is not seen.

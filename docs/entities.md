# Entities

This page is for the person who uses the firmware. It lists what the `ceza_modbus` component shows to an ESPHome
client. A client can be Home Assistant or any app on the native API. The page also says
what to know before you press things. See [Safety](safety.md) for when the board refuses a command, and why.

## Entity keys

Your device file lists the entities it wants. Under each ESPHome platform (`sensor:`, `switch:` and so on), write
one entry with `platform: ceza_modbus`, then one key for each entity. A key with nothing under it gets the default
name below.

```yaml
switch:
  - platform: ceza_modbus
    stove:
    pellet_loading:
      name: "Load pellets"
```

- An entity that the file does not list does not exist. No client reads it or sends its command. The polling, the
  checks and the log do not change. Without `stove_last_command_result`, a result shows only in the log. Without
  `stove_connected`, no entity shows the link to the stove.
- A `name:` under a key wins over the default name. The unit, icon, class and category are the component's.
- A key has no ESPHome `id:` unless the file gives one.
- The log names the key that sent a command by its fixed text, whatever its name. For the key `stove`, the line is
  `command <result> (from switch Stove)`. The result text has no entity name in it.
- A switch takes no `restore_mode:`, `initial_state:`, `restore_state:` or `inverted:`. A number takes no `min_value:`,
  `max_value:` or `step:`. See [Options](options.md#options-of-an-entity-key).

`sensor:`

| Key | Default name | What it shows |
| --- | --- | --- |
| `room_temperature` | Room temperature | the stove's own room probe, in °C |
| `fumes_temperature` | Fumes temperature | in °C |
| `fumes_extractor_speed` | Fumes extractor speed | the measured speed, in rpm |
| `fumes_extractor_target_speed` | Fumes extractor target speed | the speed the stove asks of the extractor |
| `pellet_consumption` | Pellet consumption | in kg/h, computed by the stove |
| `pellet_feeder_ratio` | Pellet feeder ratio | how long the feeder runs, as a share of each cycle, in % |
| `room_fan_speed` | Room fan speed | the speed the stove asks of the room fan, in rpm |
| `combustion_airflow` | Combustion airflow | the airflow the stove asks for, in m³/h |
| `operating_hours` | Operating hours | the hours the stove has been switched on over its whole life, counted by the stove |
| `hours_until_service` | Hours until service | below zero once the service is overdue |
| `current_on_time` | Current on time | the hours since the stove was last turned on, counted by the board |
| `stove_request_count` | Stove request count | the requests sent since the board started |
| `stove_failed_request_count` | Stove failed request count | the requests among them with no valid answer |
| `stove_command_count` | Stove command count | the commands the board took since it started |

`binary_sensor:`

| Key | Default name | What it shows |
| --- | --- | --- |
| `stove_alarm` | Stove alarm | on while an alarm is present |
| `service_due` | Service due | on once the hours since service pass the service interval, while "Stove" is on |
| `stove_connected` | Stove connected | on while the stove answers |
| `limits_from_stove` | Limits from stove | on while the stove gives the ranges, presets and fan modes the entities took at this boot; off while its limits are unread or other than at boot, after a boot with none, and always in a device file with neither the thermostat nor a number whose range comes from the stove. See [Options](options.md#the-stoves-limits) |

`text_sensor:`

| Key | Default name | What it shows |
| --- | --- | --- |
| `stove_state` | Stove state | the state the stove reports, as text |
| `stove_logic_state_code` | Stove logic state code | the step the stove is in, finer than its state |
| `stove_execution_state_code` | Stove execution state code | the level whose parameters the stove runs |
| `stove_alarm_code` | Stove alarm code | 0 when there is no alarm |
| `stove_alarm_message` | Stove alarm message | the alarm as text |
| `stove_firmware_code` | Stove firmware code | the stove's `D002` |
| `stove_parameters_code` | Stove parameters code | the stove's `D011` |
| `stove_last_command_result` | Stove last command result | how the last command ended |
| `stove_limits` | Stove limits | the limits in use as one line, such as `power levels 1 to 5, room fan levels 1 to 5 and automatic, target 5 to 40 °C, …`; `none` for a part with no usable range, after a boot with no limits, and always in a device file with neither the thermostat nor a number whose range comes from the stove |

`number:`

| Key | Default name | Range |
| --- | --- | --- |
| `target_temperature` | Target temperature | the stove's limits of `E001` |
| `power_level` | Power level | the stove's limits of `E600` |
| `room_fan_level` | Room fan level | the stove's limits of `E601` |
| `combustion_air_offset` | Combustion air offset | the stove's limits of `E616` |
| `pellet_recipe` | Pellet recipe | the stove's limits of `E618` |
| `hours_since_service` | Hours since service | 0 to 65535; the hours the stove has been switched on since the last service, counted by the stove |
| `service_interval` | Service interval | the stove's limits of `C101` |

A number whose range comes from the stove is not available at a boot where the stove gave no usable range for it.
See [Options](options.md#the-stoves-limits).

`select:`

| Key | Default name | What it shows |
| --- | --- | --- |
| `stove_mode` | Stove mode | `manual` or `automatic`. Manual is a start-type command: see [Thermostat and modes](#thermostat-and-modes). |

`switch:`

| Key | Default name |
| --- | --- |
| `stove` | Stove |
| `eco_stop` | Eco stop |
| `room_thermostat` | Room thermostat |
| `pellet_loading` | Pellet loading |
| `burner_cleaning` | Burner cleaning |

`button:`

| Key | Default name | What it does |
| --- | --- | --- |
| `clear_alarm` | Clear alarm | clears the alarm |
| `reset_service_time` | Reset service time | sets "Hours since service" to 0 |
| `log_stove_values` | Log stove values | logs every code of the table and the limits of the settings; sends nothing |

`climate:` has no key. One entry with `platform: ceza_modbus` makes the thermostat: off / heat, target temperature,
fan modes and presets. Its default name is `None`, which makes it the device's main entity. So the device file needs
a `friendly_name:` under `esphome:`, or a `name:` for the thermostat.

The thermostat's range, fan modes and presets come from [the stove's limits](options.md#the-stoves-limits):

- Range: the limits of `E001`. A target outside it is not sent: the result is
  `E001=<value> not sent: not a valid value`. The rest of the change still goes. With heat in it, the stove starts
  at the target it already holds.
- Fan modes: `1` up to the level below the highest value of `E601`, auto, and `other level`.
- Presets: none, which follows the target temperature. Also `PL1` up to the highest value of `E600`, and
  `other level`. A `PL` preset means manual mode at that power level.
- It is not available at a boot where one of `E001`, `E600`, `E601` has no usable range. While the stove's limits
  of those three are unread, or other than at boot, it sends no target, no fan level and no `PL` preset; off, heat
  and preset none still go. See [Options](options.md#the-stoves-limits).

Once the stove gives other limits than at boot, the thermostat shows the fan mode and the preset `other level`
(preset none in automatic mode). While the stove's limits are unread, it keeps the fan mode and the preset it
showed.

While the stove holds a room fan level that the fan modes do not list, the thermostat shows the fan mode
`other level`. While it holds a power level that the presets do not list, in manual mode, it shows the preset
`other level`. In automatic mode it still shows the preset none. The thermostat shows the right fan mode or preset
again once the level is back inside the stove's limits. Picking `other level` sends nothing: the result is
`E600=0 not sent: not a valid value` for the preset, `E601=0 not sent: not a valid value` for the fan mode.

## Good to know before you press things

### Commands

- **One press sends a command. The board asks for no confirmation.** See [Safety](safety.md#the-start-checks) for
  the commands a client should ask about first.
- One command goes out with nobody pressing: the board turns "Stove" off (`F000` = 0) once when the stove shows a
  new alarm. The log names its source, `(from alarm)`. With `allow_stove_to_stay_on_during_alarm: true` the board
  sends nothing. See [Options](options.md#the-hub-options).
- "Clear alarm" is the only way the board clears an alarm. With "Stove" off, the clear leaves the stove off: start
  it with "Stove" or the thermostat's heat. With "Stove" still on during the alarm, the clear relights it at once:
  turn "Stove" or the thermostat off first. The stove itself keeps "Stove" on during an alarm, and the board's
  stop is not sent in every case. See [Safety](safety.md#clear-alarm).
- While an alarm is present, "Stove" on and the thermostat's heat send nothing.
- "Eco stop" on and "Room thermostat" on are sent like any setting. Their "off" can relight the stove. See
  [Safety](safety.md#what-can-start-the-stove).
- With the room thermostat off, the stove does not keep eco stop on. The result is "not kept by the stove".
- With "Room thermostat" on, automatic mode follows the contact of the thermostat terminal. It does not follow the
  room temperature and the target.

### Thermostat and modes

- "Stove state" and the thermostat's action show the state the stove reports (`D009`). Igniting and on count as
  heating. Extinguishing shows as fan: the flame is out and the fans clear the burner.
- Setting a target temperature never changes the mode.
- Preset none switches the stove to automatic mode. A power preset (`PL1`, `PL2`, …) switches it to manual mode at
  that power level.
- "Stove mode" manual and a power preset send `F001` = 0, a start-type command with the
  [start checks](safety.md#the-start-checks). Automatic mode (`F001` = 1) and preset none are settings.
  - A refused change shows `F001=0 not sent: …` as the result. The mode stays as it was.
  - A preset whose `F001` = 0 is refused still writes its power level, and the refusal comes first.
- Say you send heat and a preset in one change. The board sends the start first, then the mode and the level. If
  the level of the first ignition matters, pick the preset before you pick heat.

### Pellet loading and burner cleaning

These two run the pellet feeder or the fumes extractor with the stove off. The board never ends a run. See
[Safety](safety.md#pellet-loading-and-burner-cleaning).

- "On" waits up to 10 s for the stove to show the run. It then ends "confirmed" or "not confirmed by the stove",
  whatever the stove answered.
- "Burner cleaning" shows on only after the pellet feeder (code `D100`) has read off for 5 s.
- "Burner cleaning" stays off while a pellet loading "on" of the board waits, and for 5 s after it.
- An "off" in that time is still sent.

### Values that can be unknown or odd

- While the board does not reach the stove, "Stove alarm" and "Service due" are unknown.
- The switches, the select and the thermostat keep their last state. ESPHome cannot show them as unknown.
- "Current on time" is the hours of a run the board recorded at the last start it saw. When a run ends is in
  [How it works](how-it-works.md#what-the-entities-show), a page for maintainers.
  - While a run is recorded, the value counts only while the stove reads burning (igniting, on or extinguishing).
    While the stove reads off or failure, it shows the hours up to the last burning read.
  - A run starts when the stove reads igniting or on. Extinguishing with no run recorded starts none: a hot stove
    reads it after "Clear alarm" with "Stove" off, with no start.
  - It is unknown while a run is recorded and the stove's state is unread or not listed, the time is not valid, or no
    burning read is known since the board started. It is also unknown while the link is down.
  - With no run recorded, it shows the hours of the last ended run, unknown before the first run.
- The text sensors show `unknown` while the board does not reach the stove or has not read the value. Text sensors
  are "Stove state", "Alarm message", "Firmware code" and the like. A client shows them as unknown.
- "Operating hours" and "Hours since service" count while the stove is switched on ("Stove" on), whether it burns
  or not. While "Stove" stays on during an alarm, the hours in failure count too, also after "Clear alarm". The
  board's "Stove" off at a new alarm ends that count. "Current on time" counts only burning time.
- The stove reports "Service due" (`D402`) only while it is switched on ("Stove" on), failure included. With
  "Stove" off, it reads off, even when the service is due.
- "Combustion airflow" (`D154`): its unit is a best guess. The component reads it as cubic feet per minute and
  shows it in m³/h.
- "Fumes temperature" (`D507`): a value over 230 °C is alarm 4.

### Command count and last result

- "Stove command count" counts the commands the board took since it started, sent or not. A command that then ended
  "already set" or "not sent in time" counts too.
- A command that the board's checks stop at once does not count. Its result starts with `not sent: …`.
- "Stove last command result" says how each command ended, as `<code>=<value> <result>`. See the table below.
- That entity holds the last result only. The log keeps each result with its source.
- The board's "Stove" off at a new alarm counts and shows its result like any command, with nobody pressing. Its
  source in the log is `alarm`.
- The board publishes each result in the next loop, after the command has ended. A command that an automation
  sends on a new result starts only then. Some results come at once, with nothing sent: the board's checks stopped
  the command, or the stove already held the value (for an on/off setting, such as "Stove" off or "Eco stop" on,
  after one read of the stove). An automation in the device file that sends the same command again on such a
  result, with no `delay`, sends it without end. For a result that comes at once, the automation sends it once
  every loop, and the log gets a line each time. In a test with "Clear alarm", that was about 100 times a second,
  and a press 2.2 s in ended "not sent: the stove's state is not read yet" ([Tested](tested.md#on-a-real-stove)).
  For an on/off setting, the board reads no other value in that time.
- "Stove request count" is exact for about three weeks without a restart. Past that, a count moves in steps of 2
  or more ([How it works](how-it-works.md#what-the-entities-show)).
- For some results the log adds a detail in parentheses. The detail is the code that was not read, such as
  `(unread: D100)`, or how old a read was.

See [What was measured](measured.md) for the stove it was measured on and what has not run on a real stove.

## Chrono programs and the clock

Chrono programs are weekly or daily timer programs of the stove.

- The board reads the chrono programs (`Z311` to `Z426`). No entity shows or sets them.
- On stoves of the measured stove's model, the panel's "Cro" picks preset programs. The maker's manual describes
  them. See [Sources](tested.md#sources), on a page for maintainers. The programs work on a whole-hour grid, 0 to 23:
  - 10 weekly programs, P01 to P10, for weekdays and the weekend.
  - 60 daily programs, chosen with "Prog".
  - Only one of weekly or daily is active.
  - The panel writes nothing that the board reads.
- On firmware `480611_06`, the panel keeps its own date, time and weekday. The board's clock write does not set
  them.

So for "Cro", set the date, the time and the weekday on the stove's panel. Read them there too, on the panel's main
screen with the stove off. "Log stove values" does not show them, because no code of the table holds them.

## Command results

"Stove last command result" shows one of the texts below. The board writes them in English, and no client
translates them.

| Result | What happened | What to do |
| --- | --- | --- |
| `confirmed` | The stove holds or reports the value. | Nothing. |
| `confirmed: already set` | Nothing was sent. The stove already held the value. | Nothing. |
| `not confirmed by the stove` | The board sent the command. The stove did not report it within 10 s, or the link went down first. For pellet loading or burner cleaning "on", it also means the stove gave no valid answer. | Check the stove. Press again if you still want it. |
| `not kept by the stove` | The board wrote the value. The stove holds another value. | Check the stove's limits and state. |
| `refused by the stove (exception N)` | The stove answered with an error. | Check the value and the stove's state. |
| `no answer from the stove` | The board sent the command and got no valid answer. The outcome is unknown. | Read the value before you press again. |
| `not confirmed (read-back lost)` | The board wrote the value and the stove answered. The read-back got no answer. The outcome is unknown. | Read the value before you press again. |
| `not sent: no link to the stove` | The link is down. | Check the wiring and the stove. |
| `not sent: the board is set to read only` | `read_only` is `true`. | Set it to `false` once the readings match the panel. |
| `not sent in time` | The command waited more than 2 s for its turn. "Stove" off never ends this way while the table keeps `F000` in a register, as the Ceza table does: it waits as long as it takes. | Press again. |
| `not sent: turned off before it was sent` | The command was "Stove" on, and "Stove" off, the thermostat's off or the board's "Stove" off at a new alarm came before the board wrote it. This holds also when the board refused the off. It still counts for `not sent: repeated too soon`. | Nothing. To start the stove, wait 30 s and press again. |
| `not sent: too many commands waiting` | 8 commands already waited, or 16 for a stop. | Wait, then press again. |
| `not sent: repeated too soon` | The board took the same start less than 30 s ago, sent or not. | Wait 30 s. |
| `not sent: the stove just started answering` | The command was a start-type command (see [the start checks](safety.md#the-start-checks)), and the stove started answering less than 35 s ago: the board started, the link was lost, or the board got a valid answer 3 s or more after it sent the request of the last one. When the board refused it at once, the log line says how long the stove was answering. A command that waited for its turn while the stove started answering again ends the same way. | Wait 35 s, then press again. |
| `not sent: the stove stopped answering` | The command was a start-type command, and when its turn came, the board had sent the request of the stove's last valid answer 2.5 s before or more. | Wait 35 s, then press again. If it ends the same way, check the wiring and the stove. |
| `not sent: unknown controller firmware` | `D002` is not one the table lists. | See [Setup](setup.md#a-firmware-code-the-table-does-not-list). |
| `not sent: controller firmware unread or unknown` | When the command's turn came, `D002` had read a code the table does not list. | Check "Stove firmware code", then press again. |
| `not sent: alarm present, clear it first` | The command was a start, "Eco stop" off, "Room thermostat" off or `F001` = 0 ("Stove mode" manual, a preset), and the stove shows an alarm. | Read the alarm. Then press "Clear alarm". |
| `not sent: the alarm is not read yet` | The board has not read the alarm since the link came up, or has not read it for 5 s. | Wait a second, then press again. If it stays, the stove does not answer these reads. Use its panel. |
| `not sent: the stove is not off` | The command was pellet loading or burner cleaning "on" while the stove is not off. Or it was their "off" while their own "on" waits and the stove is not off. | For "on", turn the stove off first. For "off", check the stove. Press "off" again if the run shows. |
| `not sent: the stove is turned on or was just turned on` | The command was pellet loading or burner cleaning "on", and one of three things holds. "Stove" reads on. Or a stove start of the board waits. Or a stove start went out less than 30 s ago. | Turn "Stove" off first. After a stove start, wait 30 s. |
| `not sent: pellet loading or burner cleaning is on` | The command was a start-type command (see [the start checks](safety.md#the-start-checks)), and one of three things holds. A run shows. Or a start of a run waits. Or a start of a run went out less than 10 s ago. | Turn the running one off first. After a start of a run, wait 10 s. |
| `not sent: the stove's state is not read yet` | A value the command needs is not read. Or, for a start-type command, the alarm or the stove state is too old (1.5 s, see [the start checks](safety.md#the-start-checks)), or, for a stove start or the clear, the stove state is none of its five values, as while the stove resets after its power comes back. [The start checks](safety.md#the-start-checks) and [Stops](safety.md#stops) list the values each command needs. | Wait a second, then press again. If it stays, the stove does not answer these reads. Use its panel. The log line names the code, such as `(read 1.8 s ago: D012)`. "Log stove values" logs `value <code>=not read` for each code not read. |
| `not sent: outside the stove's limits` | The value is outside the limits the stove gave for the setting. | Pick a value inside the limits. |
| `not sent: the stove's limits are not read yet` | The board has not read the limits since the link came up. Or a device file's automation asked an entity that got no range at boot. | Wait a few seconds, then press again. See [Options](options.md#the-stoves-limits). |
| `not sent: the stove's limits changed, restart the board` | The stove gives other limits for the setting than at this boot. | Restart the board. |
| `not sent: not a valid value` | The code cannot take this value. An example is a fraction of a whole step. Another is a value other than 0 or 1 for an on/off code. On the thermostat, it is a target outside its range, or the fan mode or preset `other level`, shown as `0`. The rest of the change still goes, a start too. | Pick another value. |
| `not sent: the code cannot be written` | The code is read-only, or not in the table, or it is `D012` outside "Clear alarm". Or it is a chrono code (`Z311` to `Z426`) and the board has not read the programs yet. Or the table breaks its own rules, which the table of this repository does not: see [How it works, Add a controller family](how-it-works.md#add-a-controller-family), a page for maintainers. | Check the code. For a chrono code, wait until the programs are read. |

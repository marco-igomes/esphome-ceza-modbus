# Entities

For the person who uses it: what `stoves/air-pellet-insert.yaml` shows to a client on the native API, such as
Home Assistant, and what to know before you press things. When a command is refused, and why:
[Safety](safety.md).

| Kind | Entities |
| --- | --- |
| Thermostat | off / heat, target temperature, fan modes from `1` to the level below `stove_room_fan_automatic_level` and auto, presets none (follow the target) and `PL1` up to `stove_highest_power_level` (manual at that power level) |
| Sensors | room temperature, fumes temperature, fumes extractor speed and target speed, pellet consumption, pellet feeder ratio, room fan speed, combustion airflow, operating hours, hours until service, current on time, combustion air offset and pellet recipe as percent |
| State | stove state, logic state code, execution state code, alarm code, alarm message, stove alarm, service due, firmware code, parameters code |
| Numbers | target temperature, power level, room fan level, combustion air offset, pellet recipe, hours since service, service interval |
| Switches | stove, eco stop, room thermostat, pellet loading, burner cleaning |
| Other | stove mode (manual / automatic), clear alarm, reset service time |
| Diagnostics | stove connected, request count, failed request count, command count, last command result, log stove values |

## Good to know before you press things

- **One press sends: the board asks for no confirmation.** The commands a client should ask before are listed in
  [Safety](safety.md#the-start-checks).
- "Clear alarm" is the only way the board clears an alarm: [Safety](safety.md#clear-alarm). "Stove" on and the
  thermostat's heat send nothing while an alarm is present.
- "Eco stop" on and "Room thermostat" on are sent like any setting. Their "off" can relight the stove:
  [Safety](safety.md#what-can-start-the-stove).
- With the room thermostat off, the stove does not keep eco stop on: "not kept by the stove".
- With "Room thermostat" on, automatic mode follows the thermostat terminal's contact, not the room temperature
  and the target.
- "Stove state" and the thermostat's action show the state the stove reports (`D009`): igniting and on are
  heating, extinguishing is cooling.
- Setting a target temperature never changes the mode. Preset none switches the stove to automatic mode; a power
  preset (`PL1`, `PL2`, …) to manual mode at that power level. Heat and a preset in one change send the start first, then the
  mode and level: pick the preset before heat if the level of the first ignition matters.
- Pellet loading and burner cleaning run the pellet feeder or the fumes extractor, with the stove off, and the
  board never ends a run: [Safety](safety.md#pellet-loading-and-burner-cleaning). "On" waits up to 10 s for the
  stove to show the run, and ends "confirmed" or "not confirmed by the stove", whatever the stove answered. A
  "Burner cleaning" shows on only once the feeder bit has read off for 5 s, and stays off while a pellet loading
  "on" of the board waits and for 5 s after it; an "off" in that time is still sent.
- While the board does not reach the stove, "Stove alarm" and "Service due" are unknown. The switches, the select
  and the thermostat keep their last state: ESPHome cannot show them as unknown.
- The text sensors (stove state, alarm message, firmware code, …) show `unknown` while the board does not reach
  the stove or has not read the value; Home Assistant shows them as unknown.
- "Service due" is reported by the stove only while it runs: with the stove off it reads off, even when the
  service is due.
- "Combustion airflow" (`D154`) has no documented unit: the stove file reads it as cubic feet per minute and shows
  it in m³/h.
- "Fumes temperature" (`D507`): over 230 °C is alarm 4; the low limit of alarm 2 (no flame) is 30 °C in Ceza's
  `E152` and 40 to 45 °C in the manual.
- "Stove command count" counts the commands the board took since it started, sent or not: one that then ended
  "already set" or "not sent in time" counts too. A command the board's checks stop (a `not sent: …` at once) does
  not count.
- "Stove last command result" says how each command ended, as `<code>=<value> <result>`; see the table below. It
  holds the last result only; the log keeps each one with its source and, for some, a detail in parentheses: the
  code not read, such as `(unread: D100)`, or how old a read was.
- What has run on a real stove, and what has not: [What is tested](tested.md).

## Chrono programs and the clock

- The chrono programs (`Z311` to `Z426`) are read, but no entity shows or sets them.
- On the measured stove's line (its maker's manual: [Sources](tested.md#sources)), the panel's "Cro" picks preset
  programs on a whole-hour grid (0 to 23): 10 weekly ones, P01 to P10, for weekdays
  and the weekend, or 60 daily ones chosen with "Prog"; only one of weekly or daily is active. It writes nothing
  the board reads.
- On firmware `480611_06` the panel keeps its own date, time and weekday: the board's clock write does not set
  them.
- So for "Cro", set the date, the time and the weekday on the stove's panel, and read them there: on the panel's
  main screen with the stove off. "Log stove values" does not show them: no code of the table holds them.

## Command results

The result texts are in English only.

| Result | What happened | What to do |
| --- | --- | --- |
| `confirmed` | the stove holds or reports the value | nothing |
| `confirmed: already set` | nothing sent: the stove already held it | nothing |
| `not confirmed by the stove` | sent, but the stove did not report it within 10 s, or the link went down first; for pellet loading or burner cleaning "on" also when the stove gave no valid answer | check the stove; press again if still wanted |
| `not kept by the stove` | written, but the stove holds another value | check the stove's limits and state |
| `refused by the stove (exception N)` | the stove answered with an error | check the value and the stove's state |
| `no answer from the stove` | sent, no valid answer: outcome unknown | read the value before you press again |
| `not confirmed (read-back lost)` | written and answered, the read-back got no answer: outcome unknown | read the value before you press again |
| `not sent: no link to the stove` | the link is down | check the wiring and the stove |
| `not sent: the board is set to read only` | `stove_read_only` is `"true"` | set it to `"false"` once the readings match the panel |
| `not sent in time` | it waited more than 2 s for its turn | press again |
| `not sent: too many commands waiting` | 8 commands already waited | wait, then press again |
| `not sent: repeated too soon` | the board took the same start less than 30 s ago, sent or not | wait 30 s |
| `not sent: unknown controller firmware` | `D002` is not one the table lists | see [Setup](setup.md#a-firmware-code-the-table-does-not-list) |
| `not sent: controller firmware unread or unknown` | when its turn came, `D002` had read a code the table does not list | check "Stove firmware code", then press again |
| `not sent: alarm present, clear it first` | a start, "Eco stop" off or "Room thermostat" off while the stove shows an alarm | read the alarm; "Clear alarm" |
| `not sent: the alarm is not read yet` | the alarm was not read since the link came up, or not read for 5 s | wait a second, then press again; if it stays, the stove does not answer these reads: use its panel |
| `not sent: the stove is not off` | pellet loading or burner cleaning "on" while the stove is not off; or their "off" while their own "on" waits and the stove is not off | "on": turn the stove off first; "off": check the stove, and press "off" again if the run shows |
| `not sent: the stove is turned on or was just turned on` | pellet loading or burner cleaning "on" while "Stove" reads on, while a stove start of the board waits, or within 30 s of one that went out | turn "Stove" off first; after a stove start, wait 30 s |
| `not sent: pellet loading or burner cleaning is on` | a start-type command ([the start checks](safety.md#the-start-checks)) while a run shows, a start of a run waits, or less than 10 s after a start of a run went out | turn the running one off first; after a start of a run, wait 10 s |
| `not sent: the stove's state is not read yet` | a value the command needs is not read, or for a start-type command the alarm or the stove state was read more than 1.5 s before. Which values each command needs: [the start checks](safety.md#the-start-checks), [Stops](safety.md#stops) | wait a second, then press again; if it stays, the stove does not answer these reads: use its panel. The log line names the code (such as `(read 1.8 s ago: D012)`), and "Log stove values" logs `value <code>=not read` for each code not read |
| `not sent: outside the stove's limits` | outside the limits the stove gave for the setting | pick a value inside them |
| `not sent: the stove's limits are not read yet` | the limits were not read since the link came up | wait a few seconds, then press again |
| `not sent: not a valid value` | the code cannot take this value, such as a fraction of a whole step, or a value other than 0 or 1 for an on/off code | pick another value |
| `not sent: the code cannot be written` | a read-only code, a code not in the table, or `D012` outside "Clear alarm" | check the code |

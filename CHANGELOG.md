# Changelog

## v0.2.1 (date of the tag)

- **The board now turns "Stove" off (`F000` = 0) by itself, once at each new alarm.** This is the default from
  this release on, also for a board that only updates: it holds whenever `read_only` is `false`. Before, the board
  sent nothing at an alarm, "Stove" stayed on as the stove keeps it, and "Clear alarm" relit the stove at once.
  Now the clear leaves the stove off, and a start is a second command. The new hub option
  `allow_stove_to_stay_on_during_alarm: true` brings back the stove's own way. The stop shows as any command,
  with the source `alarm` in the log. It is not sent for an alarm already there when the board first reads it
  (after a restart, a link loss, or 5 s with no read). It is tested on a burning stove at alarm 5 only
  ([Tested](docs/tested.md#on-a-real-stove)). See [Options](docs/options.md#the-hub-options) and
  [Safety](docs/safety.md#the-boards-stop-at-a-new-alarm).
- "Current on time" starts a run only when the stove reads igniting or on. Before, a read of extinguishing with no
  run recorded started one too: after "Clear alarm" with "Stove" off, a hot stove reads extinguishing with no
  start, and the hours of the run before the alarm were replaced by the minutes of that cool-down.
- The board publishes each command's result in the next loop, after the command has ended. Before, it published the
  result inside the call that ended the command, so a command that an automation sent on the result started inside
  the one before it. An automation that sent the same command again on each result that comes at once, with no
  `delay`, restarted the board within about a second. It now sends it once every loop, without end, and the board
  keeps running ([Tested](docs/tested.md#on-a-real-stove)). See
  [Entities](docs/entities.md#command-count-and-last-result).
- The component also validates and builds for ESPHome's host platform (`host:`), which the new integration tests
  use ([How it works](docs/how-it-works.md#tests)). There it has no Wi-Fi, no NVS and no reset reason: the current
  on time is not kept across a restart, and the board info is not sent. A board works as before.
- Five helpers of `ceza-stove-esphome.h` that no entity called and no doc named are gone: `get_number`, `has_alarm`,
  `has_known_state`, `send_command_pair` and `report_not_sent`. `get_text_if_connected` returns the text, not an
  `optional`. A device file's lambda that used them no longer compiles: it can call the methods of
  `ceza_modbus::stove()` in `ceza-stove.h` instead.
- The check scripts moved from `tests/` to `script/`, and each kind of test to a folder of its own in `tests/`
  ([How it works](docs/how-it-works.md#tests)). Before publishing a fork, run `python3 script/check-private-data.py`.
  The `make -C tests` commands are the same.

## v0.2.0 (2026-12-28)

- The board reads the ranges, the thermostat's presets and its fan modes from the stove itself, at boot, before
  Wi-Fi starts. It waits up to 10 s, and saves nothing. The thermostat and each number whose range comes from the
  stove are not available at a boot where the stove gives no usable range for them. After an upgrade over the air,
  if the stove answered late at the first boot, restart the board once by hand. A command of those entities goes
  only while the stove gives the range of the boot: else it ends "not sent: the stove's limits changed, restart the
  board" or "not sent: the stove's limits are not read yet". See [Options](docs/options.md#the-stoves-limits) for
  when the board restarts by itself.
- New entities: the binary sensor `limits_from_stove` and the text sensor `stove_limits`.
- The thermostat has one more preset and one more fan mode, `other level`. It shows them while the stove holds a
  level the other presets or fan modes do not list. Picking it sends nothing.
- The thermostat's action while the stove is extinguishing is now `fan`, not `cooling`: the stove is shutting down,
  not cooling the room.
- "Stove" off, and the thermostat's off, drop a "Stove" on that the board has not written yet. That start ends
  with a new result, "not sent: turned off before it was sent". Before, the start was written first and the stop
  went right after it. See [Safety](docs/safety.md).
- A stove start (`F000` = 1, `F004` = 0, `F003` = 0, `F001` = 0) and "Clear alarm" are refused while the stove
  state (`D009`) is none of its five values. While the stove resets after its power comes back, `D009` reads 0 for
  about 21 s. Before, a start went out then. It ends "not sent: the stove's state is not read yet".
- Every start-type command, the clear and the motor runs among them, is refused for 35 s after the stove starts
  answering: after the board starts, after a link loss, and after 3 s or more with no valid answer. After a power
  cut the stove first reads the state it had, then resets. It ends with a new result, "not sent: the stove just
  started answering". Stops are not held.
- A start-type command that waits for its turn is dropped at its turn when the stove started answering again after
  it was asked for, with the same result. It is also dropped at its turn 2.5 s after the board sent the request of
  the stove's last valid answer, with a new result, "not sent: the stove stopped answering". The 3 s with no valid
  answer count from that request too. Before, such a start could reach a stove that had just started answering
  again.
- A stop may wait while fewer than 16 commands wait. Any other command is still refused once 8 wait, so 8 waiting
  commands no longer refuse a stop. "Stove" off, and the thermostat's off, also never end "not sent in time": they
  wait for their turn as long as it takes. Before, they were dropped after 2 s. Pellet loading off and burner
  cleaning off still are, because their checks run when they are asked for. Both rules hold also for "Stove" off on
  a table that keeps `F000` as a whole register.
- **Change your device file:** delete `highest_power_level`, `room_fan_automatic_level`, `target_temperature_min`,
  `target_temperature_max`, `steps_min`, `steps_max` and `service_interval_max_hours` from `ceza_modbus:`. ESPHome
  now refuses them.

## v0.1.0 (2026-12-20)

First public release.

- ESPHome external component `ceza_modbus`: an ESP32 board talks to a pellet stove's Ceza controller over
  Modbus RTU, with no cloud.
- A thermostat (`heat` starts the stove, `off` stops it), a "Clear alarm" button, and a sensor or a control for
  every other reading and setting. See [Entities](docs/entities.md).
- The board refuses commands that are not safe. See [Safety](docs/safety.md).
- Two example device files: an M5Stack Atom Lite and a plain ESP32 development board. See [Examples](examples/README.md).
- Needs ESPHome 2026.11.3 or newer, with the ESP-IDF framework.

Known limits:

- Measured on one stove only, an air pellet insert. Hydro stoves use the same codes but were not tested. See
  [What was measured](docs/measured.md).

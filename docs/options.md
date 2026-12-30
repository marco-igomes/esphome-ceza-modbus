# Options

This page is for the person who installs the firmware. It lists every option of `ceza_modbus:` in the device file.
See [Setup](setup.md) for the steps, and [Entities](entities.md) for the entity keys.

## The hub options

```yaml
ceza_modbus:
  id: device_ceza_modbus
  read_only: true
  allow_unknown_firmware: false
  send_board_info: false
  allow_stove_to_stay_on_during_alarm: false
```

`ceza_modbus:` with nothing under it is valid. It reads the stove and writes nothing, with every default below.
A device file has one `ceza_modbus:`, because one board serves one stove.

| Option | Default | Range | Meaning |
| --- | --- | --- | --- |
| `id` | made by ESPHome | | The name other parts of the file use for the component. The examples use `device_ceza_modbus`. |
| `read_only` | `true` | `true` or `false` | `true`: the component never writes to the stove. `false`: the controls send commands, and the board turns "Stove" off at a new alarm (see `allow_stove_to_stay_on_during_alarm`). |
| `allow_unknown_firmware` | `false` | `true` or `false` | `true`: writes go out whatever firmware code (`D002`) the stove reads. See the note below this table. |
| `send_board_info` | `false` | `true` or `false` | `true`: the board sends its IP address, Wi-Fi name, Wi-Fi signal, the clock and one state value, as a Ceza Wi-Fi board does. The clock uses the board's time zone. See [Setup](setup.md#the-boards-time), and for the state value [What the board sends](setup.md#what-the-board-sends-to-the-stove). |
| `allow_stove_to_stay_on_during_alarm` | `false` | `true` or `false` | `false`: the board turns "Stove" off (`F000` = 0) once at each new alarm. `true`: the board sends nothing at an alarm, and "Stove" stays on, as the stove keeps it. See the note below this table. |
| `uart_id` | the file's `uart:` entry | a `uart:` entry | The line to the stove. Set it when the file has more than one `uart:` entry. See the note below this table. |
| `time_id` | the file's `time:` entry | a `time:` entry | The board's clock. Set it when the file has two `time:` entries. See [Setup](setup.md#the-boards-time). |

About `allow_unknown_firmware`:

- While the stove's firmware code is not in the table, the board refuses every write. The result is "not sent:
  unknown controller firmware".
- Set `true` only once the readings match the panel.

About `allow_stove_to_stay_on_during_alarm`:

- On firmware `480611_06` the stove keeps "Stove" on (`F000` = 1) during an alarm, so "Clear alarm" relights it at
  once. With `false`, the board turns "Stove" off when the alarm shows. The clear then leaves the stove off, and a
  start is a second command.
- A new alarm is one the board reads after a read of no alarm. The stop goes out with nobody asking, also with no
  Wi-Fi and no client. It shows as any command does: "Stove last command result" reads "F000=0 confirmed", "Stove
  command count" goes up by one, and the log names its source, `(from alarm)`.
- With `false`, "Stove" can still be on during an alarm. The board sends no stop in these cases:
  - the board is set to read only;
  - the alarm was already there at the board's first read of it: after a restart of the board, a link loss, or 5 s
    with no answer for the block of readings;
  - someone turned "Stove" on again on the stove's panel during the same alarm;
  - the stop was refused, as while the firmware code is not in the table. The board tries once at each new alarm.

  In each of them the clear can relight the stove. Turn "Stove" off first.
- With `true`, the log has a warning at boot: `"Stove" stays on during an alarm: "Clear alarm" relights the stove`.
- The stop is tested on a burning stove at alarm 5 only. See [What is tested](tested.md#on-a-real-stove) and
  [What was measured](measured.md).

About `uart_id`:

- The `uart:` entry must have `tx_pin` and `rx_pin`, `baud_rate: 19200` and an `rx_buffer_size` of at least 1024.
  Its data bits, parity and stop bits must be 8, `NONE` and 1, which are ESPHome's defaults. The serial settings are
  the stove's. The pins depend on the board: see [Wiring](wiring.md#the-pins-of-each-board).
- ESPHome refuses the file at validate when one is wrong. See
  [Troubleshooting](troubleshooting.md#esphome-config-refuses-the-device-file).

## The stove's limits

No option sets a range, a preset or a fan mode. The board reads them from the stove itself at boot:

| From the stove | Sets |
| --- | --- |
| `E001`, its minimum and maximum | the range of "Target temperature" and of the thermostat, in °C |
| `E600`, its minimum and maximum | the range of "Power level"; the thermostat's presets `PL1` up to the maximum |
| `E601`, its minimum and maximum | the range of "Room fan level"; the maximum is the level that means automatic, as on the stove it was measured on, and the thermostat's fan modes are the levels below it |
| `E616`, `E618` | the ranges of "Combustion air offset" and "Pellet recipe", in steps |
| `C101`, its minimum and maximum | the range of "Service interval", in hours |

How the boot goes:

```
boot ──▶ read the limits from the stove (up to 10 s, before Wi-Fi starts)
     ├─ read ──▶ each entity in the table above takes its range; the board saves nothing
     │    └─ a code with no usable range ──▶ its number is not available at this boot,
     │                                      nor is the thermostat for E001, E600 or E601
     └─ the stove gives none in 10 s ──▶ the thermostat and the numbers in the table above are not available
          └─ once the stove gives them: the board restarts once, when it is idle
```

- The wait holds every later component, Wi-Fi, the API and OTA among them, because each client gets the ranges
  and lists only when it connects. A device file with neither the thermostat nor a number in the table above does
  not wait: "Limits from stove" stays off and "Stove limits" reads `none`.
- Not available: the board hides the entity before any client connects. No client lists it, reads it or sends it a
  command. Home Assistant removes it from the device, and puts it back with its id and settings at the next boot
  that gives it a range. A device file's own automation can still call it: the command ends "not sent: the stove's
  limits are not read yet".
- A code has no usable range when the register table has no such code, the stove gives no limit for it, or its
  minimum is not below its maximum. The log names the code: "stove limits of E616 not used: ...".
- The thermostat's presets and fan modes take one digit. With a highest power level above 9, or an automatic room
  fan level above 10, the thermostat is not available; the numbers still are. The log says "the thermostat is not
  available".
- The restart once the stove gives its limits late, with at least one usable range, waits until no command is
  unfinished, the logic state (`D006`) is read, no motor run is on or starting, and 30 s have passed since the last
  start the board took. The board does not restart when this boot followed a restart by software (its own,
  ESPHome's restart button (`platform: restart`, see [Live tests](live-tests.md)), a flash over the air, or one
  ESPHome does by itself): the log says "restart the board to get the thermostat and the numbers".
- The entities keep the ranges of the boot. A command of the thermostat or of a number in the table above goes only
  while the stove gives the same range:
  - its limits unread, as after a link loss: "not sent: the stove's limits are not read yet";
  - another range: "not sent: the stove's limits changed, restart the board". The log says it once: "the stove
    gives other limits than at boot: restart the board".

  The thermostat's off, heat and preset none always go.
- "Limits from stove" is on while the stove gives the limits the entities took at this boot. "Stove limits" shows
  those as one line, `none` for a part with no usable range. See [Entities](entities.md#entity-keys).
- Some limits are plain numbers:
  - "Hours since service" runs from 0 to 65535.
  - "Service interval" moves in steps of 100.
  - Every other step is 1.
- The board also checks each command against the limits the stove gives at that moment. The board refuses a value
  outside them. The result is "not sent: outside the stove's limits".

No key picks the kind of stove or the controller family, and no key names a register table. The firmware has one
table, and reads the rest from the stove.

## Options of an entity key

A key under `platform: ceza_modbus` takes the options its ESPHome platform has, such as `name:` and `id:`. These
are refused, with the text in [Troubleshooting](troubleshooting.md#esphome-config-refuses-the-device-file):

| Key | Refused option | Why |
| --- | --- | --- |
| a switch | `restore_mode`, `initial_state`, `restore_state` | A stove switch sends no command at boot. |
| a switch | `inverted` | With `inverted: true`, ESPHome swaps on and off, so "off" would send the "on" command: a start, for "Stove". |
| a number | `min_value`, `max_value`, `step` | The stove's limits set each range: see [The stove's limits](#the-stoves-limits). |
| the thermostat | `restore_mode` | The thermostat restores nothing. |

Not options of the component: the board's pins and chip (`esp32:`, `uart:`), the Wi-Fi, the native API with its key,
OTA, and the clock source. They are ESPHome's own, set in the device file as the
[examples](../examples/README.md) show. The board's own parts, such as the Atom Lite's LED, are plain ESPHome code in
the example.

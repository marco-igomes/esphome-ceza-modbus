# Setup

This page is for the person who installs the firmware. Read [Safety](safety.md) first. Then wire the board as
[Wiring](wiring.md) shows. The [README quick start](../README.md#quick-start) lists the steps and their checks. This
page gives the detail of each step. See [Options](options.md) for every option of the device file.

## Install

1. Copy this folder into your ESPHome config folder. Name the copy `ceza-modbus/`.
2. Copy `examples/fireplace.yaml` next to that folder. Then change three things in the copy:
   - Set `ceza_modbus_path: ceza-modbus`.
   - Point the `!include` lines at `ceza-modbus/stoves/…` and `ceza-modbus/boards/…`.
   - Pick your board. In the `packages` block, move the `#` to the line of your board.

   Two kinds of path are at work here:
   - An `!include` path starts from the file that holds it.
   - `ceza_modbus_path` starts from the config folder. ESPHome looks there for the files of `includes:`.

   If you add an `on_boot`, `on_connect` or `on_disconnect` of your own, write it as a list. A list adds to the
   ones in the packages. A mapping replaces all of them. That includes the `on_boot` that starts the board's link
   to the stove.
3. Put your Wi-Fi name, your Wi-Fi password and an API key in your `secrets.yaml`. The file
   `examples/secrets.example.yaml` lists them. Make the key with `openssl rand -base64 32`.
   - OTA uploads use the same key. OTA means "over the air", an upload over Wi-Fi. ESPHome refuses an OTA key that
     differs from the API key.
   - Anyone who holds the key can install any firmware. See [Safety](safety.md#who-can-reach-it).
4. Keep `stove_read_only: "true"`. Then check two things:
   - ESPHome shows the device online.
   - The log over USB shows "master started, read only" at boot. A log over Wi-Fi does not show it, because the
     board logs it before Wi-Fi is up.

Your config folder now holds this:

```
your ESPHome config folder
  ├── fireplace.yaml       your device file, from examples/fireplace.yaml
  ├── secrets.yaml
  └── ceza-modbus/         this folder
```

## Compare with the panel

1. Compare at least four values with the stove's panel: the state, the room temperature, the target temperature
   and the power level.
2. Press "Log stove values". The log lists every code of the register table. The register table is the list of the
   stove's codes. For each code, the log shows the value your stove holds. It also shows the limits of the stove's
   settings.
3. Set the ranges in the stove file from this log.

Some codes hold private values. These are the board's IP address, the board's Wi-Fi name and the password of the
technical menu. The log shows "not logged: private" for them.

## A firmware code the table does not list

"Stove firmware code" shows the stove's `D002`. The table lists the codes it knows.

If your stove has a code that the table does not list, do two things when you turn writes on:

1. Set `stove_allow_unknown_firmware: "true"`.
2. Send the firmware code (`D002`) upstream. Add the readings you compared with the panel. Then the code can join
   `FIRMWARE_CODES` in the table.

Read the log before you share it. See [Safety, Who can reach it](safety.md#who-can-reach-it).

## The board's time

The board needs a clock for the "Current on time" sensor, and to send the time to the stove. No file of this folder
defines the clock. Your device file must define it.

- Give the device file one `time:` entry. Its id is the one that the substitution `time_id` names.
- The default id is `device_time`. You can set `time_id` to the id of your own time entry.
- Give the entry once. ESPHome stops on a second entry with the same id.

You choose where the time comes from:

- `examples/fireplace.yaml` uses `platform: sntp`. The time then comes from internet time servers. With Home
  Assistant on the native API, `platform: homeassistant` is the commented alternative there.
- Any ESPHome time platform with `now()` works under that id. See
  [ESPHome's time platforms](https://esphome.io/components/time/).
- `platform: sntp` asks the NTP Pool (`pool.ntp.org`) every 15 minutes on UDP port 123. It does so unless you set
  `servers:`. Nothing signs the answer. See [Safety](safety.md#who-can-reach-it).

Without a valid time, the board sends no clock. "Current on time" is unknown while the stove is on.

The time zone is the board's own. This table shows how the board picks it:

| The `time:` entry | Time zone |
| --- | --- |
| has a `timezone:` | that zone |
| `platform: homeassistant`, no `timezone:`, Home Assistant 2026.3.0 or newer | Home Assistant's zone |
| anything else | the zone of the computer that built the firmware |

## What the board sends to the stove

With `stove_read_only: "true"`, the board only reads.

Otherwise the board sends like a Ceza Wi-Fi board does. It sends two kinds of data.

**Board info.** This depends on `send_board_info_to_stove`:

- With `"true"`, the board sends five values. They are its IP address, its Wi-Fi name, its Wi-Fi signal, the clock
  and one state value.
- It sends them when the stove starts answering, and then every 15 minutes.
- The clock uses the board's time zone, shown above.
- With `"false"`, the board sends none of them. This is the default.

The board holds these sends back until two things are true:

- Wi-Fi is up.
- The firmware code is known. This is true of every write.

The clock also waits for a valid time. If the time comes after the first send, the clock goes alone as soon as the
time is valid. After that it goes with the rest, every 15 minutes.

**Commands.** The board sends a command when you change a control in a client.

The board logs each clock write:

- At INFO, "clock write <date and time> confirmed". The stove confirmed it.
- At WARNING, "clock write <date and time> not confirmed: <why>". The stove did not confirm it. `<why>` is one
  of: `wrong answer <hex>`, `refused (exception <n>)`, `no answer`, `not sent`.

The panel's date and time do not follow the clock write. See
[Entities](entities.md#chrono-programs-and-the-clock).

A restart of the board sends no command. The switches and the thermostat do not restore a saved state.

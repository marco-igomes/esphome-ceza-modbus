# Setup

This page is for the person who installs the firmware. Read [Safety](safety.md) first. Then wire the board as
[Wiring](wiring.md) shows. The [README quick start](../README.md#quick-start) lists the steps and their checks. This
page gives the detail of steps 2 and 3. See [Options](options.md) for every option of `ceza_modbus:`.

## Install

1. Pick the example for your board in `examples/`: `m5stack-atom-lite.yaml` or `esp32-devkit.yaml`. Copy it into
   your ESPHome config folder as your device file. Then change these things in the copy:
   - Set `name` and `friendly_name`.
   - Keep the `external_components:` source: it names the latest release. Change it only to build from a clone.
     See [Where the code comes from](#where-the-code-comes-from).
   - Check the pins in `uart:` against your wiring. See [Wiring](wiring.md#the-pins-of-each-board).
   - Delete the keys of the entities you do not want. See [Entities](entities.md#entity-keys).
   - Check the `time:` entry. See [The board's time](#the-boards-time).

   The Atom Lite example keeps its LED code in `on_boot:`, `on_connect:` and `on_disconnect:`. Add your own steps to
   those lists as more items. A step that sends a command to the stove (any action of a stove entity, such as
   `switch.turn_on` or `number.set`, or a lambda that does the same) runs with nobody asking, each time its trigger
   fires: the board cannot tell it from a press. See [The start checks](safety.md#the-start-checks).
2. Put your Wi-Fi name, your Wi-Fi password and an API key in your `secrets.yaml`. The file
   `examples/secrets.example.yaml` lists them. Make the key with `openssl rand -base64 32`.
   - OTA uploads use the same key. OTA means "over the air", an upload over Wi-Fi. ESPHome refuses an OTA key that
     differs from the API key.
   - Anyone who holds the key can install any firmware. See [Safety](safety.md#who-can-reach-it).
3. Keep `read_only: true`. Plug the board into your computer with a USB cable and run `esphome run <your device
   file>`. ESPHome builds the firmware, installs it and shows the log. The first install has to go over USB; later
   ones can go over Wi-Fi. ESPHome's own steps are in
   [Getting started](https://esphome.io/install/getting-started/). Then check two things:
   - ESPHome shows the device online.
   - The log over USB shows "master started, read only" at boot. The master is the board: it sends the requests
     on the wire, and the stove answers. To read that log again, run
     `esphome logs <your device file> --device <the USB port>`. A log over Wi-Fi does not show the line, because
     the board logs it before Wi-Fi is up.

Your config folder now holds this:

```
your ESPHome config folder
  ├── fireplace.yaml       your device file, from an example in examples/
  └── secrets.yaml
```

## Where the code comes from

The `ceza_modbus` component is not in ESPHome. `external_components:` makes ESPHome fetch it when you build.
Name a release or a commit in the `ref`. A fix gets a new version. The releases are listed in the
[Changelog](../CHANGELOG.md). These pages describe the `main` branch: what it holds that no release has yet is
under `Unreleased` there. Who can change the code you build, and what that costs, is in
[Safety, Who can reach it](safety.md#who-can-reach-it).

The examples fetch a release from GitHub:

```yaml
external_components:
  - source: github://marco-igomes/esphome-ceza-modbus@v0.2.1
    components: [ceza_modbus]
```

A clone of this repository can use its own `components` folder, with a path from the device file's own folder. For
a device file in the clone's `examples/` folder:

```yaml
external_components:
  - source:
      type: local
      path: ../components
    components: [ceza_modbus]
```

How ESPHome fetches the code:

- The next build fetches the same `ref` again after `refresh` (1 day by default). With no network, ESPHome builds
  from the copy it has.
- A branch name in place of a release or a commit takes what the branch holds at the next refresh.

## Compare with the panel

1. Compare at least four values with the stove's panel: the state, the room temperature, the target temperature
   and the power level.
2. Press "Log stove values". The log lists every code of the register table. The register table is the list of the
   stove's codes. For each code, the log shows the value your stove holds. It also shows the limits of the stove's
   settings.
3. Check "Stove limits": the ranges, presets and fan modes come from the stove's own limits, which the log above
   also shows. See [Options](options.md#the-stoves-limits).

Some codes hold private values. These are the board's IP address, the board's Wi-Fi name and the password of the
technical menu. The log shows "not logged: private" for them.

## A firmware code the table does not list

"Stove firmware code" shows the stove's `D002`. The table lists the codes it knows.

If your stove has a code that the table does not list, do two things when you turn writes on:

1. Set `allow_unknown_firmware: true`.
2. Send the firmware code (`D002`) with the **My stove** form of
   [Help and contributing](../README.md#help-and-contributing). Add the readings you compared with the panel. Then
   the code can join the list of known firmware codes.

Read the log before you share it. See [Safety, Who can reach it](safety.md#who-can-reach-it).

## The board's time

The board needs a clock for the "Current on time" sensor, and to send the time to the stove. The component does not
define the clock. Your device file must define it.

- Give the device file one `time:` entry. The component finds it.
- With two `time:` entries, set `time_id` under `ceza_modbus:` to the id of the one you mean. Without it, ESPHome
  picks one of them.
- ESPHome refuses two entries with the same id.

You choose where the time comes from:

- The examples use `platform: sntp`. The time then comes from internet time servers. With Home Assistant on the
  native API, `platform: homeassistant` is the commented alternative there.
- Any ESPHome time platform with `now()` works. See [ESPHome's time platforms](https://esphome.io/components/time/).
- `platform: sntp` asks the NTP Pool (`pool.ntp.org`) every 15 minutes on UDP port 123. It does so unless you set
  `servers:`. Who can answer it is in [Safety, Who can reach it](safety.md#who-can-reach-it).

Without a valid time, the board sends no clock and records no start or end of a run. "Current on time" is unknown while a
run is recorded.

The time zone is the board's own. This table shows how the board picks it:

| The `time:` entry | Time zone |
| --- | --- |
| has a `timezone:` | that zone |
| `platform: homeassistant`, no `timezone:`, Home Assistant 2026.3.0 or newer | Home Assistant's zone |
| anything else | the zone of the computer that built the firmware |

## What the board sends to the stove

With `read_only: true`, the component only reads.

Otherwise the board sends like a Ceza Wi-Fi board does. It sends two kinds of data. A third write is the board's
own choice: "Stove" off (`F000` = 0) once at each new alarm, unless `allow_stove_to_stay_on_during_alarm` is
`true`. See [Options](options.md#the-hub-options).

**Board info.** This depends on `send_board_info`:

- With `true`, the board sends five values. They are its IP address, its Wi-Fi name, its Wi-Fi signal, the clock
  and one state value. The state value is the one a linked Ceza Wi-Fi board writes; its meaning is not decoded
  ([Measured](measured.md)).
- It sends them when the stove starts answering, and then every 15 minutes.
- The clock uses the board's time zone, shown above.
- With `false`, the board sends none of them. This is the default.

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

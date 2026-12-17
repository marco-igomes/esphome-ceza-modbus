# Setup

For the person who installs it. Read [Safety](safety.md) first. Then wire the board: [Wiring](wiring.md). The
steps and their checks: [README, Set it up](../README.md#set-it-up); this page holds their detail. The options of
the device file: [README, Options](../README.md#options).

## Install

1. Copy this folder into your ESPHome config folder as `ceza-modbus/`.
2. Copy `examples/fireplace.yaml` beside that folder and change, in the copy:
   - `ceza_modbus_path: ceza-modbus`
   - the `!include` lines, to `ceza-modbus/stoves/…` and `ceza-modbus/boards/…`
   - the board line, to your board: move the `#` in the `packages` block

   An `!include` path counts from the file that holds it; `ceza_modbus_path` counts from the config folder, where
   ESPHome looks for the files of `includes:`. Write an `on_boot`, `on_connect` or `on_disconnect` of your own as a
   list, so it adds to the packages' own: written as a mapping, it replaces them all, the `on_boot` that starts the
   board's link to the stove too.
3. Put your Wi-Fi name, Wi-Fi password and an API key in your `secrets.yaml`. `examples/secrets.example.yaml`
   lists them. Make the key with `openssl rand -base64 32`. OTA uploads are encrypted with the same key: ESPHome
   refuses an OTA key that differs from the API key. Anyone who holds the key can install any firmware: see
   [Safety](safety.md#who-can-reach-it).

Your config folder then holds:

```
your ESPHome config folder
  ├── fireplace.yaml       your device file, from examples/fireplace.yaml
  ├── secrets.yaml
  └── ceza-modbus/         this folder
```

## Compare with the panel

1. Compare at least the state, the room temperature, the target temperature and the power level.
2. Press "Log stove values". The log then lists every code of the table with the value your stove holds, and the
   limits of its settings. A code that holds a private value (the IP address and the Wi-Fi name of the board
   info, the technical menu's password) logs "not logged: private". Set the stove file's ranges from this log.

## A firmware code the table does not list

"Stove firmware code" shows the stove's `D002`. On a code the table does not list, also set
`stove_allow_unknown_firmware: "true"` when you turn writes on. Send that firmware code (`D002`) upstream, with the
readings you compared with the panel, so it joins `FIRMWARE_CODES` in the table. Read the log before you share it:
[Safety, Who can reach it](safety.md#who-can-reach-it).

## The board's time

No file of this folder defines the board's time: the device file gives one `time:` entry with the id that the
substitution `time_id` names, `device_time` unless the device file sets `time_id` to its own time's id. Give it
once: ESPHome stops on a second one with the same id.

- `examples/fireplace.yaml` gives `platform: sntp`: the time comes from internet time servers. With Home Assistant
  on the native API, `platform: homeassistant` is the commented alternative there.
- Any ESPHome time platform with `now()` works under that id: see
  [ESPHome's time platforms](https://esphome.io/components/time/). `platform: sntp` asks the NTP Pool
  (`pool.ntp.org`) every 15 min on UDP port 123, unless its `servers:` are set. Nothing signs the answer:
  [Safety](safety.md#who-can-reach-it).
- Without a valid time the board sends no clock, and "Current on time" is unknown while the stove is on.

The time zone is the board's:

| The `time:` entry | Time zone |
| --- | --- |
| has a `timezone:` | that zone |
| `platform: homeassistant`, no `timezone:`, Home Assistant 2026.3.0 or newer | Home Assistant's |
| anything else | the zone of the computer that built the firmware |

## What the board sends to the stove

With `stove_read_only: "true"`: only reads. Otherwise, like a Ceza Wi-Fi board:

- With `send_board_info_to_stove: "true"`, when the stove starts answering and every 15 minutes: its IP address,
  Wi-Fi name, Wi-Fi signal, the clock (in the board's time zone, above), and one state value. They wait for Wi-Fi
  and, like every write, for a known firmware code. The clock also waits for the board to have a valid time: when
  that comes after the first send, the clock goes alone as soon as it comes, then with the rest every 15 minutes.
  With `"false"` (the default) none of them is sent.
- Each clock write is logged: at INFO "clock write <date and time> confirmed" once the stove confirmed it, at
  WARNING "clock write <date and time> not confirmed: <why>" otherwise. The panel's date and time do not follow
  the clock write: [Entities](entities.md#chrono-programs-and-the-clock).
- A command, when you change a control in a client, such as Home Assistant.

A restart of the board sends no command. Switches and the thermostat do not restore a saved state.

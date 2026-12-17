# Setup

For the person who installs it. Read [Safety](safety.md) first. Then wire the board: [Wiring](wiring.md). The
options of the device file: [README, Options](../README.md#options).

## Install

1. Copy this folder into your ESPHome config folder as `ceza-modbus/`.
2. Copy `examples/fireplace.yaml` beside that folder and change, in the copy:
   - `ceza_modbus_path: ceza-modbus`
   - the `!include` lines, to `ceza-modbus/stoves/…` and `ceza-modbus/boards/…`
   - the board line, to your board. `board_led` goes with the Atom Lite only: remove it for another board
3. Put your Wi-Fi name, Wi-Fi password and an API key in your `secrets.yaml`. `examples/secrets.example.yaml`
   lists them. Make the key with `openssl rand -base64 32`. OTA uploads are encrypted with the same key: ESPHome
   refuses an OTA key that differs from the API key.
4. Keep `stove_read_only: 'true'` and install.
5. Check: ESPHome shows the device online, and the log shows "master started, read only".

Your config folder then holds:

```
your ESPHome config folder
  ├── fireplace.yaml       your device file, from examples/fireplace.yaml
  ├── secrets.yaml
  └── ceza-modbus/         this folder
```

## The first start

1. Watch the log. "Stove connected" turns on when the stove answers.
2. If it stays off: check ground, then swap the two data wires. See [Wiring](wiring.md).
3. Compare the readings with the stove's own panel: state, room temperature, target temperature, power level.
   Compare your stove with [the stove it was measured on](tested.md#the-stove-it-was-measured-on).
4. Check "Stove firmware code". On a code the table does not list, every write is refused.
5. Press "Log stove values". The log then lists every code of the table with the value your stove holds, and the
   limits of its settings. A code that holds a private value (the IP address and the Wi-Fi name of the board
   info, the technical menu's password) logs "not logged: private". Set the stove file's ranges from this log.
6. Only when the readings are right, set `stove_read_only: 'false'` and install again. On another firmware code,
   also `stove_allow_unknown_firmware: 'true'`, and send that firmware code upstream, with what you compared, so
   it joins `FIRMWARE_CODES` in the table.
7. Run the [live tests](live-tests.md) that fit your stove.

## The board's time

No file of this folder defines the board's time: the device file gives one `time:` entry with
`id: device_time_homeassistant`. Give it once: ESPHome stops on a second one with the same id.

- `examples/fireplace.yaml` gives `platform: homeassistant`: the time comes from Home Assistant over the native
  API.
- Any ESPHome time platform with `now()` works under that id: see
  [ESPHome's time platforms](https://esphome.io/components/time/). Without Home Assistant on the native API, use
  one of them. `platform: sntp` asks internet time servers unless its `servers:` are set.
- Without a valid time the board sends no clock, and "Current on time" is unknown while the stove is on.

The time zone is the board's:

| The `time:` entry | Time zone |
| --- | --- |
| has a `timezone:` | that zone |
| `platform: homeassistant`, no `timezone:`, Home Assistant 2026.3.0 or newer | Home Assistant's |
| anything else | the zone of the computer that built the firmware |

## What the board sends to the stove

With `stove_read_only: 'true'`: only reads. Otherwise, like a Ceza Wi-Fi board:

- With `send_board_info_to_stove: 'true'`, when the stove starts answering and every 15 minutes: its IP address,
  Wi-Fi name, Wi-Fi signal, the clock (in the board's time zone, above), and one state value. They wait for Wi-Fi
  and, like every write, for a known firmware code. The clock also waits for the board to have a valid time: when
  that comes after the first send, the clock goes alone as soon as it comes, then with the rest every 15 minutes.
  With `'false'` (the default) none of them is sent.
- Each clock write is logged: at INFO "clock write <date and time> confirmed" once the stove confirmed it, at
  WARNING "clock write <date and time> not confirmed: <why>" otherwise. After a confirmed one, an INFO line lists
  input registers 0x006E to 0x0072 from the next poll that reads them, unless the link goes down first. The
  panel's date and time do not follow the clock write: [Entities](entities.md#chrono-programs-and-the-clock).
- A command, when you change a control in a client, such as Home Assistant.

A restart of the board sends no command. Switches and the thermostat do not restore a saved state.

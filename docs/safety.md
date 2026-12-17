# Safety

What the firmware does on each fault, what it relies on, who can reach it, and the tests to run on a real
stove. Read it before [Setup](setup.md).

## What can start the stove

Only three paths send a start:

| Path | Sends | Refused when |
| --- | --- | --- |
| "Stove" on, or the thermostat's heat | `F000` = 1 | an alarm is present or not read yet |
| "Clear alarm and start" | `D012` = 0, then `F000` = 1 once the stove confirmed the clear | the alarm is not read yet |
| A chrono program on the stove: the panel's "Cro", or the controller's programs (`Z311` to `Z426`) | the stove itself | (the stove's own schedule) |

The other dangerous commands are `D100` = 1 and `D104` = 1, a run of the pellet feeder or the fumes
extractor. They start only with the stove off.

Every one of these:

- goes out only when someone asks, never on boot, link-up, restore or retry;
- is logged with who asked ("from switch Stove", "from thermostat");
- is refused when the same one went out less than 30 s ago ("not sent: repeated too soon"); a stop is never
  refused for this;
- is dropped when it waited more than 2 s for its turn ("not sent in time");
- is refused while the stove's firmware code (`D002`) is not one the table was measured on, unless the device
  sets `stove_allow_unknown_firmware: 'true'`.

Nothing stops a feeder or extractor run by itself. Turn it off yourself, or from the stove's panel.

## Faults

On every fault the board is passive: it sends nothing, and the stove runs under its own controller.

| Fault | What the board does | What a client such as Home Assistant shows |
| --- | --- | --- |
| The stove stops answering (cable, controller off) | after 10 s: not connected; every waiting command ends "not sent: no link to the stove"; new commands are refused; once it answers again only reads go out | "Stove connected" off; sensors and numbers unknown; "Stove alarm" and "Service due" unknown; switches, select and thermostat keep their last state |
| One block of registers stops answering | after 5 s its values read nothing | its entities unknown |
| A late or broken answer | the request ends with no answer; the next one waits until the line was silent 200 ms, and is the poll of the readings, so a late answer fails that poll; commands wait for it, except "Stove" off and the thermostat's off. An answer more than about 1.4 s late, after the stove answered a later request, can still pass for another request's answer (unit tests only) ([How it works](how-it-works.md#the-order-of-requests)) | the command's result |
| More than 8 commands waiting | the next is refused | "not sent: too many commands waiting" |
| A stove state the table does not know | "unknown"; the on time and the thermostat's action are not updated | "Stove state" unknown |
| Wi-Fi or Home Assistant lost | polling goes on, nothing is sent; ESPHome restarts the board after 15 min without Home Assistant, and it starts passive | the device unavailable |
| Board reboot, power cut, crash | starts passive: switches and thermostat restore nothing, nothing is written at boot or link-up | entities unknown until the first read |
| Stove alarm | shown; cleared only by "Clear alarm and start" | "Stove alarm" on, code and message |
| A second master on the wire | a warning in the log; its traffic breaks the answers, so the link goes down as above | as "the stove stops answering" |

## What it relies on

Check each in your stove's manual: they were not checked on every stove.

- The stove controller's own interlocks and alarms: it refuses commands in some states and stops the stove on
  an alarm.
- The safety devices the manual lists, for example an over-temperature thermostat on the pellet tank or body,
  and a fumes pressure switch.
- The stove's own panel: it stays usable and wins. The firmware only asks; the controller decides.
- The wiring of [Wiring](wiring.md): 1 kΩ in series on both data wires, the divider on the answer wire, never
  the 25 V wire to the board.

## Who can reach it

| Way in | Who | Protection |
| --- | --- | --- |
| ESPHome native API | anyone on the network | `api: encryption: key`, required in the example |
| OTA upload | anyone on the network | OTA `encryption: key`, in the example |
| Home Assistant | any Home Assistant user | Home Assistant's login. Any user can start the stove: keep it off voice assistants and HomeKit |
| Web server | nobody | none is configured; do not add one |
| The wire | physical access | none, as with the Ceza Wi-Fi board |
| The log | whoever reads it | requests and answers only at VERBOSE; the Wi-Fi name and IP address are never logged |
| Values written into the stove | the stove and Ceza's app | the board info is off unless `send_board_info_to_stove: 'true'` |

## Live tests

Run them yourself: the stove cold and off unless a test says otherwise, its panel in reach, the log open.

1. Validate and compile the device file (`esphome config <file>`, then `esphome compile <file>`). Expect no
   error.
2. Install. Expect "Stove connected" on within 10 s, "Stove firmware code" and "Stove parameters code" read, and
   no write in the log after boot.
3. Read-only: set `stove_read_only: 'true'`, install, turn "Stove" on. Expect "not sent: the board is set to
   read only" and no write in the log. Set it back.
4. Link loss: stove off, unplug the answer wire. Expect after 10 s "Stove connected" off and "Stove alarm"
   unknown. Turn "Stove" on: expect "not sent: no link to the stove". Plug back: expect reads only.
5. Board power cut, stove off: unplug the board, wait, plug back. Expect nothing written at boot (with
   `send_board_info_to_stove: 'true'`: only the board info and the clock).
6. Home Assistant away: disable the device in Home Assistant for a few minutes. Expect the stove to go on as
   it was, and nothing written (with `send_board_info_to_stove: 'true'`: only the board info and the clock).
7. Rate limit: stove off; turn "Stove" on, then off at once, then on again within 30 s. Expect the second
   start refused, "not sent: repeated too soon", and the stop sent. This is a real start: pick the moment.
8. Paired write: change "Pellet recipe" by one step. Expect one write and "confirmed". Change it back.
9. Extinguishing: turn the stove off. Expect the thermostat's action "fan" until it is off.


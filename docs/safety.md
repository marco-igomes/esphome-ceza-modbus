# Safety

For the person who installs and uses it: what the firmware refuses, what it does on each fault, what it relies
on, and who can reach it. Read it before [Setup](setup.md). The tests to run on a real stove: [Live tests](live-tests.md).

The codes (`F000`, `D012`, …) are Ceza's: see [Ceza codes](how-it-works.md#ceza-codes). Where each rule lives in
the code: [How it works](how-it-works.md#where-each-rule-lives).

## What can start the stove

| Path | Sends | Notes |
| --- | --- | --- |
| "Stove" on, or the thermostat's heat | `F000` = 1 | the start checks below |
| "Clear alarm" | `D012` = 0, and nothing after it | the start checks below; [Clear alarm](#clear-alarm) |
| "Eco stop" (`F004`) off, or "Room thermostat" (`F003`) off, after an eco stop put the fire out | `F004` = 0 or `F003` = 0; the stove can relight through its own logic, with no start command | the start checks below, each with its own 30 s count |
| A chrono program on the stove: the panel's "Cro", or the controller's programs (`Z311` to `Z426`) | the stove itself | the stove's own schedule: the board sets no limit and does not log it as a start |
| "Eco stop" (`F004`) on, with "Room thermostat" (`F003`) on | the stove itself | the stove's own logic: the board sets no limit and does not log it as a start |

## The start checks

A start-type command is one that can start the stove or a motor run: `F000` = 1, `D012` = 0, `F004` = 0,
`F003` = 0, `D100` = 1, `D104` = 1. Each of them:

- goes out only when someone asks, never on boot, link-up, restore or retry;
- is logged with who asked ("from switch Stove", "from thermostat");
- if it is `F000` = 1, `F004` = 0 or `F003` = 0: is refused while an alarm is present ("not sent: alarm present,
  clear it first") or not read yet ("not sent: the alarm is not read yet"). The clear and the two runs have checks
  of their own, below;
- is refused when the alarm (`D012`) or the stove state (`D009`) was read more than 1.5 s before it was asked for
  ("not sent: the stove's state is not read yet"); the log line says how old the read was, such as
  `(read 1.8 s ago: D012)`;
- is refused while pellet loading or burner cleaning shows (logic state `D006` 10), while a start of either run
  waits (in the queue, or sent and not yet shown by a poll, up to 10 s), and for 10 s after a start of either run
  went out, also across a link loss ("not sent: pellet loading or burner cleaning is on"). While `D006` is unread
  it ends "not sent: the stove's state is not read yet". A run started on the stove's panel after the board's last
  read is not seen by this check; that read is at most 1.5 s old;
- is refused when the board took the same start less than 30 s ago, sent or not ("not sent: repeated too soon").
  The checks above come first, and a start refused by them does not count. A stop is never refused for this; a
  command the board did not take (too many waiting) or that ended "already set" does not count. The count is per
  code: "Stove" on and the thermostat's heat share `F000`; the clear, "Eco stop" off, "Room thermostat" off,
  pellet loading and burner cleaning have one each;
- is dropped when it waited more than 2 s for its turn ("not sent in time");
- is refused while the stove's firmware code (`D002`) is not read since the link came up or not read for 5 s
  ("not sent: the stove's state is not read yet"), or is not one the table lists ("not sent: unknown controller
  firmware"), unless the device sets `stove_allow_unknown_firmware: 'true'`. A command waiting for its turn when
  `D002` reads a code the table does not list ends "not sent: controller firmware unread or unknown": it is
  dropped at its turn and nothing of it is written. One the board took less than 2 s before `D002` went unread for
  5 s still goes out: its checks passed on the values read when it was asked for, as for any command that waits
  for its turn.

The board asks for no confirmation: one press sends. A confirmation is each client's job (a dashboard, an app, a
script). The commands a client should ask before: "Stove" on, the thermostat's heat, "Clear alarm", "Eco stop"
off, "Room thermostat" off, "Pellet loading" on, "Burner cleaning" on and "Reset service time".

## Clear alarm

- It is the only way to send `D012`. Any other command for `D012` ends "not sent: the code cannot be written".
- It sends `D012` = 0 and nothing after it. With no alarm it sends nothing: "confirmed: already set".
- On firmware `480611_06` the stove keeps `F000` = 1 during an alarm and relights by itself after the clear. On a
  stove that does not, start it with "Stove" after the clear.
- The start checks hold the clear because a stove that keeps `F000` = 1 relights by itself after it. While a run
  shows, a start of either waits, or one went out less than 10 s before, it sends nothing and the alarm stays.
  It also sends nothing while the alarm is not read yet.
- A clear the stove has not confirmed when the link goes down ends "not confirmed by the stove".

## Pellet loading and burner cleaning

These are the other dangerous commands (`D100` = 1 and `D104` = 1): a run of the pellet feeder or the fumes
extractor with the stove off. The board has no time limit on a run. Turn a run off here or from the stove's
panel; the panel stops either run with esc or On/Off.

- A start of a run goes only with the stove off and no run on, and not while the stove state or the logic state
  is unread ("not sent: the stove's state is not read yet").
- A start of either run ends "not sent: pellet loading or burner cleaning is on" while either run shows, while a
  start of either run waits, and for 10 s after a start of either run went out. The 30 s limit comes first: a
  second start of the same run within 30 s ends "not sent: repeated too soon", also while a run is on or a start
  waits.
- A run does not start around a stove start either. A start of either run ends "not sent: the stove is turned on
  or was just turned on":
  - while `F000` reads 1, also with the stove state off, as after an eco stop. Turn "Stove" off first;
  - while an `F000` = 1 of the board waits: in the queue, or sent and not yet answered;
  - for 30 s after an `F000` = 1 of the board ended "confirmed", "not kept by the stove", "no answer from the
    stove", "refused by the stove" or "not confirmed (read-back lost)": the stove may have got it. Also when
    "Stove" was turned off again in those 30 s. A start that ended "confirmed: already set" or any "not sent"
    starts no 30 s.
  - While `F000` is unread it ends "not sent: the stove's state is not read yet". A start the board did not send
    (the panel, a chrono program) is seen only if `F000` then reads 1, at the next poll.
- A start that went out waits for a poll to show its run whatever the stove answered: an answer, an exception, a
  broken or late answer, or none. It ends "confirmed" once a poll shows the run, else "not confirmed by the stove"
  10 s after it was asked for or when the link goes down; never "no answer from the stove" or "refused by the
  stove".
- "Pellet loading" and "Burner cleaning" have `entity_category: config`, like "Room thermostat" and "Reset service
  time". Home Assistant then leaves them out of an action aimed at an area, a device or a floor. "Stove" and the
  thermostat stay main entities: such an action still asks "Stove" on. A command by entity id is not changed.
- How a run shows: logic state code 10, with the pellet feeder bit (`D100`) on for pellet loading and off for
  burner cleaning. At the end of pellet loading the stove can turn the feeder bit off before it leaves logic
  state 10. So "Burner cleaning" shows on only once that bit has read off for 5 s, counted from the first read
  after a gap in the reads, and stays off while a pellet loading "on" of the board waits and for 5 s after it in
  the same run. A "Burner cleaning" off in those 5 s is still sent.

## Stops

"Stove" off, the thermostat's off, pellet loading off and burner cleaning off. No start check refuses a stop: they
are sent as before during a run, while a start waits and in the 30 s after a stove start.

- A run's stop is sent while its run shows, and while its own start waits with the stove off, so an "off" right
  after an "on" goes out before a poll shows the run. That "off" ends "confirmed" once the "on" ended, up to 10 s
  later, and the "on" then ends "not confirmed by the stove" if no poll showed it.
- While its own start waits and the stove is not off, the stop ends "not sent: the stove is not off", or "not sent:
  the stove's state is not read yet" while `D009` is unread.
- Any other run stop sends nothing: "confirmed: already set", or "not sent: the stove's state is not read yet"
  while `D006` or `D100` is unread.
- A stop is not sent when the board is set to read only, the link is down, 8 commands already wait, it waited more
  than 2 s for its turn, or the firmware rule refuses it.
- "Stove" off (`F000` = 0, also the thermostat's off) needs the firmware code (`D002`) read once since the link
  came up, not in the last 5 s: it uses no reading of the stove, only its own register, which it reads before it
  writes. So when the stove stops answering the reads of its readings (the input registers) while the link stays
  up, "Stove" off still goes out and is confirmed by its read-back. It is refused after a link loss until `D002`
  is read again, after a board restart until its first read, and once `D002` reads a code the table does not list.
- Pellet loading off and burner cleaning off are refused when the readings are unread: they need `D006` and `D100`.
  Use the stove's panel. A stop of any kind the board took just before the readings went unread still goes out.
- With `stove_allow_unknown_firmware: 'true'` the firmware rule refuses nothing, so a setting also goes out in
  that state; a start of the stove or of a run is still refused by its own checks.

## Faults

On every fault the board is passive: it sends no command, and the stove runs under its own controller.

| Fault | What the board does | What a client such as Home Assistant shows |
| --- | --- | --- |
| The stove stops answering (cable, controller off) | after 10 s: not connected; every command waiting for its turn ends "not sent: no link to the stove", every command waiting for the stove to confirm it ends "not confirmed by the stove"; a write already sent whose read-back had not run ends "not confirmed (read-back lost)"; new commands are refused; once it answers again only reads go out, and the board info and the clock when `send_board_info_to_stove` is `'true'` | "Stove connected" off; sensors and numbers unknown; "Stove alarm" and "Service due" unknown; switches, select and thermostat keep their last state |
| One block of registers stops answering | after 5 s its values read nothing; the chrono programs the same. When it is the block of readings (firmware code, alarm, logic state, stove state): every new command is refused, "not sent: the stove's state is not read yet", but "Stove" off and the thermostat's off still go out | its sensors and numbers unknown; switches, select and thermostat keep their last state; "Stove connected" stays on |
| A late or broken answer | the request ends with no answer; the next one waits until the line was silent 200 ms, and is the poll of the readings, so a late answer fails that poll; commands wait for it, except "Stove" off and the thermostat's off. An answer more than about 1.4 s late, after the stove answered a later request, can still pass for another request's answer | the command's result |
| More than 8 commands waiting | the next is refused | "not sent: too many commands waiting" |
| A stove state the table does not know | "unknown"; the on time and the thermostat's action are not updated | "Stove state" unknown |
| Wi-Fi or Home Assistant lost | polling goes on, no command is sent; with Wi-Fi up and `send_board_info_to_stove: 'true'`, the board info still goes every 15 minutes, with the clock while the board has a valid time; after 15 min with no client on the native API, such as Home Assistant, ESPHome's default `reboot_timeout` restarts the board, and it starts passive | the device unavailable |
| Board reboot, power cut, crash | starts passive: switches and thermostat restore nothing; nothing is written at boot or link-up but the board info and the clock, when `send_board_info_to_stove` is `'true'` | until the first read: sensors unknown; switches and the board's thermostat off; any Home Assistant entity built on it unavailable |
| Stove alarm | shown; the board clears it only through "Clear alarm" | "Stove alarm" on, code and message |
| A second master on the wire | a warning in the log; its traffic breaks the answers, so the link goes down as above | as "the stove stops answering" |

## What it relies on

Check each in your stove's manual: they were not checked on every stove. The documents named here:
[Sources](tested.md#sources).

- The stove controller's own interlocks and alarms.
- That the controller refuses a start while in alarm, or pellet loading or burner cleaning while it burns. The
  board checks both from its copy of the stove's state: for a start-type command the alarm and the stove state
  read at most 1.5 s before, the other values up to 5 s, and a command can wait up to 2 s for its turn: a change
  in those seconds reaches the controller. The same goes for a stove start against a run, and a run against a
  stove start.
- The safety devices the manual lists, for example an over-temperature thermostat on the pellet tank or body, and
  a fumes pressure switch.
- The stove's own panel. The firmware only asks; the controller decides. The board does not write back a change
  made on the panel. Look up the panel's remote-control setting (FrC).
- The wiring of [Wiring](wiring.md): 1 kΩ in series on both data wires, the divider on the answer wire, never the
  25 V wire to the board.

## Who can reach it

| Way in | Who | Protection |
| --- | --- | --- |
| ESPHome native API, without the key | anyone on the network | `api: encryption: key`, set in the example: no command without the key. Such a device can find the board by mDNS. A device on the network can hold the API's connections: ESPHome takes 5 at most and drops one that did not log in after 60 s. The stove's panel still works |
| ESPHome native API, with the key | any client that holds the key: Home Assistant, an app, a script | none past the key. It can send every command of every entity; no check reads which client asked. The board's checks still apply (read only, firmware code, alarm, pellet loading or burner cleaning, the 30 s limit), and no command can turn one off. The same key also installs firmware: see "OTA upload" |
| The board's time | any client that holds the key, with `platform: homeassistant` as the time | none. ESPHome takes a time from any client that logged in, asked for or not. With `send_board_info_to_stove: 'true'` the board writes that time to the stove with the next board info, within 15 min |
| OTA upload | anyone on the network | OTA `encryption:`, set in the example; it uses the API key, so every client that holds the API key can install any firmware, which can turn off every check of the board |
| Home Assistant | any Home Assistant user | Home Assistant's login. Any user can start the stove: keep it off voice assistants and HomeKit |
| Home Assistant taken over | whoever controls it | none. It holds the API key and gives the time: the rows "with the key", "The board's time" and "OTA upload". If it also runs the ESPHome Device Builder, the two "ESPHome Device Builder" rows too |
| Web server | nobody | none is configured; do not add one |
| MQTT | nobody | none is configured; do not add one: an MQTT broker's clients could send commands |
| A fallback hotspot (`wifi: ap:`) | anyone in Wi-Fi range, while the board has no Wi-Fi | none is configured in the example. With one, give it a password |
| The USB port | physical access | none: it installs any firmware and shows the log |
| ESPHome Device Builder, as a Home Assistant add-on | anyone who reaches it | keep the add-on option `leave_front_door_open` off, or its port 6052 unmapped: it is then opened only inside Home Assistant, behind its login. Mapping port 6052 alone does not change that. With port 6052 mapped and `leave_front_door_open: true`, it has no login for anyone on the network |
| ESPHome Device Builder, run on its own (installed with pip, or the container image `ghcr.io/esphome/esphome`) | anyone who reaches it | set both `ESPHOME_USERNAME` and `ESPHOME_PASSWORD`: until then it listens on port 6052 with no login |
| The wire | physical access | none, as with the Ceza Wi-Fi board |
| The stove's controller, or the wire, taken over | physical access | none. Every check reads what the controller answers (firmware code, alarm, stove state, limits): a controller that gives false answers passes them. "Log stove values" logs the brand and model texts as the controller gives them |
| The log | whoever reads it | requests and answers only at VERBOSE; the Wi-Fi name, the IP address and the technical menu's password: the code of this folder never logs them, but ESPHome's own lines log the IP address and the Wi-Fi names it scans, and at VERBOSE the two `wifi_info` sensors (IP address, Wi-Fi name). It holds each command with its value and the entity that asked, and each clock write with the time written (one not confirmed at WARNING, with the stove's answer when it was a wrong one); after "Log stove values" also every code of the table with its value, the six chrono programs (`Z311` to `Z426`) and the brand and model texts included. A log sent to another host with ESPHome's `syslog:` travels as plain UDP. Read a log before you share it |
| Values written into the stove | the stove and Ceza's app | the board info is off unless `send_board_info_to_stove: 'true'`. Then the board writes its IP address, the Wi-Fi name, the Wi-Fi signal and the clock. The IP address and the Wi-Fi name stay in the controller after the option is back to `'false'` |

- An ESPHome Device Builder with no login lets anyone who reaches it install any firmware, which can turn off
  every check of the board, and run any code on its host. It also holds the device files and their secrets: the
  API key and the Wi-Fi password. A build server paired with it builds the firmware too: the same trust.
- `tests/check-stove-safety.py` checks the "Web server" and "MQTT" rows for the files of this folder only, not for
  your device file.
- With `stove_read_only: 'true'` the board sends no write, command or board info, whichever way in asks.

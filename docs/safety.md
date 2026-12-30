# Safety

This page is for the person who installs and uses the firmware. It says what the firmware refuses, what it does on
each fault, what it relies on, and who can reach it. Read it before [Setup](setup.md). See
[Live tests](live-tests.md) for the tests to run on a real stove.

The codes (`F000`, `D012` and so on) are Ceza's. See [The codes](#the-codes) for the ones this page uses.

## Before you use it

This firmware sends commands to a heating appliance that burns fuel. A wrong command can start the stove. It can
clear a safety alarm, which can relight the stove. It can also run the pellet feeder or the fumes extractor.

- This is an independent project. Ceza, Solzaima, Red Pod, Stanley and any other stove maker did not make, check,
  endorse or support it. "Ceza" and the brand names only say what the firmware works with. Use it at your own risk.
- You are responsible for your stove, its installation and its safety. The stove's own safety devices must be
  installed and working. This firmware never replaces them. Keep the stove's own panel within reach.
- It was measured on one stove only. Another stove can keep a code elsewhere. See
  [What was measured](measured.md) for that stove, and for what has not run on a real stove.
- Compile it before you trust it. See [live test 1](live-tests.md). The code may differ from the builds in
  [What is tested](tested.md), a page for maintainers.
- It starts read-only. Check each value against the stove's panel before you turn writes on.
- Switch the stove off, let it cool, and unplug it from the mains before you wire the board. See
  [Wiring](wiring.md).
- Unplug the Ceza Wi-Fi board first. Each board is a master: it sends the requests on the wire, and the stove
  answers. Two masters on one wire break both.
- On every fault of its own (link lost, Wi-Fi lost, reboot) the board is passive. It sends no command, and the
  stove runs under its own controller and its own alarms. See [Faults](#faults).
- The board stops the stove by itself in one case only: it turns "Stove" off once when the stove shows a new
  alarm. The alarm and the shutdown are the stove's own; the board's stop only keeps "Clear alarm" from
  relighting it. Do not rely on it: see [The board's stop at a new alarm](#the-boards-stop-at-a-new-alarm).
- "Pellet loading" and "Burner cleaning" run the pellet feeder or the fumes extractor. The board has no time
  limit on them. Turn them off here or from the stove's panel.
- Turning "Eco stop" off can relight the stove. This is the stove's own logic. The board sends no start command.
- The board does not write back a change made on the panel.

## The codes

A Ceza code is a letter and three digits, such as `E001`. A value is written `code` = value, such as `F000` = 1.
The code ids are Ceza's. Ceza's own code list is not published, so most codes have no meaning in this project's
pages. [Entities](entities.md) gives each entity's name and code; the names are this project's.

| Letter | Kind |
| --- | --- |
| C | configuration |
| D | readings and states, such as `D012` the alarm and `D009` the stove state |
| E | settings with a range, such as `E001` the target temperature |
| F | on/off settings, such as `F000` the stove on or off |
| H, L, P | the parameters of each level the stove runs through: shutdown and cleaning, ignition, power |
| Z | the chrono programs |

These codes appear on this page and in the log:

| Code | What it is |
| --- | --- |
| `F000` | The stove on or off. `F000` = 1 is a start, `F000` = 0 a stop. |
| `D002` | The controller's firmware code. "Stove firmware code" shows it. |
| `D009` | The stove state, such as off, igniting, on and extinguishing. "Stove state" shows it. |
| `D012` | The alarm. 0 means no alarm. "Clear alarm" sends `D012` = 0. |
| `D006` | The logic state: the step the stove is in, finer than its state. 10 means a motor run shows. |
| `D100` | Pellet loading. `D100` = 1 runs the pellet feeder. |
| `D104` | Burner cleaning. `D104` = 1 runs the fumes extractor. |

A motor run is pellet loading or burner cleaning.

## What can start the stove

| Path | Sends | Notes |
| --- | --- | --- |
| "Stove" on, or the thermostat's heat | `F000` = 1 | The start checks below apply. |
| "Clear alarm" | `D012` = 0, and nothing after it | The start checks below apply. See [Clear alarm](#clear-alarm). |
| "Eco stop" (`F004`) off, or "Room thermostat" (`F003`) off, after an eco stop put the fire out | `F004` = 0 or `F003` = 0. The stove can relight through its own logic, with no start command. | The start checks below apply, each with its own 30 s count. |
| "Stove mode" manual, or a thermostat preset `PL1` up to `PL<n>` | `F001` = 0. A preset sends `E600` (the level) first. After an eco stop put the fire out, the stove can relight through its own logic. | The start checks below apply, with their own 30 s count for `F001` = 0. A preset whose `F001` = 0 is refused still writes the level. Automatic mode (`F001` = 1, preset none) is a setting. |
| A chrono program on the stove: the panel's "Cro", or the controller's programs (`Z311` to `Z426`) | The stove itself | This is the stove's own schedule. The board sets no limit and does not log it as a start. |
| "Eco stop" (`F004`) on, with "Room thermostat" (`F003`) on | The stove itself | This is the stove's own logic. The board sets no limit and does not log it as a start. |

## The start checks

The text a refused command shows, and what to do, are in [Command results](entities.md#command-results).

A start-type command is one that can start the stove or a motor run. These are the paths in the table above, plus
"Pellet loading" on and "Burner cleaning" on. Each start-type command follows these rules:

- It goes out only when someone asks. It never goes out on boot, link-up, restore or retry. This holds for the
  component. An automation you add to your own device file (`on_boot:`, `on_connect:`, `on_time:`, a script, a
  lambda) that sends one is a command with nobody asking: the board cannot tell it from a press, and sends it when
  the checks below pass.
- It is logged with who asked, such as "from switch Stove" or "from thermostat".
- It is refused for 35 s after the stove started answering: after the board starts, after a link loss, and after
  3 s or more with no valid answer from the stove. After a power cut the stove first reads the state it had, then
  resets: see the stove state below. The log line says how long the stove was answering, such as
  `(answering for 12.3 s)`.
- If it is `F000` = 1, `F004` = 0, `F003` = 0 or `F001` = 0, it is refused while an alarm is present or not read yet. The clear
  and the motor runs have checks of their own, below.
- It is refused when the alarm (`D012`) or the stove state (`D009`) was read more than 1.5 s before the command was
  asked for, or is not read. The 1.5 s counts from when the board asked the stove for that read. A late answer or a
  late board loop does not make a read newer. The log line says how old the read was, such as
  `(read 1.8 s ago: D012)`. It names the code not read, such as `(unread: D009)`.
- It is refused while pellet loading or burner cleaning shows (logic state `D006` 10). It is also refused:
  - while a start of either run waits, in the queue, or sent and not yet shown by a poll, for up to 10 s;
  - for 10 s after a start of either run went out, also across a link loss;
  - while `D006` is unread.

  A run started on the stove's panel after the board's last read of `D006` is not seen by this check. Every table
  keeps `D006` in the block of the alarm and the stove state, so that read is at most 1.5 s old.
- If it is `F000` = 1, `F004` = 0, `F003` = 0, `F001` = 0 or the clear, it is refused while the stove state (`D009`)
  is not one of its five values: off, igniting, on, extinguishing, failure. The log line names the value, such as
  `(not a known state: D009=0)`. A motor run needs the stove off, so it ends "not sent: the stove is not off" then.

  After the stove's power comes back, the stove resets. On firmware `480611_06`, `D009` reads 0 for about 21 s,
  from 11 to 12 s after the power came back. Before that, `D009` still reads the state it had. The reset ended about
  33 s after the power came back. A board powered by the stove starts after the power comes back, so its 35 s wait,
  above, lasts past the reset. A board with its own power starts that wait when the stove answers again after 3 s
  or more with no valid answer. A start still waiting for its turn then is dropped, see below. When the stove answers
  again sooner, the wait does not start, and a start asked before `D009` reads 0 is sent. How soon the stove
  answers after its power comes back is not measured.
- It is refused when the board took the same start less than 30 s ago, sent or not.
  - A start refused by any check does not count.
  - A stop is never refused for this.
  - A command the board did not take (too many waiting), or that ended "already set", does not count.
  - The count is per code. "Stove" on and the thermostat's heat share `F000`. The clear, "Eco stop" off, "Room
    thermostat" off, "Stove mode" manual (`F001` = 0, also from a preset), pellet loading and burner cleaning have
    one each.
  - `F001` = 0 is refused also when the stove already reads manual, because the checks come before the read.
    One that ends "already set" does not count.
- The checks run in this order. For "Stove" on, the thermostat's heat, "Eco stop" off, "Room thermostat" off and `F001` = 0, the
  checks above come before the 30 s limit. For the clear and the motor runs, only the 35 s wait and the 1.5 s age
  come first. Then comes the 30 s limit, then their own checks.
- It is dropped when it waited more than 2 s for its turn. At its turn it is also dropped, with nothing of it
  written:
  - when the stove started answering again after it was asked for: "not sent: the stove just started answering";
  - when the board sent the request of the stove's last valid answer 2.5 s ago or more: "not sent: the stove
    stopped answering".

  A start the table keeps as one bit, such as `F000` = 1, first reads its register, then writes it. Nothing is
  written when the answer to that read is the stove starting to answer again, and the write has both checks above
  at its turn. So a start's first request, and its write, go out less than 2.5 s after the board sent the request
  of the stove's last valid answer. The 3 s with no valid answer, above, count from that request too, so a late
  board loop never makes an answer look newer. Two things are taken as true and are not measured: a stove whose
  power was cut gives no answer for 3 s or more, and the stove answers every frame it acts on within 0.5 s. Then a
  stove whose power came back never acts on a start the board took before the stove answered again.
- It is refused in these cases, unless the device file sets `allow_unknown_firmware: true`:
  - the stove's firmware code (`D002`) is not read since the link came up, or not read for 5 s;
  - `D002` is not one the table lists.

  A command waiting for its turn is dropped at its turn when `D002` reads a code the table does not list. Nothing of
  it is written. A command the board took less than 2 s before `D002` went unread for 5 s still goes out. Its checks
  passed on the values read when it was asked for, as for any command that waits for its turn.

The board asks for no confirmation. One press sends. A confirmation is each client's job, such as a dashboard, an
app or a script. A client should ask before these commands:

- "Stove" on
- the thermostat's heat
- "Clear alarm"
- "Eco stop" off
- "Room thermostat" off
- "Stove mode" manual, and a thermostat preset (`PL1` up to `PL<n>`)
- "Pellet loading" on
- "Burner cleaning" on
- "Reset service time"

## Clear alarm

- It is the only way to send `D012`. Any other command for `D012` ends "not sent: the code cannot be written".
- It sends `D012` = 0 and nothing after it. With no alarm it sends nothing and ends "confirmed: already set", once
  the checks that come first pass: see their order in [The start checks](#the-start-checks).
- On firmware `480611_06`, the stove keeps `F000` = 1 during an alarm and relights by itself after the clear. With
  "Stove" off during the alarm, it stays off after the clear: start it with "Stove". Do the same on a stove that
  does not keep `F000` = 1.
- The board turns "Stove" off at a new alarm, so by default the clear leaves the stove off. "Stove" can still be
  on during an alarm: see [The board's stop at a new alarm](#the-boards-stop-at-a-new-alarm). Read "Stove" before
  the clear, and turn it or the thermostat off first.
- The start checks hold the clear, because a stove that keeps `F000` = 1 relights by itself after it. The clear
  sends nothing, and the alarm stays, in these cases:
  - a run shows;
  - a start of either run waits;
  - a start of either run went out less than 10 s before.

  It also sends nothing for 35 s after the stove started answering, while the alarm, the stove state or the logic
  state is not read, or while the stove state is none of its five values.
- A clear the stove has not confirmed when the link goes down ends "not confirmed by the stove".

## Pellet loading and burner cleaning

These are the other dangerous commands (`D100` = 1 and `D104` = 1). They run the pellet feeder or the fumes
extractor with the stove off. The board has no time limit on a run. Turn a run off here or from the stove's panel.
The panel stops either run with esc or On/Off.

- A start of a run goes only with the stove off and no run on. It does not go while the stove state or the logic
  state is unread, nor while the alarm is unread ("not sent: the stove's state is not read yet").
- A start of either run ends "not sent: pellet loading or burner cleaning is on" in these cases:
  - while either run shows;
  - while a start of either run waits;
  - for 10 s after a start of either run went out.

  The 30 s limit comes first. A second start of the same run within 30 s ends "not sent: repeated too soon". This
  holds also while a run is on or a start waits.
- A run does not start around a stove start either. A start of either run ends "not sent: the stove is turned on
  or was just turned on" in these cases:
  - while `F000` reads 1, also with the stove state off, as after an eco stop. Turn "Stove" off first;
  - while an `F000` = 1 of the board waits, in the queue, or sent and not yet answered;
  - for 30 s after an `F000` = 1 of the board ended "confirmed", "not kept by the stove", "no answer from the
    stove", "refused by the stove" or "not confirmed (read-back lost)". The stove may have got it. This holds also
    when "Stove" was turned off again in those 30 s. A start that ended "confirmed: already set" or any "not sent"
    starts no 30 s.

  While `F000` is unread, the start ends "not sent: the stove's state is not read yet". A start the board did not
  send (the panel, a chrono program) is seen only if `F000` then reads 1, at the next poll.
- "Pellet loading" and "Burner cleaning" have `entity_category: config`, like "Room thermostat" and "Reset service
  time". Home Assistant then leaves them out of an action aimed at an area, a device or a floor. "Stove" and the
  thermostat stay main entities, so such an action still asks "Stove" on. A command by entity id is not changed.
- See [Entities](entities.md#good-to-know-before-you-press-things) for how a run shows and how long "on" waits for
  it.

## Stops

The text a stop shows when it is not sent, and what to do, are in [Command results](entities.md#command-results).

The stops are "Stove" off, the thermostat's off, pellet loading off and burner cleaning off. No start check refuses
a stop. A stop is sent during a run, while a start waits and in the 30 s after a stove start. A client sends each
of them, except one "Stove" off that the board sends by itself: see
[The board's stop at a new alarm](#the-boards-stop-at-a-new-alarm).

- A run's stop is sent while its run shows. It is also sent while its own start waits with the stove off. So an
  "off" right after an "on" goes out before a poll shows the run. That "off" ends "confirmed" once the "on" ended,
  up to 10 s later. The "on" then ends "not confirmed by the stove" if no poll showed it.
- While its own start waits and the stove is not off, the stop ends "not sent: the stove is not off". While `D009`
  is unread, it ends "not sent: the stove's state is not read yet".
- Any other run stop sends nothing. It ends "confirmed: already set". While `D006` or `D100` is unread, it ends
  "not sent: the stove's state is not read yet".
- A stop is not sent in these cases:
  - the board is set to read only;
  - the link is down;
  - 16 commands already wait. Any other command is refused once 8 wait, so 8 waiting commands never refuse a stop;
  - pellet loading off or burner cleaning off waited more than 2 s for its turn. Its checks ran when it was asked
    for, so sent later it could reach a stove that is no longer off;
  - the firmware rule refuses it.

  "Stove" off, and the thermostat's off, wait for their turn as long as it takes: they never end "not sent in
  time". On a table that keeps `F000` in a chrono program instead of a register, `F000` = 0 goes out as any chrono
  change: refused once 8 commands wait, and dropped after 2 s, because it writes the whole program as read when it
  was asked for.
- "Stove" off, and the thermostat's off, drop a "Stove" on that the board has not written yet. That start ends
  "not sent: turned off before it was sent". It does so also when the board refuses the stop because 16 commands
  already wait; the stop then ends "not sent: too many commands waiting". A stop that goes out ends as any stop:
  "confirmed: already set" on a stove that was off, "confirmed" on one that was on. Once the start's write went
  out, the stop goes after it.
- "Stove" off (`F000` = 0, also the thermostat's off) uses no reading of the stove, only its own register. So
  when the stove stops answering the reads of its readings while the link stays up, "Stove" off still goes out
  and is confirmed. It is refused in these cases:
  - after a link loss, until the firmware code (`D002`) is read again;
  - after a board restart, until its first read;
  - once `D002` reads a code the table does not list.
- Pellet loading off and burner cleaning off are refused when the readings are unread, because they need `D006`
  and `D100`. Use the stove's panel. A stop of any kind that the board took just before the readings went unread
  still goes out.
- With `allow_unknown_firmware: true`, the firmware rule refuses nothing, so a setting also goes out in
  that state. A start of the stove or of a run is still refused by its own checks.

### The board's stop at a new alarm

With `allow_stove_to_stay_on_during_alarm: false`, the default, the board sends "Stove" off (`F000` = 0) once
when the stove shows a new alarm. Nobody asks for it, and it needs no Wi-Fi and no client.

```
alarm (D012) read above 0, after a read of 0
   ├── allow_stove_to_stay_on_during_alarm: true, or read_only: true ──▶ nothing sent
   ├── "Stove" (F000) not read yet ──▶ waits for its read
   ├── "Stove" off, and no "Stove" on waiting ──▶ nothing sent
   └── "Stove" on, or a "Stove" on waiting ──▶ F000 = 0, source "alarm", once
```

- It is a stop like "Stove" off: no start check refuses it, and it drops a "Stove" on that the board has not
  written yet. The log names its source, `command F000=0 from alarm: taken`, and its result shows like any other.
- A new alarm is one read after a read of no alarm. These are not new, and the board sends nothing for them:
  - an alarm already there at the board's first read of it, after a restart of the board or a link loss;
  - an alarm first read after the block of readings went unread for 5 s;
  - an alarm code that changes to another with no read of no alarm between them.
- The board tries once at each new alarm. A stop that is refused or not confirmed is not sent again. "Stove"
  turned on again on the stove's panel during the same alarm stays on.
- So "Stove" can be on during an alarm with the option `false`. The clear then relights the stove: see
  [Clear alarm](#clear-alarm).
- It ran once on a burning stove, at alarm 5 (fumes pressure switch), on firmware `480611_06`: the fumes extractor
  went on, faster, while the fumes were hot ([What is tested](tested.md#on-a-real-stove)). At another alarm, or on
  another stove, whether `F000` = 0 changes the stove's own shutdown is not measured. See
  [live test 24](live-tests.md).

## Faults

On every fault of its own the board is passive. It sends no command, and the stove runs under its own controller.
A stove alarm is the one case where the board sends a command by itself: see the row "Stove alarm".

The right column shows what a client such as Home Assistant shows.

| Fault | What the board does | What a client shows |
| --- | --- | --- |
| The stove stops answering (cable, controller off) | After 10 s the board is not connected. Every command waiting for its turn ends "not sent: no link to the stove". Every command waiting for the stove to confirm it ends "not confirmed by the stove". A write already sent whose read-back had not run ends "not confirmed (read-back lost)". New commands are refused. Once the stove answers again, only reads go out. The board info and the clock go out too, when `send_board_info` is `true`. Every start-type command is refused for 35 s after the stove answers again, see [The start checks](#the-start-checks). A silence that ends before the 10 s keeps the link. When the board gets a valid answer 3 s or more after it sent the request of the last one, that 35 s wait starts too, whether the stove was silent or a board loop was held. A start-type command waiting for its turn is dropped at its turn: when the request of the stove's last valid answer went out 2.5 s ago or more, or when that 35 s wait started again after it was asked for. | "Stove connected" off. Sensors and numbers unknown. "Stove alarm" and "Service due" unknown. Switches, select and thermostat keep their last state. |
| One block of registers stops answering | After 5 s its values read nothing. The chrono programs do the same. When it is the block of readings (one block holds the firmware code, alarm, logic state and stove state), every new command is refused with "not sent: the stove's state is not read yet". "Stove" off and the thermostat's off still go out. An alarm first read once the block answers again is not a new one: the board sends no stop for it. | Its sensors and numbers unknown. Switches, select and thermostat keep their last state. "Stove connected" stays on. |
| A late or broken answer | The request ends with no answer. Commands wait for the next poll of the readings, except "Stove" off and the thermostat's off while the table keeps `F000` as one bit, as the Ceza table does. A very late answer can still pass for another request's answer. See [How it works](how-it-works.md#the-order-of-requests), a page for maintainers. | The command's result |
| 8 commands waiting | The next command is refused, unless it is a stop. A stop is refused only once 16 wait. | "not sent: too many commands waiting" |
| A stove state the table does not know | The state reads "unknown". A stove start and the clear are refused, see [The start checks](#the-start-checks). The on time and the thermostat's action are not updated. "Current on time" is unknown while a run is recorded, until a state the table knows is read again. See [Current on time](entities.md#values-that-can-be-unknown-or-odd). | "Stove state" unknown |
| Wi-Fi or every client lost | Polling goes on. No command is sent, except the board's "Stove" off at a new alarm. With Wi-Fi up and `send_board_info: true`, the board info still goes every 15 minutes, with the clock while the board has a valid time. After 15 min with no client on the native API, ESPHome's default `reboot_timeout` restarts the board. It starts passive. | The device unavailable |
| Board reboot, power cut, crash | The board starts passive. Switches and thermostat restore nothing. The component writes nothing at boot or link-up, except the board info and the clock when `send_board_info` is `true`. The board forgets the starts it took, so the 30 s rules of [The start checks](#the-start-checks) and [Pellet loading and burner cleaning](#pellet-loading-and-burner-cleaning) start again empty. A start of a motor run is still refused while `F000` reads 1. Every start-type command is refused for 35 s after the stove started answering. | Until the first read: sensors unknown. Switches and the board's thermostat off. Anything a client built on it unavailable. |
| The stove gives no limits in the 10 s after boot | Every later component, Wi-Fi, the API and OTA among them, starts only after those 10 s. The thermostat and the numbers whose range comes from the stove are not available at this boot. Once the stove gives its limits, the board restarts once, when it is idle, and sends no command for it. After that restart, as after any, the 30 s rules start again empty: see the row above. When the board restarts and when it does not: [Options](options.md#the-stoves-limits). | Those entities missing. "Limits from stove" off, "Stove limits" `none`. |
| The stove gives other limits than at boot | A command of the thermostat's target, fan mode or `PL` preset, or of a number whose range comes from the stove, is not sent until the board restarts. Off, heat and preset none still go. | "not sent: the stove's limits changed, restart the board"; "Limits from stove" off |
| Stove alarm | The alarm is shown. At a new alarm the board turns "Stove" off once, unless `allow_stove_to_stay_on_during_alarm` is `true`: see [The board's stop at a new alarm](#the-boards-stop-at-a-new-alarm). The board clears the alarm only through "Clear alarm". | "Stove alarm" on, with code and message. After the board's stop: "Stove" and the thermostat off, and "F000=0 confirmed" as the last result |
| A second master on the wire | A warning in the log. Its traffic breaks the answers, so the link goes down as above. | As "the stove stops answering" |

## What it relies on

Check each item in your stove's manual. They were not checked on every stove. See [Sources](tested.md#sources) for
the documents named here.

- The stove controller's own interlocks and alarms.
- That the controller refuses a start while in alarm, and refuses pellet loading or burner cleaning while it burns.
  The board checks both from its copy of the stove's state:
  - For a start-type command, it uses the alarm and the stove state asked from the stove at most 1.5 s before.
  - It uses the other values it reads, such as the logic state and `F000`, up to 5 s old.
  - A start-type command can wait up to 2 s for its turn. A change in those seconds reaches the controller.

  The same goes for a stove start against a run, and a run against a stove start.
- The safety devices the manual lists. Examples are an over-temperature thermostat on the pellet tank or body, and
  a fumes pressure switch.
- The stove's own panel. The firmware only asks. The controller decides. The board does not write back a change
  made on the panel. FrC in the panel's menu turns the stove's infrared remote control on or off. The board does not
  use the infrared remote: it talks over the wires in [Wiring](wiring.md).
- The wiring in [Wiring](wiring.md). It has 1 kΩ in series on both data wires and the divider on the answer wire.
  The 25 V wire never goes to the board.

## Who can reach it

| Way in | Who | Protection |
| --- | --- | --- |
| ESPHome native API, without the key | Anyone on the network | `api: encryption: key`, set in the example. No command goes without the key. Such a device can find the board by its name on the local network (mDNS). A device on the network can hold the API's connections. ESPHome takes 5 at most and drops one that did not log in after 60 s. The stove's panel still works. |
| ESPHome native API, with the key | Any client that holds the key: Home Assistant, an app, a script | None past the key. The client can send every command of every entity. No check reads which client asked. The board's checks still apply, among them read only and [the start checks](#the-start-checks). No command can turn any of these checks off. The same key also installs firmware. See "OTA upload". |
| The board's time | With `platform: homeassistant`: any client that holds the key. With `platform: sntp` (the example): anyone who can answer its request, since nothing signs the answer. That is a device on your network, the path to the time servers, or the servers. | None. With `platform: homeassistant`, ESPHome takes a time from any client that logged in, asked for or not. For a time only your network gives, set the `servers:` of `platform: sntp` to a time server on it, or use `platform: homeassistant`. With `send_board_info: true`, the board writes that time to the stove with the next board info, within 15 min. Otherwise the time only feeds "Current on time". |
| The source of the code | Whoever can push to the repository you build from, or change the `ref` in your device file | None past your own choice of `ref`. `external_components:` makes ESPHome fetch the component when you build. Name a release or a commit: a push to a branch then changes nothing until you change the `ref`. Whoever can push tags can move a release's tag; a commit cannot move. How ESPHome fetches it is in [Setup](setup.md#where-the-code-comes-from). The fetched code becomes your firmware, so it can turn off every check of the board: read a change before you move to a new release or commit. |
| OTA upload | Anyone on the network | OTA `encryption:`, set in the example. It uses the API key, so anyone who holds the API key can install any firmware. That firmware can turn off every check of the board. |
| Home Assistant | Any Home Assistant user | Home Assistant's login. Any user can start the stove. Keep it off voice assistants and HomeKit. |
| Home Assistant taken over | Whoever controls it | None. It holds the API key, and it gives the time when the device file uses `platform: homeassistant`. So the rows "ESPHome native API, with the key", "The board's time" and "OTA upload" apply. If it also runs the ESPHome Device Builder, the "ESPHome Device Builder" rows apply too. |
| Web server | Nobody | None is configured. Do not add one. |
| MQTT | Nobody | None is configured. Do not add one: an MQTT broker's clients could send commands. |
| Zigbee | Nobody | None is configured. Do not add `zigbee:` (a chip with a Zigbee radio: ESP32-C5, C6, H2, H21, H4 and S31): every switch and number of the component would become a Zigbee endpoint with no API key. |
| Firmware upload over HTTP (`ota: platform: web_server`, `captive_portal:`) | Anyone who reaches port 80 | None is configured. Do not add one: it installs firmware with no login, and that firmware can turn off every check of the board. |
| Other ESPHome components that take a command with no API key (`espnow:`, `udp:`, `esp32_ble_server:`) | Nobody | None is configured. Do not add one: it could run an action on a stove entity. The board's checks still apply to each command. |
| A fallback hotspot (`wifi: ap:`) | Anyone in Wi-Fi range, while the board has no Wi-Fi | None is configured in the example. With one, give it a password. `captive_portal:` adds a firmware upload page with no login while the hotspot is up. |
| The USB port | Physical access | None. It installs any firmware and shows the log. |
| ESPHome Device Builder, as a Home Assistant add-on | Anyone who reaches it | Keep the add-on option `leave_front_door_open` off, or its port 6052 unmapped. It then opens only inside Home Assistant, behind its login. Mapping port 6052 alone does not change that. With port 6052 mapped and `leave_front_door_open: true`, it has no login for anyone on the network. |
| ESPHome Device Builder, run on its own (installed with pip, or the container image `ghcr.io/esphome/esphome`) | Anyone who reaches it | Set both `ESPHOME_USERNAME` and `ESPHOME_PASSWORD`. Until then it listens on port 6052 with no login. |
| The wire | Physical access | None, as with the Ceza Wi-Fi board. |
| The stove's controller, or the wire, taken over | Physical access | None. Every check reads what the controller answers (firmware code, alarm, stove state, limits). A controller that gives false answers passes them. "Log stove values" logs the brand and model texts as the controller gives them. |
| The log | Whoever reads it | Read a log before you share it. The list below the table says what it holds. Requests and answers appear only at VERBOSE. The code of this folder never logs the Wi-Fi name, the IP address or the technical menu's password. |
| Values written into the stove | The stove and Ceza's app | The board info is off unless `send_board_info: true`. Then the board writes its IP address, the Wi-Fi name, the Wi-Fi signal, the clock and one state value ([Setup](setup.md#what-the-board-sends-to-the-stove)). The IP address and the Wi-Fi name stay in the controller after the option is back to `false`. |

- An ESPHome Device Builder with no login lets anyone who reaches it install any firmware, which can turn off
  every check of the board. It also lets them run any code on its host. It holds the device files and their
  secrets: the API key and the Wi-Fi password. A build server paired with it builds the firmware too, so the same
  trust applies.
- The log holds each command with its value and the entity that asked. It holds each clock write with the time
  written. A write not confirmed is logged at WARNING, with the stove's answer when it was a wrong one. After "Log
  stove values", the log also holds every code of the table with its value, the six chrono programs (`Z311` to
  `Z426`) and the brand and model texts. ESPHome's own lines log the IP address and the Wi-Fi names it scans. A log
  sent to another host with ESPHome's `syslog:` travels as plain UDP.
- The examples hold no web server, MQTT, Zigbee, firmware upload over HTTP or other component that takes a
  command with no API key. Their native API and OTA need the API key, and beside ESPHome's own framework they
  fetch no code but this repository's release. They send no command to the stove by themselves. A test of this
  repository, `script/check-stove-safety.py`, keeps them so: it refuses a top-level key, a platform, a component's
  action or condition, or a lambda that is not on its lists. It reads the examples only, not your device file, and it
  does not check a hotspot under `wifi:`. What it reads, and where its lists are, is in
  [How it works, The examples' safety check](how-it-works.md#the-examples-safety-check).
- With `read_only: true`, the component sends no write, command or board info, whichever client asks. It holds
  only what the component sends: anything else in your device file that uses the stove's UART, such as ESPHome's
  `modbus:`, an entity of its `uart` platform, a `uart.write` action or a lambda, still sends. Add none. Firmware
  installed over OTA, USB or the ESPHome Device Builder can turn it off.

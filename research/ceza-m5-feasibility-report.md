# Can an ESP32 board replace the Ceza Wi-Fi board? Feasibility report

2026-12-12. Based on meter readings and a listen-only capture of the stove link with a spare M5StickC Plus.
Details, logs and timings are in the capture notes, which are not kept here.

## Verdict

**Yes, likely.** The stove link is a standard protocol, Modbus RTU, which ESPHome can speak. A replacement
needs three small parts: an ESP32 board, a 25 V → 5 V step-down and a level shifter.

The one large piece of work left is the register map: which register holds which stove value, and which write
starts which action. Update, 18:27 UTC: most of it is now mapped (on, mode, eco stop, thermostat, target,
power level, fan level, air offset, pellet recipe, burner cleaning; state and speeds on the read side).
Still open: alarm, service due, consumption, stove off, pellet
loading, clear alarm, reset service.

The M5StickC Plus works as a test probe, but it should not be the permanent board: it has a Li-Po battery
inside, and the board sits in a hot stove.

## What is known now

| Fact | Result | How sure | Evidence |
| --- | --- | --- | --- |
| Wires | 4: power, ground and two data wires | confirmed | meter, capture |
| Power | about 25 V (25 to 25.9) on black | confirmed | meter, everything powered |
| Ground | yellow | confirmed | the stick reads clean data with yellow as its ground |
| Protocol | Modbus RTU, 19200 baud, 8 data bits, no parity, 1 stop bit | confirmed | the checksums match; every byte takes 10 bit times |
| grey | requests, from the Ceza board to the stove, 5 V level, idle high | confirmed | capture; meter 4.6 to 4.9 V |
| blue | answers, from the stove (address 1) | confirmed | capture |
| blue's top voltage | 3.3 V or 5 V | unverified | the meter shows an average only |
| Who asks | the Ceza board; the stove only answers | confirmed | grey carries writes of the board's own IP and Wi-Fi signal |
| Poll round | 9 requests, about every 0.85 s | confirmed | capture |
| Board → stove writes | its IP (`0x2004`), Wi-Fi network name (`0x2024`), Wi-Fi signal (`0x2003`), the clock (function `0x43`, sub `0x0A`) | confirmed | capture |
| Burner cleaning | on `01 43 06 01 00 00 00 00`, off `01 43 06 00 00 00 00 00`; the stove acknowledges with `01 43 06` | confirmed, one test | capture at 17:58:59 and 17:59:29 UTC |
| Stove status | input registers from `0x0000`: `0x0029` logic state, `0x0026` fumes extractor rpm, `0x002A` previous state | likely, one test | only these changed during burner cleaning |
| ESPHome support | `modbus_controller` acts as the master; `custom_pdu` sends vendor codes such as `0x43` | confirmed | component catalogue in the ESPHome add-on (2026.11.3) |

## Wiring of a replacement

Wire colours are the ones at the Ceza board's plug. The colours at the adapter end differ.

```
Stove adapter J4                                           New board
                                                           ┌──────────────┐
 black  25 V ───▶ step-down 25 V → 5 V ────── 5 V ────────▶│ 5V           │
 yellow ground ───────────────────────────────────────────▶│ GND          │
                                                           │              │
                                ┌────────────────┐         │  ESP32 board │
 grey   requests ◀──────────────┤ HV1        LV1 ├◀────────┤ TX           │
 blue   answers  ──────────────▶┤ HV2        LV2 ├────────▶│ RX           │
                                │ HV ◀ 5 V    LV ├◀────────┤ 3V3          │
                                │ GND ◀ yellow   │         │  (Atom Lite) │
                                └────────────────┘         └──────────────┘
                                  level shifter
```

- The level shifter's 5 V side (HV) takes the step-down's 5 V, its 3.3 V side (LV) the board's 3V3 pin.
  The step-down, the shifter and the board all share the yellow ground. Check the board's pin map before
  wiring.
- Firmware: `uart` at 19200 8N1, `modbus` + `modbus_controller` at address 1, one sensor per register, and
  `custom_pdu` for the `0x43` commands.

## Parts

| Part | Example | Why | Notes |
| --- | --- | --- | --- |
| ESP32 board | M5Stack Atom Lite (ESP32-PICO-D4, 5 V @ 500 mA in) | no battery | AtomS3 Lite works too |
| Step-down 25 V → 5 V | Pololu D24V5F5 (5 V, 500 mA, input 5.1 to 36 V) | the wire reads up to 25.9 V; a module rated 28 V max is too close | no protection against reversed wires |
| Level shifter | Adafruit 757 (4 × BSS138, low side from 1.8 V, high side up to 10 V) | 5 V link ↔ 3.3 V ESP32; works whether blue is 3.3 V or 5 V | Adafruit lists TTL serial as a use; 19200 baud is slow for it |
| Plug for J4 | TE 104257-3 housing + 1-104480-3 contacts | a proper plug instead of Dupont wires | parked; check the contact against the housing drawing |
| Test probe | An M5StickC Plus (already in use) | listen-only capture | test use only: Li-Po battery |

## Still unknown

1. **The register map.** Which register holds each value the Ceza board shows today (temperatures, power,
   fan, alarms, service hours), and which write starts each command (on/off, mode, target temperature,
   flame, fan, eco stop, thermostat, pellet loading, clear alarm, reset service). Way to find it:
   - Values: run the probe next to the Ceza board. The board's log names each value (`D`/`E`/`F` codes) and
     the probe logs the registers at the same time, so most values can be matched by a script.
   - Commands: one test per command while the probe listens, each with the owner's yes.
2. **What the stove does without the Ceza board.** For example, whether it raises an alarm when the IP, Wi-Fi
   or clock writes stop, or when polls come at a different pace. Unverified. The first run of a new board
   needs someone at the stove.
3. **Power on the 25 V wire.** Likely enough: it powers the Ceza board's own ESP32 and STM32 today. Not
   measured.
4. **The two other `0x43` reads** (sub `0x02` and `0x09`): meaning unknown.

## What a replacement gains and loses

- Gains: the stove's own registers, read directly. For example, burner cleaning could show as on from register
  `0x0029`; today the Ceza board's STM32 never reports it when the stove is cold. It also covers a failed
  Ceza board: Ceza's shop no longer sells the Wi-Fi module (ceza.it, checked 2026-12-12).
- Loses: the logic Ceza built into the STM32 (command checks, alarm texts). All of it must be rebuilt in
  ESPHome.
- No hurry: the Ceza board works today with the house's ESPHome firmware.

## State left behind

- The stick is still wired to the breadboard (yellow → GND, blue → G26, grey → G36), on its battery,
  listen-only, logging to a syslog server.
- Temporary device `ceza-bus-probe.yaml` on the ESPHome add-on (not in the repo). Remove it when the
  capture work ends.
- The stick's original firmware is backed up.
- The breadboard stays in the stove link: 2/3 dividers on blue and grey, no resistor on black.
- Fireplace: off, logic state 2, no alarm, every switch off.
- Commands sent to the fireplace, all on the owner's request: burner cleaning off 16:09:36, on 16:13:47,
  off 16:14:14, on 17:58:59, off 17:59:29 UTC.
- Nothing in either repo was edited, committed or pushed.

## Sources

- Pololu D24V5F5: https://www.pololu.com/product/2843
- Adafruit 757: https://www.adafruit.com/product/757
- M5Stack Atom Lite: https://docs.m5stack.com/en/core/Atom-Lite
- ESPHome `modbus_controller`: https://esphome.io/components/modbus_controller/

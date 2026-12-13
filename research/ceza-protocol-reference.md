# Ceza stove: protocol reference

2026-12-13. One clean reference for the bus between the Ceza Wi-Fi board and the stove (an air pellet insert,
9 kW, stove type 6 `INS 9`, Ceza Ph2 board). It is built from the captures and tests of the bus, and from
Ceza's own name, description, data type and security level per code. `ceza-build-reference.py` matches each
code to its register; the table at the end of this file is its output.

Nothing here was read from the stove's firmware. Everything comes from listening to the bus, from write tests
done on the owner's go, and from Ceza's public code list.

## Coverage: the stove's 646 codes

| Status | Codes | Meaning |
| --- | --- | --- |
| confirmed | 463 | seen changing with the code, or written by the board, or one register only fits value and limits |
| likely | 54 | fits by value or time, not proven |
| order assumed | 30 | a group of codes fits a group of registers; which is which inside the group is assumed |
| bit open | 39 | the register is known, the bit is not (x03 and x05 of each level, D105) |
| candidate | 4 | a guess from the order of the codes: D505, D511, D518, D519 (all 0, never seen changing) |
| Wi-Fi board | 12 | kept by the Ceza Wi-Fi board itself, not a stove register |
| open | 44 | no register yet |

Open codes:
- x06 of each level (19 codes, "Aux A", all 0): a bit of the level's flags register, never set.
- H058, H059, H062, H063 (testing: pump, 3-way valve, aux 1, aux 2; all 0).
- D030, D033, D034, D401, D406, D411, D412, D414, D415, D501, D514: flags that were 0 in every capture.
  Likely bits of in `0x0015` to `0x0017`. D501 candidate: in `0x0017` bit 2.
- C001, C005 (0, limits 0..255: 19 registers fit), C008 (508), C104 (empty).
- Z310, Z330, Z350, Z370, Z390, Z410 ("Enable PRn"): the Wi-Fi board sent nothing to the stove for Z310 = 1
  (with Z300 = 0 and no day set). Not a field of the chrono record.

## Link

Modbus RTU, 19200 baud, 8N1, stove at address 1. The Wi-Fi board is the master. Values are 16 bits, high byte
first. "hr" = holding register, "in" = input register.

## Functions

| Function | Use | Frame | How sure |
| --- | --- | --- | --- |
| `0x03` | read holding registers | standard | confirmed |
| `0x04` | read input registers | standard; the board reads in `0x0000`, 116 registers, about every 5 s | confirmed |
| `0x10` | write a setting | standard, one register per write (two for D004), then a read-back with `0x03` | confirmed |
| `0x41` | limits of a block of holding registers | request `01 41 <first, 2 bytes> <count, 2 bytes>`; answer 5 bytes per register: minimum (2, signed), maximum (2), step (1) | confirmed |
| `0x42` | clear alarm (command D012 = 0) | `01 42` + CRC, no data; the stove echoes it | confirmed |
| `0x43` sub `0x05` | pellet loading (command D100) | `01 43 05 <01 or 00> 00 00 00 00` | confirmed |
| `0x43` sub `0x06` | run the fumes extractor, "cleaning" in the app (command D104) | `01 43 06 <01 or 00> 00 00 00 00` | confirmed |
| `0x43` sub `0x13` operation `0x0A` | set the stove clock | `01 43 13 0A <4-byte Unix time>`; answer `01 43 13 0A` | confirmed |
| `0x43` sub `0x13` operation `0x09` | read the six chrono programs | `01 43 13 09 00`; answer `01 43 13 09`, six records of 7 bytes, one byte 0 | confirmed |
| `0x43` sub `0x13` operation `0x05` | write one chrono program | `01 43 13 05 <record, 7 bytes>`; answer `01 43 13 05 <index>` | confirmed |
| `0x43` sub `0x13` operation `0x02` | answers one byte 0; likely Z300 or Z301 | `01 43 13 02 00` | likely |

What the board polls: hr `0x0006` (114), `0x0078` (120), `0x00f0` (89), `0x0400` (68), `0x2002` (20),
`0x2056` (49) and in `0x0000` (116). At its start it asks the limits of hr `0x0000` to `0x0148` and `0x0400` to
`0x0443`, then writes the IP address, Wi-Fi name, Wi-Fi signal and the clock. It writes those again every 15 min.

A limit of 0..65535 marks a bit field or a counter. A write to one code can change another setting in the
stove (F101 = 1 set E302 to 0; F241 = 1 set C002 to 0; neither went back by itself). After any write, compare
every holding register.

## Layout of the holding registers

| Registers | Content |
| --- | --- |
| hr `0x0006`, `0x0007`, `0x0017`, `0x011e`, `0x0131`, `0x0132` | bit fields with the F codes |
| hr `0x0008` to `0x0020` | user settings (target temperature, hydro temperatures, recipes) |
| hr `0x0021` to `0x009e` | level table 1, slots 0 to 13 (L1 to L6, 2 empty, H0 to H3, 2 empty), 9 registers each |
| hr `0x009f` to `0x00b2` | durations (E3xx) and feeder periods |
| hr `0x00b3` to `0x0103` | level table 1, slots 14 to 22 (H4, P1 to P8) |
| hr `0x010d` to `0x0144` | technical settings, counters (D004, D005, C101) |
| hr `0x0145` to `0x0148` | D001 |
| hr `0x0400` to `0x042d` | level table 2: feeder 1 and feeder 2 on time, 2 registers per slot |
| hr `0x0430` to `0x0443` | power level, fan levels, fumes temperature thresholds |
| hr `0x2002` on | written by the Wi-Fi board: signal `0x2003`, IP `0x2004`, Wi-Fi name `0x2024` on |

Level table 1, per slot: +0 flags (bit 0 = x02 fan 1, bit 1 = x04 extractor, bit 2 = x01 igniter, bits 3 and
4 = x03 fan 2 and x05 fan 3, bit 5 = x00 feeder), +1 x11, +2 x20, +3 x21, +4 x31, +5 x32, +6 x12 and x40,
+7 x41 and x42, +8 x52. Times are x 20.

## Chrono (confirmed by the test of 2026-12-13, 02:00 to 02:10 UTC)

The stove holds six programs. One record per program, 7 bytes:

| Byte | Content | Codes (program 1) |
| --- | --- | --- |
| 0 | program index, 0 to 5 | |
| 1 | start, in quarter hours from 00:00 (26 = 06:30) | Z311 |
| 2 | stop, in quarter hours | Z312 |
| 3 | room temperature, C | Z313 |
| 4 | heating temperature, C | Z314 |
| 5 | fire (power level) | Z315 |
| 6 | days: bit 0 Sunday to bit 6 Saturday | Z320 to Z326 |

Programs 2 to 6 use the same record with index 1 to 5 (codes + 20 each; index 5 confirmed with Z412).
To change one field the board writes the whole record, then reads all six back.
The stove refuses a record whose start is not before its stop: it answers with the short frame `01 43` + CRC
and keeps the old record (seen once, with 06:30 to 00:15).
"Enable PRn" (Z310 and the like) is not in the record: the board sent nothing for Z310 = 1.
Z300 (the chrono itself on or off) was not touched in the test.

## States

Logic state, D006, in `0x0029` (names from Ceza's Ph2 specification, numbers equal to the captures):

| Value | Name | Value | Name |
| --- | --- | --- | --- |
| 0 | Reset | 15 | Startup (warm) |
| 1 | Shutting down (first 10 s) | 17 | Fire On |
| 2 | Stove Off | 18 | Shutdown (from Stove On or Fire On) |
| 4 | Stove On | 19 | Shutdown from a cold start |
| 5 | Burner Cleaning | 20 | Shutdown from a warm start |
| 12 | Warm Pre-startup | 21 | Cooling |
| 13 | Pre-startup 1 | 25 | Recovery after a power outage |
| 14 | Startup (cold) | 28 | Pre-startup 2 |

Seen and not in the document: 3 (first seconds of an ignition), 10 (pellet loading or extractor by command),
22 (alarm).

Execution state, D007, in `0x0012`: it selects the level whose parameters run. Confirmed for every value below:
the feeder time, airflow and extractor speed that ran in each state equal that level's table, in two cold
ignitions (2026-12-12 18:23, 2026-12-13 02:58), one warm restart (2026-12-12 21:54) and one turn-off.

| Value | Level | Seen with logic state |
| --- | --- | --- |
| 0 | none, stove off | 2 |
| 1 | L1 Pre-Startup 1 | 13 |
| 2 | L2 Pre-Startup 2 | 28 |
| 3 | L3 Warm Pre-Startup | 12 |
| 4 | L4 Ignition A | 14 |
| 5 | L5 Ignition B | 15 |
| 7 | L6 Fire On | 17 |
| 9 | H1 Shutdown A | 18 |
| 12 | H3 Cooling | 21 |
| 14 | H4 Cleaning | 5 |
| 16, 17, 18 | P1, P2, P3 (16 + power level - 1) | 4 |

## An ignition, step by step (cold start at power level 1, two captures, same values in both)

| Step | Logic | Lasts | Feeder on / off | Airflow | Extractor | Outputs |
| --- | --- | --- | --- | --- | --- | --- |
| On command | 3 | 10 s | | | | |
| Pre-startup 1 (L1) | 13 | 121 s, 122 s (E309 = 120) | 1.5 / 2.5 s | 240 | 1600 rpm | feeder, igniter, extractor |
| Pre-startup 2 (L2) | 28 | 61 s, 60 s (E310 = 60) | 0.6 / 3.4 s | 240 | 1600 rpm | the same |
| Startup (L4) | 14 | 203 s, 81 s: until the flame is seen, at most E313 = 900 s | 0.75 / 3.25 s | 260 | 1733 rpm | the same |
| Fire On (L6) | 17 | 199 s, 199 s (E314 = 200) | 0.75 / 3.25 s | 260 | 2400 rpm | igniter off; room fan on later |
| On, power 3, 2, 1 | 4 | 10 s per step down (E319 = 10) | 0.9, 0.7, 0.55 s | 173, 173, 160 | 1800, 1800, 1600 rpm | feeder, fan, extractor |

- The flame counts as seen when in `0x0017` bit 4 comes on: the fumes read 44 C and 42 C in that poll (40 and 39 C
  in the poll before). The Fire On step starts in the same poll.
- The room fan (in `0x0019` bit 0) came on with the fumes at 66 C and 62 C: fits E207 "Temp. On Fan" = 60.
- From the on command to "on": 10 min on 2026-12-12 (stove at 23 C), 8 min 5 s on 2026-12-13 (27 C).
- A warm restart uses L3 for 181 s (E311 = 180), then L5 until the flame is seen.

Recipes: what runs is the level's value plus a share of it per recipe step. A change applies within 2 s.
Measured on 2026-12-13 with the stove burning, at power levels 1 and 5:

| Recipe | A step below 0 | A step above 0 | At -10 | At +10 |
| --- | --- | --- | --- | --- |
| Pellet (E617, E618): feeder on time | -3.33 % (1/30) | +1.67 % (1/60) | -33 % | +17 % |
| Airflow (E615, E616): airflow and extractor speed | -1.67 % (1/60) | +3.33 % (1/30) | -17 % | +33 % |

- The stove works out the change, drops its fraction, then adds it: 34 units at -8 = 34 - 9 (9.07) = 25;
  1200 rpm at -4 = 1200 - 79 = 1121; 125 at +10 = 125 + 41 (41.67) = 166.
- How sure: pellet below 0 confirmed (14 readings, six levels, five steps; they fit 3.31 to 3.43 % a step);
  airflow above 0 confirmed (16 readings, exactly 1/30); pellet above 0 likely (3 readings, 1.48 to 1.76 %);
  airflow below 0 likely (one step, two readings, 1.65 to 1.67 %).
- So pellet recipe -8 is -26.7 %, not the -25 % the first captures suggested (a rounding coincidence), and not the
  2.5 % a step of the manual.
- A power level change takes 30 s per level going up, and 10 s per level going down (once 60 s).
- The feeder off time is the period C010 (4.0 s) minus the on time.

User view, D009, in `0x0013`: 1 off, 2 igniting, 3 on, 4 extinguishing, 5 failure (confirmed).

## What the stove does after a power cut (stove off before the cut)

About 10 s in logic state 0 (Reset). Then, if the fumes read 30 C or more: state 18 (Shutdown) with the
extractor at 2750 rpm, state 21 (Cooling), off. If they read less: straight to off. No alarm.

| Power cut (UTC) | Fumes at power-on | Shutdown lasted | Fumes at its end |
| --- | --- | --- | --- |
| 2026-12-13 00:28 | 64 C | 483 s | 49 C |
| 2026-12-13 02:21 | 32 C | 417 s | 29 C |
| 2026-12-13 02:34 | 30 C | 66 s | 29 C |
| 2026-12-13 02:52 | 28 C | none: state 0, then off after 10 s | 28 C |

So the shutdown step ends after E315 (480 s), or the moment the fumes fall below E152 "Fumes Temp. Off" (30 C),
whichever comes first (likely: one timed end, two temperature ends). Cooling then ends below E150 + E302 (65 C),
so it lasted under 5 s each time. The 02:52 cut confirms the 30 C limit at power-on (one event).
A restart also clears readings that a setting change left behind (D162, D163, D510 went back to 0).

## Alarms, D012, in `0x0014`

1 ignition failed, 2 flame out, 3 pellet tank over temperature, 4 fumes over temperature, 5 fumes pressure
switch, 6 combustion airflow, 7 door open, 8 fumes extractor, 9 fumes temperature sensor, 10 igniter,
11 pellet feeder, 15 pellet level, 16 water pressure, 18 water over temperature. Seen on this stove: 5.
in `0x0009` to `0x000d` hold the last 10 alarm codes, one byte each, newest first (confirmed, one alarm).

## Registers with a meaning and no code

| Register | Meaning | How sure |
| --- | --- | --- |
| in `0x0008` low byte | 2 = no draft, 0 = draft present; follows the fumes extractor (in `0x0073` is a copy) | confirmed, three events |
| in `0x0015` bit 11 | came on while F323 (Lambda Control) was 1 | one event |
| in `0x0017` bit 2 | on while the target is at or under the room temperature, or the room thermostat is on (went off the moment the room read 21.5 C with the target at 22) | likely |
| in `0x0017` bit 4 | fumes still warm: came on at 44 C in an ignition, went off the moment the fumes fell from 30 to 29 C (twice) | likely |
| in `0x0017` bit 9 | on for 30 s after a power level write | likely |
| in `0x0019` bit 0 | room fan running | likely |
| in `0x0019` bit 2 | igniter on | likely |
| in `0x0019` bit 13 | went off while F700 (Hydro Enable) was 1 | one event |
| in `0x002b` | seconds in the current logic state | likely |
| in `0x002c` | counts in the first seconds of an ignition or shutdown | open |
| in `0x002e`, `0x0030` | the power level the stove runs at | confirmed |
| in `0x0037` | copy of in `0x0011` (water temperature) | confirmed |
| in `0x0070`, `0x0071` | stove clock: seconds, minutes | likely |
| in `0x0018` (246), `0x002f` (3), `0x006f` (64) | never changed | open |
| hr `0x0007` bit 3, hr `0x0131` bit 14 | set, no code | open |
| hr `0x0018` (0), `0x0129` (180), `0x0141` (200), `0x0144` (2000) | a value, no code | open |
| hr `0x0143` | not a setting: set at power-on. Read 2, 0, 2, 10 after four power cuts; the logic state at the cut was 2, 2, 2, 10 | open |
| hr `0x205b` | went up by one at each ignition: likely the count of ignitions | likely |

## What would close the rest

- Opening the door with the stove off, with the status log build on the board: D401, D514.
- The level bits x03, x05, x06 and H058 to H063 need a write test (one bit of a flags register at a time).
  They only matter for stoves with a second or third fan, a pump or auxiliary outputs.
- Z300 (the chrono on or off) and the six "Enable PRn" codes were not tested.

## Every code

Scale: register value = code value x scale. Level names: L1 Pre-Startup 1, L2 Pre-Startup 2, L3 Warm
Pre-Startup, L4 Ignition A, L5 Ignition B, L6 Fire On, H0 Testing, H1 Shutdown A, H2 Shutdown B, H3 Cooling,
H4 Cleaning, P1 to P7 Power 1 to 7, P8 "Power Sanit".

| Code | Name | Where | Scale | How sure | Note |
| --- | --- | --- | --- | --- | --- |
| C000 | Stove Type | in `0x006c` |  | likely |  |
| C001 | Motor Type 1 | open |  |  |  |
| C002 | Number of Fan | hr `0x000b` | 1 | confirmed |  |
| C003 | Power Levels | hr `0x010d` | 1 | confirmed |  |
| C004 | Pellets weighing | hr `0x0137` | 1 | confirmed |  |
| C005 | Motor Type 2 | open |  |  |  |
| C007 | Hydro Plan Configuration | hr `0x0117` | 1 | likely |  |
| C008 |  | open |  |  |  |
| C010 | Pellet Feeder 1 Period | hr `0x00ad` | 20 | order assumed |  |
| C011 | Pellet Feeder 1 Brake Type | hr `0x0135` | 1 | confirmed |  |
| C030 | Pellet Feeder 2 Period | hr `0x00ae` | 20 | order assumed |  |
| C031 | Pellet Feeder 2 Brake Type | hr `0x0136` | 1 | confirmed |  |
| C035 | Minimum Limiter Fan1 | hr `0x012e` | 1 | confirmed |  |
| C036 | Minimum Limiter Fan2 | hr `0x012f` | 1 | order assumed |  |
| C037 | Minimum Limiter Fan3 | hr `0x0130` | 1 | order assumed |  |
| C100 |  | in `0x006d` |  | likely |  |
| C101 | Service interval, hours (confirmed here: warning at 2100 h) | hr `0x013f` | 1 | confirmed |  |
| C102 | Password Char | in `0x003e` |  | likely | character code |
| C103 | Password Num | in `0x003f` |  | likely |  |
| C104 |  | open |  |  |  |
| C202 | Wi-Fi signal of the Wi-Fi board, dBm (confirmed here) | hr `0x2003` |  | confirmed | written by the Wi-Fi board, dBm |
| C203 | IP address of the Wi-Fi board (confirmed here) | hr `0x2004`, 2 registers |  | confirmed | written by the Wi-Fi board, low byte first |
| C300 | Logo | in `0x0044`, 8 registers |  | confirmed | 16 characters, low byte first |
| C301 | Stove Type 1 Name | in `0x004c`, 4 registers |  | confirmed | 8 characters, low byte first |
| C302 | Stove Type 2 Name | in `0x0050`, 4 registers |  | confirmed | 8 characters, low byte first |
| C303 | Stove Type 3 Name | in `0x0054`, 4 registers |  | confirmed | 8 characters, low byte first |
| C304 | Stove Type 4 Name | in `0x0058`, 4 registers |  | confirmed | 8 characters, low byte first |
| C305 | Stove Type 5 Name | in `0x005c`, 4 registers |  | confirmed | 8 characters, low byte first |
| C306 | Stove Type 6 Name | in `0x0060`, 4 registers |  | confirmed | 8 characters, low byte first |
| C307 | Stove Type 7 Name | in `0x0064`, 4 registers |  | confirmed | 8 characters, low byte first |
| C308 | Stove Type 8 Name | in `0x0068`, 4 registers |  | confirmed | 8 characters, low byte first |
| D001 | Firmware code (likely: beside D002, D003, D010) | hr `0x0145`, 4 registers |  | confirmed | four numbers: 98, 0, 3, 1 = 980003_01 |
| D002 | Comfort Firmware | in `0x0000`, 4 registers |  | confirmed | four numbers = 480611_06 |
| D003 | Security Firmware | in `0x0004`, 4 registers |  | confirmed | four numbers = 570003_02 |
| D004 | Functioning time | hr `0x013d`, 2 registers |  | confirmed | 32 bits, high word first |
| D005 | Service Time | hr `0x0140` | 1 | confirmed |  |
| D006 | Logic State | in `0x0029` |  | confirmed |  |
| D007 | Execution State | in `0x0012` |  | confirmed |  |
| D008 | Previous Logic State | in `0x002a` |  | confirmed |  |
| D009 | User View | in `0x0013` |  | confirmed |  |
| D010 | Driver Firmware | in `0x003a`, 4 registers |  | confirmed | four numbers = 950100_08 |
| D011 | Parameters Code | in `0x0038`, 2 registers |  | confirmed | 0x3030, 0x0001 = 30300001 |
| D012 | Alarm Code | in `0x0014` |  | confirmed |  |
| D030 | Modem Command Received | open |  |  |  |
| D031 | ON command | in `0x0017` bit 0 |  | confirmed |  |
| D033 | Hydro Mode Shutdown | open |  |  |  |
| D034 | Eco Shutdown | open |  |  |  |
| D100 | Pellet Feeder 1 Enabled | in `0x0019` bit 5 |  | confirmed |  |
| D104 | Extractor 1 Enabled | in `0x0019` bit 1 |  | confirmed |  |
| D105 | Pump Enabled | in `0x0019` |  | bit open | bit 6 or bit 8 |
| D150 | T. On Pellet Feeder 1 | in `0x001a` | 20 | confirmed | unsigned |
| D151 | T. Off Pellet  Feeder 1 | in `0x001b` | 20 | confirmed | unsigned |
| D152 | Fan 1 Execution Value | in `0x0021` |  | confirmed |  |
| D153 | Fan 2 Execution Value | in `0x0023` |  | likely |  |
| D154 | Airflow Execution Value | in `0x001c` |  | confirmed |  |
| D155 | RPM Execution Value | in `0x001d` |  | order assumed |  |
| D156 | Extractor Execution Value | in `0x001e` |  | order assumed |  |
| D161 | T. On Fan 1 | in `0x001f` | 20 | likely | by position, before D162 |
| D162 | T. Off Fan 1 | in `0x0020` | 20 | likely |  |
| D163 | RPM 2 Execution Value | in `0x0022` |  | likely |  |
| D164 | Fan 3 Execution Value | in `0x0024` |  | likely |  |
| D400 |  | hr `0x0118` | 1 | likely |  |
| D401 | Door Open Pre-Alarm | open |  |  |  |
| D402 | Service Hours Exceeded | in `0x0016` bit 5 |  | confirmed |  |
| D406 | Water Pressure out of range | open |  |  |  |
| D409 | Airflow Sensor Failure | in `0x0015` bit 8 |  | likely |  |
| D411 | Anomalia pressione acqua | open |  |  |  |
| D412 | Air Temp Sensor Failure | open |  |  |  |
| D413 | Water Temp Sensor Failure | in `0x0016` bit 2 |  | confirmed |  |
| D414 | Airflow Sensor Failure | open |  |  |  |
| D415 | Pellet Ending | open |  |  |  |
| D501 | Thermostat | open |  |  |  |
| D505 | Airflow | in `0x0025` |  | candidate, by position |  |
| D506 | Fumes Extractor 1 RPM | in `0x0026` |  | confirmed |  |
| D507 | Fumes Temperature | in `0x000f` |  | confirmed |  |
| D508 | Room Temperature | in `0x0010` | 2 | confirmed |  |
| D509 | Water Temperature | in `0x0011` | 2 | confirmed | unsigned; 65506 = 32753.0 = no probe; in 0x0037 is a copy |
| D510 | Photoresistance Value | in `0x0032` |  | likely |  |
| D511 | Water Pressure | in `0x0033` |  | candidate, by position |  |
| D514 | Door Open | open |  |  |  |
| D518 | Pellet Feeder 1 RPM | in `0x0027` |  | candidate, by position |  |
| D519 | Percentuale ossigeno | in `0x0028` |  | candidate, by position |  |
| D520 | Consumi misurati | in `0x0034` | 20 | confirmed |  |
| E001 | Set Room Temperature | hr `0x0008` | 1 | confirmed |  |
| E002 | Delta Temp. | hr `0x000c` | 1 | confirmed |  |
| E150 | Fumes Temp. On | hr `0x043d` | 1 | confirmed |  |
| E151 | Wood Threshold | hr `0x043e` | 1 | confirmed |  |
| E152 | Fumes Temp. Off | hr `0x043f` | 1 | confirmed |  |
| E153 | Warm Temp. Delta | hr `0x009f` | 1 | confirmed |  |
| E154 | Fumes Temp. Pre-Alarm | hr `0x0440` | 1 | confirmed |  |
| E155 | Fumes Pre-Alarm Hysteresis | hr `0x0120` | 1 | confirmed |  |
| E156 | Fumes Temp. Alarm | hr `0x0441` | 1 | confirmed |  |
| E160 |  | hr `0x00b1` | 1 | order assumed |  |
| E161 |  | hr `0x00b2` | 1 | order assumed |  |
| E200 | Set Heating Temp | hr `0x0009` | 1 | confirmed |  |
| E201 | Temp. On Pump | hr `0x000f` | 1 | order assumed |  |
| E202 | Temp. Off Pump | hr `0x0010` | 1 | order assumed |  |
| E203 | Temp. for Aux 2 Activation | hr `0x0011` | 1 | order assumed |  |
| E204 | Set Sanitary Temperature | hr `0x000a` | 1 | confirmed |  |
| E205 | Sanitary Delta | hr `0x0012` | 1 | confirmed |  |
| E206 | Water Temp. Hysteresis | hr `0x0013` | 1 | confirmed |  |
| E207 | Temp. On Fan | hr `0x0442` | 1 | confirmed |  |
| E208 | Fan Min. Temp. | hr `0x0443` | 1 | confirmed |  |
| E209 | Set Sanitary Temperature | in `0x000e` |  | likely |  |
| E300 | Max. Fumes Pre-Alarm Duration | hr `0x0121` | 1 | confirmed |  |
| E301 | Pellet sensor Pre-Alarm Duration | hr `0x0122` | 1 | confirmed |  |
| E302 | Delta Fumes Off | hr `0x0123` | 1 | confirmed |  |
| E303 | Waiting On | hr `0x000d` | 1 | order assumed |  |
| E304 | Waiting Off | hr `0x000e` | 1 | order assumed |  |
| E305 | Door Open Duration | hr `0x0124` | 1 | confirmed |  |
| E306 | Pre-Alarm Door Open Duration | hr `0x0125` | 1 | confirmed |  |
| E307 | Combustion Airflow Pre-Alarm Duration | hr `0x0126` | 1 | confirmed |  |
| E308 | Restore Duration | hr `0x00ab` | 1 | order assumed |  |
| E309 | Pre-Startup 1 Duration | hr `0x00a0` | 1 | confirmed |  |
| E310 | Pre-Startup 2 Duration | hr `0x00a1` | 1 | confirmed |  |
| E311 | Warm Pre-Startup Duration | hr `0x00a2` | 1 | confirmed |  |
| E312 | Warm Pre-Startup Duration | hr `0x0139` | 1 | order assumed |  |
| E313 | Max. Startup Duration | hr `0x00a3` | 1 | confirmed |  |
| E314 | Fire On Duration | hr `0x00a6` | 1 | confirmed |  |
| E315 | Shutdown Duration | hr `0x00a8` | 1 | confirmed |  |
| E316 | Extractor Speed Up Delay Time | hr `0x010e` | 1 | confirmed |  |
| E317 | Extractor Speed Down Delay Time | hr `0x010f` | 1 | confirmed |  |
| E318 | Power Level Step Up | hr `0x0110` | 1 | confirmed |  |
| E319 | Power Level Step Down | hr `0x0111` | 1 | confirmed |  |
| E320 | Brazier cleaning duration | hr `0x0112` | 1 | confirmed |  |
| E321 | Brazier cleaning interval | hr `0x0114` | 1 | confirmed |  |
| E322 |  | hr `0x013a` | 1 | confirmed |  |
| E323 | Ash/Brazier cleaner half-cycle duration | hr `0x013b` | 1 | confirmed |  |
| E324 |  | hr `0x00a4` | 1 | order assumed |  |
| E325 |  | hr `0x00a5` | 1 | order assumed |  |
| E326 |  | hr `0x00a7` | 1 | order assumed |  |
| E327 |  | hr `0x00a9` | 1 | order assumed |  |
| E328 |  | hr `0x00aa` | 1 | order assumed |  |
| E329 | Testing Step Duration | hr `0x00ac` | 1 | confirmed |  |
| E332 |  | hr `0x0113` | 1 | confirmed |  |
| E333 |  | hr `0x00af` | 1 | order assumed |  |
| E334 |  | hr `0x00b0` | 1 | order assumed |  |
| E340 | Oxigen % | hr `0x0115` | 2 | confirmed |  |
| E600 | Fire | hr `0x0430` | 1 | confirmed |  |
| E601 | Fan1 | hr `0x0431` | 1 | confirmed |  |
| E602 | Fan2 | hr `0x0432` | 1 | order assumed |  |
| E603 | Heating Gain | hr `0x0014` | 1 | order assumed |  |
| E604 | Sanitary Gain | hr `0x0015` | 1 | order assumed |  |
| E605 | Max Water Pressure | hr `0x0016` | 10 | confirmed |  |
| E606 | Ash/Brazier cleaner number of cycles | hr `0x013c` | 1 | confirmed |  |
| E607 | Brazier cleaning threshold | hr `0x043c` | 1 | confirmed |  |
| E608 | Fan3 (likely: follows E601 Fan1, E602 Fan2) | hr `0x0433` | 1 | order assumed |  |
| E610 | External Probe (K) | hr `0x0116` | 2 | confirmed |  |
| E613 | Door Open Threshold | hr `0x0127` | 1 | confirmed |  |
| E614 | Combustion Airflow Delta | hr `0x0128` | 1 | confirmed |  |
| E615 | Airflow recipe | hr `0x001f` | 1 | order assumed |  |
| E616 | Airflow recipe | hr `0x0020` | 1 | order assumed |  |
| E617 | Pellet recipe | hr `0x001d` | 1 | order assumed |  |
| E618 | Pellet recipe | hr `0x001e` | 1 | order assumed |  |
| F000 | On Command | hr `0x0007` bit 0 |  | confirmed |  |
| F001 | Mode | hr `0x0006` bit 0 |  | confirmed |  |
| F002 | Fire / Temp. Mode | hr `0x0131` bit 10 |  | confirmed |  |
| F003 | Thermostat | hr `0x0131` bit 2 |  | confirmed |  |
| F004 | Ecostop | hr `0x0006` bit 1 |  | confirmed |  |
| F100 | Restore Enable | hr `0x0131` bit 5 |  | confirmed |  |
| F101 | Startup B Inhibition | hr `0x0131` bit 11 |  | confirmed |  |
| F102 | Thermocouple | hr `0x0131` bit 3 |  | confirmed |  |
| F103 | Photoresistor | hr `0x0131` bit 4 |  | confirmed |  |
| F104 | Wood/Pellet | hr `0x0007` bit 1 |  | confirmed |  |
| F106 | Limit Hours Service | hr `0x011e` bit 1 |  | confirmed |  |
| F200 |  | hr `0x0132` bit 5 |  | confirmed |  |
| F220 | Pellet Feeder 1 Brake | hr `0x0132` bit 6 |  | confirmed |  |
| F221 | Enable Pellet Feeder 1 Period | hr `0x0131` bit 12 |  | confirmed |  |
| F222 | Pellet Feeder 1 RPM Control | hr `0x0132` bit 2 |  | confirmed |  |
| F240 | Pellet Feeder 2 / Ash Cleaner | hr `0x0132` bit 3 |  | confirmed |  |
| F241 | Control by Fumes Temperature | hr `0x0131` bit 8 |  | confirmed |  |
| F242 | Enable Pellet Feeder 2 Period | hr `0x0131` bit 13 |  | confirmed |  |
| F251 | Pellet Feeder 2 Brake | hr `0x0132` bit 7 |  | confirmed |  |
| F252 | Extractor 2 RPM Control | hr `0x0132` bit 4 |  | confirmed |  |
| F260 | Extractor 2 Enable | hr `0x0131` bit 9 |  | confirmed |  |
| F280 | Airflow Control | hr `0x0132` bit 1 |  | confirmed |  |
| F281 | Disable Combustion Airflow Alarm | hr `0x011e` bit 6 |  | confirmed |  |
| F320 | Extractor 1 RPM Control | hr `0x0132` bit 0 |  | confirmed |  |
| F321 | Low RPM Limiter | hr `0x0131` bit 7 |  | confirmed |  |
| F322 | Mechanical Cleaning | hr `0x0131` bit 15 |  | confirmed |  |
| F323 | Lambda Control | hr `0x0131` bit 6 |  | confirmed |  |
| F400 | Pellet Level Sensor | hr `0x0131` bit 1 |  | confirmed |  |
| F500 | Fumes Pre-Alarm Inhibition | hr `0x011e` bit 4 |  | confirmed |  |
| F700 | Hydro Enable | hr `0x0131` bit 0 |  | confirmed |  |
| F701 | Hydro Independent | hr `0x0017` bit 5 |  | confirmed |  |
| F702 | Modulating Pump | hr `0x0017` bit 1 |  | confirmed |  |
| F703 | Pompe Sensing Inhibition | hr `0x0017` bit 6 |  | confirmed |  |
| F704 | Hydro Shutdown | hr `0x0017` bit 4 |  | confirmed |  |
| F706 |  | hr `0x0017` bit 3 |  | confirmed |  |
| F707 | Water Pressostat | hr `0x0017` bit 0 |  | confirmed |  |
| F800 |  | Wi-Fi board |  | likely | kept by the Ceza Wi-Fi board, not a stove register |
| F804 |  | Wi-Fi board |  | likely | kept by the Ceza Wi-Fi board, not a stove register |
| F805 | Restore AP mode | Wi-Fi board |  | likely | kept by the Ceza Wi-Fi board, not a stove register |
| F806 | Reset AP | Wi-Fi board |  | likely | kept by the Ceza Wi-Fi board, not a stove register |
| H000 | Testing Pellet Feeder 1 | hr `0x0069` bit 5 |  | confirmed |  |
| H001 | Testing Igniter | hr `0x0069` bit 2 |  | confirmed |  |
| H002 | Testing Fan 1 | hr `0x0069` bit 0 |  | confirmed |  |
| H003 | Testing Fan 2 | hr `0x0069` |  | bit open | bit 3 or bit 4 |
| H004 | Testing Extractor 1 | hr `0x0069` bit 1 |  | confirmed |  |
| H005 | Testing Fan 3 | hr `0x0069` |  | bit open | bit 3 or bit 4 |
| H006 | Testing Aux A | open |  |  |  |
| H010 | Testing Pellet Feeder 1 On Time | hr `0x0410` | 20 | confirmed |  |
| H011 | Testing Pellet Feeder 1 Off Time | hr `0x006a` | 20 | likely |  |
| H012 | Testing Pellet Feeder RPM | hr `0x006f` | 1 | confirmed | register shared by two codes |
| H020 | Testing Airflow | hr `0x006b` | 1 | confirmed |  |
| H021 | Testing Extractor 1 Rpm | hr `0x006c` | 1 | confirmed |  |
| H030 | Testing Pellet Feeder 2 On Time | hr `0x0411` | 20 | confirmed |  |
| H031 | Testing Pellet Feeder 2 Off Time | hr `0x006d` | 20 | likely |  |
| H032 | Testing Activation Fan 1 | hr `0x006e` | 1 | confirmed |  |
| H040 | Testing Extractor 2 Rpm | hr `0x006f` | 1 | confirmed | register shared by two codes |
| H041 | Testing Activation Fan 2 | hr `0x0070` | 1 | confirmed | register shared by two codes |
| H042 | Testing Extractor 2 | hr `0x0070` | 1 | confirmed | register shared by two codes |
| H052 | Testing Activation Fan 3 | hr `0x0071` | 1 | confirmed |  |
| H058 | Testing Pump | open |  |  |  |
| H059 | Testing Valve 3-Way | open |  |  |  |
| H062 | Testing Aux 1 | open |  |  |  |
| H063 | Testing Aux 2 | open |  |  |  |
| H100 | Shutdown A: Pellet Feeder | hr `0x0072` bit 5 |  | confirmed |  |
| H101 | Shutdown A: Igniter | hr `0x0072` bit 2 |  | confirmed |  |
| H102 | Shutdown A: Fan 1 | hr `0x0072` bit 0 |  | confirmed |  |
| H103 | Shutdown A: Fan 2 | hr `0x0072` |  | bit open | bit 3 or bit 4 |
| H104 | Shutdown A: Extr. | hr `0x0072` bit 1 |  | confirmed |  |
| H105 | Shutdown A: Fan 3 | hr `0x0072` |  | bit open | bit 3 or bit 4 |
| H106 | Shutdown A: Aux A | open |  |  |  |
| H110 | Shutdown A Pellet Feeder 1 On Time | hr `0x0412` | 20 | confirmed |  |
| H111 | Shutdown A Pellet Feeder 1 Off Time | hr `0x0073` | 20 | likely |  |
| H112 | Shutdown A Pellet Feeder RPM | hr `0x0078` | 1 | confirmed | register shared by two codes |
| H120 | Shutdown A Airflow | hr `0x0074` | 1 | confirmed |  |
| H121 | Shutdown A Extractor 1 Rpm | hr `0x0075` | 1 | confirmed |  |
| H130 | Shutdown A Pellet Feeder 2 On Time | hr `0x0413` | 20 | confirmed |  |
| H131 | Shutdown A Pellet Feeder 2 Off Time | hr `0x0076` | 20 | likely |  |
| H132 | Shutdown A Activation Fan 1 | hr `0x0077` | 1 | confirmed |  |
| H140 | Shutdown A Extractor 2 Rpm | hr `0x0078` | 1 | confirmed | register shared by two codes |
| H141 | Shutdown A Activation Fan 2 | hr `0x0079` | 1 | confirmed | register shared by two codes |
| H142 | Shutdown A Extractor 2 | hr `0x0079` | 1 | confirmed | register shared by two codes |
| H152 | Shutdown A Activation Fan 3 | hr `0x007a` | 1 | confirmed |  |
| H200 | Shutdown B: Pellet Feeder | hr `0x007b` bit 5 |  | confirmed |  |
| H201 | Shutdown B: Igniter | hr `0x007b` bit 2 |  | confirmed |  |
| H202 | Shutdown B: Fan 1 | hr `0x007b` bit 0 |  | confirmed |  |
| H203 | Shutdown B: Fan 2 | hr `0x007b` |  | bit open | bit 3 or bit 4 |
| H204 | Shutdown B: Extr. | hr `0x007b` bit 1 |  | confirmed |  |
| H205 | Shutdown B: Fan 3 | hr `0x007b` |  | bit open | bit 3 or bit 4 |
| H206 | Shutdown B: Aux A | open |  |  |  |
| H210 | Shutdown B Pellet Feeder 1 On Time | hr `0x0414` | 20 | confirmed |  |
| H211 | Shutdown B Pellet Feeder 1 Off Time | hr `0x007c` | 20 | likely |  |
| H212 | Shutdown B Pellet Feeder RPM | hr `0x0081` | 1 | confirmed | register shared by two codes |
| H220 | Shutdown B Airflow | hr `0x007d` | 1 | confirmed |  |
| H221 | Shutdown B Extractor 1 Rpm | hr `0x007e` | 1 | confirmed |  |
| H230 | Shutdown B Pellet Feeder 2 On Time | hr `0x0415` | 20 | confirmed |  |
| H231 | Shutdown B Pellet Feeder 2 Off Time | hr `0x007f` | 20 | likely |  |
| H232 | Shutdown B Activation Fan 1 | hr `0x0080` | 1 | confirmed |  |
| H240 | Shutdown B Extractor 2 Rpm | hr `0x0081` | 1 | confirmed | register shared by two codes |
| H241 | Shutdown B Activation Fan 2 | hr `0x0082` | 1 | confirmed | register shared by two codes |
| H242 | Shutdown B Extractor 2 | hr `0x0082` | 1 | confirmed | register shared by two codes |
| H252 | Shutdown B Activation Fan 3 | hr `0x0083` | 1 | confirmed |  |
| H300 | Cooling: Pellet Feeder | hr `0x0084` bit 5 |  | confirmed |  |
| H301 | Cooling: Igniter | hr `0x0084` bit 2 |  | confirmed |  |
| H302 | Cooling: Fan 1 | hr `0x0084` bit 0 |  | confirmed |  |
| H303 | Cooling: Fan 2 | hr `0x0084` |  | bit open | bit 3 or bit 4 |
| H304 | Cooling: Extr. | hr `0x0084` bit 1 |  | confirmed |  |
| H305 | Cooling: Fan 3 | hr `0x0084` |  | bit open | bit 3 or bit 4 |
| H306 | Cooling: Aux A | open |  |  |  |
| H310 | Cooling Pellet Feeder 1 On Time | hr `0x0416` | 20 | confirmed |  |
| H311 | Cooling Pellet Feeder 1 Off Time | hr `0x0085` | 20 | likely |  |
| H312 | Cooling Pellet Feeder RPM | hr `0x008a` | 1 | confirmed | register shared by two codes |
| H320 | Cooling Airflow | hr `0x0086` | 1 | confirmed |  |
| H321 | Cooling Extractor 1 Rpm | hr `0x0087` | 1 | confirmed |  |
| H330 | Cooling Pellet Feeder 2 On Time | hr `0x0417` | 20 | confirmed |  |
| H331 | Cooling Pellet Feeder 2 Off Time | hr `0x0088` | 20 | likely |  |
| H332 | Cooling Activation Fan 1 | hr `0x0089` | 1 | confirmed |  |
| H340 | Cooling Extractor 2 Rpm | hr `0x008a` | 1 | confirmed | register shared by two codes |
| H341 | Cooling Activation Fan 2 | hr `0x008b` | 1 | confirmed | register shared by two codes |
| H342 | Cooling Extractor 2 | hr `0x008b` | 1 | confirmed | register shared by two codes |
| H352 | Cooling Activation Fan 3 | hr `0x008c` | 1 | confirmed |  |
| H400 | Cleaning: Pellet Feeder | hr `0x00b3` bit 5 |  | confirmed |  |
| H401 | Cleaning: Igniter | hr `0x00b3` bit 2 |  | confirmed |  |
| H402 | Cleaning: Fan 1 | hr `0x00b3` bit 0 |  | confirmed |  |
| H403 | Cleaning: Fan 2 | hr `0x00b3` |  | bit open | bit 3 or bit 4 |
| H404 | Cleaning: Extr. | hr `0x00b3` bit 1 |  | confirmed |  |
| H405 | Cleaning: Fan 3 | hr `0x00b3` |  | bit open | bit 3 or bit 4 |
| H406 | Cleaning: Aux A | open |  |  |  |
| H410 | Cleaning Cycle Pellet Feeder 1 On Time | hr `0x041c` | 20 | confirmed |  |
| H411 | Cleaning Cycle Pellet Feeder 1 Off Time | hr `0x00b4` | 20 | likely |  |
| H412 | Cleaning Cycle Pellet Feeder 1 RPM | hr `0x00b9` | 1 | confirmed | register shared by two codes |
| H420 | Cleaning Cycle Airflow | hr `0x00b5` | 1 | confirmed |  |
| H421 | Cleaning Cycle Extractor 1 Rpm | hr `0x00b6` | 1 | confirmed |  |
| H430 | Cleaning Cycle Pellet Feeder 2 On Time | hr `0x041d` | 20 | confirmed |  |
| H431 | Cleaning Cycle Pellet Feeder 2 Off Time | hr `0x00b7` | 20 | likely |  |
| H432 | Cleaning Activation Fan 1 | hr `0x00b8` | 1 | confirmed |  |
| H440 | Cleaning Cycle Extractor 2 Rpm | hr `0x00b9` | 1 | confirmed | register shared by two codes |
| H441 | Cleaning Activation Fan 2 | hr `0x00ba` | 1 | confirmed | register shared by two codes |
| H442 | Cleaning Cycle Extractor 2 | hr `0x00ba` | 1 | confirmed | register shared by two codes |
| H452 | Cleaning Activation Fan 3 | hr `0x00bb` | 1 | confirmed |  |
| L100 | Pre-Startup 1: Pellet Feeder | hr `0x0021` bit 5 |  | confirmed |  |
| L101 | Pre-Startup 1: Igniter | hr `0x0021` bit 2 |  | confirmed |  |
| L102 | Pre-Startup 1: Fan 1 | hr `0x0021` bit 0 |  | confirmed |  |
| L103 | Pre-Startup 1: Fan 2 | hr `0x0021` |  | bit open | bit 3 or bit 4 |
| L104 | Pre-Startup 1: Extr. | hr `0x0021` bit 1 |  | confirmed |  |
| L105 | Pre-Startup 1: Fan 3 | hr `0x0021` |  | bit open | bit 3 or bit 4 |
| L106 | Pre-Startup 1: Aux A | open |  |  |  |
| L110 | Pre-Startup 1 Pellet Feeder 1 On Time | hr `0x0400` | 20 | confirmed |  |
| L111 | Pre-Startup 1 Pellet Feeder 1 Off Time | hr `0x0022` | 20 | likely |  |
| L112 | Pre-Startup 1 Pellet Feeder RPM | hr `0x0027` | 1 | confirmed | register shared by two codes |
| L120 | Pre-Startup 1 Airflow | hr `0x0023` | 1 | confirmed |  |
| L121 | Pre-Startup 1 Extractor 1 Rpm | hr `0x0024` | 1 | confirmed |  |
| L130 | Pre-Startup 1 Pellet Feeder 2 On Time | hr `0x0401` | 20 | confirmed |  |
| L131 | Pre-Startup 1 Pellet Feeder 2 Off Time | hr `0x0025` | 20 | likely |  |
| L132 | Pre-Startup 1 Activation Fan 1 | hr `0x0026` | 1 | confirmed |  |
| L140 | Pre-Startup 1 Extractor 2 Rpm | hr `0x0027` | 1 | confirmed | register shared by two codes |
| L141 | Pre-Startup 1 Activation Fan 2 | hr `0x0028` | 1 | confirmed | register shared by two codes |
| L142 | Pre-Startup 1 Extractor 2 | hr `0x0028` | 1 | confirmed | register shared by two codes |
| L152 | Pre-Startup 1 Activation Fan 3 | hr `0x0029` | 1 | confirmed |  |
| L200 | Pre-Startup 2: Pellet Feeder | hr `0x002a` bit 5 |  | confirmed |  |
| L201 | Pre-Startup 2: Igniter | hr `0x002a` bit 2 |  | confirmed |  |
| L202 | Pre-Startup 2: Fan 1 | hr `0x002a` bit 0 |  | confirmed |  |
| L203 | Pre-Startup 2: Fan 2 | hr `0x002a` |  | bit open | bit 3 or bit 4 |
| L204 | Pre-Startup 2: Extr. | hr `0x002a` bit 1 |  | confirmed |  |
| L205 | Pre-Startup 2: Fan 3 | hr `0x002a` |  | bit open | bit 3 or bit 4 |
| L206 | Pre-Startup 2: Aux A | open |  |  |  |
| L210 | Pre-Startup 2 Pellet Feeder 1 On Time | hr `0x0402` | 20 | confirmed |  |
| L211 | Pre-Startup 2 Pellet Feeder 1 Off Time | hr `0x002b` | 20 | likely |  |
| L212 | Pre-Startup 2 Pellet Feeder RPM | hr `0x0030` | 1 | confirmed | register shared by two codes |
| L220 | Pre-Startup 2 Airflow | hr `0x002c` | 1 | confirmed |  |
| L221 | Pre-Startup 2 Extractor 1 Rpm | hr `0x002d` | 1 | confirmed |  |
| L230 | Pre-Startup 2 Pellet Feeder 2 On Time | hr `0x0403` | 20 | confirmed |  |
| L231 | Pre-Startup 2 Pellet Feeder 2 Off Time | hr `0x002e` | 20 | likely |  |
| L232 | Pre-Startup 2 Activation Fan 1 | hr `0x002f` | 1 | confirmed |  |
| L240 | Pre-Startup 2 Extractor 2 Rpm | hr `0x0030` | 1 | confirmed | register shared by two codes |
| L241 | Pre-Startup 2 Activation Fan 2 | hr `0x0031` | 1 | confirmed | register shared by two codes |
| L242 | Pre-Startup 2 Extractor 2 | hr `0x0031` | 1 | confirmed | register shared by two codes |
| L252 | Pre-Startup 2 Activation Fan 3 | hr `0x0032` | 1 | confirmed |  |
| L300 | Pre-Startup a Caldo: Pellet Feeder | hr `0x0033` bit 5 |  | confirmed |  |
| L301 | Pre-Startup a Caldo: Igniter | hr `0x0033` bit 2 |  | confirmed |  |
| L302 | Pre-Startup a Caldo: Fan 1 | hr `0x0033` bit 0 |  | confirmed |  |
| L303 | Pre-Startup a Caldo: Fan 2 | hr `0x0033` |  | bit open | bit 3 or bit 4 |
| L304 | Pre-Startup a Caldo: Extr. | hr `0x0033` bit 1 |  | confirmed |  |
| L305 | Pre-Startup a Caldo: Fan 3 | hr `0x0033` |  | bit open | bit 3 or bit 4 |
| L306 | Warm Pre-Startup: Aux A | open |  |  |  |
| L310 | Warm Pre-Startup Pellet Feeder 1 On Time | hr `0x0404` | 20 | confirmed |  |
| L311 | Warm Pre-Startup Pellet Feeder 1 Off Time | hr `0x0034` | 20 | likely |  |
| L312 | Warm Pre-Startup Pellet Feeder RPM | hr `0x0039` | 1 | confirmed | register shared by two codes |
| L320 | Warm Pre-Startup Airflow | hr `0x0035` | 1 | confirmed |  |
| L321 | Warm Pre-Startup Extractor 1 Rpm | hr `0x0036` | 1 | confirmed |  |
| L330 | Warm Pre-Startup Pellet Feeder 2 On Time | hr `0x0405` | 20 | confirmed |  |
| L331 | Warm Pre-Startup Pellet Feeder 2 Off Time | hr `0x0037` | 20 | likely |  |
| L332 | Warm Pre-Startup Activation Fan 1 | hr `0x0038` | 1 | confirmed |  |
| L340 | Warm Pre-Startup Extractor 2 Rpm | hr `0x0039` | 1 | confirmed | register shared by two codes |
| L341 | Warm Pre-Startup Activation Fan 2 | hr `0x003a` | 1 | confirmed | register shared by two codes |
| L342 | Warm Pre-Startup Extractor 2 | hr `0x003a` | 1 | confirmed | register shared by two codes |
| L352 | Warm Pre-Startup Activation Fan 3 | hr `0x003b` | 1 | confirmed |  |
| L400 | Startup A: Pellet Feeder | hr `0x003c` bit 5 |  | confirmed |  |
| L401 | Startup A: Igniter | hr `0x003c` bit 2 |  | confirmed |  |
| L402 | Startup A: Fan 1 | hr `0x003c` bit 0 |  | confirmed |  |
| L403 | Startup A: Fan 2 | hr `0x003c` |  | bit open | bit 3 or bit 4 |
| L404 | Startup A: Extr. | hr `0x003c` bit 1 |  | confirmed |  |
| L405 | Startup A: Fan 3 | hr `0x003c` |  | bit open | bit 3 or bit 4 |
| L406 | Ignition A: Aux A | open |  |  |  |
| L410 | Ignition A Pellet Feeder 1 On Time | hr `0x0406` | 20 | confirmed |  |
| L411 | Ignition A Pellet Feeder 1 Off Time | hr `0x003d` | 20 | likely |  |
| L412 | Ignition A Pellet Feeder RPM | hr `0x0042` | 1 | confirmed | register shared by two codes |
| L420 | Ignition A Airflow | hr `0x003e` | 1 | confirmed |  |
| L421 | Ignition A Extractor 1 Rpm | hr `0x003f` | 1 | confirmed |  |
| L430 | Ignition A Pellet Feeder 2 On Time | hr `0x0407` | 20 | confirmed |  |
| L431 | Ignition A Pellet Feeder 2 Off Time | hr `0x0040` | 20 | likely |  |
| L432 | Ignition A Activation Fan 1 | hr `0x0041` | 1 | confirmed |  |
| L440 | Ignition A Extractor 2 Rpm | hr `0x0042` | 1 | confirmed | register shared by two codes |
| L441 | Ignition A Activation Fan 2 | hr `0x0043` | 1 | confirmed | register shared by two codes |
| L442 | Ignition A Extractor 2 | hr `0x0043` | 1 | confirmed | register shared by two codes |
| L452 | Ignition A Activation Fan 3 | hr `0x0044` | 1 | confirmed |  |
| L500 | Startup B: Pellet Feeder | hr `0x0045` bit 5 |  | confirmed |  |
| L501 | Startup B: Igniter | hr `0x0045` bit 2 |  | confirmed |  |
| L502 | Startup B: Fan 1 | hr `0x0045` bit 0 |  | confirmed |  |
| L503 | Startup B: Fan 2 | hr `0x0045` |  | bit open | bit 3 or bit 4 |
| L504 | Startup B: Extr. | hr `0x0045` bit 1 |  | confirmed |  |
| L505 | Startup B: Fan 3 | hr `0x0045` |  | bit open | bit 3 or bit 4 |
| L506 | Ignition B: Aux A | open |  |  |  |
| L510 | Ignition B Pellet Feeder 1 On Time | hr `0x0408` | 20 | confirmed |  |
| L511 | Ignition B Pellet Feeder 1 Off Time | hr `0x0046` | 20 | likely |  |
| L512 | Ignition B Pellet Feeder RPM | hr `0x004b` | 1 | confirmed | register shared by two codes |
| L520 | Ignition B Airflow | hr `0x0047` | 1 | confirmed |  |
| L521 | Ignition B Extractor 1 Rpm | hr `0x0048` | 1 | confirmed |  |
| L530 | Ignition B Pellet Feeder 2 On Time | hr `0x0409` | 20 | confirmed |  |
| L531 | Ignition B Pellet Feeder 2 Off Time | hr `0x0049` | 20 | likely |  |
| L532 | Ignition B Activation Fan 1 | hr `0x004a` | 1 | confirmed |  |
| L540 | Ignition B Extractor 2 Rpm | hr `0x004b` | 1 | confirmed | register shared by two codes |
| L541 | Ignition B Activation Fan 2 | hr `0x004c` | 1 | confirmed | register shared by two codes |
| L542 | Ignition B Extractor 2 | hr `0x004c` | 1 | confirmed | register shared by two codes |
| L552 | Ignition B Activation Fan 3 | hr `0x004d` | 1 | confirmed |  |
| L600 | Fire On A: Pellet Feeder | hr `0x004e` bit 5 |  | confirmed |  |
| L601 | Fire On A: Igniter | hr `0x004e` bit 2 |  | confirmed |  |
| L602 | Fire On A: Fan 1 | hr `0x004e` bit 0 |  | confirmed |  |
| L603 | Fire On A: Fan 2 | hr `0x004e` |  | bit open | bit 3 or bit 4 |
| L604 | Fire On A: Extr. | hr `0x004e` bit 1 |  | confirmed |  |
| L605 | Fire On A: Fan 3 | hr `0x004e` |  | bit open | bit 3 or bit 4 |
| L606 | Fire On: Aux A | open |  |  |  |
| L610 | Fire On Pellet Feeder 1 On Time | hr `0x040a` | 20 | confirmed |  |
| L611 | Fire On Pellet Feeder 1 Off Time | hr `0x004f` | 20 | likely |  |
| L612 | Fire On Pellet Feeder RPM | hr `0x0054` | 1 | confirmed | register shared by two codes |
| L620 | Fire On Airflow | hr `0x0050` | 1 | confirmed |  |
| L621 | Fire On Extractor 1 Rpm | hr `0x0051` | 1 | confirmed |  |
| L630 | Fire On Pellet Feeder 2 On Time | hr `0x040b` | 20 | confirmed |  |
| L631 | Fire On Pellet Feeder 2 Off Time | hr `0x0052` | 20 | likely |  |
| L632 | Fire On Activation Fan 1 | hr `0x0053` | 1 | confirmed |  |
| L640 | Fire On Extractor 2 Rpm | hr `0x0054` | 1 | confirmed | register shared by two codes |
| L641 | Fire On Activation Fan 2 | hr `0x0055` | 1 | confirmed | register shared by two codes |
| L642 | Fire On Extractor 2 | hr `0x0055` | 1 | confirmed | register shared by two codes |
| L652 | Fire On Activation Fan 3 | hr `0x0056` | 1 | confirmed |  |
| P100 | Power 1: Pellet Feeder | hr `0x00bc` bit 5 |  | confirmed |  |
| P101 | Power 1: Igniter | hr `0x00bc` bit 2 |  | confirmed |  |
| P102 | Power 1: Fan 1 | hr `0x00bc` bit 0 |  | confirmed |  |
| P103 | Power 1: Fan 2 | hr `0x00bc` |  | bit open | bit 3 or bit 4 |
| P104 | Power 1: Extr. | hr `0x00bc` bit 1 |  | confirmed |  |
| P105 | Power 1: Fan 3 | hr `0x00bc` |  | bit open | bit 3 or bit 4 |
| P106 | Power 1: Aux A | open |  |  |  |
| P110 | Power 1 Pellet Feeder 1 On Time | hr `0x041e` | 20 | confirmed |  |
| P111 | Power 1 Pellet Feeder 1 Off Time | hr `0x00bd` | 20 | likely |  |
| P112 | Power 1 Pellet Feeder 1 RPM | hr `0x00c2` | 1 | confirmed | register shared by two codes |
| P120 | Power 1 Airflow | hr `0x00be` | 1 | confirmed |  |
| P121 | Power 1 Extractor 1 Rpm | hr `0x00bf` | 1 | confirmed |  |
| P130 | Power 1 Pellet Feeder 2 On Time | hr `0x041f` | 20 | confirmed |  |
| P131 | Power 1 Pellet Feeder 2 Off Time | hr `0x00c0` | 20 | likely |  |
| P132 | Fan1 Level 1 | hr `0x00c1` | 1 | confirmed |  |
| P140 | Power 1 Extractor 2 Rpm | hr `0x00c2` | 1 | confirmed | register shared by two codes |
| P141 | Fan2 Level 1 | hr `0x00c3` | 1 | confirmed | register shared by two codes |
| P142 | Power 1 Extractor 2 | hr `0x00c3` | 1 | confirmed | register shared by two codes |
| P152 | Fan3 Level 1 | hr `0x00c4` | 1 | confirmed |  |
| P200 | Power 2: Pellet Feeder | hr `0x00c5` bit 5 |  | confirmed |  |
| P201 | Power 2: Igniter | hr `0x00c5` bit 2 |  | confirmed |  |
| P202 | Power 2: Fan 1 | hr `0x00c5` bit 0 |  | confirmed |  |
| P203 | Power 2: Fan 2 | hr `0x00c5` |  | bit open | bit 3 or bit 4 |
| P204 | Power 2: Extr. | hr `0x00c5` bit 1 |  | confirmed |  |
| P205 | Power 2: Fan 3 | hr `0x00c5` |  | bit open | bit 3 or bit 4 |
| P206 | Power 2: Aux A | open |  |  |  |
| P210 | Power 2 Pellet Feeder 1 On Time | hr `0x0420` | 20 | confirmed |  |
| P211 | Power 2 Pellet Feeder 1 Off Time | hr `0x00c6` | 20 | likely |  |
| P212 | Power 2 Pellet Feeder 1 RPM | hr `0x00cb` | 1 | confirmed | register shared by two codes |
| P220 | Power 2 Airflow | hr `0x00c7` | 1 | confirmed |  |
| P221 | Power 2 Extractor 1 Rpm | hr `0x00c8` | 1 | confirmed |  |
| P230 | Power 2 Pellet Feeder 2 On Time | hr `0x0421` | 20 | confirmed |  |
| P231 | Power 2 Pellet Feeder 2 Off Time | hr `0x00c9` | 20 | likely |  |
| P232 | Fan1 Level 2 | hr `0x00ca` | 1 | confirmed |  |
| P240 | Power 2 Extractor 2 Rpm | hr `0x00cb` | 1 | confirmed | register shared by two codes |
| P241 | Fan2 Level 2 | hr `0x00cc` | 1 | confirmed | register shared by two codes |
| P242 | Power 2 Extractor 2 | hr `0x00cc` | 1 | confirmed | register shared by two codes |
| P252 | Fan3 Level 2 | hr `0x00cd` | 1 | confirmed |  |
| P300 | Power 3: Pellet Feeder | hr `0x00ce` bit 5 |  | confirmed |  |
| P301 | Power 3: Igniter | hr `0x00ce` bit 2 |  | confirmed |  |
| P302 | Power 3: Fan 1 | hr `0x00ce` bit 0 |  | confirmed |  |
| P303 | Power 3: Fan 2 | hr `0x00ce` |  | bit open | bit 3 or bit 4 |
| P304 | Power 3: Extr. | hr `0x00ce` bit 1 |  | confirmed |  |
| P305 | Power 3: Fan 3 | hr `0x00ce` |  | bit open | bit 3 or bit 4 |
| P306 | Power 3: Aux A | open |  |  |  |
| P310 | Power 3 Pellet Feeder 1 On Time | hr `0x0422` | 20 | confirmed |  |
| P311 | Power 3 Pellet Feeder 1 Off Time | hr `0x00cf` | 20 | likely |  |
| P312 | Power 3 Pellet Feeder 1 RPM | hr `0x00d4` | 1 | confirmed | register shared by two codes |
| P320 | Power 3 Airflow | hr `0x00d0` | 1 | confirmed |  |
| P321 | Power 3 Extractor 1 Rpm | hr `0x00d1` | 1 | confirmed |  |
| P330 | Power 3 Pellet Feeder 2 On Time | hr `0x0423` | 20 | confirmed |  |
| P331 | Power 3 Pellet Feeder 2 Off Time | hr `0x00d2` | 20 | likely |  |
| P332 | Fan1 Level 3 | hr `0x00d3` | 1 | confirmed |  |
| P340 | Power 3 Extractor 2 Rpm | hr `0x00d4` | 1 | confirmed | register shared by two codes |
| P341 | Fan2 Level 3 | hr `0x00d5` | 1 | confirmed | register shared by two codes |
| P342 | Power 3 Extractor 2 | hr `0x00d5` | 1 | confirmed | register shared by two codes |
| P352 | Fan3 Level 3 | hr `0x00d6` | 1 | confirmed |  |
| P400 | Power 4: Pellet Feeder | hr `0x00d7` bit 5 |  | confirmed |  |
| P401 | Power 4: Igniter | hr `0x00d7` bit 2 |  | confirmed |  |
| P402 | Power 4: Fan 1 | hr `0x00d7` bit 0 |  | confirmed |  |
| P403 | Power 4: Fan 2 | hr `0x00d7` |  | bit open | bit 3 or bit 4 |
| P404 | Power 4: Extr. | hr `0x00d7` bit 1 |  | confirmed |  |
| P405 | Power 4: Fan 3 | hr `0x00d7` |  | bit open | bit 3 or bit 4 |
| P406 | Power 4: Aux A | open |  |  |  |
| P410 | Power 4 Pellet Feeder 1 On Time | hr `0x0424` | 20 | confirmed |  |
| P411 | Power 4 Pellet Feeder 1 Off Time | hr `0x00d8` | 20 | likely |  |
| P412 | Power 4 Pellet Feeder 1 RPM | hr `0x00dd` | 1 | confirmed | register shared by two codes |
| P420 | Power 4 Airflow | hr `0x00d9` | 1 | confirmed |  |
| P421 | Power 4 Extractor 1 Rpm | hr `0x00da` | 1 | confirmed |  |
| P430 | Power 4 Pellet Feeder 2 On Time | hr `0x0425` | 20 | confirmed |  |
| P431 | Power 4 Pellet Feeder 2 Off Time | hr `0x00db` | 20 | likely |  |
| P432 | Fan1 Level 4 | hr `0x00dc` | 1 | confirmed |  |
| P440 | Power 4 Extractor 2 Rpm | hr `0x00dd` | 1 | confirmed | register shared by two codes |
| P441 | Fan2 Level 4 | hr `0x00de` | 1 | confirmed | register shared by two codes |
| P442 | Power 4 Extractor 2 | hr `0x00de` | 1 | confirmed | register shared by two codes |
| P452 | Fan3 Level 4 | hr `0x00df` | 1 | confirmed |  |
| P500 | Power 5: Pellet Feeder | hr `0x00e0` bit 5 |  | confirmed |  |
| P501 | Power 5: Igniter | hr `0x00e0` bit 2 |  | confirmed |  |
| P502 | Power 5: Fan 1 | hr `0x00e0` bit 0 |  | confirmed |  |
| P503 | Power 5: Fan 2 | hr `0x00e0` |  | bit open | bit 3 or bit 4 |
| P504 | Power 5: Extr. | hr `0x00e0` bit 1 |  | confirmed |  |
| P505 | Power 5: Fan 3 | hr `0x00e0` |  | bit open | bit 3 or bit 4 |
| P506 | Power 5: Aux A | open |  |  |  |
| P510 | Power 5 Pellet Feeder 1 On Time | hr `0x0426` | 20 | confirmed |  |
| P511 | Power 5 Pellet Feeder 1 Off Time | hr `0x00e1` | 20 | likely |  |
| P512 | Power 5 Pellet Feeder 1 RPM | hr `0x00e6` | 1 | confirmed | register shared by two codes |
| P520 | Power 5 Airflow | hr `0x00e2` | 1 | confirmed |  |
| P521 | Power 5 Extractor 1 Rpm | hr `0x00e3` | 1 | confirmed |  |
| P530 | Power 5 Pellet Feeder 2 On Time | hr `0x0427` | 20 | confirmed |  |
| P531 | Power 5 Pellet Feeder 2 Off Time | hr `0x00e4` | 20 | likely |  |
| P532 | Fan1 Level 5 | hr `0x00e5` | 1 | confirmed |  |
| P540 | Power 5 Extractor 2 Rpm | hr `0x00e6` | 1 | confirmed | register shared by two codes |
| P541 | Fan2 Level 5 | hr `0x00e7` | 1 | confirmed | register shared by two codes |
| P542 | Power 5 Extractor 2 | hr `0x00e7` | 1 | confirmed | register shared by two codes |
| P552 | Fan3 Level 5 | hr `0x00e8` | 1 | confirmed |  |
| P600 | Power 6: Pellet Feeder | hr `0x00e9` bit 5 |  | confirmed |  |
| P601 | Power 6: Igniter | hr `0x00e9` bit 2 |  | confirmed |  |
| P602 | Power 6: Fan 1 | hr `0x00e9` bit 0 |  | confirmed |  |
| P603 | Power 6: Fan 2 | hr `0x00e9` |  | bit open | bit 3 or bit 4 |
| P604 | Power 6: Extr. | hr `0x00e9` bit 1 |  | confirmed |  |
| P605 | Power 6: Fan 3 | hr `0x00e9` |  | bit open | bit 3 or bit 4 |
| P606 | Power 6: Aux A | open |  |  |  |
| P610 | Power 6 Pellet Feeder 1 On Time | hr `0x0428` | 20 | confirmed |  |
| P611 | Power 6 Pellet Feeder 1 Off Time | hr `0x00ea` | 20 | likely |  |
| P612 | Power 6 Pellet Feeder 1 RPM | hr `0x00ef` | 1 | confirmed | register shared by two codes |
| P620 | Power 6 Airflow | hr `0x00eb` | 1 | confirmed |  |
| P621 | Power 6 Extractor 1 Rpm | hr `0x00ec` | 1 | confirmed |  |
| P630 | Power 6 Pellet Feeder 2 On Time | hr `0x0429` | 20 | confirmed |  |
| P631 | Power 6 Pellet Feeder 2 Off Time | hr `0x00ed` | 20 | likely |  |
| P632 | Power 6 Activation Fan 1 | hr `0x00ee` | 1 | confirmed |  |
| P640 | Power 6 Extractor 2 Rpm | hr `0x00ef` | 1 | confirmed | register shared by two codes |
| P641 | Power 6 Activation Fan 2 | hr `0x00f0` | 1 | confirmed | register shared by two codes |
| P642 | Power 6 Extractor 2 | hr `0x00f0` | 1 | confirmed | register shared by two codes |
| P652 | Power 6 Activation Fan 3 | hr `0x00f1` | 1 | confirmed |  |
| P700 | Power 7: Pellet Feeder | hr `0x00f2` bit 5 |  | confirmed |  |
| P701 | Power 7: Igniter | hr `0x00f2` bit 2 |  | confirmed |  |
| P702 | Power 7: Fan 1 | hr `0x00f2` bit 0 |  | confirmed |  |
| P703 | Power 7: Fan 2 | hr `0x00f2` |  | bit open | bit 3 or bit 4 |
| P704 | Power 7: Extr. | hr `0x00f2` bit 1 |  | confirmed |  |
| P705 | Power 7: Fan 3 | hr `0x00f2` |  | bit open | bit 3 or bit 4 |
| P706 | Power 7: Aux A | open |  |  |  |
| P710 | Power 7 Pellet Feeder 1 On Time | hr `0x042a` | 20 | confirmed |  |
| P711 | Power 7 Pellet Feeder 1 Off Time | hr `0x00f3` | 20 | likely |  |
| P712 | Power 7 Pellet Feeder 1 RPM | hr `0x00f8` | 1 | confirmed | register shared by two codes |
| P720 | Power 7 Airflow | hr `0x00f4` | 1 | confirmed |  |
| P721 | Power 7 Extractor 1 Rpm | hr `0x00f5` | 1 | confirmed |  |
| P730 | Power 7 Pellet Feeder 2 On Time | hr `0x042b` | 20 | confirmed |  |
| P731 | Power 7 Pellet Feeder 2 Off Time | hr `0x00f6` | 20 | likely |  |
| P732 | Power 7 Activation Fan 1 | hr `0x00f7` | 1 | confirmed |  |
| P740 | Power 7 Extractor 2 Rpm | hr `0x00f8` | 1 | confirmed | register shared by two codes |
| P741 | Power 7 Activation Fan 2 | hr `0x00f9` | 1 | confirmed | register shared by two codes |
| P742 | Power 7 Extractor 2 | hr `0x00f9` | 1 | confirmed | register shared by two codes |
| P752 | Power 7 Activation Fan 3 | hr `0x00fa` | 1 | confirmed |  |
| P800 | Power Sanit: Pellet Feeder | hr `0x00fb` bit 5 |  | confirmed |  |
| P801 | Power Sanit: Igniter | hr `0x00fb` bit 2 |  | confirmed |  |
| P802 | Power Sanit: Fan 1 | hr `0x00fb` bit 0 |  | confirmed |  |
| P803 | Power Sanit: Fan 2 | hr `0x00fb` |  | bit open | bit 3 or bit 4 |
| P804 | Power Sanit: Extr. | hr `0x00fb` bit 1 |  | confirmed |  |
| P805 | Power Sanit: Fan 3 | hr `0x00fb` |  | bit open | bit 3 or bit 4 |
| P806 | Power Sanit: Aux A | open |  |  |  |
| P810 | Pellet Feeder 1 On time | hr `0x042c` | 20 | confirmed |  |
| P811 | Pellet Feeder 1 Off time | hr `0x00fc` | 20 | likely |  |
| P812 | Power Sanit Pellet Feeder 1 RPM | hr `0x0101` | 1 | confirmed | register shared by two codes |
| P820 | Power Sanit Airflow | hr `0x00fd` | 1 | confirmed |  |
| P821 | Power Sanit Extractor 1 Rpm | hr `0x00fe` | 1 | confirmed |  |
| P830 | Pellet Feeder 2 On time | hr `0x042d` | 20 | confirmed |  |
| P831 | Pellet Feeder 2 Off time | hr `0x00ff` | 20 | likely |  |
| P832 | Power Sanit Activation Fan 1 | hr `0x0100` | 1 | confirmed |  |
| P840 | Power Sanit Extractor 2 Rpm | hr `0x0101` | 1 | confirmed | register shared by two codes |
| P841 | Power Sanit Activation Fan 2 | hr `0x0102` | 1 | confirmed | register shared by two codes |
| P842 | Power Sanit Extractor 2 | hr `0x0102` | 1 | confirmed | register shared by two codes |
| P852 | Power Sanit Activation Fan 3 | hr `0x0103` | 1 | confirmed |  |
| Z205 | Restart Required Alarm | Wi-Fi board |  | likely | kept by the Ceza Wi-Fi board, not a stove register |
| Z210 | Http notify 1 | Wi-Fi board |  | likely | kept by the Ceza Wi-Fi board, not a stove register |
| Z211 | Http notify 2 | Wi-Fi board |  | likely | kept by the Ceza Wi-Fi board, not a stove register |
| Z212 | Fast Updates | Wi-Fi board |  | likely | kept by the Ceza Wi-Fi board, not a stove register |
| Z213 | Mode Hide | Wi-Fi board |  | likely | kept by the Ceza Wi-Fi board, not a stove register |
| Z220 | Fast Updates Delay | Wi-Fi board |  | likely | kept by the Ceza Wi-Fi board, not a stove register |
| Z221 | Slow Updates Delay | Wi-Fi board |  | likely | kept by the Ceza Wi-Fi board, not a stove register |
| Z230 | FW Update State | Wi-Fi board |  | likely | kept by the Ceza Wi-Fi board, not a stove register |
| Z231 | FW Update Type | Wi-Fi board |  | likely | kept by the Ceza Wi-Fi board, not a stove register |
| Z232 | FW Update Version | Wi-Fi board |  | likely | kept by the Ceza Wi-Fi board, not a stove register |
| Z300 | Enable Chrono | function 0x43 group 0x13 operation 0x02 |  | likely |  |
| Z301 |  | function 0x43 group 0x13 operation 0x02 |  | likely |  |
| Z302 | Timezone | Wi-Fi board |  | likely | kept by the Ceza Wi-Fi board, not a stove register |
| Z310 | Enable PR1 | open |  |  |  |
| Z311 | Start Time PR1 | chrono record 0, byte 1 |  | confirmed | quarter hours from 00:00 |
| Z312 | Stop Time PR1 | chrono record 0, byte 2 |  | confirmed | quarter hours from 00:00 |
| Z313 | Room temp PR1 | chrono record 0, byte 3 |  | confirmed |  |
| Z314 | Heating Temp PR1 | chrono record 0, byte 4 |  | confirmed |  |
| Z315 | Fire PR1 | chrono record 0, byte 5 |  | confirmed |  |
| Z320 | Sunday PR1 | chrono record 0, byte 6 bit 0 |  | confirmed |  |
| Z321 | Monday PR1 | chrono record 0, byte 6 bit 1 |  | confirmed |  |
| Z322 | Tuensday PR1 | chrono record 0, byte 6 bit 2 |  | confirmed |  |
| Z323 | Wednesday PR1 | chrono record 0, byte 6 bit 3 |  | confirmed |  |
| Z324 | Thursday PR1 | chrono record 0, byte 6 bit 4 |  | confirmed |  |
| Z325 | Friday PR1 | chrono record 0, byte 6 bit 5 |  | confirmed |  |
| Z326 | Saturday PR1 | chrono record 0, byte 6 bit 6 |  | confirmed |  |
| Z330 | Enable PR2 | open |  |  |  |
| Z331 | Start Time PR2 | chrono record 1, byte 1 |  | confirmed | quarter hours from 00:00 |
| Z332 | Stop Time PR2 | chrono record 1, byte 2 |  | confirmed | quarter hours from 00:00 |
| Z333 | Room Temp PR2 | chrono record 1, byte 3 |  | confirmed |  |
| Z334 | Heating Temp PR2 | chrono record 1, byte 4 |  | confirmed |  |
| Z335 | Fire PR2 | chrono record 1, byte 5 |  | confirmed |  |
| Z340 | Sunday PR2 | chrono record 1, byte 6 bit 0 |  | confirmed |  |
| Z341 | Monday PR2 | chrono record 1, byte 6 bit 1 |  | confirmed |  |
| Z342 | Tuensday PR2 | chrono record 1, byte 6 bit 2 |  | confirmed |  |
| Z343 | Wednesday PR2 | chrono record 1, byte 6 bit 3 |  | confirmed |  |
| Z344 | Thursday PR2 | chrono record 1, byte 6 bit 4 |  | confirmed |  |
| Z345 | Friday PR2 | chrono record 1, byte 6 bit 5 |  | confirmed |  |
| Z346 | Saturday PR2 | chrono record 1, byte 6 bit 6 |  | confirmed |  |
| Z350 | Enable PR3 | open |  |  |  |
| Z351 | Start Time PR3 | chrono record 2, byte 1 |  | confirmed | quarter hours from 00:00 |
| Z352 | Stop Time PR3 | chrono record 2, byte 2 |  | confirmed | quarter hours from 00:00 |
| Z353 | Room Temp PR3 | chrono record 2, byte 3 |  | confirmed |  |
| Z354 | Heating Temp PR3 | chrono record 2, byte 4 |  | confirmed |  |
| Z355 | Fire PR3 | chrono record 2, byte 5 |  | confirmed |  |
| Z360 | Sunday PR3 | chrono record 2, byte 6 bit 0 |  | confirmed |  |
| Z361 | Monday PR3 | chrono record 2, byte 6 bit 1 |  | confirmed |  |
| Z362 | Tuensday PR3 | chrono record 2, byte 6 bit 2 |  | confirmed |  |
| Z363 | Wednesday PR3 | chrono record 2, byte 6 bit 3 |  | confirmed |  |
| Z364 | Thursday PR3 | chrono record 2, byte 6 bit 4 |  | confirmed |  |
| Z365 | Friday PR3 | chrono record 2, byte 6 bit 5 |  | confirmed |  |
| Z366 | Saturday PR3 | chrono record 2, byte 6 bit 6 |  | confirmed |  |
| Z370 | Enable PR4 | open |  |  |  |
| Z371 | Start Time PR4 | chrono record 3, byte 1 |  | confirmed | quarter hours from 00:00 |
| Z372 | Stop Time PR4 | chrono record 3, byte 2 |  | confirmed | quarter hours from 00:00 |
| Z373 | Room Temp PR4 | chrono record 3, byte 3 |  | confirmed |  |
| Z374 | Heating Temp PR4 | chrono record 3, byte 4 |  | confirmed |  |
| Z375 | Fire PR4 | chrono record 3, byte 5 |  | confirmed |  |
| Z380 | Sunday PR4 | chrono record 3, byte 6 bit 0 |  | confirmed |  |
| Z381 | Monday PR4 | chrono record 3, byte 6 bit 1 |  | confirmed |  |
| Z382 | Tuensday PR4 | chrono record 3, byte 6 bit 2 |  | confirmed |  |
| Z383 | Wednesday PR4 | chrono record 3, byte 6 bit 3 |  | confirmed |  |
| Z384 | Thursday PR4 | chrono record 3, byte 6 bit 4 |  | confirmed |  |
| Z385 | Friday PR4 | chrono record 3, byte 6 bit 5 |  | confirmed |  |
| Z386 | Saturday PR4 | chrono record 3, byte 6 bit 6 |  | confirmed |  |
| Z390 | Enable PR5 | open |  |  |  |
| Z391 | Start Time PR5 | chrono record 4, byte 1 |  | confirmed | quarter hours from 00:00 |
| Z392 | Stop Time PR5 | chrono record 4, byte 2 |  | confirmed | quarter hours from 00:00 |
| Z393 | Room Temp PR5 | chrono record 4, byte 3 |  | confirmed |  |
| Z394 | Heating Temp PR5 | chrono record 4, byte 4 |  | confirmed |  |
| Z395 | Fire PR5 | chrono record 4, byte 5 |  | confirmed |  |
| Z400 | Sunday PR5 | chrono record 4, byte 6 bit 0 |  | confirmed |  |
| Z401 | Monday PR5 | chrono record 4, byte 6 bit 1 |  | confirmed |  |
| Z402 | Tuensday PR5 | chrono record 4, byte 6 bit 2 |  | confirmed |  |
| Z403 | Wednesday PR5 | chrono record 4, byte 6 bit 3 |  | confirmed |  |
| Z404 | Thursday PR5 | chrono record 4, byte 6 bit 4 |  | confirmed |  |
| Z405 | Friday PR5 | chrono record 4, byte 6 bit 5 |  | confirmed |  |
| Z406 | Saturday PR5 | chrono record 4, byte 6 bit 6 |  | confirmed |  |
| Z410 | enable PR6 | open |  |  |  |
| Z411 | Start Time PR6 | chrono record 5, byte 1 |  | confirmed | quarter hours from 00:00 |
| Z412 | Stop Time PR6 | chrono record 5, byte 2 |  | confirmed | quarter hours from 00:00 |
| Z413 | Room Temp PR6 | chrono record 5, byte 3 |  | confirmed |  |
| Z414 | Heating Temp PR6 | chrono record 5, byte 4 |  | confirmed |  |
| Z415 | Fire PR6 | chrono record 5, byte 5 |  | confirmed |  |
| Z420 | Sunday PR6 | chrono record 5, byte 6 bit 0 |  | confirmed |  |
| Z421 | Monday PR6 | chrono record 5, byte 6 bit 1 |  | confirmed |  |
| Z422 | Tuensday PR6 | chrono record 5, byte 6 bit 2 |  | confirmed |  |
| Z423 | Wednesday PR6 | chrono record 5, byte 6 bit 3 |  | confirmed |  |
| Z424 | Thursday PR6 | chrono record 5, byte 6 bit 4 |  | confirmed |  |
| Z425 | Friday PR6 | chrono record 5, byte 6 bit 5 |  | confirmed |  |
| Z426 | Saturday PR6 | chrono record 5, byte 6 bit 6 |  | confirmed |  |

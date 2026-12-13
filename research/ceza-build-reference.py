"""Builds the code table with registers: ceza-code-names.json gets a "register" entry per code.

Usage: python3 -I ceza-build-reference.py <ceza-code-names.json> <limits.json> <status dump> <out.json> <out-table.md>
limits.json: holding register values and function 0x41 limits read from the probe's capture.
"""
import json
import re
import sys

names_path, limits_path, dump_path, out_json, out_md = sys.argv[1:6]
dump_codes = {match.group(1) for match in (re.match(r"^([A-Z]\d{3})=", line) for line in open(dump_path)) if match}
document = json.load(open(names_path))
captured = json.load(open(limits_path))
register_values = {int(key): value for key, value in captured["regs"].items()}
register_limits = {int(key): value for key, value in captured["limits"].items()}

CONFIRMED, LIKELY, ASSUMED = "confirmed", "likely", "order assumed"
BIT_OPEN, CANDIDATE = "bit open", "candidate, by position"
COUNTERS = ("D004", "D005")
placements = {}


def place(code, kind, address, sure, **extra):
    entry = {"kind": kind, "address": f"0x{address:04x}", "sure": sure}
    entry.update(extra)
    placements[code] = entry


def holding(code, address, sure=CONFIRMED, **extra):
    place(code, "holding", address, sure, **extra)


def holding_bit(code, address, bit, sure=CONFIRMED):
    place(code, "holding", address, sure, bit=bit)


def input_register(code, address, sure=CONFIRMED, **extra):
    place(code, "input", address, sure, **extra)


# On/off codes: single bits, each confirmed by its own write frame.
for address, bits in {
    0x0006: {0: "F001", 1: "F004"},
    0x0007: {0: "F000", 1: "F104"},
    0x0017: {0: "F707", 1: "F702", 3: "F706", 4: "F704", 5: "F701", 6: "F703"},
    0x011E: {1: "F106", 4: "F500", 6: "F281"},
    0x0131: {0: "F700", 1: "F400", 2: "F003", 3: "F102", 4: "F103", 5: "F100", 6: "F323", 7: "F321", 8: "F241",
             9: "F260", 10: "F002", 11: "F101", 12: "F221", 13: "F242", 15: "F322"},
    0x0132: {0: "F320", 1: "F280", 2: "F222", 3: "F240", 4: "F252", 5: "F200", 6: "F220", 7: "F251"},
}.items():
    for bit, code in bits.items():
        holding_bit(code, address, bit)

# Settings: one holding register each. scale = register value / code value.
for code, address, sure, scale in [
    ("E001", 0x0008, CONFIRMED, 1), ("E200", 0x0009, CONFIRMED, 1), ("E204", 0x000A, CONFIRMED, 1),
    ("C002", 0x000B, CONFIRMED, 1), ("E002", 0x000C, CONFIRMED, 1), ("E303", 0x000D, ASSUMED, 1),
    ("E304", 0x000E, ASSUMED, 1), ("E201", 0x000F, ASSUMED, 1), ("E202", 0x0010, ASSUMED, 1),
    ("E203", 0x0011, ASSUMED, 1), ("E205", 0x0012, CONFIRMED, 1), ("E206", 0x0013, CONFIRMED, 1),
    ("E603", 0x0014, ASSUMED, 1), ("E604", 0x0015, ASSUMED, 1), ("E605", 0x0016, CONFIRMED, 10),
    ("E617", 0x001D, ASSUMED, 1), ("E618", 0x001E, ASSUMED, 1), ("E615", 0x001F, ASSUMED, 1),
    ("E616", 0x0020, ASSUMED, 1), ("E153", 0x009F, CONFIRMED, 1), ("E309", 0x00A0, CONFIRMED, 1),
    ("E310", 0x00A1, CONFIRMED, 1), ("E311", 0x00A2, CONFIRMED, 1), ("E313", 0x00A3, CONFIRMED, 1),
    ("E324", 0x00A4, ASSUMED, 1), ("E325", 0x00A5, ASSUMED, 1), ("E314", 0x00A6, CONFIRMED, 1),
    ("E326", 0x00A7, ASSUMED, 1), ("E315", 0x00A8, CONFIRMED, 1), ("E327", 0x00A9, ASSUMED, 1),
    ("E328", 0x00AA, ASSUMED, 1), ("E308", 0x00AB, ASSUMED, 1), ("E329", 0x00AC, CONFIRMED, 1),
    ("C010", 0x00AD, ASSUMED, 20), ("C030", 0x00AE, ASSUMED, 20), ("E333", 0x00AF, ASSUMED, 1),
    ("E334", 0x00B0, ASSUMED, 1), ("E160", 0x00B1, ASSUMED, 1), ("E161", 0x00B2, ASSUMED, 1),
    ("C003", 0x010D, CONFIRMED, 1), ("E316", 0x010E, CONFIRMED, 1), ("E317", 0x010F, CONFIRMED, 1),
    ("E318", 0x0110, CONFIRMED, 1), ("E319", 0x0111, CONFIRMED, 1), ("E320", 0x0112, CONFIRMED, 1),
    ("E332", 0x0113, CONFIRMED, 1), ("E321", 0x0114, CONFIRMED, 1), ("E340", 0x0115, CONFIRMED, 2),
    ("E610", 0x0116, CONFIRMED, 2), ("C007", 0x0117, LIKELY, 1), ("D400", 0x0118, LIKELY, 1),
    ("E155", 0x0120, CONFIRMED, 1), ("E300", 0x0121, CONFIRMED, 1), ("E301", 0x0122, CONFIRMED, 1),
    ("E302", 0x0123, CONFIRMED, 1), ("E305", 0x0124, CONFIRMED, 1), ("E306", 0x0125, CONFIRMED, 1),
    ("E307", 0x0126, CONFIRMED, 1), ("E613", 0x0127, CONFIRMED, 1), ("E614", 0x0128, CONFIRMED, 1),
    ("C035", 0x012E, CONFIRMED, 1), ("C036", 0x012F, ASSUMED, 1), ("C037", 0x0130, ASSUMED, 1),
    ("C011", 0x0135, CONFIRMED, 1), ("C031", 0x0136, CONFIRMED, 1), ("C004", 0x0137, CONFIRMED, 1),
    ("E312", 0x0139, ASSUMED, 1), ("E322", 0x013A, CONFIRMED, 1), ("E323", 0x013B, CONFIRMED, 1),
    ("E606", 0x013C, CONFIRMED, 1), ("C101", 0x013F, CONFIRMED, 1), ("D005", 0x0140, CONFIRMED, 1),
    ("E600", 0x0430, CONFIRMED, 1), ("E601", 0x0431, CONFIRMED, 1), ("E602", 0x0432, ASSUMED, 1),
    ("E608", 0x0433, ASSUMED, 1), ("E607", 0x043C, CONFIRMED, 1), ("E150", 0x043D, CONFIRMED, 1),
    ("E151", 0x043E, CONFIRMED, 1), ("E152", 0x043F, CONFIRMED, 1), ("E154", 0x0440, CONFIRMED, 1),
    ("E156", 0x0441, CONFIRMED, 1), ("E207", 0x0442, CONFIRMED, 1), ("E208", 0x0443, CONFIRMED, 1),
]:
    holding(code, address, sure, scale=scale)

holding("D004", 0x013D, CONFIRMED, count=2, note="32 bits, high word first")
holding("D001", 0x0145, CONFIRMED, count=4, note="four numbers: 98, 0, 3, 1 = 980003_01")
holding("C202", 0x2003, CONFIRMED, note="written by the Wi-Fi board, dBm")
holding("C203", 0x2004, CONFIRMED, count=2, note="written by the Wi-Fi board, low byte first")

# Readings: input registers. scale = register value / code value.
input_register("D002", 0x0000, count=4, note="four numbers = 480611_06")
input_register("D003", 0x0004, count=4, note="four numbers = 570003_02")
input_register("E209", 0x000E, LIKELY)
input_register("D507", 0x000F)
input_register("D508", 0x0010, scale=2)
input_register("D509", 0x0011, CONFIRMED, scale=2, note="unsigned; 65506 = 32753.0 = no probe; in 0x0037 is a copy")
input_register("D007", 0x0012)
input_register("D009", 0x0013)
input_register("D012", 0x0014)
input_register("D402", 0x0016, bit=5)
input_register("D413", 0x0016, bit=2)
input_register("D409", 0x0015, LIKELY, bit=8)
place("D105", "input", 0x0019, BIT_OPEN, note="bit 6 or bit 8")
input_register("D505", 0x0025, CANDIDATE)
input_register("D518", 0x0027, CANDIDATE)
input_register("D519", 0x0028, CANDIDATE)
input_register("D511", 0x0033, CANDIDATE)
input_register("D031", 0x0017, bit=0)
input_register("D100", 0x0019, bit=5)
input_register("D104", 0x0019, bit=1)
input_register("D150", 0x001A, scale=20, note="unsigned")
input_register("D151", 0x001B, scale=20, note="unsigned")
input_register("D154", 0x001C)
input_register("D155", 0x001D, ASSUMED)
input_register("D156", 0x001E, ASSUMED)
input_register("D161", 0x001F, LIKELY, scale=20, note="by position, before D162")
input_register("D162", 0x0020, LIKELY, scale=20)
input_register("D152", 0x0021)
input_register("D163", 0x0022, LIKELY)
input_register("D153", 0x0023, LIKELY)
input_register("D164", 0x0024, LIKELY)
input_register("D506", 0x0026)
input_register("D006", 0x0029)
input_register("D008", 0x002A)
input_register("D510", 0x0032, LIKELY)
input_register("D520", 0x0034, scale=20)
input_register("D011", 0x0038, count=2, note="0x3030, 0x0001 = 30300001")
input_register("D010", 0x003A, count=4, note="four numbers = 950100_08")
input_register("C102", 0x003E, LIKELY, note="character code")
input_register("C103", 0x003F, LIKELY)
input_register("C300", 0x0044, count=8, note="16 characters, low byte first")
for index in range(8):
    input_register(f"C30{index + 1}", 0x004C + 4 * index, count=4, note="8 characters, low byte first")
input_register("C000", 0x006C, LIKELY)
input_register("C100", 0x006D, LIKELY)

# Per-level tables. 23 slots; table 1 has 9 registers per slot, table 2 has 2.
slots = ["L1", "L2", "L3", "L4", "L5", "L6", None, None, "H0", "H1", "H2", "H3", None, None, "H4",
         "P1", "P2", "P3", "P4", "P5", "P6", "P7", "P8"]
flag_bits = {"00": 5, "01": 2, "02": 0, "04": 1}
table_1 = {"11": (1, 20, LIKELY), "20": (2, 1, CONFIRMED), "21": (3, 1, CONFIRMED), "31": (4, 20, LIKELY),
           "32": (5, 1, CONFIRMED), "12": (6, 1, CONFIRMED), "40": (6, 1, CONFIRMED), "41": (7, 1, CONFIRMED),
           "42": (7, 1, CONFIRMED), "52": (8, 1, CONFIRMED)}
for slot, level in enumerate(slots):
    if level is None:
        continue
    base = 0x0021 + 9 * slot if slot <= 13 else 0x00B3 + 9 * (slot - 14)
    for suffix, bit in flag_bits.items():
        holding_bit(level + suffix, base, bit)
    for suffix, (offset, scale, sure) in table_1.items():
        extra = {"scale": scale}
        if suffix in ("12", "40", "41", "42"):
            extra["note"] = "register shared by two codes"
        holding(level + suffix, base + offset, sure, **extra)
    holding(level + "10", 0x0400 + 2 * slot, CONFIRMED, scale=20)
    holding(level + "30", 0x0400 + 2 * slot + 1, CONFIRMED, scale=20)
    for suffix in ("03", "05"):
        place(level + suffix, "holding", base, BIT_OPEN, note="bit 3 or bit 4")

# Codes that are not a register: the chrono, function 0x43 group 0x13.
# One record per program: index, start, stop, room temperature, heating temperature, fire, days.
via_function = {
    "Z300": ("function 0x43 group 0x13 operation 0x02", LIKELY, ""),
    "Z301": ("function 0x43 group 0x13 operation 0x02", LIKELY, ""),
}
chrono_fields = {1: ("byte 1", "quarter hours from 00:00"), 2: ("byte 2", "quarter hours from 00:00"),
                 3: ("byte 3", ""), 4: ("byte 4", ""), 5: ("byte 5", "")}
for program in range(6):
    first = 310 + 20 * program
    for offset, (where, note) in chrono_fields.items():
        via_function[f"Z{first + offset}"] = (f"chrono record {program}, {where}", CONFIRMED, note)
    for day in range(7):
        via_function[f"Z{first + 10 + day}"] = (f"chrono record {program}, byte 6 bit {day}", CONFIRMED, "")
for code, (text, sure, note) in via_function.items():
    placements[code] = {"kind": "function", "address": text, "sure": sure}
    if note:
        placements[code]["note"] = note
board_codes = ["Z205", "Z210", "Z211", "Z212", "Z213", "Z220", "Z221", "Z230", "Z231", "Z232", "Z302", "F800",
               "F804", "F805", "F806"]
for code in board_codes:
    placements[code] = {"kind": "wifi board", "address": "", "sure": LIKELY,
                        "note": "kept by the Ceza Wi-Fi board, not a stove register"}

problems = []
stove_codes = 0
counts = {}
for entry in document["codes"]:
    code = entry["code"]
    entry.pop("register", None)
    on_stove = code in dump_codes
    entry["on_example_stove"] = on_stove
    placement = placements.get(code)
    if placement:
        entry["register"] = placement
        # check the value of plain holding settings against the capture
        if placement["kind"] == "holding" and "bit" not in placement and "scale" in placement and "example_value" in entry and code not in COUNTERS:
            address = int(placement["address"], 16)
            try:
                expected = float(entry["example_value"]) * placement["scale"]
            except ValueError:
                expected = None
            actual = register_values.get(address)
            if expected is not None and actual is not None and abs(expected - actual) > 1e-6:
                problems.append(f"{code}: dump {entry['example_value']} x {placement['scale']} = {expected:g}, register {placement['address']} holds {actual}")
    if on_stove:
        stove_codes += 1
        key = "open"
        if placement:
            key = "Wi-Fi board" if placement["kind"] == "wifi board" else placement["sure"]
        counts[key] = counts.get(key, 0) + 1

document["register_notes"] = {
    "link": "Modbus RTU, 19200 8N1, stove address 1",
    "kind": {"holding": "function 3 to read, function 16 to write one register", "input": "function 4",
             "function": "a Ceza function, not a register", "wifi board": "not on the bus"},
    "scale": "register value = code value x scale",
    "sure": {CONFIRMED: "seen changing with the code, or written by the board, or one register only fits value and limits",
             LIKELY: "fits by value or time, not proven",
             ASSUMED: "a group of codes fits a group of registers; which is which inside the group is assumed",
             BIT_OPEN: "the register is known, the bit is not",
             CANDIDATE: "a guess from the order of the codes; value 0, never seen changing"},
}
json.dump(document, open(out_json, "w"), indent=2, ensure_ascii=False)

rows = ["| Code | Name | Where | Scale | How sure | Note |", "| --- | --- | --- | --- | --- | --- |"]
for entry in document["codes"]:
    placement = entry.get("register")
    if not entry["on_example_stove"] and not placement:
        continue
    if placement:
        short = {"holding": "hr", "input": "in", "function": "", "wifi board": "Wi-Fi board"}[placement["kind"]]
        where = f"{short} `{placement['address']}`" if placement["kind"] in ("holding", "input") else (placement["address"] or short)
        if "bit" in placement:
            where += f" bit {placement['bit']}"
        if placement.get("count", 1) > 1:
            where += f", {placement['count']} registers"
        rows.append(f"| {entry['code']} | {entry.get('name') or ''} | {where} | {placement.get('scale', '')} | {placement['sure']} | {placement.get('note', '')} |")
    else:
        rows.append(f"| {entry['code']} | {entry.get('name') or ''} | open |  |  |  |")
open(out_md, "w").write("\n".join(rows) + "\n")

print("codes on the stove:", stove_codes)
for key in sorted(counts):
    print(f"  {key}: {counts[key]}")
print("value checks that failed:", len(problems))
for problem in problems[:40]:
    print("  ", problem)
open_codes = [entry["code"] for entry in document["codes"] if entry["on_example_stove"] and "register" not in entry]
print("open:", " ".join(open_codes))

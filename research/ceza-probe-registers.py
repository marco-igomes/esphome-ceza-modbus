"""Rebuilds the whole frames the UART probe logged and gives the registers of each read block.

load_blocks(path) -> {(function, first_register): [(time, [register values])...]}
"""
import re

HEADER = re.compile(r"^(\S+) .*blue #(\d+) (\d+) bytes, answer to ([0-9a-f]+)")
PART = re.compile(r"blue #(\d+) \+(\d+): ([0-9a-f]+)")


def crc16(data):
    crc = 0xFFFF
    for byte in data:
        crc ^= byte
        for _ in range(8):
            crc = (crc >> 1) ^ 0xA001 if crc & 1 else crc >> 1
    return crc


def load_frames(path):
    frames = {}
    for line in open(path, errors="replace"):
        header = HEADER.search(line)
        if header:
            at, number, length, request = header.groups()
            frames[int(number)] = {"at": at[11:19], "length": int(length), "request": request, "parts": {}}
            continue
        part = PART.search(line)
        if part and int(part.group(1)) in frames:
            frames[int(part.group(1))]["parts"][int(part.group(2))] = part.group(3)
    whole = []
    for number, frame in sorted(frames.items()):
        data = bytes.fromhex("".join(frame["parts"][key] for key in sorted(frame["parts"])))
        if len(data) != frame["length"] or crc16(data[:-2]) != data[-2] | data[-1] << 8:
            continue
        whole.append((number, frame["at"], frame["request"], data))
    return whole


def load_blocks(path):
    blocks = {}
    for number, at, request, data in load_frames(path):
        request_bytes = bytes.fromhex(request)
        if len(request_bytes) < 6 or request_bytes[1] not in (3, 4) or data[1] != request_bytes[1]:
            continue
        first = request_bytes[2] << 8 | request_bytes[3]
        count = request_bytes[4] << 8 | request_bytes[5]
        if data[2] != 2 * count:
            continue
        values = [data[3 + 2 * index] << 8 | data[4 + 2 * index] for index in range(count)]
        blocks.setdefault((request_bytes[1], first), []).append((at, values))
    return blocks


if __name__ == "__main__":
    import sys
    for (function, first), entries in sorted(load_blocks(sys.argv[1]).items()):
        print(f"function {function} from 0x{first:04x}: {len(entries[0][1])} registers, {len(entries)} answers, "
              f"first {entries[0][0]}, last {entries[-1][0]}")

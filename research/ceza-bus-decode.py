"""Rebuilds the probe's bursts from its log and decodes them as UART bytes.

Usage: decode_probe.py <log file> [bit_us]
"""
import collections
import re
import sys

HEADER = re.compile(r"probe: \[I\]\[probe:\d+\]: (blue|grey) #(\d+) at (\d+) ms: (\d+) timings")
TIMINGS = re.compile(r"probe: \[I\]\[probe:\d+\]: (blue|grey) #(\d+) > (.*)$")


def load(path):
    bursts = collections.OrderedDict()
    for line in open(path, errors="replace"):
        header = HEADER.search(line)
        if header:
            wire, number, at_ms, count = header.groups()
            bursts[int(number)] = {"wire": wire, "at_ms": int(at_ms), "count": int(count), "timings": []}
            continue
        part = TIMINGS.search(line)
        if part and int(part.group(2)) in bursts:
            bursts[int(part.group(2))]["timings"] += [int(value) for value in part.group(3).split()]
    return bursts


def decode(timings, bit_us, idle_high):
    """Samples the level at each bit centre; returns bytes and framing errors."""
    edges = []
    time_us = 0.0
    for value in timings:
        high = value > 0
        edges.append((time_us, high, abs(value)))
        time_us += abs(value)
    end_us = time_us

    def level_at(at_us):
        for start, high, length in edges:
            if start <= at_us < start + length:
                return high
        return idle_high

    data, errors = [], 0
    at_us = 0.0
    while at_us < end_us:
        if level_at(at_us + 1) != idle_high:  # start bit
            byte = 0
            for bit in range(8):
                level = level_at(at_us + (1.5 + bit) * bit_us)
                one = level == idle_high
                byte |= (1 if one else 0) << bit
            stop_ok = level_at(at_us + 9.5 * bit_us) == idle_high
            errors += 0 if stop_ok else 1
            data.append(byte)
            at_us += 9.5 * bit_us
            # move to the next edge back to the active level
            next_start = None
            for start, high, length in edges:
                if start > at_us and high != idle_high:
                    next_start = start
                    break
            if next_start is None:
                break
            at_us = next_start
        else:
            next_start = None
            for start, high, length in edges:
                if start > at_us and high != idle_high:
                    next_start = start
                    break
            if next_start is None:
                break
            at_us = next_start
    return bytes(data), errors


def main():
    bursts = load(sys.argv[1])
    print("bursts rebuilt:", len(bursts), "| complete:", sum(1 for b in bursts.values() if len(b["timings"]) == b["count"]))
    for wire in ("blue", "grey"):
        values = [abs(v) for b in bursts.values() if b["wire"] == wire for v in b["timings"]]
        if not values:
            continue
        first_signs = collections.Counter("+" if b["timings"][0] > 0 else "-" for b in bursts.values() if b["wire"] == wire and b["timings"])
        histogram = collections.Counter(min(v // 10 * 10, 2000) for v in values)
        print(f"\n{wire}: {len(values)} timings, first timing sign {dict(first_signs)}")
        print("  most common lengths (10 us bins):", sorted(histogram.most_common(14)))
    bit_us = float(sys.argv[2]) if len(sys.argv) > 2 else None
    if bit_us:
        for wire in ("blue", "grey"):
            for idle_high in (True, False):
                total_errors = total_bytes = 0
                for b in bursts.values():
                    if b["wire"] != wire or len(b["timings"]) != b["count"]:
                        continue
                    data, errors = decode(b["timings"], bit_us, idle_high)
                    total_errors += errors
                    total_bytes += len(data)
                print(f"{wire} idle {'high' if idle_high else 'low '} at {bit_us} us/bit: {total_bytes} bytes, {total_errors} stop-bit errors")


if __name__ == "__main__":
    main()

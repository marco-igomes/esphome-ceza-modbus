"""Timeline of what changed on the stove link: writes on grey, and registers that changed in blue's answers.

Usage: probe_changes.py <probe log> <from HH:MM:SS> [<to HH:MM:SS>]
"""
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import importlib.util
_spec = importlib.util.spec_from_file_location("probe_registers", os.path.join(os.path.dirname(os.path.abspath(__file__)), "ceza-probe-registers.py"))
p = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(p)

GREY = re.compile(r"^(\S+) .*grey #(\d+) (\d+) bytes: ([0-9a-f]+)")
# Requests of the normal poll round, and the board's periodic Wi-Fi signal and clock writes
ROUTINE = ("0103", "0104", "01431302", "01431309", "0143130a", "01102003")
# Registers that tick on their own: seconds in state, the clock, Wi-Fi signal
NOISY = {(4, 0x2B), (4, 0x70), (4, 0x71), (4, 0x72), (3, 0x2003)}


def signed(value):
    return value - 0x10000 if value >= 0x8000 else value


def main():
    path, start = sys.argv[1], sys.argv[2]
    end = sys.argv[3] if len(sys.argv) > 3 else "99:99:99"
    events = []
    for line in open(path, errors="replace"):
        match = GREY.search(line)
        if match and not match.group(4).startswith(ROUTINE):
            events.append((match.group(1)[11:19], int(match.group(2)), f"GREY write  {match.group(4)}"))
    answers = {}
    for number, at, request, data in p.load_frames(path):
        if data[1] == 0x43 or request[2:4] not in ("03", "04"):
            if not request.startswith(ROUTINE):
                events.append((at, number, f"blue answer {data.hex()} (to {request})"))
    for (function, first), entries in p.load_blocks(path).items():
        previous_by_length = {}
        for at, values in entries:
            previous = previous_by_length.get(len(values))
            if previous is not None:
                changes = [f"{'in' if function == 4 else 'hr'} 0x{first + i:04x}: {signed(a)} -> {signed(b)}"
                           for i, (a, b) in enumerate(zip(previous, values))
                           if a != b and (function, first + i) not in NOISY]
                if changes:
                    events.append((at, 10**9, "  " + "; ".join(changes)))
            previous_by_length[len(values)] = values
    for at, _, text in sorted(e for e in events if start <= e[0] <= end):
        print(at, text)


if __name__ == "__main__":
    main()

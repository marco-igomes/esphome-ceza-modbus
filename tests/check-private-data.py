"""Fails when a file of this folder holds a value that looks private.

Run before publishing: `python3 check-private-data.py`. It reads, as they are on disk now, the files a commit
can hold (tracked, or new and not ignored), or every file of the folder when git gives no list the check can trust,
and checks:
  - an IP address (IPv4 or IPv6) outside the ranges kept for documentation (192.0.2.x, 198.51.100.x,
    203.0.113.x, 2001:db8::/32)
  - a MAC address, an e-mail address, a three-digit device number in square brackets
  - an entity id with a three-digit device number: custom_NNN or esphome_NNN
  - a Wi-Fi name, password, key, token, PSK, user name or secret written out in a YAML file instead of `!secret`,
    also as a list item, in quotes or in a `{...}` mapping; in secrets.example.yaml, a value that is not a
    placeholder ("your ..." or "replace with ...")
  - in the fixtures: a frame with an invalid checksum, and the places where a recording of a stove holds
    private values: the board's IP address, the Wi-Fi name and the technical menu's password (their registers
    are read from the BUS_PROFILE of each table file, components/ceza_modbus/ceza-*-registers.h). The chrono
    answers (function 0x43) are not
    checked
"""

# Keeps the type hints as text, so `list[int] | None` also runs on Python 3.9
from __future__ import annotations

import ipaddress
import os
import re
import subprocess
import sys
from pathlib import Path

FOLDER = Path(__file__).resolve().parent.parent
THIS_CHECK = Path(__file__).resolve().relative_to(FOLDER)
FIXTURES = Path(__file__).resolve().parent / "fixtures"
TABLES = FOLDER / "components" / "ceza_modbus"
TABLE_FILES = "ceza-*-registers.h"
SKIPPED_FOLDERS = {"build", ".git", "__pycache__"}
EXAMPLE_SECRETS = "secrets.example.yaml"

DOCUMENTATION_NETWORKS = [ipaddress.ip_network(network)
                          for network in ("192.0.2.0/24", "198.51.100.0/24", "203.0.113.0/24", "2001:db8::/32")]
IP_ADDRESS = re.compile(r"(?<![\d.])(?:\d{1,3}\.){3}\d{1,3}(?![\d.])")
IPV6_ADDRESS = re.compile(r"(?<![\w:.])[0-9A-Fa-f]{0,4}(?::[0-9A-Fa-f]{0,4}){2,7}(?![\w:.])")
MAC_ADDRESS = re.compile(r"(?<![0-9A-Fa-f:-])(?:[0-9A-Fa-f]{2}[:-]){5}[0-9A-Fa-f]{2}(?![0-9A-Fa-f:-])")
EMAIL_ADDRESS = re.compile(r"[\w.+-]+@[\w-]+\.[A-Za-z]{2,}")
DEVICE_NUMBER = re.compile(r"\[\d{3}\]")
DEVICE_ENTITY_ID = re.compile(r"\b(?:custom|esphome)_\d{3}\b")
# A key at the start of a line, after `- `, or inside a flow mapping; its name also in quotes
SECRET_KEY = re.compile(r"(?:^\s*(?:-\s+)?|[{,]\s*)[\"']?(\w*(?:ssid|password|key|token|psk|username|secret))[\"']?"
                        r"\s*:\s*([^,}\s][^,}]*)")
# How every value of secrets.example.yaml starts
EXAMPLE_PLACEHOLDERS = ("your ", "replace with")
# The private registers of a table file's BUS_PROFILE, by field name
IP_ADDRESS_REGISTER = re.compile(r"\.ip_address_register\s*=\s*(0x[0-9A-Fa-f]+)\s*[,}]")
SSID_REGISTER = re.compile(r"\.ssid_register\s*=\s*(0x[0-9A-Fa-f]+)\s*[,}]")
SSID_REGISTER_COUNT = re.compile(r"\.ssid_register_count\s*=\s*(\d+)\s*[,}]")
PASSWORD_REGISTERS = re.compile(
    r"\.password_registers\s*=\s*\{RegisterKind::(HOLDING_REGISTER|INPUT_REGISTER),\s*(0x[0-9A-Fa-f]+),\s*(\d+)\}")
# The read function of each register kind
READ_FUNCTIONS = {"HOLDING_REGISTER": 0x03, "INPUT_REGISTER": 0x04}

# What a cleaned fixture holds where a recording holds the Wi-Fi name
PLACEHOLDER_SSID = b"Example WiFi"


def table_files() -> list[Path]:
    found = sorted(TABLES.glob(TABLE_FILES))
    if not found:
        sys.exit(f"no table file {TABLE_FILES} in {TABLES.relative_to(FOLDER)}/: the check cannot run")
    return found


def board_info_registers() -> list[tuple[int, int, int]]:
    """The IP address register, the Wi-Fi name register and its count, of every table file."""
    found = []
    for path in table_files():
        text = path.read_text(encoding="utf-8-sig")
        fields = [IP_ADDRESS_REGISTER.search(text), SSID_REGISTER.search(text), SSID_REGISTER_COUNT.search(text)]
        if not all(fields):
            sys.exit(f"{path.relative_to(FOLDER)}: no board info registers found: the check cannot run")
        found.append((int(fields[0].group(1), 16), int(fields[1].group(1), 16), int(fields[2].group(1))))
    return found


def password_registers() -> list[tuple[int, int]]:
    """The read function and the address of each register of the technical menu's password, of every table file."""
    found = []
    for path in table_files():
        match = PASSWORD_REGISTERS.search(path.read_text(encoding="utf-8-sig"))
        if match is None:
            sys.exit(f"{path.relative_to(FOLDER)}: no password registers found: the check cannot run")
        first = int(match.group(2), 16)
        found += [(READ_FUNCTIONS[match.group(1)], address) for address in range(first, first + int(match.group(3)))]
    return found


def published_files(folder: Path) -> list[Path] | None:
    """The files a commit can hold from `folder`, as they are on disk now: tracked, or new and not ignored; None when
    git gives no list the check can trust."""
    try:
        # Git starts a hook or an alias with variables that name its own repository, which may not be the folder's
        repository_variables = subprocess.run(["git", "rev-parse", "--local-env-vars"], capture_output=True, check=True,
                                              text=True).stdout.split()
        environment = {name: value for name, value in os.environ.items() if name not in repository_variables}
        top = subprocess.run(["git", "-C", str(folder), "rev-parse", "--show-toplevel"],
                             capture_output=True, check=True, env=environment)
        listed = subprocess.run(["git", "-C", str(folder), "ls-files", "-z", "--cached", "--others",
                                 "--exclude-standard"], capture_output=True, check=True, env=environment)
    except (OSError, subprocess.CalledProcessError):
        return None
    top_level = Path(os.fsdecode(top.stdout.rstrip(b"\n"))).resolve()
    # A folder inside another repository would get that repository's ignore rules
    if top_level != folder.resolve():
        return None
    paths = {folder / os.fsdecode(name) for name in listed.stdout.split(b"\0") if name}
    # An ignore rule from outside the folder can leave out this check too
    if folder / THIS_CHECK not in paths:
        return None
    # A tracked file deleted from disk is still listed
    return sorted(path for path in paths if path.is_file())


def folder_files(folder: Path = FOLDER) -> list[Path]:
    """The files a commit can hold; every file outside SKIPPED_FOLDERS when git gives no list the check can trust."""
    published = published_files(folder)
    if published is not None:
        return published
    return sorted(path for path in folder.rglob("*")
                  if path.is_file() and not SKIPPED_FOLDERS.intersection(path.relative_to(folder).parts))


def is_documentation_address(text: str) -> bool:
    try:
        address = ipaddress.ip_address(text)
    except ValueError:
        return True  # not an address after all, such as a version number
    return any(address in network for network in DOCUMENTATION_NETWORKS)


def text_problems(path: Path, folder: Path = FOLDER) -> list[str]:
    try:
        lines = path.read_text(encoding="utf-8-sig").splitlines()
    except UnicodeDecodeError:
        return [f"{path.relative_to(folder)}: not a text file"]
    problems = []
    for number, line in enumerate(lines, start=1):
        where = f"{path.relative_to(folder)}:{number}"
        if any(not is_documentation_address(found) for found in IP_ADDRESS.findall(line)):
            problems.append(f"{where}: an IP address outside the documentation ranges")
        # A hex digit keeps a bare `::` out
        if any(re.search(r"[0-9A-Fa-f]", found) and not is_documentation_address(found)
               for found in IPV6_ADDRESS.findall(line)):
            problems.append(f"{where}: an IPv6 address outside the documentation range")
        if MAC_ADDRESS.search(line):
            problems.append(f"{where}: a MAC address")
        if EMAIL_ADDRESS.search(line):
            problems.append(f"{where}: an e-mail address")
        if DEVICE_NUMBER.search(line):
            problems.append(f"{where}: a device number")
        if DEVICE_ENTITY_ID.search(line):
            problems.append(f"{where}: an entity id with a device number")
        for secret in SECRET_KEY.finditer(line):
            if path.name == EXAMPLE_SECRETS:
                if not secret.group(2).strip("'\"").lower().startswith(EXAMPLE_PLACEHOLDERS):
                    problems.append(f"{where}: {secret.group(1)} holds a value, not a placeholder")
            elif path.suffix == ".yaml" and not secret.group(2).startswith(("!secret", "${", "#")):
                problems.append(f"{where}: {secret.group(1)} is written out, not a !secret")
    return problems


def crc(data: bytes) -> bytes:
    value = 0xFFFF
    for byte in data:
        value ^= byte
        for _ in range(8):
            value = (value >> 1) ^ 0xA001 if value & 1 else value >> 1
    return bytes([value & 0xFF, value >> 8])


def registers_at(first: int, data: bytes, address: int, count: int) -> list[int] | None:
    """`count` registers from `address` out of register data that starts at `first`; None when not all are in it."""
    offset = 2 * (address - first)
    if address < first or offset + 2 * count > len(data):
        return None
    return [data[offset + 2 * index] << 8 | data[offset + 2 * index + 1] for index in range(count)]


def is_placeholder_ip(registers: list[int], is_read: bool) -> bool:
    """A read gives each register low byte first; a write holds the four numbers in order."""
    pairs = [(value & 0xFF, value >> 8) if is_read else (value >> 8, value & 0xFF) for value in registers]
    numbers = [number for pair in pairs for number in pair]
    return not any(numbers) or is_documentation_address(".".join(map(str, numbers)))


def is_placeholder_ssid(registers: list[int]) -> bool:
    name = b"".join(bytes([value >> 8, value & 0xFF]) for value in registers).rstrip(b"\0")
    return name in (b"", PLACEHOLDER_SSID)


def exchange_problems(request: bytes, answer: bytes) -> list[str]:
    problems = []
    if crc(request[:-2]) != request[-2:] or crc(answer[:-2]) != answer[-2:]:
        return ["a frame with an invalid checksum"]
    function, first = request[1], request[2] << 8 | request[3]
    if function == 0x10:
        data, is_read = request[7:-2], False
    elif function in (0x03, 0x04):
        data, is_read = answer[3:-2], True
    else:
        return problems
    for ip_address_register, ssid_register, ssid_register_count in (board_info_registers() if function in (0x03, 0x10) else []):
        ip_address = registers_at(first, data, ip_address_register, 2)
        if ip_address is not None and not is_placeholder_ip(ip_address, is_read):
            problems.append("the board's IP address is not a documentation address")
        ssid = registers_at(first, data, ssid_register, ssid_register_count)
        if ssid is not None and not is_placeholder_ssid(ssid):
            problems.append("the Wi-Fi name is not the placeholder")
        touches_ssid = first < ssid_register + ssid_register_count and first + len(data) // 2 > ssid_register
        if ssid is None and touches_ssid:
            problems.append("part of the Wi-Fi name's registers: cannot be checked")
    read_function = 0x03 if function == 0x10 else function
    for password_function, address in password_registers():
        password = registers_at(first, data, address, 1) if password_function == read_function else None
        if password is not None and password != [0]:
            problems.append("the technical menu's password is not zero")
    return problems


def fixture_problems(path: Path) -> list[str]:
    problems = []
    for number, line in enumerate(path.read_text(encoding="utf-8-sig").splitlines(), start=1):
        if not line or line.startswith("#"):
            continue
        try:
            request, answer = (bytes.fromhex(part) for part in line.split())
        except ValueError:
            problems.append(f"{path.relative_to(FOLDER)}:{number}: not a request and an answer in hex")
            continue
        problems += [f"{path.relative_to(FOLDER)}:{number}: {problem}" for problem in exchange_problems(request, answer)]
    return problems


def problems(files: list[Path]) -> list[str]:
    found = []
    for path in files:
        found += text_problems(path)
    for path in sorted(FIXTURES.glob("*.txt")):
        if not path.name.endswith(".expected.txt"):
            found += fixture_problems(path)
    return found


if __name__ == "__main__":
    files = folder_files()
    found = problems(files)
    for problem in found:
        print(problem)
    print(f"{len(files)} files checked: {'no private-looking value' if not found else f'{len(found)} to fix'}")
    sys.exit(1 if found else 0)

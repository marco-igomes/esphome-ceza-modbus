"""Fails when a board file with the status LED (boards/*.yaml with `id: device_status_led`) no longer shows Wi-Fi and
the stove link as docs/wiring.md says.

  - at boot (priority 600), when Wi-Fi drops, and when "Stove connected" changes it runs device_script_show_status;
    when Wi-Fi connects it shows blue for 30 s first, then the state
  - device_script_show_status: blink blue with no Wi-Fi, blink yellow while the stove does not answer, else the
    blink stops and the device file's own script runs; each of the three turns the LED on
  - the 30 s of blue restart on each connect and end at their delay
  - "Stove connected" is a binary sensor of core/bus/ceza-bus.yaml, and the default of
    status_led_when_connected_script is a script of the board file
  - every effect the file starts is "none" or an effect of the LED: ESPHome only logs a name it does not find
Comments are left out before the file is compared.
"""

# Keeps the type hints as text, so `list[str]` also runs on Python 3.9
from __future__ import annotations

import re
import sys
from pathlib import Path

FOLDER = Path(__file__).resolve().parent.parent
BUS_PACKAGE = Path("core") / "bus" / "ceza-bus.yaml"
STATUS_LED = re.compile(r"^    id: device_status_led$", re.MULTILINE)
TRAILING_COMMENT = re.compile(r"\s+#\s.*$")
STOVE_CONNECTED = "device_binary_sensor_stove_connected"
CONNECTED_SCRIPT_DEFAULT = re.compile(r"^  status_led_when_connected_script: (\w+)$", re.MULTILINE)
SCRIPT_ID = re.compile(r"^  - id: (\w+)$", re.MULTILINE)
EFFECT_NAME = re.compile(r'^          name: "([^"]+)"$', re.MULTILINE)
EFFECT_STARTED = re.compile(r'set_effect\("([^"]*)"\)|^\s+effect: "?([^"\n]+?)"?$', re.MULTILINE)
NO_EFFECT = "none"

# Each rule and the lines the file must hold, in this order and with this indent; the line after them is less
# indented than their last, so nothing is added to the block
RULES = {
    "the state is shown at boot": """\
esphome:
  on_boot:
    - priority: 600
      then:
        - script.execute: device_script_show_status""",
    "Wi-Fi connecting shows the 30 s of blue, then the state": """\
wifi:
  on_connect:
    - script.execute: device_script_show_wifi_connected
    - script.wait: device_script_show_wifi_connected
    - script.execute: device_script_show_status""",
    "Wi-Fi dropping ends the 30 s of blue and shows the state": """\
  on_disconnect:
    - script.stop: device_script_show_wifi_connected
    - script.execute: device_script_show_status""",
    "a change of \"Stove connected\" shows the state": f"""\
binary_sensor:
  - id: !extend {STOVE_CONNECTED}
    on_state:
      - script.execute: device_script_show_status""",
    "device_script_show_status shows Wi-Fi first, then the stove link, each turning the LED on": """\
  - id: device_script_show_status
    then:
      - lambda: |-
          const bool is_wifi_connected = wifi::global_wifi_component->is_connected();
          const bool is_showing_wifi_connected = id(device_script_show_wifi_connected).is_running();
          const bool is_stove_connected = ceza_modbus::is_connected();
          if (!is_wifi_connected) {
            id(device_status_led).turn_on().set_effect("Blink blue").perform();
          } else if (!is_showing_wifi_connected) {
            if (!is_stove_connected) {
              id(device_status_led).turn_on().set_effect("Blink yellow").perform();
            } else {
              id(device_status_led).turn_on().set_effect("none").perform();
              id(device_script_show_when_connected).execute();
            }
          }""",
    "the 30 s of blue restart on each connect and end at their delay": """\
  - id: device_script_show_wifi_connected
    mode: restart
    then:
      - light.turn_on:
          id: device_status_led
          brightness: 100%
          red: 0%
          green: 0%
          blue: 100%
          effect: none
      - delay: 30s""",
}


def code_text(text: str) -> str:
    """The file without its comments and blank lines, each line ending in a newline."""
    lines = [TRAILING_COMMENT.sub("", line).rstrip() for line in text.splitlines() if not line.lstrip().startswith("#")]
    return "".join(f"{line}\n" for line in lines if line)


def indent(line: str) -> int:
    return len(line) - len(line.lstrip(" "))


def holds_block(code: str, lines: str) -> bool:
    """True when `code` holds `lines` as whole lines, and the line after them, if any, ends their block."""
    start = f"\n{code}".find(f"\n{lines}\n")
    if start < 0:
        return False
    next_lines = code[start + len(lines) + 1:].splitlines()
    return not next_lines or indent(next_lines[0]) < indent(lines.splitlines()[-1])


def board_problems(relative: Path, text: str, bus_package_text: str) -> list[str]:
    code = code_text(text)
    found = [f"{relative}: {rule}: not as written in check-status-led.py"
             for rule, lines in RULES.items() if not holds_block(code, lines)]
    if not re.search(rf"^    id: {STOVE_CONNECTED}$", bus_package_text, re.MULTILINE):
        found.append(f"{relative}: {STOVE_CONNECTED} is not a sensor of {BUS_PACKAGE}")
    default = CONNECTED_SCRIPT_DEFAULT.findall(code)
    if not default or default[0] not in SCRIPT_ID.findall(code):
        found.append(f"{relative}: the default of status_led_when_connected_script is not a script of the file")
    effects = {name.lower() for name in EFFECT_NAME.findall(code)}
    for called, written in EFFECT_STARTED.findall(code):
        started = called or written
        if started.lower() != NO_EFFECT and started.lower() not in effects:
            found.append(f"{relative}: the effect \"{started}\" is not an effect of the LED")
    return found


def problems(folder: Path = FOLDER) -> list[str]:
    bus_package = folder / BUS_PACKAGE
    if not bus_package.exists():
        sys.exit(f"no {BUS_PACKAGE} found: the check cannot run")
    bus_package_text = bus_package.read_text(encoding="utf-8-sig")
    found = []
    for path in sorted((folder / "boards").glob("*.yaml")):
        text = path.read_text(encoding="utf-8-sig")
        if STATUS_LED.search(text):
            found += board_problems(path.relative_to(folder), text, bus_package_text)
    return found


if __name__ == "__main__":
    found = problems()
    for problem in found:
        print(problem)
    print("status LED: " + ("shows Wi-Fi and the stove link" if not found else f"{len(found)} to fix"))
    sys.exit(1 if found else 0)

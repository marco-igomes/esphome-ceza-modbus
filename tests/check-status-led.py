"""Fails when boards/m5stack-atom-lite.yaml no longer shows Wi-Fi and the stove link on its LED as docs/wiring.md says.

  - the LED is internal: no client sees it or turns it on or off
  - at boot (priority 600), when Wi-Fi drops, and when "Stove connected" changes it runs device_script_show_status;
    when Wi-Fi connects it shows blue for 30 s first, then the state
  - device_script_show_status: blink blue with no Wi-Fi, blink yellow while the stove does not answer, else the
    blink stops and the device file's own script runs; each turns the LED on
  - "Blink blue" and "Blink yellow" each blink their colour, on and off every 250 ms
  - the device file's own script runs only from device_script_show_when_connected, only while Wi-Fi is up, the 30 s
    of blue are over and the stove answers
  - the 30 s of blue restart on each connect and end at their delay
  - "Stove connected" is a binary sensor of core/bus/ceza-bus.yaml, and the default of
    status_led_when_connected_script is the board file's script that turns the LED off
  - every effect the file starts is "none" or an effect of the LED: ESPHome only logs a name it does not find
  - each rule's lines are their whole block, and no other line but the LED's id and the default of
    status_led_when_connected_script names the LED or a script of the rules
Comments are left out before the file is compared. Other board files are not read.
"""

import re
import sys
from pathlib import Path
from typing import Optional

FOLDER = Path(__file__).resolve().parent.parent
BOARD_FILE = Path("boards") / "m5stack-atom-lite.yaml"
BUS_PACKAGE = Path("core") / "bus" / "ceza-bus.yaml"
TRAILING_COMMENT = re.compile(r"\s+#\s.*$")
STATUS_LED_ID = "device_status_led"
STATUS_LED_ID_LINE = f"    id: {STATUS_LED_ID}"
STATUS_LED = re.compile(f"^{STATUS_LED_ID_LINE}$", re.MULTILINE)
INTERNAL_STATUS_LED = re.compile(r"^    id: device_status_led\n    internal: true$", re.MULTILINE)
STOVE_CONNECTED = "device_binary_sensor_stove_connected"
CONNECTED_SCRIPT_DEFAULT = re.compile(r"^  status_led_when_connected_script: (\w+)$", re.MULTILINE)
TURN_OFF_SCRIPT = "device_script_turn_off_status_led"
CONNECTED_SCRIPT_RUN = "${status_led_when_connected_script}"
EFFECT_NAME = re.compile(r'^          name: "([^"]+)"$', re.MULTILINE)
EFFECT_STARTED = re.compile(r'set_effect\("([^"]*)"\)|^\s+effect: "?([^"\n]+?)"?$', re.MULTILINE)
NO_EFFECT = "none"


def strobe(name: str, red: str, green: str, blue: str) -> str:
    """The lines of a strobe effect that shows one colour for 250 ms, then nothing for 250 ms."""
    return f"""\
      - strobe:
          name: "{name}"
          colors:
            - state: true
              brightness: 100%
              red: {red}
              green: {green}
              blue: {blue}
              duration: 250ms
            - state: false
              duration: 250ms"""


# Each rule and the lines the file must hold, in this order and with this indent, as their whole block
RULES = {
    "the state is shown at boot": """\
esphome:
  on_boot:
    - priority: 600
      then:
        - script.execute: device_script_show_status""",
    "Wi-Fi connecting shows the 30 s of blue, then the state; Wi-Fi dropping ends them and shows the state": """\
wifi:
  on_connect:
    - script.execute: device_script_show_wifi_connected
    - script.wait: device_script_show_wifi_connected
    - script.execute: device_script_show_status
  on_disconnect:
    - script.stop: device_script_show_wifi_connected
    - script.execute: device_script_show_status""",
    "\"Blink blue\" blinks blue": strobe("Blink blue", "0%", "0%", "100%"),
    "\"Blink yellow\" blinks yellow": strobe("Blink yellow", "100%", "100%", "0%"),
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
    "the device file's own script runs only while Wi-Fi is up, the 30 s are over and the stove answers": """\
  - id: device_script_show_when_connected
    then:
      - if:
          condition:
            and:
              - wifi.connected:
              - not:
                  script.is_running: device_script_show_wifi_connected
              - lambda: 'return ceza_modbus::is_connected();'
          then:
            - script.execute: ${status_led_when_connected_script}""",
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
    "the default script for the connected state turns the LED off": f"""\
  - id: {TURN_OFF_SCRIPT}
    then:
      - light.turn_off: device_status_led""",
}
# The LED and the scripts the rules hold
HELD_IDS = [STATUS_LED_ID, *re.findall(r"^  - id: (\w+)$", "\n".join(RULES.values()), re.MULTILINE)]


def code_text(text: str) -> str:
    """The file without its comments and blank lines, each line ending in a newline."""
    lines = [TRAILING_COMMENT.sub("", line).rstrip() for line in text.splitlines() if not line.lstrip().startswith("#")]
    return "".join(f"{line}\n" for line in lines if line)


def indent(line: str) -> int:
    return len(line) - len(line.lstrip(" "))


def block_range(code_lines: list[str], lines: str) -> Optional[range]:
    """The numbers of the code lines from the first of `lines` to the end of their block, the lines after them
    indented deeper than their first; None when `code_lines` do not hold `lines` as whole lines."""
    block = lines.splitlines()
    for start in range(len(code_lines) - len(block) + 1):
        if code_lines[start:start + len(block)] == block:
            end = start + len(block)
            while end < len(code_lines) and indent(code_lines[end]) > indent(block[0]):
                end += 1
            return range(start, end)
    return None


def board_problems(code: str, bus_package_text: str) -> list[str]:
    code_lines = code.splitlines()
    found, held_lines = [], set()
    for rule, lines in RULES.items():
        block = block_range(code_lines, lines)
        if block is None or len(block) != len(lines.splitlines()):
            found.append(f"{BOARD_FILE}: {rule}: not as written in check-status-led.py")
        if block is not None:
            held_lines.update(block)
    if not found:
        held_lines.update(number for number, line in enumerate(code_lines)
                          if line == STATUS_LED_ID_LINE or CONNECTED_SCRIPT_DEFAULT.match(line))
        other_lines = "\n".join(line for number, line in enumerate(code_lines) if number not in held_lines)
        found += [f"{BOARD_FILE}: {held_id} is named outside the lines check-status-led.py holds"
                  for held_id in HELD_IDS if re.search(rf"\b{held_id}\b", other_lines)]
    if not INTERNAL_STATUS_LED.search(code):
        found.append(f"{BOARD_FILE}: device_status_led is not followed by internal: true")
    if not re.search(rf"^    id: {STOVE_CONNECTED}$", bus_package_text, re.MULTILINE):
        found.append(f"{BOARD_FILE}: {STOVE_CONNECTED} is not a sensor of {BUS_PACKAGE}")
    if code.count(CONNECTED_SCRIPT_RUN) != 1:
        found.append(f"{BOARD_FILE}: {CONNECTED_SCRIPT_RUN} is run outside device_script_show_when_connected")
    if CONNECTED_SCRIPT_DEFAULT.findall(code) != [TURN_OFF_SCRIPT]:
        found.append(f"{BOARD_FILE}: the default of status_led_when_connected_script is not {TURN_OFF_SCRIPT}")
    effects = {name.lower() for name in EFFECT_NAME.findall(code)}
    for called, written in EFFECT_STARTED.findall(code):
        started = called or written
        if started.lower() != NO_EFFECT and started.lower() not in effects:
            found.append(f"{BOARD_FILE}: the effect \"{started}\" is not an effect of the LED")
    return found


def problems(folder: Path = FOLDER) -> list[str]:
    bus_package = folder / BUS_PACKAGE
    board = folder / BOARD_FILE
    if not bus_package.exists():
        sys.exit(f"no {BUS_PACKAGE} found: the check cannot run")
    if not board.exists():
        sys.exit(f"no {BOARD_FILE} found: the check cannot run")
    code = code_text(board.read_text(encoding="utf-8-sig"))
    if not STATUS_LED.search(code):
        sys.exit(f"no light with id device_status_led in {BOARD_FILE}: the check cannot run")
    return board_problems(code, bus_package.read_text(encoding="utf-8-sig"))


if __name__ == "__main__":
    found = problems()
    for problem in found:
        print(problem)
    print("status LED: " + ("shows Wi-Fi and the stove link" if not found else f"{len(found)} to fix"))
    sys.exit(1 if found else 0)

"""fake_stove: a stove on a UART with no wire, for the integration tests. Not part of the component.

The SimulatedStove of tests/fixtures/simulated-stove.h answers each request the master writes, after the time a
stove takes. It starts with the registers, limits and chrono programs of the fixtures it names, then the settings
of the FAKE_STOVE variable (fake-stove.h lists them). The keys of the stove's line, such as baud_rate, are there
for the hub's check of its UART; they change nothing here. `coverage: true` builds every source file of the
program with clang's source coverage.
"""

from pathlib import Path

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import uart
from esphome.components.const import CONF_DATA_BITS, CONF_PARITY, CONF_STOP_BITS
from esphome.const import CONF_BAUD_RATE, CONF_ID, CONF_RX_BUFFER_SIZE

# The hub needs the uart component; this one stands in for its only UART
AUTO_LOAD = ["uart"]

# tests/fixtures/, which holds simulated-stove.h and the files it loads
FIXTURES_FOLDER = Path(__file__).resolve().parents[3] / "fixtures"

CONF_FIXTURES = "fixtures"
CONF_ANSWER_DELAY = "answer_delay"
CONF_COVERAGE = "coverage"
COVERAGE_FLAGS = ("-fprofile-instr-generate", "-fcoverage-mapping")

fake_stove_ns = cg.global_ns.namespace("fake_stove")
FakeStove = fake_stove_ns.class_("FakeStove", uart.UARTComponent, cg.Component)

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(FakeStove),
        cv.Optional(CONF_FIXTURES, default=["poll-round-off.txt", "limits.txt"]): cv.ensure_list(cv.string_strict),
        # The stove's own delay before it answers, as the test programs' bench takes it
        cv.Optional(CONF_ANSWER_DELAY, default="5ms"): cv.positive_time_period_milliseconds,
        cv.Optional(CONF_COVERAGE, default=False): cv.boolean,
        cv.Optional(CONF_BAUD_RATE, default=19200): cv.positive_int,
        cv.Optional(CONF_DATA_BITS, default=8): cv.positive_int,
        cv.Optional(CONF_PARITY, default="NONE"): cv.string_strict,
        cv.Optional(CONF_STOP_BITS, default=1): cv.positive_int,
        cv.Optional(CONF_RX_BUFFER_SIZE, default=1024): cv.positive_int,
    }
).extend(cv.COMPONENT_SCHEMA)


async def to_code(config):
    cg.add_build_flag(f"-I{FIXTURES_FOLDER}")
    if config[CONF_COVERAGE]:
        for flag in COVERAGE_FLAGS:
            cg.add_build_flag(flag)
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    for name in config[CONF_FIXTURES]:
        cg.add(var.load_fixture(name))
    cg.add(var.set_answer_delay_ms(config[CONF_ANSWER_DELAY].total_milliseconds))

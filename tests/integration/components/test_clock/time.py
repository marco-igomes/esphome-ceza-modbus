"""The time platform of test_clock: `time: - platform: test_clock`."""

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import time as time_
from esphome.const import CONF_ID

test_clock_ns = cg.global_ns.namespace("test_clock")
TestClock = test_clock_ns.class_("TestClock", time_.RealTimeClock)

CONFIG_SCHEMA = time_.TIME_SCHEMA.extend({cv.GenerateID(): cv.declare_id(TestClock)}).extend(cv.COMPONENT_SCHEMA)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    await time_.register_time(var, config)

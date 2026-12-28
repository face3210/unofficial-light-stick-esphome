# SPDX-License-Identifier: MIT
import esphome.codegen as cg
from esphome.components import text_sensor
import esphome.config_validation as cv
from esphome.const import ENTITY_CATEGORY_DIAGNOSTIC

from . import CONF_LIGHT_STICK_ID, LightStickHub

DEPENDENCIES = ["light_stick"]

# The last bytes sent.
CONFIG_SCHEMA = text_sensor.text_sensor_schema(
    icon="mdi:code-braces",
    entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
).extend({cv.GenerateID(CONF_LIGHT_STICK_ID): cv.use_id(LightStickHub)})


async def to_code(config):
    var = await text_sensor.new_text_sensor(config)
    hub = await cg.get_variable(config[CONF_LIGHT_STICK_ID])
    cg.add(hub.set_last_frames_sensor(var))

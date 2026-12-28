# SPDX-License-Identifier: MIT
import esphome.codegen as cg
from esphome.components import light
import esphome.config_validation as cv
from esphome.const import (
    CONF_DEFAULT_TRANSITION_LENGTH,
    CONF_GAMMA_CORRECT,
    CONF_OUTPUT_ID,
)

from . import CONF_LIGHT_STICK_ID, LightStickHub, light_stick_ns

DEPENDENCIES = ["light_stick"]

LightStickLight = light_stick_ns.class_("LightStickLight", light.LightOutput)

CONFIG_SCHEMA = light.RGB_LIGHT_SCHEMA.extend(
    {
        cv.GenerateID(CONF_OUTPUT_ID): cv.declare_id(LightStickLight),
        cv.GenerateID(CONF_LIGHT_STICK_ID): cv.use_id(LightStickHub),
        # The radio is too slow for transitions. Gamma 1.0 sends the color as
        # it was picked.
        cv.Optional(
            CONF_DEFAULT_TRANSITION_LENGTH, default="0s"
        ): cv.positive_time_period_milliseconds,
        cv.Optional(CONF_GAMMA_CORRECT, default=1.0): cv.positive_float,
    }
)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_OUTPUT_ID])
    await light.register_light(var, config)
    hub = await cg.get_variable(config[CONF_LIGHT_STICK_ID])
    cg.add(var.set_hub(hub))

# SPDX-License-Identifier: MIT
import esphome.codegen as cg
from esphome.components import light, remote_base
from esphome.components.esp32 import VARIANT_ESP32S3, get_esp32_variant
from esphome.components.logger import USB_CDC, request_console
from esphome.components.remote_base import CONF_TRANSMITTER_ID
import esphome.config_validation as cv
from esphome.const import (
    CONF_BAUD_RATE,
    CONF_HARDWARE_UART,
    CONF_ID,
    CONF_LOGGER,
    CONF_UART_ID,
)
from esphome.core import CORE
import esphome.final_validate as fv

CODEOWNERS = ["@face3210"]
DEPENDENCIES = ["remote_transmitter"]
AUTO_LOAD = ["light", "remote_base"]

CONF_BIT_TIME = "bit_time"
CONF_CC1101_ID = "cc1101_id"
CONF_CHECKSUM_SEED = "checksum_seed"
CONF_CONSOLE_ID = "console_id"
CONF_LED_ID = "led_id"
CONF_LED_STATUS = "led_status"
CONF_LIGHT_STICK_ID = "light_stick_id"
CONF_REPEATS = "repeats"
CONF_USB_COMMANDS = "usb_commands"

# The longest command, and room for a few more to arrive while the board is busy.
CONSOLE_RX_BUFFER_SIZE = 512

light_stick_ns = cg.esphome_ns.namespace("light_stick")
LightStickHub = light_stick_ns.class_("LightStickHub", cg.Component)
LightStickConsole = light_stick_ns.class_("LightStickConsole", cg.Component)

cc1101_ns = cg.esphome_ns.namespace("cc1101")
CC1101Component = cc1101_ns.class_("CC1101Component", cg.Component)

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(LightStickHub),
        cv.GenerateID(CONF_TRANSMITTER_ID): cv.use_id(
            remote_base.RemoteTransmitterBase
        ),
        cv.Optional(CONF_CC1101_ID): cv.use_id(CC1101Component),
        cv.Optional(CONF_CHECKSUM_SEED, default=0x86): cv.hex_uint8_t,
        cv.Optional(CONF_BIT_TIME, default="250us"): cv.All(
            cv.positive_time_period_microseconds,
            cv.Range(
                min=cv.TimePeriod(microseconds=100),
                max=cv.TimePeriod(microseconds=1000),
            ),
        ),
        cv.Optional(CONF_REPEATS, default=6): cv.int_range(min=1, max=10),
        # A light that shows the color being sent, such as the LED of the board.
        cv.Optional(CONF_LED_ID): cv.use_id(light.LightState),
        cv.Optional(CONF_LED_STATUS, default=True): cv.boolean,
        # Takes text commands on the port the logger uses.
        cv.Optional(CONF_USB_COMMANDS, default=False): cv.All(
            cv.boolean, cv.Any(False, cv.requires_component("logger"))
        ),
        cv.GenerateID(CONF_CONSOLE_ID): cv.declare_id(LightStickConsole),
    }
).extend(cv.COMPONENT_SCHEMA)


def _final_validate(config):
    if not config[CONF_USB_COMMANDS]:
        return
    full_config = fv.full_config.get()
    logger = full_config[CONF_LOGGER]
    if logger[CONF_BAUD_RATE] == 0:
        raise cv.Invalid(
            "usb_commands needs the logger, so its baud_rate cannot be 0",
            path=[CONF_USB_COMMANDS],
        )
    if (
        CORE.is_esp32
        and logger[CONF_HARDWARE_UART] == USB_CDC
        and get_esp32_variant() == VARIANT_ESP32S3
    ):
        raise cv.Invalid(
            "usb_commands does not work with the logger's hardware_uart: USB_CDC",
            path=[CONF_USB_COMMANDS],
        )
    improv = full_config.get("improv_serial")
    if improv is not None and CONF_UART_ID not in improv:
        raise cv.Invalid(
            "usb_commands and improv_serial cannot share the port, remove one of them",
            path=[CONF_USB_COMMANDS],
        )


FINAL_VALIDATE_SCHEMA = _final_validate


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    transmitter = await cg.get_variable(config[CONF_TRANSMITTER_ID])
    cg.add(var.set_transmitter(transmitter))
    if CONF_CC1101_ID in config:
        cg.add_define("USE_LIGHT_STICK_CC1101")
        radio = await cg.get_variable(config[CONF_CC1101_ID])
        cg.add(var.set_radio(radio))
    cg.add(var.set_checksum_seed(config[CONF_CHECKSUM_SEED]))
    cg.add(var.set_bit_time(config[CONF_BIT_TIME].total_microseconds))
    cg.add(var.set_repeats(config[CONF_REPEATS]))
    if CONF_LED_ID in config and config[CONF_LED_STATUS]:
        cg.add(var.set_led(await cg.get_variable(config[CONF_LED_ID])))
    if config[CONF_USB_COMMANDS]:
        cg.add_define("USE_LIGHT_STICK_CONSOLE")
        request_console(CONSOLE_RX_BUFFER_SIZE)
        console = cg.new_Pvariable(config[CONF_CONSOLE_ID])
        await cg.register_component(console, {})
        cg.add(console.set_hub(var))

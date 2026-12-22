"""Compatibility with the Broadlink integration of Home Assistant.

The device answers the Broadlink LAN protocol like an RM4 Pro (with the radio
of bl3361) or an RM4 mini (infrared only), so the original integration can add
it, learn codes with `remote.learn_command` and send them with
`remote.send_command`, next to the ESPHome integration.

    broadlink_compat:
      name: Living room          # optional, shown during discovery
      product_id: 0x6026         # optional, picked from the hardware

The infrared transmitter and receiver are found by themselves when there is one
of each, as on every RM4. The radio is used when the config has a `bl3361`, the
temperature and humidity of the HTS2 cable when it has an `hts2`.
"""

import esphome.codegen as cg
from esphome.components import remote_receiver, remote_transmitter, sensor, socket
import esphome.config_validation as cv
from esphome.const import (
    CONF_HUMIDITY,
    CONF_ID,
    CONF_NAME,
    CONF_PLATFORM,
    CONF_TEMPERATURE,
)
from esphome.core import CORE

CODEOWNERS = ["@seb5594"]
DEPENDENCIES = ["remote_transmitter", "remote_receiver", "wifi"]
AUTO_LOAD = ["socket"]

CONF_PRODUCT_ID = "product_id"
CONF_FIRMWARE_VERSION = "firmware_version"
CONF_TRANSMITTER_ID = "transmitter_id"
CONF_RECEIVER_ID = "receiver_id"
CONF_TEMPERATURE_SENSOR = "temperature_sensor"
CONF_HUMIDITY_SENSOR = "humidity_sensor"

# Product IDs the integration knows (see SUPPORTED_TYPES of broadlink-async).
# The product ID decides which entities the integration creates: radio entities
# only for an RM4 Pro.
PRODUCT_RM4_PRO = 0x6026
PRODUCT_RM4_MINI = 0x610E

broadlink_compat_ns = cg.esphome_ns.namespace("broadlink_compat")
BroadlinkCompat = broadlink_compat_ns.class_("BroadlinkCompat", cg.Component)


def firmware_version(value):
    """A number, or a version like 1.5.1, which becomes 10501.

    The integration shows it as the firmware of the device.
    """
    if isinstance(value, int):
        return cv.int_range(min=0, max=0xFFFF)(value)
    parts = str(value).split(".")
    try:
        major, minor, patch = (int(part) for part in (parts + ["0", "0"])[:3])
    except ValueError as err:
        raise cv.Invalid(f"{value} is neither a number nor a version") from err
    return cv.int_range(min=0, max=0xFFFF)(major * 10000 + minor * 100 + patch)


CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(BroadlinkCompat),
            cv.Optional(CONF_NAME): cv.string_strict,
            cv.Optional(CONF_PRODUCT_ID): cv.hex_int_range(min=1, max=0xFFFF),
            cv.Optional(CONF_FIRMWARE_VERSION, default=0): firmware_version,
            cv.GenerateID(CONF_TRANSMITTER_ID): cv.use_id(
                remote_transmitter.RemoteTransmitterComponent
            ),
            cv.GenerateID(CONF_RECEIVER_ID): cv.use_id(
                remote_receiver.RemoteReceiverComponent
            ),
            # Temperature and humidity for the sensors the integration creates
            # for the HTS2 cable, by default those of the cable. Without any the
            # integration reads 0 and creates none.
            cv.Optional(CONF_TEMPERATURE_SENSOR): cv.use_id(sensor.Sensor),
            cv.Optional(CONF_HUMIDITY_SENSOR): cv.use_id(sensor.Sensor),
        }
    ).extend(cv.COMPONENT_SCHEMA),
    # The socket goes straight to lwIP, as found on the chip of every RM4.
    cv.only_on(["rtl87xx"]),
    socket.consume_sockets(1, "broadlink_compat", socket.SocketType.UDP),
)


def hts2_sensor_id(measurement):
    """The ID of a sensor of the HTS2 cable, None without the cable."""
    for entry in CORE.config.get("sensor", []):
        if entry[CONF_PLATFORM] == "hts2":
            return entry[measurement][CONF_ID]
    return None


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)

    cg.add(var.set_transmitter(await cg.get_variable(config[CONF_TRANSMITTER_ID])))
    cg.add(var.set_receiver(await cg.get_variable(config[CONF_RECEIVER_ID])))

    radio = CORE.config.get("bl3361")
    if radio is not None:
        cg.add_define("USE_BROADLINK_COMPAT_RADIO")
        cg.add(var.set_radio(await cg.get_variable(radio[CONF_ID])))

    product_id = config.get(CONF_PRODUCT_ID)
    if product_id is None:
        product_id = PRODUCT_RM4_PRO if radio is not None else PRODUCT_RM4_MINI
    cg.add(var.set_product_id(product_id))
    cg.add(var.set_firmware_version(config[CONF_FIRMWARE_VERSION]))
    name = config.get(CONF_NAME) or CORE.friendly_name or CORE.name
    cg.add(var.set_device_name(name))

    if temperature := config.get(CONF_TEMPERATURE_SENSOR) or hts2_sensor_id(CONF_TEMPERATURE):
        cg.add(var.set_temperature_sensor(await cg.get_variable(temperature)))
    if humidity := config.get(CONF_HUMIDITY_SENSOR) or hts2_sensor_id(CONF_HUMIDITY):
        cg.add(var.set_humidity_sensor(await cg.get_variable(humidity)))

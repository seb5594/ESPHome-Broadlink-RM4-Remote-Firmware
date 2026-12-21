import esphome.codegen as cg
import esphome.config_validation as cv
from esphome import pins
from esphome.components import sensor
from esphome.const import (
    CONF_ID, CONF_SDA, CONF_SCL, CONF_TEMPERATURE, CONF_HUMIDITY,
    CONF_NUMBER, CONF_INVERTED, UNIT_CELSIUS, UNIT_PERCENT,
    DEVICE_CLASS_TEMPERATURE, DEVICE_CLASS_HUMIDITY, STATE_CLASS_MEASUREMENT,
)

hts2_ns = cg.esphome_ns.namespace("hts2")
HTS2 = hts2_ns.class_("HTS2", cg.PollingComponent)


def validate_bus(config):
    sda, scl = config[CONF_SDA], config[CONF_SCL]
    if sda[CONF_NUMBER] == scl[CONF_NUMBER]:
        raise cv.Invalid("SDA and SCL must be different pins")
    if sda.get(CONF_INVERTED, False) or scl.get(CONF_INVERTED, False):
        raise cv.Invalid("HTS2 GPIOs must not be inverted")
    return config


CONFIG_SCHEMA = cv.All(
    cv.Schema({
        cv.GenerateID(): cv.declare_id(HTS2),
        cv.Required(CONF_SDA): pins.internal_gpio_input_pin_schema,
        cv.Required(CONF_SCL): pins.internal_gpio_input_pin_schema,
        cv.Required(CONF_TEMPERATURE): sensor.sensor_schema(
            unit_of_measurement=UNIT_CELSIUS,
            accuracy_decimals=1,
            device_class=DEVICE_CLASS_TEMPERATURE,
            state_class=STATE_CLASS_MEASUREMENT,
        ),
        cv.Required(CONF_HUMIDITY): sensor.sensor_schema(
            unit_of_measurement=UNIT_PERCENT,
            accuracy_decimals=1,
            device_class=DEVICE_CLASS_HUMIDITY,
            state_class=STATE_CLASS_MEASUREMENT,
        ),
    }).extend(cv.polling_component_schema("60s")),
    cv.only_on(["rtl87xx"]),
    validate_bus,
)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    cg.add(var.set_sda(await cg.gpio_pin_expression(config[CONF_SDA])))
    cg.add(var.set_scl(await cg.gpio_pin_expression(config[CONF_SCL])))
    cg.add(var.set_temperature(await sensor.new_sensor(config[CONF_TEMPERATURE])))
    cg.add(var.set_humidity(await sensor.new_sensor(config[CONF_HUMIDITY])))

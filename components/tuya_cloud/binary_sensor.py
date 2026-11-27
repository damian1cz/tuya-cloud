import esphome.codegen as cg
from esphome.components import binary_sensor
import esphome.config_validation as cv
from esphome.const import CONF_TYPE, DEVICE_CLASS_CONNECTIVITY, ENTITY_CATEGORY_DIAGNOSTIC

from . import CONF_TUYA_CLOUD_ID, TuyaCloud

DEPENDENCIES = ["tuya_cloud"]

TYPES = ["connected", "activated"]

CONFIG_SCHEMA = binary_sensor.binary_sensor_schema(
    device_class=DEVICE_CLASS_CONNECTIVITY,
    entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
).extend(
    {
        cv.GenerateID(CONF_TUYA_CLOUD_ID): cv.use_id(TuyaCloud),
        cv.Required(CONF_TYPE): cv.one_of(*TYPES, lower=True),
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_TUYA_CLOUD_ID])
    sensor = await binary_sensor.new_binary_sensor(config)
    cg.add(getattr(hub, f"set_{config[CONF_TYPE]}_binary_sensor")(sensor))

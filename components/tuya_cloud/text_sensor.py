import esphome.codegen as cg
from esphome.components import text_sensor
import esphome.config_validation as cv
from esphome.const import CONF_TYPE, ENTITY_CATEGORY_DIAGNOSTIC

from . import CONF_TUYA_CLOUD_ID, TuyaCloud

DEPENDENCIES = ["tuya_cloud"]

TYPES = ["bind_url", "device_id", "status"]

CONFIG_SCHEMA = text_sensor.text_sensor_schema(
    entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
).extend(
    {
        cv.GenerateID(CONF_TUYA_CLOUD_ID): cv.use_id(TuyaCloud),
        cv.Required(CONF_TYPE): cv.one_of(*TYPES, lower=True),
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_TUYA_CLOUD_ID])
    sensor = await text_sensor.new_text_sensor(config)
    cg.add(getattr(hub, f"set_{config[CONF_TYPE]}_text_sensor")(sensor))

"""ESPHome external component: Tuya cloud device via TuyaOpen-Core."""

import logging
import re

from esphome import automation
import esphome.codegen as cg
from esphome.components import (
    binary_sensor,
    esp32,
    number,
    select,
    sensor,
    switch,
    text_sensor,
)
import esphome.config_validation as cv
from esphome.const import (
    CONF_ID,
    CONF_LOG_LEVEL,
    CONF_OTA,
    CONF_REF,
    CONF_SOURCE,
    CONF_TRIGGER_ID,
    CONF_TYPE,
    CONF_URL,
    CONF_VALUE,
)
from esphome.core import CORE, Lambda
import esphome.final_validate as fv

_LOGGER = logging.getLogger(__name__)

CODEOWNERS = []
DEPENDENCIES = ["esp32", "wifi"]
MULTI_CONF = False

CONF_TUYA_CLOUD_ID = "tuya_cloud_id"
CONF_PRODUCT_ID = "product_id"
CONF_UUID = "uuid"
CONF_AUTH_KEY = "auth_key"
CONF_SOFTWARE_VERSION = "software_version"
CONF_ON_CONNECTED = "on_connected"
CONF_ON_DISCONNECTED = "on_disconnected"
CONF_ON_BIND_START = "on_bind_start"
CONF_ON_ACTIVATED = "on_activated"
CONF_ON_RESET = "on_reset"
CONF_ON_DATAPOINT = "on_datapoint"
CONF_DATAPOINTS = "datapoints"
CONF_DP_ID = "dp_id"
CONF_MULTIPLY = "multiply"

DEFAULT_SOURCE_URL = "https://github.com/tuya/TuyaOpen-Core"
DEFAULT_SOURCE_REF = "2c3a408e05883e07ca81ba59e5701a2a6eeaa218"
DEFAULT_SOFTWARE_VERSION = "1.0.0"

tuya_cloud_ns = cg.esphome_ns.namespace("tuya_cloud")
TuyaCloud = tuya_cloud_ns.class_("TuyaCloud", cg.Component)

ConnectedTrigger = tuya_cloud_ns.class_("ConnectedTrigger", automation.Trigger.template())
DisconnectedTrigger = tuya_cloud_ns.class_("DisconnectedTrigger", automation.Trigger.template())
ResetTrigger = tuya_cloud_ns.class_("ResetTrigger", automation.Trigger.template())
BindStartTrigger = tuya_cloud_ns.class_(
    "BindStartTrigger", automation.Trigger.template(cg.std_string)
)
ActivatedTrigger = tuya_cloud_ns.class_(
    "ActivatedTrigger", automation.Trigger.template(cg.std_string)
)
UnbindAction = tuya_cloud_ns.class_("UnbindAction", automation.Action)
IsConnectedCondition = tuya_cloud_ns.class_("IsConnectedCondition", automation.Condition)

DpType = tuya_cloud_ns.enum("DpType", is_class=True)
DatapointTrigger = tuya_cloud_ns.class_("DatapointTrigger", automation.Trigger.template())
ReportAction = tuya_cloud_ns.class_("ReportAction", automation.Action)

# on_datapoint / tuya_cloud.report type -> (DpType, C++ type of x / value, static value validator)
DP_AUTOMATION_TYPES = {
    "bool": (DpType.BOOL, cg.bool_, cv.boolean),
    "int": (DpType.VALUE, cg.int32, cv.int_range(min=-(2**31), max=2**31 - 1)),
    "enum": (DpType.ENUM, cg.uint32, cv.uint32_t),
    "bitmap": (DpType.BITMAP, cg.uint32, cv.uint32_t),
    "string": (DpType.STRING, cg.std_string, cv.string),
    "raw": (DpType.RAW, cg.std_vector.template(cg.uint8), cv.ensure_list(cv.hex_uint8_t)),
}

DatapointLink = tuya_cloud_ns.class_("DatapointLink")

# datapoints key -> (entity class, link class, takes multiply)
DATAPOINT_LINKS = {
    "switch": (switch.Switch, tuya_cloud_ns.class_("SwitchLink", DatapointLink), False),
    "binary_sensor": (
        binary_sensor.BinarySensor,
        tuya_cloud_ns.class_("BinarySensorLink", DatapointLink),
        False,
    ),
    "sensor": (sensor.Sensor, tuya_cloud_ns.class_("SensorLink", DatapointLink), True),
    "number": (number.Number, tuya_cloud_ns.class_("NumberLink", DatapointLink), True),
    "select": (select.Select, tuya_cloud_ns.class_("SelectLink", DatapointLink), False),
    "text_sensor": (
        text_sensor.TextSensor,
        tuya_cloud_ns.class_("TextSensorLink", DatapointLink),
        False,
    ),
}

# key -> (trigger class, trigger argument list)
LIFECYCLE_TRIGGERS = {
    CONF_ON_CONNECTED: (ConnectedTrigger, []),
    CONF_ON_DISCONNECTED: (DisconnectedTrigger, []),
    CONF_ON_RESET: (ResetTrigger, []),
    CONF_ON_BIND_START: (BindStartTrigger, [(cg.std_string, "x")]),
    CONF_ON_ACTIVATED: (ActivatedTrigger, [(cg.std_string, "x")]),
}

# ESPHome-style names -> CORE_LOG_LEVEL_E (ERR=0, WARN=1, NOTICE=2, INFO=3, DEBUG=4, TRACE=5); 0xFF = off.
SDK_LOG_LEVELS = {
    "NONE": 0xFF,
    "ERROR": 0,
    "WARN": 1,
    "INFO": 3,
    "DEBUG": 4,
    "VERBOSE": 5,
}

_VERSION_RE = re.compile(r"^\d+\.\d+\.\d+$")
_PRODUCT_ID_RE = re.compile(r"^[A-Za-z0-9]{1,16}$")


def _product_id(value):
    value = cv.string_strict(value)
    if not _PRODUCT_ID_RE.match(value):
        raise cv.Invalid("product_id must be 1-16 letters or digits")
    return value


def _uuid(value):
    value = cv.string_strict(value)
    if not 1 <= len(value) <= 25 or any(c.isspace() for c in value):
        raise cv.Invalid("uuid must be 1-25 characters without spaces")
    return value


def _auth_key(value):
    value = cv.string_strict(value)
    if len(value) != 32:
        raise cv.Invalid(f"auth_key must be exactly 32 characters (got {len(value)})")
    return value


def is_valid_software_version(value: str) -> bool:
    return bool(_VERSION_RE.match(value)) and len(value) <= 10


def _software_version(value):
    value = cv.string_strict(value)
    if not is_valid_software_version(value):
        raise cv.Invalid("software_version must look like 1.2.3 (digits, max 10 characters)")
    return value


def _require_esp_idf(config):
    if CORE.target_framework != "esp-idf":
        raise cv.Invalid(
            "tuya_cloud requires the esp-idf framework (esp32: framework: type: esp-idf)"
        )
    version = esp32.idf_version()
    if version >= cv.Version(6, 0, 0):
        raise cv.Invalid(
            f"tuya_cloud needs ESP-IDF 5.x (TuyaOpen-Core uses the mbedtls 3 API), got {version}; "
            "set esp32: framework: version: 5.5.6"
        )
    return config


def _validate_multiply(conf):
    takes_multiply = [key for key, (_, _, multiply) in DATAPOINT_LINKS.items() if multiply]
    if CONF_MULTIPLY in conf and not any(key in conf for key in takes_multiply):
        raise cv.Invalid("multiply is only valid for sensor and number")
    return conf


DATAPOINT_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.Required(CONF_DP_ID): cv.int_range(min=1, max=255),
            cv.Optional(CONF_MULTIPLY): cv.All(
                cv.float_, cv.Range(min=0, min_included=False)
            ),
            **{
                cv.Optional(key): cv.use_id(entity_class)
                for key, (entity_class, _, _) in DATAPOINT_LINKS.items()
            },
        }
    ),
    cv.has_exactly_one_key(*DATAPOINT_LINKS),
    _validate_multiply,
)


def _unique_dp_ids(datapoints):
    seen = set()
    for conf in datapoints:
        dp_id = conf[CONF_DP_ID]
        if dp_id in seen:
            raise cv.Invalid(f"dp_id {dp_id} is used more than once in datapoints")
        seen.add(dp_id)
    return datapoints


SOURCE_SCHEMA = cv.Schema(
    {
        cv.Optional(CONF_URL, default=DEFAULT_SOURCE_URL): cv.url,
        cv.Optional(CONF_REF, default=DEFAULT_SOURCE_REF): cv.string_strict,
    }
)

CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(TuyaCloud),
            cv.Required(CONF_PRODUCT_ID): _product_id,
            cv.Required(CONF_UUID): _uuid,
            cv.Required(CONF_AUTH_KEY): _auth_key,
            cv.Optional(CONF_SOFTWARE_VERSION): _software_version,
            cv.Optional(CONF_OTA, default=True): cv.boolean,
            cv.Optional(CONF_LOG_LEVEL, default="INFO"): cv.enum(SDK_LOG_LEVELS, upper=True),
            cv.Optional(CONF_SOURCE, default={}): SOURCE_SCHEMA,
            cv.Optional(CONF_DATAPOINTS, default=[]): cv.All(
                cv.ensure_list(DATAPOINT_SCHEMA), _unique_dp_ids
            ),
            cv.Optional(CONF_ON_DATAPOINT): automation.validate_automation(
                {
                    cv.GenerateID(CONF_TRIGGER_ID): cv.declare_id(DatapointTrigger),
                    cv.Required(CONF_DP_ID): cv.int_range(min=1, max=255),
                    cv.Required(CONF_TYPE): cv.one_of(*DP_AUTOMATION_TYPES, lower=True),
                }
            ),
            **{
                cv.Optional(key): automation.validate_automation(
                    {cv.GenerateID(CONF_TRIGGER_ID): cv.declare_id(trigger_class)}
                )
                for key, (trigger_class, _) in LIFECYCLE_TRIGGERS.items()
            },
        }
    ).extend(cv.COMPONENT_SCHEMA),
    _require_esp_idf,
)


def _final_validate(config):
    full_config = fv.full_config.get()
    if config[CONF_OTA] and CONF_OTA not in full_config:
        raise cv.Invalid(
            "tuya_cloud with ota: true requires an 'ota:' block "
            "(e.g. ota: [{platform: esphome}]), or set tuya_cloud: ota: false"
        )
    return config


FINAL_VALIDATE_SCHEMA = _final_validate


def _software_version_for(config) -> str:
    if CONF_SOFTWARE_VERSION in config:
        return config[CONF_SOFTWARE_VERSION]
    project = CORE.config.get("esphome", {}).get("project", {})
    version = project.get("version")
    if version and is_valid_software_version(str(version)):
        return str(version)
    if version:
        _LOGGER.warning(
            "esphome project.version %r is not x.y.z (max 10 chars); tuya_cloud reports %s",
            version,
            DEFAULT_SOFTWARE_VERSION,
        )
    return DEFAULT_SOFTWARE_VERSION


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)

    cg.add(var.set_product_id(config[CONF_PRODUCT_ID]))
    cg.add(var.set_uuid(config[CONF_UUID]))
    cg.add(var.set_auth_key(config[CONF_AUTH_KEY]))
    cg.add(var.set_software_version(_software_version_for(config)))
    cg.add(var.set_ota_enabled(config[CONF_OTA]))
    cg.add(var.set_sdk_log_level(config[CONF_LOG_LEVEL]))

    for conf in config[CONF_DATAPOINTS]:
        key = next(key for key in DATAPOINT_LINKS if key in conf)
        _, link_class, takes_multiply = DATAPOINT_LINKS[key]
        entity = await cg.get_variable(conf[key])
        link_args = [conf[CONF_DP_ID], entity]
        if takes_multiply:
            link_args.append(conf.get(CONF_MULTIPLY, 1.0))
        cg.add(var.add_datapoint_link(link_class.new(*link_args)))

    for conf in config.get(CONF_ON_DATAPOINT, []):
        dp_type, ctype, _ = DP_AUTOMATION_TYPES[conf[CONF_TYPE]]
        trigger = cg.new_Pvariable(
            conf[CONF_TRIGGER_ID], cg.TemplateArguments(ctype), var, conf[CONF_DP_ID], dp_type
        )
        await automation.build_automation(trigger, [(ctype, "x")], conf)

    for key, (_, args) in LIFECYCLE_TRIGGERS.items():
        for conf in config.get(key, []):
            trigger = cg.new_Pvariable(conf[CONF_TRIGGER_ID], var)
            await automation.build_automation(trigger, args, conf)

    from .sdk import add_sdk

    await add_sdk(config)


HUB_ID_SCHEMA = automation.maybe_simple_id({cv.GenerateID(): cv.use_id(TuyaCloud)})


@automation.register_action("tuya_cloud.unbind", UnbindAction, HUB_ID_SCHEMA, synchronous=True)
async def unbind_action_to_code(config, action_id, template_arg, args):
    var = cg.new_Pvariable(action_id, template_arg)
    await cg.register_parented(var, config[CONF_ID])
    return var


def _validate_report_value(conf):
    if not isinstance(conf[CONF_VALUE], Lambda):
        conf[CONF_VALUE] = DP_AUTOMATION_TYPES[conf[CONF_TYPE]][2](conf[CONF_VALUE])
    return conf


REPORT_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(): cv.use_id(TuyaCloud),
            cv.Required(CONF_DP_ID): cv.int_range(min=1, max=255),
            cv.Required(CONF_TYPE): cv.one_of(*DP_AUTOMATION_TYPES, lower=True),
            cv.Required(CONF_VALUE): cv.templatable(cv.valid),
        }
    ),
    _validate_report_value,
)


@automation.register_action("tuya_cloud.report", ReportAction, REPORT_SCHEMA, synchronous=True)
async def report_action_to_code(config, action_id, template_arg, args):
    hub = await cg.get_variable(config[CONF_ID])
    dp_type, ctype, _ = DP_AUTOMATION_TYPES[config[CONF_TYPE]]
    var = cg.new_Pvariable(
        action_id, cg.TemplateArguments(ctype, *template_arg), hub, config[CONF_DP_ID], dp_type
    )
    to_exp = None
    if config[CONF_TYPE] == "raw":
        to_exp = lambda data: cg.RawExpression(  # noqa: E731
            f"std::vector<uint8_t>{{{', '.join(str(b) for b in data)}}}"
        )
    value = await cg.templatable(config[CONF_VALUE], args, ctype, to_exp=to_exp)
    cg.add(var.set_value(value))
    return var


@automation.register_condition("tuya_cloud.is_connected", IsConnectedCondition, HUB_ID_SCHEMA)
async def is_connected_condition_to_code(config, condition_id, template_arg, args):
    var = cg.new_Pvariable(condition_id, template_arg)
    await cg.register_parented(var, config[CONF_ID])
    return var

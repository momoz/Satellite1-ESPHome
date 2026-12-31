"""Test builds only: records every internal-memory allocation of the start-up, for scripts/heap-trace."""
import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components.esp32 import add_idf_sdkconfig_option
from esphome.components.olsen_wake_capture import OlsenWakeCapture
from esphome.const import CONF_ID

DEPENDENCIES = ["olsen_wake_capture", "psram"]
CONF_WAKE_CAPTURE = "wake_capture"
CONF_RECORDS = "records"

OlsenHeapTrace = cg.esphome_ns.namespace("olsen_heap_trace").class_("OlsenHeapTrace", cg.Component)

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(OlsenHeapTrace),
        cv.Required(CONF_WAKE_CAPTURE): cv.use_id(OlsenWakeCapture),
        cv.Optional(CONF_RECORDS, default=12000): cv.int_range(min=1000, max=14000),
    }
).extend(cv.COMPONENT_SCHEMA)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    add_idf_sdkconfig_option("CONFIG_HEAP_USE_HOOKS", True)
    cg.add(var.set_wake_capture(await cg.get_variable(config[CONF_WAKE_CAPTURE])))
    cg.add(var.set_records(config[CONF_RECORDS]))

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import logger, sensor, text_sensor
from esphome.components.loopback.speaker import LoopbackSpeaker
from esphome.components.olsen_wake_capture import OlsenWakeCapture
from esphome.const import CONF_ID

CODEOWNERS = ["@momoz"]
DEPENDENCIES = ["logger", "olsen_wake_capture"]

CONF_WAKE_CAPTURE = "wake_capture"
CONF_LOOPBACK = "loopback"
CONF_SIZE = "size"
CONF_PROBLEMS_SENSOR = "problems_sensor"
CONF_LAST_PROBLEM_SENSOR = "last_problem_sensor"

OlsenDiag = cg.esphome_ns.namespace("olsen_diag").class_("OlsenDiag", cg.Component)

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(OlsenDiag),
        cv.Required(CONF_WAKE_CAPTURE): cv.use_id(OlsenWakeCapture),
        cv.Required(CONF_LOOPBACK): cv.use_id(LoopbackSpeaker),
        cv.Optional(CONF_SIZE, default=262144): cv.int_range(min=16384, max=1048576),
        cv.Required(CONF_PROBLEMS_SENSOR): cv.use_id(sensor.Sensor),
        cv.Required(CONF_LAST_PROBLEM_SENSOR): cv.use_id(text_sensor.TextSensor),
    }
).extend(cv.COMPONENT_SCHEMA)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    logger.request_log_listener()
    cg.add(var.set_wake_capture(await cg.get_variable(config[CONF_WAKE_CAPTURE])))
    cg.add(var.set_loopback(await cg.get_variable(config[CONF_LOOPBACK])))
    cg.add(var.set_size(config[CONF_SIZE]))
    cg.add(var.set_problems_sensor(await cg.get_variable(config[CONF_PROBLEMS_SENSOR])))
    cg.add(var.set_last_problem_sensor(await cg.get_variable(config[CONF_LAST_PROBLEM_SENSOR])))

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import microphone, number, sensor, socket, switch, text, text_sensor
from esphome.components import select as select_comp
from esphome.const import CONF_ID
from esphome.components.esp32 import include_builtin_idf_component

CODEOWNERS = ["@momoz"]
DEPENDENCIES = ["microphone", "network"]

CONF_MICROPHONE = "microphone"
CONF_ROOM = "room"
CONF_ROOMS_BY_MAC = "rooms_by_mac"
CONF_DEFAULT_WORD = "default_word"
CONF_WEB_PORT = "web_port"
CONF_CLIP_DURATION = "clip_duration"
CONF_POST_ROLL = "post_roll"
CONF_RING_DURATION = "ring_duration"
CONF_MAX_CLIPS = "max_clips"
CONF_TRAINING_SWITCH = "training_switch"
CONF_SPEAKER_SELECT = "speaker_select"
CONF_TRAINER_URL_TEXT = "trainer_url_text"
CONF_TRAINER_TOKEN_TEXT = "trainer_token_text"
CONF_AUTO_OFF_NUMBER = "auto_off_number"
CONF_CLIP_COUNT_SENSOR = "clip_count_sensor"
CONF_STATUS_SENSOR = "status_sensor"
CONF_SESSION_SENSOR = "session_sensor"
CONF_CLIPS_SENT_SENSOR = "clips_sent_sensor"
CONF_DEFAULT_TRAINER_URL = "default_trainer_url"
CONF_FALLBACK_TRAINER_URL = "fallback_trainer_url"

olsen_ns = cg.esphome_ns.namespace("olsen_wake_capture")
OlsenWakeCapture = olsen_ns.class_("OlsenWakeCapture", cg.Component)


def _consume(config):
    # httpd listener + a few clients, plus the upload client
    socket.consume_sockets(5, "olsen_wake_capture")(config)
    return config


CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(OlsenWakeCapture),
            cv.Required(CONF_MICROPHONE): microphone.microphone_source_schema(),
            cv.Optional(CONF_ROOM, default="office"): cv.string,
            # One image for every Sat1: last 6 hex digits of the MAC -> room tag. Falls back to `room`.
            cv.Optional(CONF_ROOMS_BY_MAC, default={}): cv.Schema({cv.string: cv.string}),
            cv.Optional(CONF_DEFAULT_WORD, default="Hey Jarvis"): cv.string,
            cv.Optional(CONF_WEB_PORT, default=8088): cv.port,
            cv.Optional(CONF_CLIP_DURATION, default="3000ms"): cv.positive_time_period_milliseconds,
            cv.Optional(CONF_POST_ROLL, default="400ms"): cv.positive_time_period_milliseconds,
            cv.Optional(CONF_RING_DURATION, default="6000ms"): cv.positive_time_period_milliseconds,
            cv.Optional(CONF_MAX_CLIPS, default=6): cv.int_range(1, 8),
            cv.Optional(CONF_TRAINING_SWITCH): cv.use_id(switch.Switch),
            cv.Optional(CONF_SPEAKER_SELECT): cv.use_id(select_comp.Select),
            cv.Optional(CONF_TRAINER_URL_TEXT): cv.use_id(text.Text),
            cv.Optional(CONF_TRAINER_TOKEN_TEXT): cv.use_id(text.Text),
            # Hours after which Training Mode turns itself off (0 = never).
            cv.Optional(CONF_AUTO_OFF_NUMBER): cv.use_id(number.Number),
            cv.Optional(CONF_CLIP_COUNT_SENSOR): cv.use_id(sensor.Sensor),
            cv.Optional(CONF_STATUS_SENSOR): cv.use_id(text_sensor.TextSensor),
            # What the trainer's recording session for this device is doing ("None" when there is none).
            cv.Optional(CONF_SESSION_SENSOR): cv.use_id(text_sensor.TextSensor),
            cv.Optional(CONF_CLIPS_SENT_SENSOR): cv.use_id(sensor.Sensor),
            cv.Optional(CONF_DEFAULT_TRAINER_URL, default=""): cv.string,
            cv.Optional(CONF_FALLBACK_TRAINER_URL, default=""): cv.string,
        }
    ).extend(cv.COMPONENT_SCHEMA),
    _consume,
)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)

    include_builtin_idf_component("esp_http_server")
    include_builtin_idf_component("esp_http_client")

    mic_source = await microphone.microphone_source_to_code(config[CONF_MICROPHONE], passive=True)
    cg.add(var.set_microphone_source(mic_source))

    cg.add(var.set_room(config[CONF_ROOM]))
    for mac, room in config[CONF_ROOMS_BY_MAC].items():
        cg.add(var.add_room_for_mac(mac.lower(), room))
    cg.add(var.set_default_word(config[CONF_DEFAULT_WORD]))
    cg.add(var.set_web_port(config[CONF_WEB_PORT]))
    cg.add(var.set_clip_ms(config[CONF_CLIP_DURATION].total_milliseconds))
    cg.add(var.set_post_roll_ms(config[CONF_POST_ROLL].total_milliseconds))
    cg.add(var.set_ring_ms(config[CONF_RING_DURATION].total_milliseconds))
    cg.add(var.set_max_clips(config[CONF_MAX_CLIPS]))

    if CONF_TRAINING_SWITCH in config:
        cg.add(var.set_training_switch(await cg.get_variable(config[CONF_TRAINING_SWITCH])))
    if CONF_SPEAKER_SELECT in config:
        cg.add(var.set_speaker_select(await cg.get_variable(config[CONF_SPEAKER_SELECT])))
    if CONF_TRAINER_URL_TEXT in config:
        cg.add(var.set_url_text(await cg.get_variable(config[CONF_TRAINER_URL_TEXT])))
    if CONF_TRAINER_TOKEN_TEXT in config:
        cg.add(var.set_token_text(await cg.get_variable(config[CONF_TRAINER_TOKEN_TEXT])))
    if CONF_AUTO_OFF_NUMBER in config:
        cg.add(var.set_auto_off_number(await cg.get_variable(config[CONF_AUTO_OFF_NUMBER])))
    if CONF_CLIP_COUNT_SENSOR in config:
        cg.add(var.set_clip_count_sensor(await cg.get_variable(config[CONF_CLIP_COUNT_SENSOR])))
    if CONF_STATUS_SENSOR in config:
        cg.add(var.set_status_sensor(await cg.get_variable(config[CONF_STATUS_SENSOR])))
    if CONF_SESSION_SENSOR in config:
        cg.add(var.set_session_sensor(await cg.get_variable(config[CONF_SESSION_SENSOR])))
    if CONF_CLIPS_SENT_SENSOR in config:
        cg.add(var.set_clips_sent_sensor(await cg.get_variable(config[CONF_CLIPS_SENT_SENSOR])))
    cg.add(var.set_default_trainer_url(config[CONF_DEFAULT_TRAINER_URL]))
    cg.add(var.set_fallback_trainer_url(config[CONF_FALLBACK_TRAINER_URL]))

import gzip
from pathlib import Path

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import binary_sensor, button, mdns, sensor, socket, switch, uart
from esphome.components import text_sensor as esphome_text_sensor  # OLSEN: avoid the local text_sensor.py platform
from esphome.components.esp32 import add_idf_component, include_builtin_idf_component
from esphome.const import CONF_ESPHOME, CONF_ID, Framework
from esphome.core.entity_helpers import (
    register_device_class,
    register_icon,
    register_unit_of_measurement,
)
from esphome.core import CORE, HexInt
import esphome.final_validate as fv

CODEOWNERS = ["@FutureProofHomes"]
DEPENDENCIES = ["network","uart"]
MULTI_CONF = False


def _consume_sockets(config):
    """Register socket needs for this component."""
    # Example: 1 web-server
    socket.consume_sockets(1, "satellite1_radar")(config)
    return config


# OLSEN: runtime entity headroom removed; radar entities are now created by code generation below.
CONF_LD2410_HTML_ID = "ld2410_html_id"
CONF_LD2450_HTML_ID = "ld2450_html_id"
CONF_SATELLITE1_RADAR_ID = "satellite1_radar_id"

satellite1_radar_ns = cg.esphome_ns.namespace("satellite1_radar")
# OLSEN: custom button/switch classes (press_action / write_state implemented in radar_entities)
Satellite1RadarButton = satellite1_radar_ns.class_("Satellite1RadarButton", button.Button, cg.Component)
Satellite1RadarTunerSwitch = satellite1_radar_ns.class_(
    "Satellite1RadarTunerSwitch", switch.Switch, cg.Component
)
Satellite1Radar = satellite1_radar_ns.class_(
    "Satellite1Radar", cg.Component, uart.UARTDevice
)

CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(Satellite1Radar),
            cv.GenerateID(CONF_LD2410_HTML_ID): cv.declare_id(cg.uint8),
            cv.GenerateID(CONF_LD2450_HTML_ID): cv.declare_id(cg.uint8),
        }
    )
    .extend(cv.COMPONENT_SCHEMA)
    .extend(uart.UART_DEVICE_SCHEMA),
    cv.only_with_framework(Framework.ESP_IDF),
    _consume_sockets,
)

def _final_validate(config):
    full_config = fv.full_config.get()[CONF_ESPHOME]
    if "web_server" not in full_config:
        mdns.COMPONENTS_WITH_MDNS_SERVICES = (
            *mdns.COMPONENTS_WITH_MDNS_SERVICES,
            "satellite1_radar",
        )
    return config

FINAL_VALIDATE_SCHEMA = _final_validate

async def to_code(config):
    include_builtin_idf_component("json")
    include_builtin_idf_component("esp_http_server")
    # OLSEN: ESP-IDF 6.x (ESPHome 2026.12) removed the built-in "json" component;
    # cJSON now ships as the managed component espressif/cjson (IDF 6.0 migration guide).
    add_idf_component(name="espressif/cjson", ref="1.7.19")
    device_class_indices = {
        "distance": register_device_class("distance"),
        "illuminance": register_device_class("illuminance"),
        "occupancy": register_device_class("occupancy"),
        "motion": register_device_class("motion"),
    }
    unit_indices = {
        "centimeter": register_unit_of_measurement("cm"),
        "percent": register_unit_of_measurement("%"),
    }
    icon_indices = {
        "radar": register_icon("mdi:radar"),
        "chip": register_icon("mdi:chip"),
        "signal": register_icon("mdi:signal"),
        "motion_sensor": register_icon("mdi:motion-sensor"),
        "account_multiple": register_icon("mdi:account-multiple"),
        "account": register_icon("mdi:account"),
        "account_arrow_right": register_icon("mdi:account-arrow-right"),
        "tune_vertical": register_icon("mdi:tune-vertical"),
        "factory": register_icon("mdi:factory"),
        "restart": register_icon("mdi:restart"),
        "database_refresh": register_icon("mdi:database-refresh"),
    }

    if any(device_class_indices.values()):
        cg.add_define("USE_ENTITY_DEVICE_CLASS")
    if any(unit_indices.values()):
        cg.add_define("USE_ENTITY_UNIT_OF_MEASUREMENT")
    if any(icon_indices.values()):
        cg.add_define("USE_ENTITY_ICON")

    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    await uart.register_uart_device(var, config)

    # Expose lightweight tuner HTTP endpoint to Home Assistant device info
    # so HA can show the Web UI link without enabling full web_server component.
    cg.add_define("USE_WEBSERVER")
    cg.add_define("USE_WEBSERVER_PORT", 80)

    cg.add(
        var.set_device_class_indices(
            device_class_indices["distance"],
            device_class_indices["illuminance"],
            device_class_indices["occupancy"],
            device_class_indices["motion"],
        )
    )
    cg.add(var.set_unit_indices(unit_indices["centimeter"], unit_indices["percent"]))
    cg.add(
        var.set_icon_indices(
            icon_indices["radar"],
            icon_indices["chip"],
            icon_indices["signal"],
            icon_indices["motion_sensor"],
            icon_indices["account_multiple"],
            icon_indices["account"],
            icon_indices["account_arrow_right"],
            icon_indices["tune_vertical"],
            icon_indices["factory"],
            icon_indices["restart"],
            icon_indices["database_refresh"],
        )
    )

    base_dir = Path(__file__).parent
    ld2410_path = base_dir / "tuner_ui" / "radar_tuner_ld2410.html"
    ld2450_path = base_dir / "tuner_ui" / "radar_tuner_ld2450.html"

    ld2410_gz = gzip.compress(ld2410_path.read_bytes(), compresslevel=9)
    ld2450_gz = gzip.compress(ld2450_path.read_bytes(), compresslevel=9)

    ld2410_progmem = cg.progmem_array(
        config[CONF_LD2410_HTML_ID],
        tuple(map(HexInt, ld2410_gz)),
    )
    ld2450_progmem = cg.progmem_array(
        config[CONF_LD2450_HTML_ID],
        tuple(map(HexInt, ld2450_gz)),
    )


    # OLSEN: declare the radar entities at code-generation time (ESPHome 2026.12 forbids
    # App.register_*() at run time). Names, categories, device classes, units, icons, state
    # classes and disabled_by_default match the old runtime-created entities exactly, so the
    # Home Assistant unique_id (<mac>/0/<platform>/<name>) and entity_ids stay the same.
    diag = "diagnostic"
    codegen_entities = [
        # (setter, platform module, schema kwargs, entity kwargs)
        ("set_presence", binary_sensor, binary_sensor.binary_sensor_schema(device_class="occupancy"),
         {"name": "Room Presence"}),
        ("set_radar_firmware", esphome_text_sensor, esphome_text_sensor.text_sensor_schema(entity_category=diag, icon="mdi:chip"),
         {"name": "Radar Firmware"}),
        ("set_target_state", esphome_text_sensor, esphome_text_sensor.text_sensor_schema(icon="mdi:motion-sensor"),
         {"name": "Radar Target"}),
        ("set_factory_reset", button,
         button.button_schema(Satellite1RadarButton, entity_category=diag, icon="mdi:factory"),
         {"name": "Radar Factory Reset"}),
        ("set_restart", button, button.button_schema(Satellite1RadarButton, entity_category=diag, icon="mdi:restart"),
         {"name": "Radar Restart"}),
        ("set_tuner_webui", switch,
         switch.switch_schema(Satellite1RadarTunerSwitch, entity_category=diag, icon="mdi:tune-vertical"),
         {"name": "Radar Tuner WebUI"}),
        # LD2410 only
        ("set_moving_distance", sensor,
         sensor.sensor_schema(device_class="distance", unit_of_measurement="cm", state_class="measurement",
                              accuracy_decimals=0),
         {"name": "Radar Moving Distance"}),
        ("set_still_distance", sensor,
         sensor.sensor_schema(device_class="distance", unit_of_measurement="cm", state_class="measurement",
                              accuracy_decimals=0),
         {"name": "Radar Still Distance"}),
        ("set_moving_energy", sensor,
         sensor.sensor_schema(unit_of_measurement="%", icon="mdi:signal", entity_category=diag,
                              state_class="measurement", accuracy_decimals=0),
         {"name": "Radar Moving Energy", "disabled_by_default": True}),
        ("set_still_energy", sensor,
         sensor.sensor_schema(unit_of_measurement="%", icon="mdi:signal", entity_category=diag,
                              state_class="measurement", accuracy_decimals=0),
         {"name": "Radar Still Energy", "disabled_by_default": True}),
        ("set_detection_distance", sensor,
         sensor.sensor_schema(device_class="distance", unit_of_measurement="cm", entity_category=diag,
                              state_class="measurement", accuracy_decimals=0),
         {"name": "Radar Detection Distance", "disabled_by_default": True}),
        ("set_illuminance", sensor,
         sensor.sensor_schema(device_class="illuminance", entity_category=diag, state_class="measurement"),
         {"name": "Radar Illuminance", "disabled_by_default": True}),
        ("set_update_sensors", button,
         button.button_schema(Satellite1RadarButton, entity_category=diag, icon="mdi:database-refresh"),
         {"name": "Radar Update Sensors"}),
        # LD2450 only
        ("set_targets_total", sensor,
         sensor.sensor_schema(icon="mdi:account-multiple", state_class="measurement", accuracy_decimals=0),
         {"name": "Radar Targets Total"}),
        ("set_targets_still", sensor,
         sensor.sensor_schema(icon="mdi:account", state_class="measurement", accuracy_decimals=0),
         {"name": "Radar Targets Still"}),
        ("set_targets_moving", sensor,
         sensor.sensor_schema(icon="mdi:account-arrow-right", state_class="measurement", accuracy_decimals=0),
         {"name": "Radar Targets Moving"}),
    ]
    new_entity = {
        sensor: sensor.new_sensor,
        binary_sensor: binary_sensor.new_binary_sensor,
        esphome_text_sensor: esphome_text_sensor.new_text_sensor,
        button: button.new_button,
        switch: switch.new_switch,
    }
    for setter, module, schema, entity_conf in codegen_entities:
        # OLSEN: explicit ids; ESPHome 2026.12 needs a named static variable to put an entity in the App list
        conf = dict(entity_conf)
        conf["id"] = f"sat1_radar_{setter[len('set_'):]}"
        entity = await new_entity[module](schema(conf))
        cg.add(getattr(var, setter)(entity))
    for n in range(3):
        zone_schema = esphome_text_sensor.text_sensor_schema(icon="mdi:motion-sensor")
        entity = await esphome_text_sensor.new_text_sensor(
            zone_schema({"name": f"Radar Zone {n + 1}", "id": f"sat1_radar_zone_{n + 1}"})
        )
        cg.add(var.set_zone_state(n, entity))

    cg.add(var.set_ld2410_html(ld2410_progmem, len(ld2410_gz)))
    cg.add(var.set_ld2450_html(ld2450_progmem, len(ld2450_gz)))
    return var

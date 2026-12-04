#pragma once

#include "esphome/core/component.h"
#include "esphome/components/uart/uart.h"
#include "esphome/components/sensor/sensor.h"
#include "esphome/components/binary_sensor/binary_sensor.h"
#include "esphome/components/text_sensor/text_sensor.h"
#include "esphome/components/switch/switch.h"
#include "esphome/components/button/button.h"
#include <cstddef>
#include <atomic>
#include <memory>

#include "radar_entities.h"
#include "ld2410_handler.h"
#include "ld2450_handler.h"
#include "radar_tuner_server.h"

namespace esphome {
namespace satellite1_radar {

enum class RadarType : uint8_t {
  UNKNOWN = 0,
  NONE,
  LD2410,
  LD2450,
};

static const uint32_t DETECT_TIMEOUT_MS = 3000;

class Satellite1Radar : public Component, public uart::UARTDevice {
 public:
  float get_setup_priority() const override { return setup_priority::DATA; }
  void setup() override;
  void loop() override;
  void dump_config() override;
  bool can_proceed() override { return this->detection_complete_ || this->is_failed(); }

  RadarType get_detected_type() const { return detected_type_; }
  bool is_detection_complete() const { return detection_complete_; }
  void set_radar_type_text_sensor(text_sensor::TextSensor *sensor) { this->radar_type_text_sensor_ = sensor; }

  // OLSEN: entities created by code generation (see RadarCodegenEntities)
  void set_codegen_entities(const RadarCodegenEntities &entities) { this->codegen_entities_ = entities; }
  // OLSEN: per-entity setters called from satellite1_radar/__init__.py
  void set_presence(binary_sensor::BinarySensor *x) { this->codegen_entities_.presence = x; }
  void set_radar_firmware(text_sensor::TextSensor *x) { this->codegen_entities_.radar_firmware = x; }
  void set_target_state(text_sensor::TextSensor *x) { this->codegen_entities_.target_state = x; }
  void set_factory_reset(button::Button *x) { this->codegen_entities_.factory_reset = x; }
  void set_restart(button::Button *x) { this->codegen_entities_.restart = x; }
  void set_tuner_webui(switch_::Switch *x) { this->codegen_entities_.tuner_webui = x; }
  void set_moving_distance(sensor::Sensor *x) { this->codegen_entities_.moving_distance = x; }
  void set_still_distance(sensor::Sensor *x) { this->codegen_entities_.still_distance = x; }
  void set_moving_energy(sensor::Sensor *x) { this->codegen_entities_.moving_energy = x; }
  void set_still_energy(sensor::Sensor *x) { this->codegen_entities_.still_energy = x; }
  void set_detection_distance(sensor::Sensor *x) { this->codegen_entities_.detection_distance = x; }
  void set_illuminance(sensor::Sensor *x) { this->codegen_entities_.illuminance = x; }
  void set_update_sensors(button::Button *x) { this->codegen_entities_.update_sensors = x; }
  void set_targets_total(sensor::Sensor *x) { this->codegen_entities_.targets_total = x; }
  void set_targets_still(sensor::Sensor *x) { this->codegen_entities_.targets_still = x; }
  void set_targets_moving(sensor::Sensor *x) { this->codegen_entities_.targets_moving = x; }
  void set_zone_state(size_t i, text_sensor::TextSensor *x) {
    if (i < 3)
      this->codegen_entities_.zone_state[i] = x;
  }

  // --- Radar tuner server ---
  RadarTunerServer &get_tuner_server() { return tuner_server_; }
  void start_tuner();
  void stop_tuner();
  void set_ld2410_html(const uint8_t *data, size_t len) {
    ld2410_html_gz_ = data;
    ld2410_html_gz_len_ = len;
  }
  void set_ld2450_html(const uint8_t *data, size_t len) {
    ld2450_html_gz_ = data;
    ld2450_html_gz_len_ = len;
  }

  void set_device_class_indices(uint8_t distance, uint8_t illuminance, uint8_t occupancy, uint8_t motion) {
    this->device_class_meta_ = {distance, illuminance, occupancy, motion};
  }

  void set_unit_indices(uint8_t centimeter, uint8_t percent) { this->unit_meta_ = {centimeter, percent}; }

  void set_icon_indices(uint8_t radar, uint8_t chip, uint8_t signal, uint8_t motion_sensor, uint8_t account_multiple,
                        uint8_t account, uint8_t account_arrow_right, uint8_t tune_vertical, uint8_t factory,
                        uint8_t restart, uint8_t database_refresh) {
    this->icon_meta_ = {
        radar,         chip,    signal,  motion_sensor,   account_multiple, account, account_arrow_right,
        tune_vertical, factory, restart, database_refresh};
  }

 protected:
  void process_detection_();
  void finalize_detection_(RadarType type);
  void create_common_entities_();
  void hide_entities_for_other_model_();  // OLSEN

  RadarType detected_type_{RadarType::UNKNOWN};
  bool detection_started_{false};
  bool detection_complete_{false};
  bool pre_detect_recovery_pending_{false};
  uint32_t pre_detect_recovery_sent_ms_{0};
  uint32_t detect_start_ms_{0};
  static const uint32_t PRE_DETECT_RECOVERY_SETTLE_MS = 20;
  uint8_t detect_ring_buf_[4]{};
  size_t detect_ring_pos_{0};
  DeviceClassMeta device_class_meta_{};
  UnitMeta unit_meta_{};
  IconMeta icon_meta_{};

  text_sensor::TextSensor *radar_type_text_sensor_{nullptr};

  // OLSEN: was std::unique_ptr<Satellite1RadarTunerSwitch> runtime_tuner_switch_{}; now codegen-created
  RadarCodegenEntities codegen_entities_{};
  bool tuner_callback_attached_{false};  // OLSEN

  // Protocol handlers (allocated only for detected radar type)
  std::unique_ptr<LD2410Handler> ld2410_{};
  std::unique_ptr<LD2450Handler> ld2450_{};

  RadarTunerServer tuner_server_{};
  std::atomic_bool write_config_pending_{false};
  const uint8_t *ld2410_html_gz_{nullptr};
  size_t ld2410_html_gz_len_{0};
  const uint8_t *ld2450_html_gz_{nullptr};
  size_t ld2450_html_gz_len_{0};
};

}  // namespace satellite1_radar
}  // namespace esphome

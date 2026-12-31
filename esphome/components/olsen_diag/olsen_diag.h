#pragma once
// Flight recorder for the Satellite1: keeps the audio path's log lines, warnings, and memory and playback readings in
// PSRAM, and names playback and memory problems when they happen. Read by scripts/sat1-diag from port 8088:
//   GET /api/diag            the readings now, as JSON
//   GET /api/diag/log?after=N   recorded lines from position N; the X-Diag-Next header is the next position
#include "esphome/components/loopback/loopback.h"
#include "esphome/components/olsen_wake_capture/olsen_wake_capture.h"
#include "esphome/components/sensor/sensor.h"
#include "esphome/components/text_sensor/text_sensor.h"
#include "esphome/core/component.h"
#include "esphome/core/helpers.h"

#include <esp_http_server.h>

namespace esphome::olsen_diag {

class OlsenDiag : public Component {
 public:
  void setup() override;
  void loop() override;
  void dump_config() override;
  // Before the wake capture starts its web server, late enough for PSRAM and the logger.
  float get_setup_priority() const override { return setup_priority::DATA; }

  void set_wake_capture(olsen_wake_capture::OlsenWakeCapture *c) { this->capture_ = c; }
  void set_loopback(loopback::LoopbackSpeaker *l) { this->loopback_ = l; }
  void set_size(size_t size) { this->size_ = size; }
  void set_problems_sensor(sensor::Sensor *s) { this->problems_sensor_ = s; }
  void set_last_problem_sensor(text_sensor::TextSensor *s) { this->last_problem_sensor_ = s; }
  /// Main loop: true while a reply or an announcement should be audible.
  void set_speaking(bool speaking);

 protected:
  void add_(const char *line, size_t len);
  void sample_(const char *why);
  void problem_(const char *what);
  void check_memory_();
  void check_playback_();
  static void on_log_(void *self, uint8_t level, const char *tag, const char *message, size_t len);
  static esp_err_t handle_state_(httpd_req_t *req);
  static esp_err_t handle_log_(httpd_req_t *req);

  olsen_wake_capture::OlsenWakeCapture *capture_{nullptr};
  loopback::LoopbackSpeaker *loopback_{nullptr};
  sensor::Sensor *problems_sensor_{nullptr};
  text_sensor::TextSensor *last_problem_sensor_{nullptr};

  RAMUniquePtr<char[]> buf_;
  size_t size_{262144};
  Mutex mutex_;
  uint64_t head_{0};
  uint32_t boot_id_{0};

  uint32_t last_check_ms_{0};
  uint32_t last_sample_ms_{0};
  uint32_t problems_{0};
  // Playback watch
  bool speaking_{false};
  bool heard_{false};
  bool reported_{false};
  uint32_t speaking_since_ms_{0};
  uint32_t speaking_start_played_{0};
  uint32_t seen_resyncs_{0};
  // Memory watch: what the heap looked like while there was plenty
  bool low_{false};
  uint32_t low_since_ms_{0};
  size_t low_min_{0};
  size_t lowest_{SIZE_MAX};  // of the total, checked every 250 ms
  size_t base_blocks_{0};
  size_t base_used_{0};
};

}  // namespace esphome::olsen_diag

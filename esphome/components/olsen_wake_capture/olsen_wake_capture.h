#pragma once

// Olsen training-mode clip capture for Satellite1.
// Records the same processed microphone channel the wake-word model reads
// (Sat1 channel 1, gain_factor 6) into a PSRAM ring, snapshots WAV clips on
// wake-word detection, HA rejection, or a manual background capture, keeps a
// few clips in PSRAM, serves them on a small web page (port 8088), and POSTs
// them to a configurable trainer URL. See INGEST-API.md.

#include "esphome/core/component.h"
#include "esphome/core/helpers.h"
#include "esphome/core/preferences.h"
#include "esphome/components/microphone/microphone_source.h"
#include "esphome/components/number/number.h"
#include "esphome/components/switch/switch.h"
#include "esphome/components/select/select.h"
#include "esphome/components/text/text.h"
#include "esphome/components/sensor/sensor.h"
#include "esphome/components/text_sensor/text_sensor.h"

#include <esp_http_server.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

namespace esphome {
namespace olsen_wake_capture {

static constexpr size_t OLSEN_URL_LEN = 192;
static constexpr size_t OLSEN_ROOM_LEN = 32;
static constexpr size_t OLSEN_TOKEN_LEN = 96;
static constexpr uint8_t OLSEN_MAX_CLIPS = 8;
static constexpr uint32_t OLSEN_SAMPLE_RATE = 16000;
static constexpr uint32_t OLSEN_BYTES_PER_SEC = OLSEN_SAMPLE_RATE * 2;  // 16-bit mono

// microWakeWord scores for the detection behind a clip, on the firmware's 0-255 scale (0 = unknown).
struct Score {
  uint8_t max{0};
  uint8_t avg{0};
  uint8_t cutoff{0};
};

// Home Assistant's verdict on a verified wake (wake word audio). 0 = not checked or not known yet.
enum HaVerdict : uint8_t {
  HA_NONE = 0,
  HA_ACCEPTED = 1,
  HA_REJECTED = 2,
};

enum ClipLabel : uint8_t {
  LABEL_POSITIVE = 0,
  LABEL_FALSE_WAKE = 1,
  LABEL_REJECTED_POSITIVE = 2,
  LABEL_NEGATIVE = 3,  // manual background capture
  LABEL_PROMPTED = 4,  // "Training Record Now"
  LABEL_SESSION_FALSE_WAKE = 5,  // a wake during a "Catch false wakes" session, whatever HA decided
};

struct Clip {
  bool used{false};
  uint32_t id{0};
  uint8_t *wav{nullptr};  // PSRAM, includes 44-byte WAV header
  size_t wav_len{0};
  uint8_t label{LABEL_POSITIVE};
  uint8_t speaker{2};
  char word[32]{};
  char trigger[16]{};
  char captured_at[24]{};
  uint32_t captured_ms{0};
  uint8_t upload_attempts{0};
  bool uploaded{false};
  bool uploading{false};
  uint32_t next_retry_ms{0};
  Score score{};
  uint8_t ha_verdict{HA_NONE};
};

struct StoredSettings {
  uint8_t training{0};
  uint8_t speaker{2};  // 0 Mike, 1 Donna, 2 Unspecified
  char url[OLSEN_URL_LEN]{};
  char token[OLSEN_TOKEN_LEN]{};
};

class OlsenWakeCapture : public Component {
 public:
  void setup() override;
  void loop() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::AFTER_WIFI; }

  void set_microphone_source(microphone::MicrophoneSource *source) { this->mic_source_ = source; }
  // OLSEN: read by the Wake Mic Gain setting (config/olsen/mic-gain.yaml), so clips follow the model's gain.
  microphone::MicrophoneSource *get_microphone_source() { return this->mic_source_; }
  void set_room(const std::string &room) { this->room_ = room; }
  void add_room_for_mac(const std::string &mac_suffix, const std::string &room) {
    this->rooms_by_mac_.emplace_back(mac_suffix, room);
  }
  void set_default_word(const std::string &word) { this->default_word_ = word; }
  /// Another component's GET page on this server. Call before the web server starts (from setup()).
  void add_route(const char *uri, esp_err_t (*handler)(httpd_req_t *), void *ctx) {
    this->extra_routes_.push_back({uri, handler, ctx});
  }
  void set_web_port(uint16_t port) { this->web_port_ = port; }
  void set_clip_ms(uint32_t ms) { this->clip_ms_ = ms; }
  void set_post_roll_ms(uint32_t ms) { this->post_roll_ms_ = ms; }
  void set_ring_ms(uint32_t ms) { this->ring_ms_ = ms; }
  void set_max_clips(uint8_t n) { this->max_clips_ = n; }

  void set_training_switch(switch_::Switch *s) { this->training_switch_ = s; }
  void set_speaker_select(select::Select *s) { this->speaker_select_ = s; }
  void set_url_text(text::Text *t) { this->url_text_ = t; }
  void set_token_text(text::Text *t) { this->token_text_ = t; }
  void set_auto_off_number(number::Number *n) { this->auto_off_number_ = n; }
  void set_clip_count_sensor(sensor::Sensor *s) { this->clip_count_sensor_ = s; }
  void set_status_sensor(text_sensor::TextSensor *s) { this->status_sensor_ = s; }
  void set_session_sensor(text_sensor::TextSensor *s) { this->session_sensor_ = s; }

  // HA / web actions
  void set_training(bool on);
  bool training() const { return this->settings_.training != 0; }
  void set_speaker_index(uint8_t index);
  uint8_t speaker_index() const { return this->settings_.speaker; }
  void set_trainer_url(const std::string &url);
  const char *trainer_url() const { return this->settings_.url; }

  void on_wake_word_detected(const std::string &wake_word);
  void on_wake_word_rejected();
  /// Home Assistant accepted the wake it verified.
  void on_wake_word_verified();
  /// Scores of the detection microWakeWord is about to report (main loop, just before its trigger).
  void note_detection(uint8_t max_p, uint8_t avg_p, uint8_t cutoff);
  /// Main loop, ~4x a second: true while a voice turn runs or a reply plays. Uploads wait for it to clear.
  void set_voice_busy(bool busy);
  void capture_background();
  void record_now();
  void retry_uploads();
  /// Ends this device's recording session in the trainer. Training Mode stays as it is.
  void stop_session();
  void set_trainer_token(const std::string &token);
  void set_default_trainer_url(const std::string &url) { this->default_url_ = url; }
  void set_fallback_trainer_url(const std::string &url) { this->fallback_url_ = url; }
  void set_clips_sent_sensor(sensor::Sensor *s) { this->clips_sent_sensor_ = s; }

 protected:
  void on_audio_(const microphone::AudioCapture &capture);
  void schedule_capture_(uint8_t label, const char *trigger, const std::string &word);
  void snapshot_(uint8_t label, const char *trigger, const std::string &word, Score score = {},
                 uint8_t ha_verdict = HA_NONE);
  void start_web_();
  void start_upload_task_();
  void upload_loop_();
  bool upload_clip_(Clip &clip);
  bool post_clip_to_(Clip &clip, const std::string &post_url);
  void publish_status_(const std::string &status);
  void save_settings_();
  void sync_entities_();
  const char *speaker_name_(uint8_t index) const;
  const char *label_name_(uint8_t label) const;
  std::string iso_utc_now_() const;
  int find_recent_wake_(uint32_t window_ms);
  static bool is_wake_label_(uint8_t label) {
    return label == LABEL_POSITIVE || label == LABEL_SESSION_FALSE_WAKE;
  }
  void free_clip_(Clip &clip);
  /// Upload task: gives back the memory of clips the trainer has (about 96 kB each).
  void free_sent_clips_();
  std::string trainer_base_() const;
  static std::string trainer_base_of_(const std::string &url);
  std::string upload_url_() const;
  void poll_session_();
  void post_stop_session_();
  void publish_session_();
  void queue_status_(const char *status);
  void apply_session_json_(const char *json, size_t len);
  void background_tick_();
  const char *speaker_slug_(uint8_t index) const;

  static void upload_task_trampoline_(void *arg);
  static esp_err_t handle_root_(httpd_req_t *req);
  static esp_err_t handle_status_(httpd_req_t *req);
  static esp_err_t handle_training_(httpd_req_t *req);
  static esp_err_t handle_speaker_(httpd_req_t *req);
  static esp_err_t handle_trainer_(httpd_req_t *req);
  static esp_err_t handle_capture_(httpd_req_t *req);
  static esp_err_t handle_clips_(httpd_req_t *req);
  static esp_err_t handle_clip_(httpd_req_t *req);
  static esp_err_t handle_delete_(httpd_req_t *req);
  static esp_err_t handle_record_(httpd_req_t *req);
  static esp_err_t handle_retry_(httpd_req_t *req);

  microphone::MicrophoneSource *mic_source_{nullptr};
  std::string room_{"office"};
  std::vector<std::pair<std::string, std::string>> rooms_by_mac_;
  std::string default_word_{"Hey Jarvis"};
  uint16_t web_port_{8088};
  uint32_t clip_ms_{3000};
  uint32_t post_roll_ms_{400};
  uint32_t ring_ms_{6000};
  uint8_t max_clips_{6};

  uint8_t *ring_{nullptr};
  size_t ring_size_{0};
  size_t ring_write_{0};
  size_t ring_filled_{0};
  portMUX_TYPE ring_mux_ = portMUX_INITIALIZER_UNLOCKED;

  Clip clips_[OLSEN_MAX_CLIPS];
  SemaphoreHandle_t clip_mutex_{nullptr};
  uint32_t next_clip_id_{1};

  // pending post-roll capture
  bool pending_{false};
  uint32_t pending_due_ms_{0};
  uint8_t pending_label_{LABEL_POSITIVE};
  char pending_trigger_[16]{};
  std::string pending_word_;
  Score pending_score_{};
  uint8_t pending_verdict_{HA_NONE};
  // Last detection's scores (main loop only).
  Score det_score_{};
  uint32_t det_ms_{0};
  // Upload hold while the device is in a voice turn (Tater Native Firmware issue #25: uploads compete with the reply).
  bool busy_{false};
  uint32_t busy_since_ms_{0};
  uint32_t idle_since_ms_{0};
  std::atomic<bool> hold_uploads_{false};

  std::string last_detected_word_;
  uint32_t last_wake_id_{0};

  StoredSettings settings_{};
  ESPPreferenceObject pref_;

  struct ExtraRoute {
    const char *uri;
    esp_err_t (*handler)(httpd_req_t *);
    void *ctx;
  };
  std::vector<ExtraRoute> extra_routes_;
  httpd_handle_t server_{nullptr};
  bool web_started_{false};
  uint32_t last_web_try_ms_{0};
  uint8_t web_try_count_{0};
  TaskHandle_t upload_task_{nullptr};

  switch_::Switch *training_switch_{nullptr};
  select::Select *speaker_select_{nullptr};
  text::Text *url_text_{nullptr};
  // The token is never published. While one is saved, the text entity shows this placeholder (so Home
  // Assistant does not read "unknown" after every reboot and look as if it was lost); writing the
  // placeholder back is ignored.
  text::Text *token_text_{nullptr};
  // Training Mode auto-off, in hours (0 = never); counted from turn-on or from the boot that restored it.
  number::Number *auto_off_number_{nullptr};
  uint32_t training_since_ms_{0};
  void publish_token_state_();
  sensor::Sensor *clip_count_sensor_{nullptr};
  sensor::Sensor *clips_sent_sensor_{nullptr};
  std::string default_url_;
  std::string fallback_url_;
  text_sensor::TextSensor *status_sensor_{nullptr};
  text_sensor::TextSensor *session_sensor_{nullptr};
  const char *session_published_{nullptr};

  std::string status_{"idle"};
  std::string upload_status_;
  bool upload_status_pending_{false};

  // Web requests arrive on the httpd task. Entity/preference changes are queued
  // here and applied in loop() on the main task.
  enum WebCmd : uint8_t {
    WEB_TRAINING_ON = 1 << 0,
    WEB_TRAINING_OFF = 1 << 1,
    WEB_SPEAKER = 1 << 2,
    WEB_URL = 1 << 3,
    WEB_CAPTURE = 1 << 4,
    WEB_RETRY = 1 << 5,
    WEB_RECORD = 1 << 6,
  };
  uint8_t web_cmds_{0};
  uint8_t web_speaker_{2};
  char web_url_[OLSEN_URL_LEN]{};
  void queue_web_cmd_(uint8_t cmd);
  uint32_t clips_captured_total_{0};
  uint32_t clips_uploaded_total_{0};
  uint32_t upload_failures_{0};

  // Trainer session (INGEST-API.md section 4), polled by the upload task.
  bool session_active_{false};
  bool session_supported_{true};
  char session_mode_[16]{};
  char session_id_[40]{};
  uint32_t record_now_seq_{0};
  bool record_now_seen_{false};
  uint32_t capture_seconds_{0};
  uint32_t background_interval_s_{20};
  uint32_t last_background_ms_{0};
  uint32_t last_poll_ms_{0};
  // Last answered poll (guarded by clip_mutex_). A session shown for longer than this without one is not trusted.
  uint32_t last_poll_ok_ms_{0};
  std::atomic<bool> stop_session_requested_{false};
  bool session_record_pending_{false};
  bool session_background_pending_{false};
};

}  // namespace olsen_wake_capture
}  // namespace esphome

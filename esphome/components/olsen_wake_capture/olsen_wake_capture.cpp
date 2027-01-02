#include "olsen_wake_capture.h"

#include "esphome/core/application.h"
#include "esphome/core/log.h"
#include "esphome/core/helpers.h"
#include "esphome/components/wifi/wifi_component.h"

#include <esp_http_client.h>
#include <esp_system.h>
#include <freertos/idf_additions.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

namespace esphome {
namespace olsen_wake_capture {

static const char *const TAG = "olsen_wake_capture";

static const char *const SPEAKERS[] = {"Mike", "Donna", "Unspecified"};
static const char *const LABELS[] = {"positive", "false_wake", "rejected_positive", "negative", "prompted",
                                     "session_false_wake"};
static const char *const SPEAKER_SLUGS[] = {"mike", "donna", "unknown"};

// With no answered poll for this long, the last known session is no longer shown as running.
static constexpr uint32_t SESSION_STALE_MS = 60000;

// ---------------------------------------------------------------- WAV header
static void write_wav_header(uint8_t *hdr, uint32_t pcm_bytes) {
  auto put32 = [&](int off, uint32_t v) {
    hdr[off] = v & 0xFF;
    hdr[off + 1] = (v >> 8) & 0xFF;
    hdr[off + 2] = (v >> 16) & 0xFF;
    hdr[off + 3] = (v >> 24) & 0xFF;
  };
  auto put16 = [&](int off, uint16_t v) {
    hdr[off] = v & 0xFF;
    hdr[off + 1] = (v >> 8) & 0xFF;
  };
  memcpy(hdr, "RIFF", 4);
  put32(4, 36 + pcm_bytes);
  memcpy(hdr + 8, "WAVE", 4);
  memcpy(hdr + 12, "fmt ", 4);
  put32(16, 16);          // fmt chunk size
  put16(20, 1);           // PCM
  put16(22, 1);           // mono
  put32(24, 16000);       // sample rate
  put32(28, 16000 * 2);   // byte rate
  put16(32, 2);           // block align
  put16(34, 16);          // bits
  memcpy(hdr + 36, "data", 4);
  put32(40, pcm_bytes);
}

static std::string json_escape(const char *s) {
  std::string out;
  for (const char *p = s; *p; p++) {
    unsigned char c = static_cast<unsigned char>(*p);
    if (c == '"' || c == '\\') {
      out.push_back('\\');
      out.push_back(static_cast<char>(c));
    } else if (c < 0x20) {
      char buf[8];
      snprintf(buf, sizeof(buf), "\\u%04x", c);
      out += buf;
    } else {
      out.push_back(static_cast<char>(c));
    }
  }
  return out;
}

static int hex_val(char c) {
  if (c >= '0' && c <= '9')
    return c - '0';
  if (c >= 'a' && c <= 'f')
    return c - 'a' + 10;
  if (c >= 'A' && c <= 'F')
    return c - 'A' + 10;
  return -1;
}

static std::string url_decode(const char *s) {
  std::string out;
  for (size_t i = 0; s[i]; i++) {
    if (s[i] == '%' && s[i + 1] && s[i + 2]) {
      int hi = hex_val(s[i + 1]);
      int lo = hex_val(s[i + 2]);
      if (hi >= 0 && lo >= 0) {
        out.push_back(static_cast<char>((hi << 4) | lo));
        i += 2;
        continue;
      }
    }
    if (s[i] == '+') {
      out.push_back(' ');
    } else {
      out.push_back(s[i]);
    }
  }
  return out;
}

// ---------------------------------------------------------------- lifecycle
void OlsenWakeCapture::setup() {
  if (!this->rooms_by_mac_.empty()) {
    uint8_t mac[6];
    get_mac_address_raw(mac);
    char suffix_buf[7];
    snprintf(suffix_buf, sizeof(suffix_buf), "%02x%02x%02x", mac[3], mac[4], mac[5]);
    const std::string suffix(suffix_buf);
    for (const auto &entry : this->rooms_by_mac_) {
      if (entry.first == suffix) {
        this->room_ = entry.second;
        break;
      }
    }
  }
  this->clip_mutex_ = xSemaphoreCreateMutex();

  RAMAllocator<uint8_t> alloc;  // prefers PSRAM
  this->ring_size_ = (static_cast<size_t>(this->ring_ms_) * OLSEN_BYTES_PER_SEC) / 1000;
  this->ring_size_ &= ~static_cast<size_t>(1);  // even, whole samples
  this->ring_ = alloc.allocate(this->ring_size_);
  if (this->ring_ == nullptr) {
    ESP_LOGE(TAG, "Could not allocate %u byte ring buffer", (unsigned) this->ring_size_);
    this->mark_failed();
    return;
  }
  memset(this->ring_, 0, this->ring_size_);

  this->pref_ = global_preferences->make_preference<StoredSettings>(fnv1_hash("olsen.wake_capture.settings"));
  StoredSettings loaded{};
  if (this->pref_.load(&loaded)) {
    this->settings_ = loaded;
    this->settings_.token[OLSEN_TOKEN_LEN - 1] = '\0';
    this->settings_.url[OLSEN_URL_LEN - 1] = '\0';
    if (this->settings_.speaker > 2)
      this->settings_.speaker = 2;
  }
  // Training Mode keeps its last state across reboots (moDev-2026.12.4-7; before that it was forced
  // OFF, INGEST-API.md section 5). The optional auto-off number turns it off after N hours.
  if (this->settings_.training)
    this->training_since_ms_ = millis();
  if (this->settings_.url[0] == '\0' && !this->default_url_.empty())
    strlcpy(this->settings_.url, this->default_url_.c_str(), OLSEN_URL_LEN);

  if (this->mic_source_ != nullptr) {
    this->mic_source_->add_data_callback(
        [this](const microphone::AudioCapture &capture) { this->on_audio_(capture); });
  }

  this->start_upload_task_();
  this->sync_entities_();
  this->publish_status_(this->training() ? "training mode on" : "training mode off");
}

void OlsenWakeCapture::queue_web_cmd_(uint8_t cmd) {
  if (this->clip_mutex_ != nullptr)
    xSemaphoreTake(this->clip_mutex_, portMAX_DELAY);
  this->web_cmds_ |= cmd;
  if (this->clip_mutex_ != nullptr)
    xSemaphoreGive(this->clip_mutex_);
}

void OlsenWakeCapture::loop() {
  if (this->settings_.training && this->auto_off_number_ != nullptr && this->auto_off_number_->has_state()) {
    const float hours = this->auto_off_number_->state;
    if (hours >= 1.0f) {
      const uint32_t limit_ms = static_cast<uint32_t>(hours) * 3600000UL;
      if (millis() - this->training_since_ms_ >= limit_ms) {
        ESP_LOGI(TAG, "Training Mode auto-off after %u h", static_cast<unsigned>(hours));
        this->set_training(false);
        this->publish_status_("training mode off (auto-off)");
      }
    }
  }
  uint8_t cmds = 0;
  uint8_t speaker = 2;
  std::string url;
  if (this->clip_mutex_ != nullptr)
    xSemaphoreTake(this->clip_mutex_, portMAX_DELAY);
  cmds = this->web_cmds_;
  this->web_cmds_ = 0;
  speaker = this->web_speaker_;
  if (cmds & WEB_URL)
    url = this->web_url_;
  if (this->clip_mutex_ != nullptr)
    xSemaphoreGive(this->clip_mutex_);

  if (cmds & WEB_TRAINING_ON)
    this->set_training(true);
  if (cmds & WEB_TRAINING_OFF)
    this->set_training(false);
  if (cmds & WEB_SPEAKER)
    this->set_speaker_index(speaker);
  if (cmds & WEB_URL)
    this->set_trainer_url(url);
  if (cmds & WEB_CAPTURE)
    this->capture_background();
  if (cmds & WEB_RETRY)
    this->retry_uploads();
  if (cmds & WEB_RECORD)
    this->record_now();

  bool rec = false, bg = false;
  if (this->clip_mutex_ != nullptr)
    xSemaphoreTake(this->clip_mutex_, portMAX_DELAY);
  rec = this->session_record_pending_;
  bg = this->session_background_pending_;
  this->session_record_pending_ = false;
  this->session_background_pending_ = false;
  if (this->clip_mutex_ != nullptr)
    xSemaphoreGive(this->clip_mutex_);
  if (rec)
    this->record_now();
  if (bg)
    this->snapshot_(LABEL_NEGATIVE, "background", this->default_word_);

  // Start once Wi-Fi is up. Don't gate on the global Wi-Fi pointer: if it is unset the
  // page would never start. httpd_start fails harmlessly until the network is ready, so retry.
  bool net_up = wifi::global_wifi_component == nullptr || wifi::global_wifi_component->is_connected();
  if (!this->web_started_ && net_up && (millis() - this->last_web_try_ms_ >= 5000 || this->last_web_try_ms_ == 0)) {
    this->last_web_try_ms_ = millis();
    this->start_web_();
  }

  if (this->pending_ && (int32_t) (millis() - this->pending_due_ms_) >= 0) {
    this->pending_ = false;
    this->snapshot_(this->pending_label_, this->pending_trigger_, this->pending_word_, this->pending_score_,
                    this->pending_verdict_);
  }

  if (this->upload_status_pending_) {
    std::string st;
    if (this->clip_mutex_ != nullptr)
      xSemaphoreTake(this->clip_mutex_, portMAX_DELAY);
    st = this->upload_status_;
    this->upload_status_pending_ = false;
    if (this->clip_mutex_ != nullptr)
      xSemaphoreGive(this->clip_mutex_);
    this->publish_status_(st);
  }

  this->publish_session_();
}

void OlsenWakeCapture::publish_session_() {
  if (this->session_sensor_ == nullptr)
    return;
  const char *state = "None";
  // The device only asks the trainer about sessions while Training Mode is on.
  if (this->training()) {
    if (this->clip_mutex_ != nullptr)
      xSemaphoreTake(this->clip_mutex_, portMAX_DELAY);
    if (this->session_active_) {
      if (millis() - this->last_poll_ok_ms_ > SESSION_STALE_MS) {
        state = "Trainer not answering";
      } else if (strcmp(this->session_mode_, "prompted") == 0) {
        state = "Saying Hey Jarvis";
      } else if (strcmp(this->session_mode_, "background") == 0) {
        state = "Room sound";
      } else if (strcmp(this->session_mode_, "false_wake") == 0) {
        state = "Catching false wakes";
      } else {
        state = "Natural wakes";
      }
    }
    if (this->clip_mutex_ != nullptr)
      xSemaphoreGive(this->clip_mutex_);
  }
  // String literals: comparing the text keeps this independent of literal merging.
  if (this->session_published_ != nullptr && strcmp(this->session_published_, state) == 0)
    return;
  this->session_published_ = state;
  this->session_sensor_->publish_state(state);
}

void OlsenWakeCapture::dump_config() {
  ESP_LOGCONFIG(TAG, "Olsen wake-word training capture:");
  ESP_LOGCONFIG(TAG, "  Room: %s", this->room_.c_str());
  ESP_LOGCONFIG(TAG, "  Web page port: %u", this->web_port_);
  ESP_LOGCONFIG(TAG, "  Clip length: %u ms, post-roll: %u ms, ring: %u ms", (unsigned) this->clip_ms_,
                (unsigned) this->post_roll_ms_, (unsigned) this->ring_ms_);
  ESP_LOGCONFIG(TAG, "  Clips kept on device: %u", this->max_clips_);
  ESP_LOGCONFIG(TAG, "  Training mode: %s", this->training() ? "on" : "off");
  ESP_LOGCONFIG(TAG, "  Trainer URL: %s", this->settings_.url[0] ? this->settings_.url : "(not set)");
}

// ---------------------------------------------------------------- audio ring
void OlsenWakeCapture::on_audio_(const microphone::AudioCapture &capture) {
  if (this->ring_ == nullptr)
    return;
  const auto &info = capture.stream_info;
  if (info.get_bits_per_sample() != 16 || info.get_channels() != 1 || info.get_sample_rate() != OLSEN_SAMPLE_RATE)
    return;
  const uint8_t *data = capture.data.data();
  size_t len = capture.data.size();
  if (len == 0)
    return;
  if (len > this->ring_size_) {
    data += len - this->ring_size_;
    len = this->ring_size_;
  }
  portENTER_CRITICAL(&this->ring_mux_);
  size_t first = std::min(len, this->ring_size_ - this->ring_write_);
  memcpy(this->ring_ + this->ring_write_, data, first);
  if (len > first)
    memcpy(this->ring_, data + first, len - first);
  this->ring_write_ = (this->ring_write_ + len) % this->ring_size_;
  this->ring_filled_ = std::min(this->ring_size_, this->ring_filled_ + len);
  portEXIT_CRITICAL(&this->ring_mux_);
}

// ---------------------------------------------------------------- captures
void OlsenWakeCapture::schedule_capture_(uint8_t label, const char *trigger, const std::string &word) {
  if (this->pending_) {
    // Finish the earlier capture now rather than dropping it.
    this->pending_ = false;
    this->snapshot_(this->pending_label_, this->pending_trigger_, this->pending_word_, this->pending_score_,
                    this->pending_verdict_);
  }
  this->pending_ = true;
  this->pending_label_ = label;
  strlcpy(this->pending_trigger_, trigger, sizeof(this->pending_trigger_));
  this->pending_word_ = word.empty() ? this->default_word_ : word;
  this->pending_due_ms_ = millis() + this->post_roll_ms_;
  this->pending_verdict_ = HA_NONE;
  this->pending_score_ = Score{};
  // A wake-driven clip carries the detection's scores; HA's rejection arrives a few seconds after it.
  if (label != LABEL_NEGATIVE && label != LABEL_PROMPTED && this->det_ms_ != 0 && (millis() - this->det_ms_) <= 6000)
    this->pending_score_ = this->det_score_;
}

void OlsenWakeCapture::note_detection(uint8_t max_p, uint8_t avg_p, uint8_t cutoff) {
  this->det_score_.max = max_p;
  this->det_score_.avg = avg_p;
  this->det_score_.cutoff = cutoff;
  this->det_ms_ = millis();
  if (this->det_ms_ == 0)
    this->det_ms_ = 1;
}

void OlsenWakeCapture::set_voice_busy(bool busy) {
  const uint32_t now = millis();
  if (busy && !this->busy_) {
    this->busy_ = true;
    this->busy_since_ms_ = now;
  } else if (!busy && this->busy_) {
    this->busy_ = false;
    this->idle_since_ms_ = now == 0 ? 1 : now;
  }
  bool hold;
  if (this->busy_) {
    hold = (now - this->busy_since_ms_) < 60000;  // failsafe: a stuck "busy" never blocks uploads for long
  } else {
    hold = this->idle_since_ms_ != 0 && (now - this->idle_since_ms_) < 1500;
  }
  const bool was = this->hold_uploads_.exchange(hold);
  if (was && !hold && this->upload_task_ != nullptr)
    xTaskNotifyGive(this->upload_task_);
}

void OlsenWakeCapture::on_wake_word_verified() {
  if (!this->training())
    return;
  if (this->clip_mutex_ != nullptr)
    xSemaphoreTake(this->clip_mutex_, portMAX_DELAY);
  int idx = this->find_recent_wake_(8000);
  if (idx >= 0)
    this->clips_[idx].ha_verdict = HA_ACCEPTED;
  if (this->clip_mutex_ != nullptr)
    xSemaphoreGive(this->clip_mutex_);
  if (idx < 0 && this->pending_ && is_wake_label_(this->pending_label_))
    this->pending_verdict_ = HA_ACCEPTED;
}

void OlsenWakeCapture::on_wake_word_detected(const std::string &wake_word) {
  this->last_detected_word_ = wake_word;
  if (!this->training())
    return;
  uint8_t label = LABEL_POSITIVE;
  if (this->session_active_ && strcmp(this->session_mode_, "false_wake") == 0)
    label = LABEL_SESSION_FALSE_WAKE;
  ESP_LOGI(TAG, "Wake word '%s' detected in training mode; capturing %s clip", wake_word.c_str(),
           this->label_name_(label));
  this->schedule_capture_(label, "wake_word", wake_word);
}

void OlsenWakeCapture::on_wake_word_rejected() {
  if (!this->training())
    return;
  // If the utterance that was just detected was already saved as positive, relabel it
  // instead of storing a second copy.
  if (this->clip_mutex_ != nullptr)
    xSemaphoreTake(this->clip_mutex_, portMAX_DELAY);
  int idx = this->find_recent_wake_(4000);
  if (idx >= 0 && this->clips_[idx].label == LABEL_SESSION_FALSE_WAKE) {
    // Already filed as a session false wake: only add HA's verdict (it goes out with the clip).
    this->clips_[idx].ha_verdict = HA_REJECTED;
    if (this->clip_mutex_ != nullptr)
      xSemaphoreGive(this->clip_mutex_);
    return;
  }
  if (idx >= 0) {
    this->clips_[idx].label = LABEL_REJECTED_POSITIVE;
    this->clips_[idx].ha_verdict = HA_REJECTED;
    this->clips_[idx].uploaded = false;  // re-upload with new label if it already went out
    this->clips_[idx].upload_attempts = 0;
    if (this->clip_mutex_ != nullptr)
      xSemaphoreGive(this->clip_mutex_);
    ESP_LOGI(TAG, "HA rejected wake word; relabeled clip %u as rejected_positive", (unsigned) this->clips_[idx].id);
    this->publish_status_("HA rejected wake word (clip relabeled)");
    return;
  }
  if (this->clip_mutex_ != nullptr)
    xSemaphoreGive(this->clip_mutex_);

  if (this->pending_ && is_wake_label_(this->pending_label_)) {
    if (this->pending_label_ == LABEL_POSITIVE)
      this->pending_label_ = LABEL_REJECTED_POSITIVE;
    this->pending_verdict_ = HA_REJECTED;
    return;
  }
  ESP_LOGI(TAG, "HA rejected wake word in training mode; capturing false_wake clip");
  this->schedule_capture_(LABEL_FALSE_WAKE, "rejected", this->last_detected_word_);
  this->pending_verdict_ = HA_REJECTED;
}

void OlsenWakeCapture::capture_background() {
  if (!this->training()) {
    this->publish_status_("training mode off; background not captured");
    return;
  }
  ESP_LOGI(TAG, "Manual background capture");
  this->snapshot_(LABEL_NEGATIVE, "manual", this->default_word_);
}

int OlsenWakeCapture::find_recent_wake_(uint32_t window_ms) {
  // caller holds clip mutex
  for (uint8_t i = 0; i < OLSEN_MAX_CLIPS; i++) {
    Clip &c = this->clips_[i];
    if (c.used && c.id == this->last_wake_id_ && is_wake_label_(c.label) &&
        (millis() - c.captured_ms) <= window_ms) {
      return i;
    }
  }
  return -1;
}

void OlsenWakeCapture::free_clip_(Clip &clip) {
  if (clip.wav != nullptr) {
    RAMAllocator<uint8_t> alloc;
    alloc.deallocate(clip.wav, clip.wav_len);
  }
  clip = Clip{};
}

void OlsenWakeCapture::snapshot_(uint8_t label, const char *trigger, const std::string &word, Score score,
                                 uint8_t ha_verdict) {
  if (this->ring_ == nullptr)
    return;

  size_t want = (static_cast<size_t>(this->clip_ms_) * OLSEN_BYTES_PER_SEC) / 1000;
  want &= ~static_cast<size_t>(1);

  RAMAllocator<uint8_t> alloc;
  uint8_t *wav = alloc.allocate(want + 44);
  if (wav == nullptr) {
    ESP_LOGE(TAG, "Could not allocate clip buffer");
    this->publish_status_("clip allocation failed");
    return;
  }

  size_t got;
  portENTER_CRITICAL(&this->ring_mux_);
  got = std::min(want, this->ring_filled_);
  size_t start = (this->ring_write_ + this->ring_size_ - got) % this->ring_size_;
  size_t first = std::min(got, this->ring_size_ - start);
  memcpy(wav + 44, this->ring_ + start, first);
  if (got > first)
    memcpy(wav + 44 + first, this->ring_, got - first);
  portEXIT_CRITICAL(&this->ring_mux_);

  write_wav_header(wav, got);

  std::string ts = this->iso_utc_now_();

  if (this->clip_mutex_ != nullptr)
    xSemaphoreTake(this->clip_mutex_, portMAX_DELAY);

  // pick a free slot, else evict the oldest uploaded clip, else the oldest clip
  int slot = -1;
  for (uint8_t i = 0; i < this->max_clips_; i++) {
    if (!this->clips_[i].used) {
      slot = i;
      break;
    }
  }
  if (slot < 0) {
    uint32_t best_id = UINT32_MAX;
    for (uint8_t i = 0; i < this->max_clips_; i++) {
      if (this->clips_[i].uploaded && !this->clips_[i].uploading && this->clips_[i].id < best_id) {
        best_id = this->clips_[i].id;
        slot = i;
      }
    }
  }
  if (slot < 0) {
    uint32_t best_id = UINT32_MAX;
    for (uint8_t i = 0; i < this->max_clips_; i++) {
      if (!this->clips_[i].uploading && this->clips_[i].id < best_id) {
        best_id = this->clips_[i].id;
        slot = i;
      }
    }
  }
  if (slot < 0) {
    if (this->clip_mutex_ != nullptr)
      xSemaphoreGive(this->clip_mutex_);
    alloc.deallocate(wav, want + 44);
    return;
  }

  this->free_clip_(this->clips_[slot]);
  Clip &c = this->clips_[slot];
  c.used = true;
  c.id = this->next_clip_id_++;
  c.wav = wav;
  c.wav_len = got + 44;
  c.label = label;
  c.speaker = this->settings_.speaker;
  strlcpy(c.word, (word.empty() ? this->default_word_ : word).c_str(), sizeof(c.word));
  strlcpy(c.trigger, trigger, sizeof(c.trigger));
  strlcpy(c.captured_at, ts.c_str(), sizeof(c.captured_at));
  c.captured_ms = millis();
  c.score = score;
  c.ha_verdict = ha_verdict;
  if (is_wake_label_(label))
    this->last_wake_id_ = c.id;
  this->clips_captured_total_++;

  if (this->clip_mutex_ != nullptr)
    xSemaphoreGive(this->clip_mutex_);

  ESP_LOGI(TAG, "Captured clip %u: label=%s speaker=%s word=%s bytes=%u", (unsigned) c.id, this->label_name_(label),
           this->speaker_name_(c.speaker), c.word, (unsigned) c.wav_len);

  char buf[96];
  snprintf(buf, sizeof(buf), "captured %s clip #%u (%s)", this->label_name_(label), (unsigned) c.id,
           this->speaker_name_(c.speaker));
  this->publish_status_(buf);

  if (this->upload_task_ != nullptr)
    xTaskNotifyGive(this->upload_task_);
}

// ---------------------------------------------------------------- settings
void OlsenWakeCapture::save_settings_() {
  this->pref_.save(&this->settings_);
}

void OlsenWakeCapture::set_training(bool on) {
  if (on && !this->settings_.training)
    this->training_since_ms_ = millis();
  this->settings_.training = on ? 1 : 0;
  this->save_settings_();
  if (this->training_switch_ != nullptr && this->training_switch_->state != on)
    this->training_switch_->publish_state(on);
  this->publish_status_(on ? "training mode on" : "training mode off");
}

void OlsenWakeCapture::set_speaker_index(uint8_t index) {
  if (index > 2)
    index = 2;
  this->settings_.speaker = index;
  this->save_settings_();
  if (this->speaker_select_ != nullptr)
    this->speaker_select_->publish_state(static_cast<size_t>(index));
}

void OlsenWakeCapture::set_trainer_url(const std::string &url) {
  strlcpy(this->settings_.url, url.c_str(), OLSEN_URL_LEN);
  this->save_settings_();
  if (this->url_text_ != nullptr)
    this->url_text_->publish_state(std::string(this->settings_.url));
  if (this->upload_task_ != nullptr)
    xTaskNotifyGive(this->upload_task_);
}

void OlsenWakeCapture::sync_entities_() {
  if (this->training_switch_ != nullptr)
    this->training_switch_->publish_state(this->training());
  if (this->speaker_select_ != nullptr)
    this->speaker_select_->publish_state(static_cast<size_t>(this->settings_.speaker));
  if (this->url_text_ != nullptr)
    this->url_text_->publish_state(std::string(this->settings_.url));
  this->publish_token_state_();
}

static const char *const TOKEN_PLACEHOLDER = "********";

void OlsenWakeCapture::publish_token_state_() {
  if (this->token_text_ != nullptr)
    this->token_text_->publish_state(this->settings_.token[0] != '\0' ? TOKEN_PLACEHOLDER : "");
}

void OlsenWakeCapture::retry_uploads() {
  if (this->clip_mutex_ != nullptr)
    xSemaphoreTake(this->clip_mutex_, portMAX_DELAY);
  for (auto &c : this->clips_) {
    if (c.used && !c.uploaded) {
      c.upload_attempts = 0;
      c.next_retry_ms = 0;
    }
  }
  if (this->clip_mutex_ != nullptr)
    xSemaphoreGive(this->clip_mutex_);
  if (this->upload_task_ != nullptr)
    xTaskNotifyGive(this->upload_task_);
}

void OlsenWakeCapture::stop_session() {
  this->stop_session_requested_ = true;
  if (this->upload_task_ != nullptr)
    xTaskNotifyGive(this->upload_task_);
}

const char *OlsenWakeCapture::speaker_name_(uint8_t index) const { return SPEAKERS[index > 2 ? 2 : index]; }

const char *OlsenWakeCapture::speaker_slug_(uint8_t index) const { return SPEAKER_SLUGS[index > 2 ? 2 : index]; }

void OlsenWakeCapture::record_now() {
  if (!this->training()) {
    this->publish_status_("training mode off; record now ignored");
    return;
  }
  ESP_LOGI(TAG, "Record now (prompted)");
  this->snapshot_(LABEL_PROMPTED, "prompted", this->default_word_);
}

void OlsenWakeCapture::set_trainer_token(const std::string &token) {
  // The placeholder is what the entity shows for a saved token; sending it back keeps the saved one.
  if (token != TOKEN_PLACEHOLDER) {
    strlcpy(this->settings_.token, token.c_str(), OLSEN_TOKEN_LEN);
    this->save_settings_();
  }
  this->publish_token_state_();
}

const char *OlsenWakeCapture::label_name_(uint8_t label) const { return LABELS[label > 5 ? 0 : label]; }

std::string OlsenWakeCapture::iso_utc_now_() const {
  time_t now = ::time(nullptr);
  if (now < 1600000000)  // clock not synced
    return "";
  struct tm t;
  gmtime_r(&now, &t);
  char buf[24];
  strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &t);
  return buf;
}

void OlsenWakeCapture::publish_status_(const std::string &status) {
  this->status_ = status;
  if (this->status_sensor_ != nullptr)
    this->status_sensor_->publish_state(status);
  if (this->clip_count_sensor_ != nullptr) {
    int n = 0;
    for (auto &c : this->clips_)
      if (c.used)
        n++;
    this->clip_count_sensor_->publish_state(n);
  }
  if (this->clips_sent_sensor_ != nullptr)
    this->clips_sent_sensor_->publish_state(this->clips_uploaded_total_);
}


// The upload task must not touch the API. Hand the text to loop().
void OlsenWakeCapture::queue_status_(const char *status) {
  if (this->clip_mutex_ != nullptr)
    xSemaphoreTake(this->clip_mutex_, portMAX_DELAY);
  this->upload_status_ = status;
  this->upload_status_pending_ = true;
  if (this->clip_mutex_ != nullptr)
    xSemaphoreGive(this->clip_mutex_);
}

// ---------------------------------------------------------------- upload
void OlsenWakeCapture::upload_task_trampoline_(void *arg) {
  static_cast<OlsenWakeCapture *>(arg)->upload_loop_();
}

void OlsenWakeCapture::start_upload_task_() {
  if (this->upload_task_ != nullptr)
    return;
  // The stack goes to PSRAM: the task lives forever and only waits, reads clips and talks HTTP. It
  // must not write flash (settings are saved from loop()). Internal memory is the fallback.
  if (xTaskCreateWithCaps(OlsenWakeCapture::upload_task_trampoline_, "olsen_upload", 8192, this, 3, &this->upload_task_,
                          MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS)
    xTaskCreate(OlsenWakeCapture::upload_task_trampoline_, "olsen_upload", 8192, this, 3, &this->upload_task_);
}

// Six sent clips used to stay until newer ones replaced them: 576 kB of PSRAM, too little left for a spoken reply.
// The wait leaves room for Home Assistant's verdict, which can relabel a sent clip for up to 8 seconds.
static constexpr uint32_t KEEP_SENT_MS = 30000;

void OlsenWakeCapture::free_sent_clips_() {
  if (this->clip_mutex_ != nullptr)
    xSemaphoreTake(this->clip_mutex_, portMAX_DELAY);
  for (auto &c : this->clips_) {
    if (c.used && c.uploaded && !c.uploading && millis() - c.captured_ms > KEEP_SENT_MS)
      this->free_clip_(c);
  }
  if (this->clip_mutex_ != nullptr)
    xSemaphoreGive(this->clip_mutex_);
}

void OlsenWakeCapture::upload_loop_() {
  for (;;) {
    ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(2000));
    this->free_sent_clips_();
    if (this->stop_session_requested_.exchange(false))
      this->post_stop_session_();
    this->poll_session_();
    this->background_tick_();
    if (this->settings_.url[0] == '\0')
      continue;
    if (wifi::global_wifi_component == nullptr || !wifi::global_wifi_component->is_connected())
      continue;

    for (;;) {
      if (this->hold_uploads_.load())
        break;  // set_voice_busy() wakes this task when the turn and its reply are over
      int slot = -1;
      if (this->clip_mutex_ != nullptr)
        xSemaphoreTake(this->clip_mutex_, portMAX_DELAY);
      for (uint8_t i = 0; i < OLSEN_MAX_CLIPS; i++) {
        Clip &c = this->clips_[i];
        if (c.used && !c.uploaded && !c.uploading && c.upload_attempts < 3 &&
            (c.next_retry_ms == 0 || (int32_t) (millis() - c.next_retry_ms) >= 0)) {
          slot = i;
          c.uploading = true;
          break;
        }
      }
      if (this->clip_mutex_ != nullptr)
        xSemaphoreGive(this->clip_mutex_);
      if (slot < 0)
        break;

      bool ok = this->upload_clip_(this->clips_[slot]);

      if (this->clip_mutex_ != nullptr)
        xSemaphoreTake(this->clip_mutex_, portMAX_DELAY);
      Clip &c = this->clips_[slot];
      c.uploading = false;
      if (ok) {
        c.uploaded = true;
        this->clips_uploaded_total_++;
      } else {
        c.upload_attempts++;
        c.next_retry_ms = millis() + 15000;
        this->upload_failures_++;
      }
      uint32_t id = c.id;
      if (this->clip_mutex_ != nullptr)
        xSemaphoreGive(this->clip_mutex_);

      char buf[80];
      snprintf(buf, sizeof(buf), ok ? "uploaded clip #%u" : "upload failed clip #%u", (unsigned) id);
      this->queue_status_(buf);
    }
  }
}

bool OlsenWakeCapture::upload_clip_(Clip &clip) {
  if (clip.wav == nullptr || this->settings_.url[0] == '\0')
    return false;
  std::string primary = this->upload_url_();
  if (this->post_clip_to_(clip, primary))
    return true;
  std::string fallback = this->fallback_url_;
  if (!fallback.empty() && fallback != primary && this->trainer_base_of_(fallback) != this->trainer_base_()) {
    ESP_LOGW(TAG, "Primary trainer %s failed; trying fallback %s", primary.c_str(), fallback.c_str());
    return this->post_clip_to_(clip, fallback);
  }
  return false;
}

bool OlsenWakeCapture::post_clip_to_(Clip &clip, const std::string &post_url) {
  esp_http_client_config_t cfg = {};
  cfg.url = post_url.c_str();
  cfg.method = HTTP_METHOD_POST;
  cfg.timeout_ms = 10000;
  // The X-* clip headers plus session and auth run past the default 512-byte TX buffer
  // ("Buffer length is small to fit all the headers, required 487 bytes, buffer size 480").
  cfg.buffer_size_tx = 1024;
  esp_http_client_handle_t client = esp_http_client_init(&cfg);
  if (client == nullptr)
    return false;

  std::string device = App.get_name().str();
  char idbuf[12];
  snprintf(idbuf, sizeof(idbuf), "%u", (unsigned) clip.id);

  // Map internal labels to INGEST-API.md values.
  const char *label = "positive";
  const char *event = "wake";
  switch (clip.label) {
    case LABEL_POSITIVE:
      label = "positive";
      event = "wake";
      break;
    case LABEL_PROMPTED:
      label = "positive";
      event = "prompted";
      break;
    case LABEL_FALSE_WAKE:
      label = "false_wake";
      event = "ha_rejected";
      break;
    case LABEL_SESSION_FALSE_WAKE:
      // Its own event: "ha_rejected" means Home Assistant really refused the wake (X-HA-Verdict says which).
      label = "false_wake";
      event = "session_false_wake";
      break;
    case LABEL_REJECTED_POSITIVE:
      // Device fired, HA rejected. Leave unlabeled for review.
      label = "unlabeled";
      event = "ha_rejected";
      break;
    case LABEL_NEGATIVE:
    default:
      label = "background";
      event = "background";
      break;
  }
  const char *speaker = this->speaker_slug_(clip.speaker);
  const char *verdict = clip.ha_verdict == HA_ACCEPTED ? "accepted" : clip.ha_verdict == HA_REJECTED ? "rejected" : "none";
  char notes[160];
  const int gain = this->mic_source_ != nullptr ? (int) this->mic_source_->get_gain_factor() : 0;
  snprintf(notes, sizeof(notes), "speaker=%s room=%s label=%s device_label=%s ha=%s gain=%d", speaker,
           this->room_.c_str(), label, this->label_name_(clip.label), verdict, gain);
  char maxbuf[4], avgbuf[4], cutbuf[4];
  snprintf(maxbuf, sizeof(maxbuf), "%u", (unsigned) clip.score.max);
  snprintf(avgbuf, sizeof(avgbuf), "%u", (unsigned) clip.score.avg);
  snprintf(cutbuf, sizeof(cutbuf), "%u", (unsigned) clip.score.cutoff);

  esp_http_client_set_header(client, "Content-Type", "audio/wav");
  esp_http_client_set_header(client, "X-Audio-Format", "wav");
  esp_http_client_set_header(client, "X-Source-Device", device.c_str());
  esp_http_client_set_header(client, "X-Device", device.c_str());
  esp_http_client_set_header(client, "X-Room", this->room_.c_str());
  esp_http_client_set_header(client, "X-Speaker", speaker);
  esp_http_client_set_header(client, "X-Label", label);
  esp_http_client_set_header(client, "X-Event-Type", event);
  esp_http_client_set_header(client, "X-Wake-Word", clip.word);
  esp_http_client_set_header(client, "X-Captured-At", clip.captured_at);
  esp_http_client_set_header(client, "X-Clip-Id", idbuf);
  esp_http_client_set_header(client, "X-Mic-Channel", "mww");
  esp_http_client_set_header(client, "X-Notes", notes);
  if (clip.score.cutoff != 0) {
    // 0-255, the firmware's own scale (the trainer accepts 0-1 or 0-255).
    esp_http_client_set_header(client, "X-Max-Probability", maxbuf);
    esp_http_client_set_header(client, "X-Average-Probability", avgbuf);
    esp_http_client_set_header(client, "X-Probability-Cutoff", cutbuf);
  }
  if (clip.ha_verdict != HA_NONE)
    esp_http_client_set_header(client, "X-HA-Verdict", verdict);
  if (this->session_id_[0] != '\0')
    esp_http_client_set_header(client, "X-Session-Id", this->session_id_);
  if (this->settings_.token[0] != '\0')
    esp_http_client_set_header(client, "X-Trainer-Token", this->settings_.token);

  // Point at the PSRAM buffer; no internal-RAM copy of the WAV.
  esp_http_client_set_post_field(client, reinterpret_cast<const char *>(clip.wav), static_cast<int>(clip.wav_len));

  esp_err_t err = esp_http_client_perform(client);
  int status = esp_http_client_get_status_code(client);
  esp_http_client_cleanup(client);

  bool ok = (err == ESP_OK && status >= 200 && status < 300);
  ESP_LOGI(TAG, "Upload clip %u -> %s (err=%s status=%d)", (unsigned) clip.id, ok ? "ok" : "failed",
           esp_err_to_name(err), status);
  return ok;
}



// ---------------------------------------------------------------- trainer URL + session poll
std::string OlsenWakeCapture::trainer_base_() const { return trainer_base_of_(this->settings_.url); }

std::string OlsenWakeCapture::trainer_base_of_(const std::string &url) {
  std::string u = url;
  while (!u.empty() && u.back() == '/')
    u.pop_back();
  // strip known endpoint paths so we can build sibling endpoints
  const char *suffixes[] = {"/api/upload_captured_audio_raw", "/api/v1/ingest"};
  for (auto *suf : suffixes) {
    size_t n = strlen(suf);
    if (u.size() >= n && u.compare(u.size() - n, n, suf) == 0) {
      u.resize(u.size() - n);
      break;
    }
  }
  return u;
}

std::string OlsenWakeCapture::upload_url_() const {
  std::string u = this->settings_.url;
  if (u.find("/api/") != std::string::npos)
    return u;
  std::string base = this->trainer_base_();
  // Companion (INGEST-API.md section 2) listens on 8790 and documents /api/v1/ingest.
  // Tater on 8789 uses /api/upload_captured_audio_raw. The companion also aliases the Tater path.
  if (base.find(":8790") != std::string::npos)
    return base + "/api/v1/ingest";
  return base + "/api/upload_captured_audio_raw";
}

void OlsenWakeCapture::background_tick_() {
  if (!this->training() || !this->session_active_)
    return;
  if (strcmp(this->session_mode_, "background") != 0)
    return;
  uint32_t interval = this->background_interval_s_ == 0 ? 20 : this->background_interval_s_;
  if (this->last_background_ms_ != 0 && (millis() - this->last_background_ms_) < interval * 1000)
    return;
  this->last_background_ms_ = millis();
  if (this->clip_mutex_ != nullptr)
    xSemaphoreTake(this->clip_mutex_, portMAX_DELAY);
  this->session_background_pending_ = true;
  if (this->clip_mutex_ != nullptr)
    xSemaphoreGive(this->clip_mutex_);
}

void OlsenWakeCapture::apply_session_json_(const char *json, size_t len) {
  // Minimal parser for the fields we use. Avoids a JSON library dependency.
  auto find_bool = [&](const char *key, bool &out) {
    std::string k = std::string("\"") + key + "\"";
    const char *p = strstr(json, k.c_str());
    if (p == nullptr)
      return;
    p = strchr(p + k.size(), ':');
    if (p == nullptr)
      return;
    p++;
    while (*p == ' ')
      p++;
    if (strncmp(p, "true", 4) == 0)
      out = true;
    else if (strncmp(p, "false", 5) == 0)
      out = false;
  };
  auto find_str = [&](const char *key, char *out, size_t out_len) {
    std::string k = std::string("\"") + key + "\"";
    const char *p = strstr(json, k.c_str());
    if (p == nullptr)
      return;
    p = strchr(p + k.size(), ':');
    if (p == nullptr)
      return;
    p++;
    while (*p == ' ')
      p++;
    if (*p != '"')
      return;
    p++;
    size_t i = 0;
    while (*p && *p != '"' && i + 1 < out_len)
      out[i++] = *p++;
    out[i] = '\0';
  };
  auto find_uint = [&](const char *key, uint32_t &out) {
    std::string k = std::string("\"") + key + "\"";
    const char *p = strstr(json, k.c_str());
    if (p == nullptr)
      return;
    p = strchr(p + k.size(), ':');
    if (p == nullptr)
      return;
    out = strtoul(p + 1, nullptr, 10);
  };

  bool active = false;
  find_bool("active", active);
  char mode[16]{};
  char sid[40]{};
  uint32_t seq = 0;
  uint32_t cap_s = 0;
  uint32_t bg_s = 0;
  find_str("mode", mode, sizeof(mode));
  find_str("session_id", sid, sizeof(sid));
  find_uint("record_now_seq", seq);
  find_uint("capture_seconds", cap_s);
  find_uint("background_interval_s", bg_s);

  if (this->clip_mutex_ != nullptr)
    xSemaphoreTake(this->clip_mutex_, portMAX_DELAY);
  this->last_poll_ok_ms_ = millis();
  this->session_active_ = active;
  strlcpy(this->session_mode_, mode, sizeof(this->session_mode_));
  strlcpy(this->session_id_, sid, sizeof(this->session_id_));
  if (cap_s > 0)
    this->capture_seconds_ = cap_s;
  if (bg_s > 0)
    this->background_interval_s_ = bg_s;
  if (this->record_now_seen_ && seq != this->record_now_seq_ && active)
    this->session_record_pending_ = true;
  this->record_now_seq_ = seq;
  this->record_now_seen_ = true;
  if (this->clip_mutex_ != nullptr)
    xSemaphoreGive(this->clip_mutex_);
}

void OlsenWakeCapture::poll_session_() {
  if (!this->session_supported_ || this->settings_.url[0] == '\0')
    return;
  if (!this->training())
    return;
  if (this->last_poll_ms_ != 0 && (millis() - this->last_poll_ms_) < 2000)
    return;
  this->last_poll_ms_ = millis();

  std::string device = App.get_name().str();
  std::string url = this->trainer_base_() + "/api/v1/devices/" + device + "/session";

  esp_http_client_config_t cfg = {};
  cfg.url = url.c_str();
  cfg.method = HTTP_METHOD_GET;
  cfg.timeout_ms = 4000;
  esp_http_client_handle_t client = esp_http_client_init(&cfg);
  if (client == nullptr)
    return;
  if (this->settings_.token[0] != '\0')
    esp_http_client_set_header(client, "X-Trainer-Token", this->settings_.token);

  esp_err_t err = esp_http_client_open(client, 0);
  if (err != ESP_OK) {
    esp_http_client_cleanup(client);
    return;
  }
  int content_length = esp_http_client_fetch_headers(client);
  int status = esp_http_client_get_status_code(client);
  if (status == 404) {
    // Tater direct: no session endpoint. Capture only from local switches.
    this->session_supported_ = false;
    esp_http_client_close(client);
    esp_http_client_cleanup(client);
    return;
  }
  char buf[768];
  int total = 0;
  if (status == 200) {
    while (total < (int) sizeof(buf) - 1) {
      int r = esp_http_client_read(client, buf + total, sizeof(buf) - 1 - total);
      if (r <= 0)
        break;
      total += r;
    }
    buf[total] = '\0';
    this->apply_session_json_(buf, total);
  }
  (void) content_length;
  esp_http_client_close(client);
  esp_http_client_cleanup(client);
}

void OlsenWakeCapture::post_stop_session_() {
  if (this->settings_.url[0] == '\0') {
    this->queue_status_("no trainer address; session not stopped");
    return;
  }
  std::string device = App.get_name().str();
  std::string url = this->trainer_base_() + "/api/v1/devices/" + device + "/session/stop";
  esp_http_client_config_t cfg = {};
  cfg.url = url.c_str();
  cfg.method = HTTP_METHOD_POST;
  cfg.timeout_ms = 4000;
  esp_http_client_handle_t client = esp_http_client_init(&cfg);
  if (client == nullptr) {
    this->queue_status_("could not stop the session");
    return;
  }
  if (this->settings_.token[0] != '\0')
    esp_http_client_set_header(client, "X-Trainer-Token", this->settings_.token);
  esp_http_client_set_post_field(client, "", 0);
  esp_err_t err = esp_http_client_perform(client);
  int status = esp_http_client_get_status_code(client);
  esp_http_client_cleanup(client);
  ESP_LOGI(TAG, "Stop session -> err=%s status=%d", esp_err_to_name(err), status);
  if (err != ESP_OK) {
    this->queue_status_("trainer not answering; session not stopped");
  } else if (status == 200) {
    this->queue_status_("session stopped");
    this->last_poll_ms_ = 0;  // ask again right away, so the sensor follows
  } else if (status == 404 || status == 405) {
    this->queue_status_("update the trainer to stop sessions from here");
  } else {
    this->queue_status_("trainer refused; session not stopped");
  }
}

// ---------------------------------------------------------------- web page
static const char TRAINING_PAGE[] = R"HTML(<!doctype html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Satellite training</title>
<style>
 body{font-family:-apple-system,system-ui,sans-serif;background:#111418;color:#e8eaed;margin:0;padding:16px}
 h1{font-size:22px;margin:0 0 4px} .sub{color:#9aa0a6;margin-bottom:16px}
 .card{background:#1c2128;border-radius:14px;padding:16px;margin-bottom:14px}
 .row{display:flex;gap:10px;flex-wrap:wrap;align-items:center}
 button{font-size:16px;padding:12px 16px;border-radius:10px;border:0;background:#2d6cdf;color:#fff}
 button.sec{background:#30363d} button.danger{background:#8b2e2e}
 .pill{display:inline-block;padding:6px 12px;border-radius:999px;font-weight:600}
 .on{background:#1f6f3f} .off{background:#5a3a3a}
 input{font-size:16px;padding:10px;border-radius:8px;border:1px solid #444;background:#0d1117;color:#e8eaed;flex:1;min-width:220px}
 table{width:100%;border-collapse:collapse;font-size:14px} td,th{padding:8px 6px;border-bottom:1px solid #2a2f36;text-align:left}
 a{color:#8ab4f8}
</style></head><body>
<h1>Wake word training</h1>
<div class="sub" id="dev">Satellite</div>
<div class="card">
 <div class="row">
  <span id="mode" class="pill off">Training off</span>
  <button id="toggle">Turn training on</button>
 </div>
 <p id="status" class="sub"></p>
</div>
<div class="card">
 <div class="row"><b>Speaker</b>
  <button class="sec sp" data-s="Mike">Mike</button>
  <button class="sec sp" data-s="Donna">Donna</button>
  <button class="sec sp" data-s="Unspecified">Unspecified</button>
 </div>
 <p class="sub">Pick who is about to say the wake word. Clips captured after a detection are tagged with this speaker.</p>
 <div class="row"><button id="bg">Capture background (negative)</button></div>
</div>
<div class="card">
 <b>Trainer URL</b>
 <div class="row" style="margin-top:8px"><input id="url" placeholder="http://trainer:8789/api/v1/clips"><button id="saveurl">Save</button></div>
 <p class="sub">Clips are sent here as 16 kHz mono 16-bit WAV. Leave empty to only keep them on this page.</p>
</div>
<div class="card">
 <div class="row"><b>Clips on this satellite</b><button class="sec" id="retry">Retry uploads</button></div>
 <table><thead><tr><th>#</th><th>Label</th><th>Speaker</th><th>Word</th><th>Upload</th><th></th></tr></thead>
 <tbody id="clips"></tbody></table>
</div>
<script>
async function post(u){await fetch(u,{method:'POST'});refresh()}
async function refresh(){
 const s=await (await fetch('/api/status')).json();
 document.getElementById('dev').textContent=s.device+' · '+s.room+' · '+location.host;
 const m=document.getElementById('mode');
 m.textContent=s.training?'Training on':'Training off';
 m.className='pill '+(s.training?'on':'off');
 document.getElementById('toggle').textContent=s.training?'Turn training off':'Turn training on';
 document.getElementById('toggle').onclick=()=>post('/api/training?on='+(s.training?'0':'1'));
 document.getElementById('status').textContent=s.status+' · captured '+s.captured_total+' · uploaded '+s.uploaded_total;
 document.querySelectorAll('.sp').forEach(b=>{b.style.outline=(b.dataset.s===s.speaker)?'3px solid #8ab4f8':'none';b.onclick=()=>post('/api/speaker?name='+encodeURIComponent(b.dataset.s))});
 const u=document.getElementById('url'); if(document.activeElement!==u) u.value=s.trainer_url;
 const c=await (await fetch('/api/clips')).json();
 document.getElementById('clips').innerHTML=c.clips.map(x=>`<tr><td>${x.id}</td><td>${x.label}</td><td>${x.speaker}</td><td>${x.word}</td><td>${x.uploaded?'uploaded':(x.attempts>=3?'failed':'pending')}</td><td><a href="/api/clip?id=${x.id}">wav</a> · <a href="#" onclick="post('/api/delete?id=${x.id}');return false">delete</a></td></tr>`).join('')||'<tr><td colspan=6>No clips yet</td></tr>';
}
document.getElementById('bg').onclick=()=>post('/api/capture');
document.getElementById('retry').onclick=()=>post('/api/retry');
document.getElementById('saveurl').onclick=()=>post('/api/trainer?url='+encodeURIComponent(document.getElementById('url').value));
refresh(); setInterval(refresh,3000);
</script></body></html>)HTML";

static OlsenWakeCapture *self_of(httpd_req_t *req) { return static_cast<OlsenWakeCapture *>(req->user_ctx); }

static bool query_value(httpd_req_t *req, const char *key, std::string &out) {
  size_t len = httpd_req_get_url_query_len(req) + 1;
  if (len <= 1)
    return false;
  std::string q(len, '\0');
  if (httpd_req_get_url_query_str(req, &q[0], len) != ESP_OK)
    return false;
  char val[OLSEN_URL_LEN * 3];
  if (httpd_query_key_value(q.c_str(), key, val, sizeof(val)) != ESP_OK)
    return false;
  out = url_decode(val);
  return true;
}

// The device web UI (web_server on port 80) reads this API cross-origin from the same host. Only an
// Origin whose host equals this request's Host (port dropped) is echoed, so other sites on the LAN
// still cannot read the clips. Simple GET/POST requests only, so no preflight is needed.
static void allow_same_host_origin(httpd_req_t *req) {
  char origin[96]{};
  char host[64]{};
  if (httpd_req_get_hdr_value_str(req, "Origin", origin, sizeof(origin)) != ESP_OK)
    return;
  if (httpd_req_get_hdr_value_str(req, "Host", host, sizeof(host)) != ESP_OK)
    return;
  const char *o = origin;
  if (strncmp(o, "http://", 7) == 0)
    o += 7;
  else
    return;
  size_t ol = strcspn(o, ":/");
  size_t hl = strcspn(host, ":");
  if (ol == 0 || ol != hl || strncmp(o, host, ol) != 0)
    return;
  static thread_local char echo[96];
  strlcpy(echo, origin, sizeof(echo));
  httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", echo);
  httpd_resp_set_hdr(req, "Vary", "Origin");
}

static esp_err_t send_json(httpd_req_t *req, const std::string &json) {
  allow_same_host_origin(req);
  httpd_resp_set_type(req, "application/json");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  return httpd_resp_send(req, json.c_str(), json.size());
}

void OlsenWakeCapture::start_web_() {
  httpd_config_t config = HTTPD_DEFAULT_CONFIG();
  config.server_port = this->web_port_;
  // Each httpd instance needs its own UDP control port. Step through candidates on retries
  // in case 32769 is taken by another component.
  static const uint16_t ctrl_ports[] = {32769, 32770, 32771, 32766};
  config.ctrl_port = ctrl_ports[this->web_try_count_ % 4];
  this->web_try_count_++;
  config.max_uri_handlers = 12 + this->extra_routes_.size();
  config.max_open_sockets = 3;
  config.lru_purge_enable = true;
  config.stack_size = 8192;

  esp_err_t err = httpd_start(&this->server_, &config);
  if (err != ESP_OK) {
    ESP_LOGW(TAG, "Training web page not started yet: %s (retrying)", esp_err_to_name(err));
    this->server_ = nullptr;
    if (this->clip_mutex_ != nullptr)
      xSemaphoreTake(this->clip_mutex_, portMAX_DELAY);
    this->upload_status_ = std::string("web page error: ") + esp_err_to_name(err) + " (try " +
                           std::to_string(this->web_try_count_) + ", ctrl " +
                           std::to_string(ctrl_ports[(this->web_try_count_ - 1) % 4]) + ")";
    this->upload_status_pending_ = true;
    if (this->clip_mutex_ != nullptr)
      xSemaphoreGive(this->clip_mutex_);
    return;
  }
  this->web_started_ = true;
  this->publish_status_(std::string(this->training() ? "training mode on" : "training mode off") +
                        "; web page on port " + std::to_string(this->web_port_));
  struct Route {
    const char *uri;
    httpd_method_t method;
    esp_err_t (*handler)(httpd_req_t *);
  };
  const Route routes[] = {
      {"/", HTTP_GET, handle_root_},
      {"/api/status", HTTP_GET, handle_status_},
      {"/api/training", HTTP_POST, handle_training_},
      {"/api/speaker", HTTP_POST, handle_speaker_},
      {"/api/trainer", HTTP_POST, handle_trainer_},
      {"/api/capture", HTTP_POST, handle_capture_},
      {"/api/record", HTTP_POST, handle_record_},
      {"/api/clips", HTTP_GET, handle_clips_},
      {"/api/clip", HTTP_GET, handle_clip_},
      {"/api/delete", HTTP_POST, handle_delete_},
      {"/api/retry", HTTP_POST, handle_retry_},
  };
  for (const auto &r : routes) {
    httpd_uri_t u = {};
    u.uri = r.uri;
    u.method = r.method;
    u.handler = r.handler;
    u.user_ctx = this;
    httpd_register_uri_handler(this->server_, &u);
  }
  for (const auto &r : this->extra_routes_) {
    httpd_uri_t u = {};
    u.uri = r.uri;
    u.method = HTTP_GET;
    u.handler = r.handler;
    u.user_ctx = r.ctx;
    httpd_register_uri_handler(this->server_, &u);
  }
  ESP_LOGI(TAG, "Training web page on port %u", this->web_port_);
}

esp_err_t OlsenWakeCapture::handle_root_(httpd_req_t *req) {
  httpd_resp_set_type(req, "text/html");
  return httpd_resp_send(req, TRAINING_PAGE, HTTPD_RESP_USE_STRLEN);
}

static const char *reset_reason_str_() {
  switch (esp_reset_reason()) {
    case ESP_RST_POWERON: return "power_on";
    case ESP_RST_EXT: return "external_pin";
    case ESP_RST_SW: return "software_restart";
    case ESP_RST_PANIC: return "panic";
    case ESP_RST_INT_WDT: return "interrupt_watchdog";
    case ESP_RST_TASK_WDT: return "task_watchdog";
    case ESP_RST_WDT: return "other_watchdog";
    case ESP_RST_DEEPSLEEP: return "deep_sleep";
    case ESP_RST_BROWNOUT: return "brownout";
    case ESP_RST_SDIO: return "sdio";
    case ESP_RST_USB: return "usb";
    case ESP_RST_JTAG: return "jtag";
    case ESP_RST_EFUSE: return "efuse";
    case ESP_RST_PWR_GLITCH: return "power_glitch";
    case ESP_RST_CPU_LOCKUP: return "cpu_lockup";
    default: return "unknown";
  }
}

esp_err_t OlsenWakeCapture::handle_status_(httpd_req_t *req) {
  auto *self = self_of(req);
  int stored = 0;
  if (self->clip_mutex_ != nullptr)
    xSemaphoreTake(self->clip_mutex_, portMAX_DELAY);
  for (auto &c : self->clips_)
    if (c.used)
      stored++;
  std::string status = self->status_;
  std::string last_upload = self->upload_status_;
  bool session_active = self->session_active_;
  std::string session_mode = self->session_mode_;
  if (self->clip_mutex_ != nullptr)
    xSemaphoreGive(self->clip_mutex_);

  std::string j = "{";
  j += "\"device\":\"" + json_escape(App.get_name().c_str()) + "\",";
  j += "\"room\":\"" + json_escape(self->room_.c_str()) + "\",";
  j += "\"training\":" + std::string(self->training() ? "true" : "false") + ",";
  j += "\"speaker\":\"" + std::string(self->speaker_name_(self->settings_.speaker)) + "\",";
  j += "\"trainer_url\":\"" + json_escape(self->settings_.url) + "\",";
  j += "\"status\":\"" + json_escape(status.c_str()) + "\",";
  j += "\"clips_stored\":" + std::to_string(stored) + ",";
  j += "\"captured_total\":" + std::to_string(self->clips_captured_total_) + ",";
  j += "\"uploaded_total\":" + std::to_string(self->clips_uploaded_total_) + ",";
  j += "\"upload_failures\":" + std::to_string(self->upload_failures_) + ",";
  j += "\"last_upload\":\"" + json_escape(last_upload.c_str()) + "\",";
  j += "\"session_active\":" + std::string(session_active ? "true" : "false") + ",";
  j += "\"session_mode\":\"" + json_escape(session_mode.c_str()) + "\",";
  j += "\"token_set\":" + std::string(self->settings_.token[0] != '\0' ? "true" : "false") + ",";
  j += "\"uptime_s\":" + std::to_string(static_cast<unsigned long long>(millis_64() / 1000ULL)) + ",";
  j += "\"reset_reason\":\"" + std::string(reset_reason_str_()) + "\"";
  j += "}";
  return send_json(req, j);
}

esp_err_t OlsenWakeCapture::handle_training_(httpd_req_t *req) {
  auto *self = self_of(req);
  std::string on;
  bool value = !self->training();
  if (query_value(req, "on", on))
    value = (on == "1" || on == "true");
  self->queue_web_cmd_(value ? WEB_TRAINING_ON : WEB_TRAINING_OFF);
  return send_json(req, "{\"ok\":true}");
}

esp_err_t OlsenWakeCapture::handle_speaker_(httpd_req_t *req) {
  auto *self = self_of(req);
  std::string name;
  if (query_value(req, "name", name)) {
    for (uint8_t i = 0; i < 3; i++) {
      if (name == SPEAKERS[i]) {
        if (self->clip_mutex_ != nullptr)
          xSemaphoreTake(self->clip_mutex_, portMAX_DELAY);
        self->web_speaker_ = i;
        if (self->clip_mutex_ != nullptr)
          xSemaphoreGive(self->clip_mutex_);
        self->queue_web_cmd_(WEB_SPEAKER);
        break;
      }
    }
  }
  return send_json(req, "{\"ok\":true}");
}

esp_err_t OlsenWakeCapture::handle_trainer_(httpd_req_t *req) {
  auto *self = self_of(req);
  std::string url;
  if (query_value(req, "url", url)) {
    if (self->clip_mutex_ != nullptr)
      xSemaphoreTake(self->clip_mutex_, portMAX_DELAY);
    strlcpy(self->web_url_, url.c_str(), OLSEN_URL_LEN);
    if (self->clip_mutex_ != nullptr)
      xSemaphoreGive(self->clip_mutex_);
    self->queue_web_cmd_(WEB_URL);
  }
  return send_json(req, "{\"ok\":true}");
}

esp_err_t OlsenWakeCapture::handle_capture_(httpd_req_t *req) {
  auto *self = self_of(req);
  self->queue_web_cmd_(WEB_CAPTURE);
  return send_json(req, "{\"ok\":true}");
}

esp_err_t OlsenWakeCapture::handle_record_(httpd_req_t *req) {
  self_of(req)->queue_web_cmd_(WEB_RECORD);
  return send_json(req, "{\"ok\":true}");
}

esp_err_t OlsenWakeCapture::handle_retry_(httpd_req_t *req) {
  self_of(req)->queue_web_cmd_(WEB_RETRY);
  return send_json(req, "{\"ok\":true}");
}

esp_err_t OlsenWakeCapture::handle_clips_(httpd_req_t *req) {
  auto *self = self_of(req);
  std::string j = "{\"clips\":[";
  bool first = true;
  if (self->clip_mutex_ != nullptr)
    xSemaphoreTake(self->clip_mutex_, portMAX_DELAY);
  for (auto &c : self->clips_) {
    if (!c.used)
      continue;
    if (!first)
      j += ",";
    first = false;
    j += "{\"id\":" + std::to_string(c.id);
    j += ",\"label\":\"" + std::string(self->label_name_(c.label)) + "\"";
    j += ",\"speaker\":\"" + std::string(self->speaker_name_(c.speaker)) + "\"";
    j += ",\"word\":\"" + json_escape(c.word) + "\"";
    j += ",\"trigger\":\"" + json_escape(c.trigger) + "\"";
    j += ",\"captured_at\":\"" + json_escape(c.captured_at) + "\"";
    j += ",\"bytes\":" + std::to_string(c.wav_len);
    j += ",\"uploaded\":" + std::string(c.uploaded ? "true" : "false");
    j += ",\"attempts\":" + std::to_string(c.upload_attempts);
    j += "}";
  }
  if (self->clip_mutex_ != nullptr)
    xSemaphoreGive(self->clip_mutex_);
  j += "]}";
  return send_json(req, j);
}

esp_err_t OlsenWakeCapture::handle_clip_(httpd_req_t *req) {
  auto *self = self_of(req);
  std::string ids;
  if (!query_value(req, "id", ids)) {
    httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "missing id");
    return ESP_FAIL;
  }
  uint32_t id = strtoul(ids.c_str(), nullptr, 10);
  if (self->clip_mutex_ != nullptr)
    xSemaphoreTake(self->clip_mutex_, portMAX_DELAY);
  Clip *found = nullptr;
  for (auto &c : self->clips_) {
    if (c.used && c.id == id) {
      found = &c;
      break;
    }
  }
  if (found == nullptr || found->wav == nullptr) {
    if (self->clip_mutex_ != nullptr)
      xSemaphoreGive(self->clip_mutex_);
    httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "no such clip");
    return ESP_FAIL;
  }
  // Copy out so the clip can't be freed mid-send.
  size_t len = found->wav_len;
  RAMAllocator<uint8_t> alloc;
  uint8_t *copy = alloc.allocate(len);
  if (copy != nullptr)
    memcpy(copy, found->wav, len);
  if (self->clip_mutex_ != nullptr)
    xSemaphoreGive(self->clip_mutex_);
  if (copy == nullptr) {
    httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "no memory");
    return ESP_FAIL;
  }
  allow_same_host_origin(req);
  httpd_resp_set_type(req, "audio/wav");
  char disp[48];
  snprintf(disp, sizeof(disp), "attachment; filename=\"clip-%u.wav\"", (unsigned) id);
  httpd_resp_set_hdr(req, "Content-Disposition", disp);
  esp_err_t err = httpd_resp_send(req, reinterpret_cast<const char *>(copy), len);
  alloc.deallocate(copy, len);
  return err;
}

esp_err_t OlsenWakeCapture::handle_delete_(httpd_req_t *req) {
  auto *self = self_of(req);
  std::string ids;
  if (query_value(req, "id", ids)) {
    uint32_t id = strtoul(ids.c_str(), nullptr, 10);
    if (self->clip_mutex_ != nullptr)
      xSemaphoreTake(self->clip_mutex_, portMAX_DELAY);
    for (auto &c : self->clips_) {
      if (c.used && c.id == id && !c.uploading) {
        self->free_clip_(c);
        break;
      }
    }
    if (self->clip_mutex_ != nullptr)
      xSemaphoreGive(self->clip_mutex_);
  }
  return send_json(req, "{\"ok\":true}");
}

}  // namespace olsen_wake_capture
}  // namespace esphome

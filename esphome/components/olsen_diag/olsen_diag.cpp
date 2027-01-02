#include "olsen_diag.h"
#include "log_filter.h"

#include "esphome/components/logger/logger.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"

#include <esp_heap_caps.h>
#include <esp_random.h>
#include <esp_wifi.h>

#include <algorithm>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace esphome::olsen_diag {

static const char *const TAG = "olsen_diag";
static constexpr uint32_t INTERNAL = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
static constexpr size_t LOW_BYTES = 30000;
static constexpr size_t OK_BYTES = 45000;
static constexpr uint32_t SILENT_MS = 8000;
static constexpr uint32_t BLOCKED_MS = 2000;

void OlsenDiag::setup() {
  this->buf_ = RAMAllocator<char>(RAMAllocator<char>::ALLOC_EXTERNAL).make_unique_array_for_overwrite(this->size_);
  if (!this->buf_) {
    ESP_LOGE(TAG, "No memory for the flight recorder");
    this->mark_failed();
    return;
  }
  this->boot_id_ = esp_random();
  logger::global_logger->add_log_callback(this, OlsenDiag::on_log_);
  this->capture_->add_route("/api/diag", handle_state_, this);
  this->capture_->add_route("/api/diag/log", handle_log_, this);
  this->problems_sensor_->publish_state(0);
  this->last_problem_sensor_->publish_state("None since the restart");
}

void OlsenDiag::dump_config() {
  ESP_LOGCONFIG(TAG, "Flight recorder: %u KB, /api/diag on the training page's port",
                static_cast<unsigned>(this->size_ / 1024));
}

void OlsenDiag::on_log_(void *self, uint8_t level, const char *tag, const char *message, size_t len) {
  if (!keep_line(level, tag, message))
    return;
  // Drop the colour codes and keep one line per record.
  char line[400];
  size_t at = 0;
  for (size_t i = 0; i < len && at < sizeof(line) - 1; i++) {
    if (message[i] == '\x1b') {
      while (i < len && message[i] != 'm')
        i++;
      continue;
    }
    if (message[i] != '\r')
      line[at++] = message[i] == '\n' ? ' ' : message[i];
  }
  static_cast<OlsenDiag *>(self)->add_(line, at);
}

void OlsenDiag::add_(const char *line, size_t len) {
  char stamp[16];
  const int n = snprintf(stamp, sizeof(stamp), "%" PRIu32 " ", millis());
  LockGuard lock(this->mutex_);
  auto put = [this](const char *data, size_t size) {
    const size_t pos = this->head_ % this->size_;
    const size_t first = std::min(size, this->size_ - pos);
    memcpy(this->buf_.get() + pos, data, first);
    memcpy(this->buf_.get(), data + first, size - first);
    this->head_ += size;
  };
  put(stamp, n);
  put(line, len);
  put("\n", 1);
}

void OlsenDiag::sample_(const char *why) {
  const auto s = this->loopback_->get_stats();
  multi_heap_info_t heap;
  heap_caps_get_info(&heap, INTERNAL);
  int rssi = 0;
  esp_wifi_sta_get_rssi(&rssi);
  char line[340];
  const int n = snprintf(line, sizeof(line),
                         "[S] %s free=%u largest=%u lowest=%u blocks=%u psram=%u psram_largest=%u rssi=%d written=%" PRIu32
                         " played=%" PRIu32 " open=%" PRId32 " resets=%" PRIu32 " missed=%" PRIu32 " blocked_ms=%" PRIu32
                         " run=%d stop=%d restart=%d speaking=%d",
                         why, (unsigned) heap.total_free_bytes, (unsigned) heap.largest_free_block,
                         (unsigned) std::min(this->lowest_, heap.total_free_bytes), (unsigned) heap.allocated_blocks,
                         (unsigned) heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
                         (unsigned) heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM), rssi, s.committed, s.played, s.lead,
                         s.resyncs, s.lost_total, s.blocked_ms, s.output_running, s.output_stopped, s.restart_pending,
                         this->speaking_);
  if (n > 0)
    this->add_(line, std::min<size_t>(n, sizeof(line) - 1));
}

void OlsenDiag::problem_(const char *what) {
  ++this->problems_;
  ESP_LOGW(TAG, "Problem %" PRIu32 ": %s", this->problems_, what);
  this->sample_("problem");
  this->problems_sensor_->publish_state(this->problems_);
  this->last_problem_sensor_->publish_state(what);
}

void OlsenDiag::set_speaking(bool speaking) {
  if (speaking == this->speaking_)
    return;
  this->speaking_ = speaking;
  if (speaking) {
    this->speaking_since_ms_ = millis();
    this->speaking_start_played_ = this->loopback_->get_stats().played;
    this->heard_ = this->reported_ = false;
  }
  this->sample_(speaking ? "speak_start" : "speak_end");
}

void OlsenDiag::check_playback_() {
  const auto s = this->loopback_->get_stats();
  if (s.resyncs != this->seen_resyncs_) {
    this->seen_resyncs_ = s.resyncs;
    this->problem_("Playback counts were wrong and were repaired");
  }
  if (!this->speaking_)
    return;
  if (s.played != this->speaking_start_played_)
    this->heard_ = true;
  if (this->reported_)
    return;
  if (s.blocked_ms > BLOCKED_MS) {
    this->reported_ = true;
    this->problem_("Playback blocked: the speaker refuses new sound");
  } else if (!this->heard_ && millis() - this->speaking_since_ms_ > SILENT_MS) {
    this->reported_ = true;
    this->problem_("No sound 8 seconds into a reply or announcement");
  }
}

void OlsenDiag::check_memory_() {
  multi_heap_info_t heap;
  heap_caps_get_info(&heap, INTERNAL);
  this->lowest_ = std::min(this->lowest_, heap.total_free_bytes);
  if (!this->low_) {
    if (heap.total_free_bytes >= LOW_BYTES) {
      if (!this->speaking_ && heap.total_free_bytes >= OK_BYTES) {
        this->base_blocks_ = heap.allocated_blocks;
        this->base_used_ = heap.total_allocated_bytes;
      }
      return;
    }
    this->low_ = true;
    this->low_since_ms_ = millis();
    this->low_min_ = heap.total_free_bytes;
    // The average size of what was added tells what took it: about 1.6 kB each is network traffic.
    const int32_t blocks = static_cast<int32_t>(heap.allocated_blocks - this->base_blocks_);
    const int32_t bytes = static_cast<int32_t>(heap.total_allocated_bytes - this->base_used_);
    char what[160];
    snprintf(what, sizeof(what), "Low memory: %u bytes free; %" PRId32 " bytes more in %" PRId32 " more blocks",
             (unsigned) heap.total_free_bytes, bytes, blocks);
    this->problem_(what);
    return;
  }
  this->low_min_ = std::min(this->low_min_, heap.total_free_bytes);
  if (heap.total_free_bytes >= OK_BYTES) {
    this->low_ = false;
    ESP_LOGW(TAG, "Memory is back after %" PRIu32 " ms; lowest seen %u bytes", millis() - this->low_since_ms_,
             (unsigned) this->low_min_);
  }
}

void OlsenDiag::loop() {
  const uint32_t now = millis();
  if (now - this->last_check_ms_ < 250)
    return;
  this->last_check_ms_ = now;
  this->check_memory_();
  this->check_playback_();
  const uint32_t every = this->low_ ? 1000 : (this->speaking_ ? 2000 : 60000);
  if (now - this->last_sample_ms_ >= every) {
    this->last_sample_ms_ = now;
    this->sample_("tick");
  }
}

esp_err_t OlsenDiag::handle_state_(httpd_req_t *req) {
  auto *self = static_cast<OlsenDiag *>(req->user_ctx);
  const auto s = self->loopback_->get_stats();
  uint64_t head;
  {
    LockGuard lock(self->mutex_);
    head = self->head_;
  }
  char json[512];
  const int n = snprintf(
      json, sizeof(json),
      "{\"boot\":%" PRIu32 ",\"uptime_ms\":%" PRIu64 ",\"millis\":%" PRIu32 ",\"head\":%" PRIu64
      ",\"problems\":%" PRIu32 ",\"free\":%u,\"largest\":%u,\"lowest\":%u,\"psram\":%u,\"psram_largest\":%u,\"written\":%" PRIu32 ",\"played\":%" PRIu32
      ",\"open\":%" PRId32 ",\"resets\":%" PRIu32 ",\"missed\":%" PRIu32 ",\"blocked_ms\":%" PRIu32 "}",
      self->boot_id_, millis_64(), millis(), head, self->problems_, (unsigned) heap_caps_get_free_size(INTERNAL),
      (unsigned) heap_caps_get_largest_free_block(INTERNAL), (unsigned) std::min(self->lowest_, heap_caps_get_free_size(INTERNAL)),
      (unsigned) heap_caps_get_free_size(MALLOC_CAP_SPIRAM), (unsigned) heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM),
      s.committed, s.played, s.lead, s.resyncs, s.lost_total, s.blocked_ms);
  httpd_resp_set_type(req, "application/json");
  return httpd_resp_send(req, json, n);
}

esp_err_t OlsenDiag::handle_log_(httpd_req_t *req) {
  auto *self = static_cast<OlsenDiag *>(req->user_ctx);
  uint64_t pos = 0;
  char query[48], value[24];
  if (httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK &&
      httpd_query_key_value(query, "after", value, sizeof(value)) == ESP_OK)
    pos = strtoull(value, nullptr, 10);
  uint64_t end;
  {
    LockGuard lock(self->mutex_);
    end = self->head_;
    const uint64_t oldest = end > self->size_ ? end - self->size_ : 0;
    // A position from before a restart starts over
    if (pos > end || pos < oldest)
      pos = oldest;
  }
  char next[24], boot[16];
  snprintf(next, sizeof(next), "%" PRIu64, end);
  snprintf(boot, sizeof(boot), "%" PRIu32, self->boot_id_);
  httpd_resp_set_type(req, "text/plain");
  httpd_resp_set_hdr(req, "X-Diag-Next", next);
  httpd_resp_set_hdr(req, "X-Diag-Boot", boot);
  char chunk[1024];
  while (pos < end) {
    size_t n;
    {
      LockGuard lock(self->mutex_);
      const uint64_t oldest = self->head_ > self->size_ ? self->head_ - self->size_ : 0;
      pos = std::max(pos, oldest);
      if (pos >= end)
        break;
      n = std::min<uint64_t>(sizeof(chunk), end - pos);
      const size_t at = pos % self->size_;
      const size_t first = std::min(n, self->size_ - at);
      memcpy(chunk, self->buf_.get() + at, first);
      memcpy(chunk + first, self->buf_.get(), n - first);
    }
    if (httpd_resp_send_chunk(req, chunk, n) != ESP_OK)
      return ESP_FAIL;
    pos += n;
  }
  return httpd_resp_send_chunk(req, nullptr, 0);
}

}  // namespace esphome::olsen_diag

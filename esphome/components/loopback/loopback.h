#pragma once

#ifdef USE_ESP32

#include "playback_ledger.h"  // OLSEN

#include "esphome/components/microphone/microphone.h"
#include "esphome/components/speaker/speaker.h"
#include "esphome/core/component.h"
#include "esphome/core/static_task.h"

#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

namespace esphome::loopback {

class LoopbackMicrophone final : public microphone::Microphone {
 public:
  explicit LoopbackMicrophone(uint32_t rate) { this->audio_stream_info_ = audio::AudioStreamInfo(16, 1, rate); }
  void start() override {
    ++this->listeners_;
    this->state_ = microphone::STATE_RUNNING;
  }
  void stop() override {
    if (this->listeners_ == 0)
      return;
    if (--this->listeners_ == 0)
      this->state_ = microphone::STATE_STOPPED;
  }
  bool has_listeners() const { return this->listeners_ != 0; }
  void publish(int16_t *data, size_t frames, int64_t time) {
    if (this->has_listeners())
      this->publish_audio_({reinterpret_cast<uint8_t *>(data), frames * 2}, this->audio_stream_info_, time);
  }

 protected:
  std::atomic<unsigned> listeners_{};
};

/// OLSEN: what the flight recorder (olsen_diag) reads.
struct LoopbackStats {
  uint32_t committed;
  uint32_t played;
  int32_t lead;
  uint32_t resyncs;
  uint32_t lost_total;
  uint32_t blocked_ms;  // how long the current write has been refused, 0 = not refused
  bool restart_pending;
  bool output_running;
  bool output_stopped;
};

class LoopbackSpeaker : public Component, public speaker::Speaker {
 public:
  LoopbackSpeaker(speaker::Speaker *output, LoopbackMicrophone *mic, uint32_t rate)
      : output_(output), mic_(mic), rate_(rate) {}
  void setup() override;
  void loop() override;
  size_t play(const uint8_t *data, size_t length) override { return this->play(data, length, 0); }
  size_t play(const uint8_t *data, size_t length, TickType_t wait) override;
  void start() override;
  void stop() override {
    this->restart_pending_ = 0;
    this->output_->stop();
  }
  void drain() override {
    this->restart_pending_ = 0;
    this->output_->drain();
  }
  void finish() override {
    this->restart_pending_ = 0;
    this->output_->finish();
  }
  void set_pause_state(bool paused) override { this->output_->set_pause_state(paused); }
  bool get_pause_state() const override { return this->output_->get_pause_state(); }
  bool has_buffered_data() const override { return this->output_->has_buffered_data(); }
  void set_volume(float volume) override { this->output_->set_volume(volume); }
  float get_volume() override { return this->output_->get_volume(); }
  void set_mute_state(bool mute) override { this->output_->set_mute_state(mute); }
  bool get_mute_state() override { return this->output_->get_mute_state(); }
  // OLSEN: false = keep the reference even when this speaker's own volume is 0 or muted. On the Satellite1 those carry
  // OLSEN: the music level only: announcements have their own level (mixer gain plus the DAC level set by
  // OLSEN: audio_gain_reconcile), so they can be audible while the volume seen here is 0. Input the mixer silenced is
  // OLSEN: already zeros by the time it gets here.
  void set_follow_output_volume(bool follow) { this->follow_output_volume_ = follow; }  // OLSEN
  void set_task_stack_in_psram(bool task_stack_in_psram) { this->task_stack_in_psram_ = task_stack_in_psram; }

  LoopbackStats get_stats();  // OLSEN

 protected:
  bool has_unplayed_audio() const override { return !this->output_->is_played_out() && !this->output_->is_stopped(); }
  struct Played {
    int64_t end_us;
    uint32_t offset;
    uint32_t frames;
    uint8_t width;
    uint8_t channels;
    // Mute and volume when the frames played, so a later change does not apply to them.
    bool audible;
  };
  static void microphone_task(void *arg);
  void render_(int16_t *mono, int count, int64_t start_us);
  void on_played_(uint32_t frames, int64_t end_us);
  bool sync_stream_();
  void apply_stream_();
  void release_reference_();
  /// Copies data into the history before the output sees it. Returns how many bytes may be played.
  size_t stage_(const uint8_t *data, size_t length);
  // OLSEN: 262144 instead of upstream's 131072. The Satellite1 plays 32 bit stereo (384 kB/s) through a 500 ms speaker
  // OLSEN: buffer; the smaller history would hold that buffer to about 240 ms. Must stay a power of two. In PSRAM.
  static constexpr uint32_t RING_SIZE = 262144;  // OLSEN
  static constexpr size_t PLAYED_QUEUE_LENGTH = 64;
  speaker::Speaker *output_;
  LoopbackMicrophone *mic_;
  const uint32_t rate_;
  RAMUniquePtr<uint8_t[]> ring_;
  Mutex mutex_;
  StaticTask microphone_task_;
  RAMUniquePtr<uint8_t[]> played_storage_;
  StaticQueue_t played_queue_buffer_;
  QueueHandle_t played_queue_{};
  // OLSEN: committed_ and played_ upstream
  PlaybackLedger ledger_;
  uint32_t last_progress_ms_{};  // OLSEN: last time the output reported or accepted audio
  uint32_t blocked_since_ms_{};  // OLSEN: since when the history refuses writes, 0 = it does not
  uint32_t lost_total_{};        // OLSEN
  uint32_t last_lost_log_ms_{};  // OLSEN
  uint32_t reported_resyncs_{};  // OLSEN
  std::atomic<uint8_t> restart_pending_{};
  uint8_t width_{};
  uint8_t channels_{};
  bool rate_matches_{};
  bool follow_output_volume_{true};  // OLSEN
  bool task_stack_in_psram_{};
  std::atomic<uint8_t> audible_{1};
  std::atomic<uint32_t> lost_{};
#if ESPHOME_LOG_LEVEL >= ESPHOME_LOG_LEVEL_DEBUG
  uint32_t partial_writes_{};
  uint32_t zero_writes_{};
  uint32_t last_write_ms_{};
  uint32_t max_lead_{};
  uint32_t throttled_writes_{};
  bool report_pending_{};
#endif
};

}  // namespace esphome::loopback

#endif  // USE_ESP32

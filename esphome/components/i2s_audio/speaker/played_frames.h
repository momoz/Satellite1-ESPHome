#pragma once
// OLSEN: which part of each DMA buffer was real audio. The speaker task always writes whole buffers and pads them with
// OLSEN: silence; only real frames may be reported as played, as ESPHome's own driver does. Counting the silence made
// OLSEN: "played" run ahead of "written" for as long as the speaker was idle (loopback then blocked all sound).
// Plain C++ without ESP headers, so tests/host can run it on a computer.

#include <cstddef>
#include <cstdint>

namespace esphome {
namespace i2s_audio {

/// One record per DMA buffer handed to the driver, oldest first. Used by the speaker task only.
class PlayedFrames {
 public:
  static constexpr size_t CAPACITY = 32;

  /// A buffer with this many real frames (0 = only silence) was written.
  void push(uint32_t real_frames) {
    if (this->count_ == CAPACITY) {
      // Never lose real frames: whoever waits for them would wait forever.
      this->records_[(this->first_ + this->count_ - 1) % CAPACITY] += real_frames;
      return;
    }
    this->records_[(this->first_ + this->count_) % CAPACITY] = real_frames;
    ++this->count_;
  }

  /// The oldest buffer finished playing. Returns its real frames; 0 for silence or when nothing was recorded.
  uint32_t pop() {
    if (this->count_ == 0)
      return 0;
    const uint32_t real = this->records_[this->first_];
    this->first_ = (this->first_ + 1) % CAPACITY;
    --this->count_;
    return real;
  }

  /// Buffers written and not yet reported as sent. More than the driver holds means a sent event was lost.
  size_t in_flight() const { return this->count_; }

 protected:
  uint32_t records_[CAPACITY]{};
  size_t first_{0};
  size_t count_{0};
};

}  // namespace i2s_audio
}  // namespace esphome

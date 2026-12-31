#pragma once
// OLSEN: bytes handed to the output against bytes it reported as played, with the checks that keep a wrong report from
// OLSEN: ever blocking sound. Plain C++ without ESP headers, so tests/host can run it on a computer.

#include <cstdint>

namespace esphome::loopback {

struct PlaybackLedger {
  uint32_t committed{0};
  uint32_t played{0};
  uint32_t resyncs{0};

  /// Bytes written and not yet played. Slightly negative while a write is still being accounted for.
  int32_t lead() const { return static_cast<int32_t>(this->committed - this->played); }

  /// History that must be kept, in bytes: what is not yet played plus the margin.
  uint32_t used(uint32_t margin) const {
    const int32_t lead = this->lead();
    return (lead > 0 ? static_cast<uint32_t>(lead) : 0) + margin;
  }

  /// The history bounds the lead both ways. Outside it the output's reports are wrong: start again from here.
  bool heal(uint32_t history) {
    const int32_t lead = this->lead();
    const int32_t limit = static_cast<int32_t>(history);
    if (lead <= limit && lead >= -limit)
      return false;
    this->resync();
    return true;
  }

  void resync() {
    this->played = this->committed;
    ++this->resyncs;
  }
};

}  // namespace esphome::loopback

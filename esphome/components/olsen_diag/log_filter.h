#pragma once
// What the flight recorder may keep. Port 8088 has no sign-in, so nothing said in the house and no secret goes in.
// Plain C++, tested by tests/host.
#include <cstdint>
#include <cstring>

namespace esphome::olsen_diag {

/// `level` is ESPHome's: 1 error, 2 warning, 3 info, 4 config, 5 debug.
inline bool keep_line(uint8_t level, const char *tag, const char *message) {
  // These print passwords, tokens, reply addresses or what was said and answered, also in warnings.
  static const char *const never[] = {"text_sensor", "text", "http_request", "json", "web_server", "voice_assistant",
                                      "olsen_wake_capture"};
  static const char *const words[] = {"assword", "oken", "ssid", "SSID", "http://", "https://"};
  for (const char *n : never)
    if (strcmp(tag, n) == 0)
      return false;
  for (const char *w : words)
    if (strstr(message, w) != nullptr)
      return false;
  if (level <= 2)
    return true;
  static const char *const audio[] = {"loopback", "i2s_audio", "mixer", "resampler", "speaker_source", "media_player",
                                      "sendspin", "micro_decoder", "olsen_diag", "crash_report", "wake_mute"};
  for (const char *a : audio)
    if (strncmp(tag, a, strlen(a)) == 0)
      return level <= 5;
  return false;
}

}  // namespace esphome::olsen_diag

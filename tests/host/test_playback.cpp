// Runs on the Mac: scripts/test-host.sh
#include "../../esphome/components/i2s_audio/speaker/played_frames.h"
#include "../../esphome/components/loopback/playback_ledger.h"
#include "../../esphome/components/olsen_diag/log_filter.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <random>

using esphome::i2s_audio::PlayedFrames;
using esphome::loopback::PlaybackLedger;
using esphome::olsen_diag::keep_line;

#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); exit(1); } } while (0)

constexpr uint32_t RING = 262144, MARGIN = 38400, STRIDE = 8, BUF = 240, RATE = 48000;

static uint32_t room(const PlaybackLedger &l) { const uint32_t u = l.used(MARGIN); return u < RING ? RING - u : 0; }

// 12.30-3: silence counted as played, no repair. A reply after `idle_s` seconds of silence finds room or not.
static bool old_firmware_accepts(uint32_t idle_s) {
  PlaybackLedger l;
  for (uint32_t s = 0; s < idle_s; s++) l.played += RATE * STRIDE;
  return room(l) > 0;
}

int main() {
  // The bug: fine for 93 minutes, silent for the next 93, and so on.
  CHECK(old_firmware_accepts(60));
  CHECK(old_firmware_accepts(92 * 60));
  CHECK(!old_firmware_accepts(94 * 60));
  CHECK(!old_firmware_accepts(180 * 60));
  CHECK(old_firmware_accepts(190 * 60));

  // The fixed driver: two days of silence with a reply every hour. Nothing drifts, sound is always accepted.
  {
    PlayedFrames written; PlaybackLedger l; uint64_t in = 0, out = 0; std::deque<int> dma;
    for (int i = 0; i < 4; i++) { written.push(0); dma.push_back(0); }
    const uint64_t buffers = 2ull * 86400 * RATE / BUF, hour = 3600ull * RATE / BUF, reply = 5ull * RATE / BUF;
    for (uint64_t b = 0; b < buffers; b++) {
      const uint64_t at = b % hour;
      const uint32_t real = at < reply ? BUF : (at == reply ? 100 : 0);
      if (real) { CHECK(room(l) >= real * STRIDE); l.committed += real * STRIDE; in += real; }
      written.push(real); dma.push_back(0);
      dma.pop_front();
      const uint32_t p = written.pop(); l.played += p * STRIDE; out += p;
      CHECK(l.lead() >= 0 && l.lead() <= int32_t(4 * BUF * STRIDE));
      CHECK(!l.heal(RING));
    }
    CHECK(in == out && l.lead() == 0 && l.resyncs == 0);
  }

  // Lost sent events: the driver hands back what must have played, and no real frame is lost or counted twice.
  {
    std::mt19937 rng(7); PlayedFrames written; uint64_t in = 0, out = 0;
    for (int i = 0; i < 200000; i++) {
      for (int k = 0; k < 4; k++) { const uint32_t r = rng() % 3 ? rng() % (BUF + 1) : 0; written.push(r); in += r; }
      const int events = 4 - (rng() % 50 == 0 ? rng() % 5 : 0);
      for (int k = 0; k < events; k++) out += written.pop();
      while (written.in_flight() > 4) out += written.pop();
    }
    while (written.in_flight()) out += written.pop();
    CHECK(in == out);
    CHECK(written.pop() == 0);
    for (size_t i = 0; i < PlayedFrames::CAPACITY + 5; i++) written.push(10);
    uint64_t sum = 0; while (written.in_flight()) sum += written.pop();
    CHECK(sum == (PlayedFrames::CAPACITY + 5) * 10);
  }

  // Second layer: with the old driver's wrong reports, the repair alone keeps sound possible at every moment.
  {
    PlaybackLedger l;
    for (uint32_t i = 0; i < 48u * 3600 * 200; i++) { l.played += BUF * STRIDE; l.heal(RING); CHECK(room(l) > 0); }
    CHECK(l.resyncs > 0);
  }
  // Counter wrap with correct reports is not a problem and is not repaired.
  {
    PlaybackLedger l; l.committed = l.played = 0xFFFFFF00u;
    l.committed += 192000; CHECK(l.lead() == 192000 && !l.heal(RING)); l.played += 192000; CHECK(l.lead() == 0);
  }

  // Nothing said and no secret reaches the page.
  CHECK(!keep_line(5, "voice_assistant", "Speech recognised as: \"hello\""));
  CHECK(!keep_line(2, "voice_assistant", "Response: \"hello\""));
  CHECK(!keep_line(5, "text_sensor", "'Web UI Password': Sending state 'x'"));
  CHECK(!keep_line(2, "wifi", "bad password for SSID"));
  CHECK(!keep_line(5, "speaker_source_media_player", "Playing http://ha/api/tts_proxy/abc"));
  CHECK(!keep_line(5, "api", "anything"));
  CHECK(keep_line(2, "wifi", "Disconnected"));
  CHECK(keep_line(5, "loopback.speaker", "Reference output"));
  CHECK(keep_line(1, "http", "failed"));
  puts("host tests passed");
}

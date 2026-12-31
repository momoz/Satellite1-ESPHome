#include "olsen_heap_trace.h"

#include <esp_cpu_utils.h>
#include <esp_debug_helpers.h>
#include <esp_heap_caps.h>
#include <esp_memory_utils.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <atomic>
#include <cinttypes>
#include <cstdio>
#include <cstring>

namespace esphome::olsen_heap_trace {

static constexpr uint32_t INTERNAL = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
static constexpr int DEPTH = 7;

struct Record {
  uint32_t us;
  uint32_t ptr;
  uint32_t size;  // 0 = free
  uint32_t free_bytes;
  char task[12];
  uint32_t pc[DEPTH];
};
static_assert(sizeof(Record) == 56);

static Record *s_records = nullptr;  // PSRAM
static uint32_t s_capacity = 0;
static std::atomic<uint32_t> s_next{0};

static void IRAM_ATTR __attribute__((noinline)) note(void *ptr, size_t size) {
  if (s_records == nullptr || ptr == nullptr || !esp_ptr_internal(ptr) || xPortInIsrContext())
    return;
  const uint32_t i = s_next.fetch_add(1, std::memory_order_relaxed);
  if (i >= s_capacity)
    return;
  Record &r = s_records[i];
  r.us = static_cast<uint32_t>(esp_timer_get_time());
  r.ptr = reinterpret_cast<uint32_t>(ptr);
  r.size = size;
  r.free_bytes = heap_caps_get_free_size(INTERNAL);
  const char *name = xTaskGetSchedulerState() == taskSCHEDULER_NOT_STARTED ? "boot" : pcTaskGetName(nullptr);
  strncpy(r.task, name, sizeof(r.task));
  memset(r.pc, 0, sizeof(r.pc));
  if (size == 0)
    return;
  esp_backtrace_frame_t frame{};
  esp_backtrace_get_start(&frame.pc, &frame.sp, &frame.next_pc);
  for (int d = 0; d < DEPTH + 2; d++) {
    if (d >= 2)
      r.pc[d - 2] = esp_cpu_process_stack_pc(frame.pc);
    if (frame.next_pc == 0 || !esp_backtrace_get_next_frame(&frame))
      break;
  }
}

void OlsenHeapTrace::setup() {
  auto *records = static_cast<Record *>(heap_caps_malloc(this->records_ * sizeof(Record), MALLOC_CAP_SPIRAM));
  if (records == nullptr) {
    this->mark_failed();
    return;
  }
  s_capacity = this->records_;
  s_records = records;
  this->capture_->add_route("/api/diag/heap", handle_, this);
}

esp_err_t OlsenHeapTrace::handle_(httpd_req_t *req) {
  const uint32_t seen = s_next.load();
  const uint32_t n = std::min(seen, s_capacity);
  char head[120];
  const int len = snprintf(head, sizeof(head), "HEAPTRACE1 records=%" PRIu32 " seen=%" PRIu32 " lowest=%u\n", n, seen,
                           (unsigned) heap_caps_get_minimum_free_size(INTERNAL));
  httpd_resp_set_type(req, "application/octet-stream");
  httpd_resp_send_chunk(req, head, len);
  const auto *data = reinterpret_cast<const char *>(s_records);
  for (size_t at = 0, total = n * sizeof(Record); at < total; at += 4096) {
    if (httpd_resp_send_chunk(req, data + at, std::min<size_t>(4096, total - at)) != ESP_OK)
      return ESP_FAIL;
  }
  return httpd_resp_send_chunk(req, nullptr, 0);
}

}  // namespace esphome::olsen_heap_trace

extern "C" {
void IRAM_ATTR esp_heap_trace_alloc_hook(void *ptr, size_t size, uint32_t) {
  esphome::olsen_heap_trace::note(ptr, size == 0 ? 1 : size);
}
void IRAM_ATTR esp_heap_trace_free_hook(void *ptr) { esphome::olsen_heap_trace::note(ptr, 0); }
}

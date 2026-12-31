#pragma once
#include "esphome/components/olsen_wake_capture/olsen_wake_capture.h"
#include "esphome/core/component.h"

namespace esphome::olsen_heap_trace {

/// Test builds only. Serves GET /api/diag/heap: a header line, then the raw records.
class OlsenHeapTrace : public Component {
 public:
  void setup() override;
  float get_setup_priority() const override { return 2000.0f; }  // before everything else
  void set_wake_capture(olsen_wake_capture::OlsenWakeCapture *c) { this->capture_ = c; }
  void set_records(uint32_t n) { this->records_ = n; }

 protected:
  static esp_err_t handle_(httpd_req_t *req);
  olsen_wake_capture::OlsenWakeCapture *capture_{nullptr};
  uint32_t records_{12000};
};

}  // namespace esphome::olsen_heap_trace

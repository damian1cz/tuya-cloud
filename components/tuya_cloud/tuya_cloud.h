#pragma once

#include <atomic>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "esphome/core/component.h"
#include "esphome/core/defines.h"
#include "esphome/core/helpers.h"

#ifdef USE_BINARY_SENSOR
#include "esphome/components/binary_sensor/binary_sensor.h"
#endif
#ifdef USE_TEXT_SENSOR
#include "esphome/components/text_sensor/text_sensor.h"
#endif

#include "datapoint_links.h"
#include "dp_types.h"

namespace esphome::tuya_cloud {

enum class InboundKind : uint8_t {
  DP,
  CONNECTED,
  DISCONNECTED,
  BIND_START,
  ACTIVATED,
  RESET,
  RESET_COMPLETE,
  REBOOT_REQUEST,
};

/// An SDK event copied off the SDK thread, applied on ESPHome's main loop.
struct InboundEvent {
  InboundKind kind;
  uint8_t dp_id{0};
  DpValue value{};
  std::string text;  // BIND_START: bind URL, ACTIVATED: device id
};

class TuyaCloud : public Component {
 public:
  void set_product_id(const char *value) { this->product_id_ = value; }
  void set_uuid(const char *value) { this->uuid_ = value; }
  void set_auth_key(const char *value) { this->auth_key_ = value; }
  void set_software_version(const char *value) { this->software_version_ = value; }
  void set_ota_enabled(bool value) { this->ota_enabled_ = value; }
  void set_sdk_log_level(uint8_t value) { this->sdk_log_level_ = value; }

  void setup() override;
  void loop() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::AFTER_WIFI; }

  /// Any thread (SDK threads included): queue an event for the main loop.
  void push_inbound(InboundEvent &&event);
  /// Any thread: report a DP value once connected; a newer value for the same DP replaces it.
  void queue_report(uint8_t dp_id, DpValue value, bool force = false);
  /// Main loop: remove the cloud binding (tuya_iot_reset), then reboot into bind mode.
  /// Ignored while not paired: the SDK would discard a pending pairing token.
  void request_unbind();

  bool is_connected() const { return this->connected_; }
  bool is_activated() const { return this->activated_; }
  const std::string &get_bind_url() const { return this->bind_url_; }
  const std::string &get_device_id() const { return this->device_id_; }

  template<typename F> void add_on_connected_callback(F &&cb) { this->connected_callbacks_.add(std::forward<F>(cb)); }
  template<typename F> void add_on_disconnected_callback(F &&cb) {
    this->disconnected_callbacks_.add(std::forward<F>(cb));
  }
  template<typename F> void add_on_bind_start_callback(F &&cb) { this->bind_start_callbacks_.add(std::forward<F>(cb)); }
  template<typename F> void add_on_activated_callback(F &&cb) { this->activated_callbacks_.add(std::forward<F>(cb)); }
  template<typename F> void add_on_reset_callback(F &&cb) { this->reset_callbacks_.add(std::forward<F>(cb)); }
  template<typename F> void add_on_datapoint_callback(F &&cb) { this->datapoint_callbacks_.add(std::forward<F>(cb)); }
  /// An on_datapoint trigger handles this DP (only used to log unhandled DPs).
  void note_datapoint_handler(uint8_t dp_id) { this->handled_dp_ids_.push_back(dp_id); }

  void add_datapoint_link(DatapointLink *link) { this->links_.push_back(link); }

#ifdef USE_BINARY_SENSOR
  void set_connected_binary_sensor(binary_sensor::BinarySensor *sensor) { this->connected_binary_sensor_ = sensor; }
  void set_activated_binary_sensor(binary_sensor::BinarySensor *sensor) { this->activated_binary_sensor_ = sensor; }
#endif
#ifdef USE_TEXT_SENSOR
  void set_bind_url_text_sensor(text_sensor::TextSensor *sensor) { this->bind_url_text_sensor_ = sensor; }
  void set_device_id_text_sensor(text_sensor::TextSensor *sensor) { this->device_id_text_sensor_ = sensor; }
  void set_status_text_sensor(text_sensor::TextSensor *sensor) { this->status_text_sensor_ = sensor; }
#endif

  // Tuya-task side (tuya_task.cpp). Called from SDK threads.
  void on_link_change(bool up);
  bool link_up() const { return this->link_up_.load(); }
  const char *get_product_id() const { return this->product_id_; }
  const char *get_uuid() const { return this->uuid_; }

 protected:
  static void task_entry_(void *arg);
  void task_main_();
  /// Tuya task: send pending reports (only while connected).
  void drain_outbound_();

  void apply_inbound_(InboundEvent &event);
  void apply_datapoint_(uint8_t dp_id, const DpValue &value);
  void publish_status_();
  const char *status_text_() const;

  const char *product_id_{""};
  const char *uuid_{""};
  const char *auth_key_{""};
  const char *software_version_{"1.0.0"};
  bool ota_enabled_{true};
  uint8_t sdk_log_level_{3};

  std::atomic<bool> link_up_{false};
  std::atomic<bool> unbind_requested_{false};
  TaskHandle_t task_handle_{nullptr};

  Mutex inbound_lock_;
  std::vector<InboundEvent> inbound_;
  Mutex outbound_lock_;
  PendingReports outbound_;

  // Main-loop state
  bool connected_{false};
  bool ever_connected_{false};
  bool activated_{false};
  bool waiting_for_bind_{false};
  std::string bind_url_;
  std::string device_id_;

  CallbackManager<void()> connected_callbacks_;
  CallbackManager<void()> disconnected_callbacks_;
  CallbackManager<void(const std::string &)> bind_start_callbacks_;
  CallbackManager<void(const std::string &)> activated_callbacks_;
  CallbackManager<void()> reset_callbacks_;
  CallbackManager<void(uint8_t, const DpValue &)> datapoint_callbacks_;
  std::vector<uint8_t> handled_dp_ids_;
  std::vector<DatapointLink *> links_;

#ifdef USE_BINARY_SENSOR
  binary_sensor::BinarySensor *connected_binary_sensor_{nullptr};
  binary_sensor::BinarySensor *activated_binary_sensor_{nullptr};
#endif
#ifdef USE_TEXT_SENSOR
  text_sensor::TextSensor *bind_url_text_sensor_{nullptr};
  text_sensor::TextSensor *device_id_text_sensor_{nullptr};
  text_sensor::TextSensor *status_text_sensor_{nullptr};
#endif
};

/// The single hub instance, used by the SDK's C callbacks.
extern TuyaCloud *global_tuya_cloud;  // NOLINT(cppcoreguidelines-avoid-non-const-global-variables)

}  // namespace esphome::tuya_cloud

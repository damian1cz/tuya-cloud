#include "tuya_cloud.h"

#include <cstring>

#include "esphome/core/application.h"
#include "esphome/core/log.h"

namespace esphome::tuya_cloud {

static const char *const TAG = "tuya_cloud";

// Tuya task: SDK init plus the tuya_iot_yield loop. Priority matches the
// upstream demo's app thread (THREAD_PRIO_1 = 4).
static const uint32_t TASK_STACK_SIZE = 8192;
static const UBaseType_t TASK_PRIORITY = 4;

void TuyaCloud::setup() {
  global_tuya_cloud = this;
  for (auto *link : this->links_)
    link->attach(this);
  this->publish_status_();
  BaseType_t ok = xTaskCreate(TuyaCloud::task_entry_, "tuya_cloud", TASK_STACK_SIZE, this, TASK_PRIORITY,
                              &this->task_handle_);
  if (ok != pdPASS) {
    ESP_LOGE(TAG, "Could not start the Tuya task");
    this->mark_failed();
  }
}

void TuyaCloud::push_inbound(InboundEvent &&event) {
  {
    LockGuard guard(this->inbound_lock_);
    this->inbound_.push_back(std::move(event));
  }
  App.wake_loop_threadsafe();
}

void TuyaCloud::queue_report(uint8_t dp_id, DpValue value, bool force) {
  LockGuard guard(this->outbound_lock_);
  this->outbound_.set(dp_id, std::move(value), force);
}

void TuyaCloud::request_unbind() {
  if (!this->activated_) {
    ESP_LOGW(TAG, "Not paired with Tuya, nothing to unbind");
    return;
  }
  this->unbind_requested_.store(true);
}

void TuyaCloud::loop() {
  std::vector<InboundEvent> events;
  {
    LockGuard guard(this->inbound_lock_);
    if (this->inbound_.empty())
      return;
    events.swap(this->inbound_);
  }
  for (auto &event : events)
    this->apply_inbound_(event);
}

void TuyaCloud::apply_inbound_(InboundEvent &event) {
  switch (event.kind) {
    case InboundKind::DP:
      this->apply_datapoint_(event.dp_id, event.value);
      break;
    case InboundKind::CONNECTED:
      ESP_LOGI(TAG, "Connected to Tuya cloud");
      this->connected_ = true;
      this->ever_connected_ = true;
      this->publish_status_();
      // The app shows correct values only after a full-state report, even for unchanged values.
      for (auto *link : this->links_)
        link->report_current();
      this->connected_callbacks_.call();
      break;
    case InboundKind::DISCONNECTED:
      ESP_LOGW(TAG, "Disconnected from Tuya cloud");
      this->connected_ = false;
      this->publish_status_();
      this->disconnected_callbacks_.call();
      break;
    case InboundKind::BIND_START:
      this->waiting_for_bind_ = true;
      this->bind_url_ = event.text;
      ESP_LOGI(TAG, "Not paired yet. Open this link with the Smart Life / Tuya app to pair: %s",
               this->bind_url_.c_str());
#ifdef USE_TEXT_SENSOR
      if (this->bind_url_text_sensor_ != nullptr)
        this->bind_url_text_sensor_->publish_state(this->bind_url_);
#endif
      this->publish_status_();
      this->bind_start_callbacks_.call(this->bind_url_);
      break;
    case InboundKind::ACTIVATED:
      ESP_LOGI(TAG, "Activated, device id %s", event.text.c_str());
      this->activated_ = true;
      this->waiting_for_bind_ = false;
      this->device_id_ = event.text;
#ifdef USE_TEXT_SENSOR
      if (this->device_id_text_sensor_ != nullptr)
        this->device_id_text_sensor_->publish_state(this->device_id_);
#endif
      this->publish_status_();
      this->activated_callbacks_.call(this->device_id_);
      break;
    case InboundKind::RESET:
      ESP_LOGW(TAG, "Cloud requested a reset (type %d)", (int) event.value.i);
      break;
    case InboundKind::RESET_COMPLETE:
      ESP_LOGW(TAG, "Tuya binding removed, rebooting into bind mode");
      this->reset_callbacks_.call();
      App.safe_reboot();
      break;
    case InboundKind::REBOOT_REQUEST:
      ESP_LOGI(TAG, "Rebooting");
      App.safe_reboot();
      break;
  }
}

void TuyaCloud::apply_datapoint_(uint8_t dp_id, const DpValue &value) {
  bool handled = false;
  for (auto *link : this->links_) {
    if (link->get_dp_id() == dp_id) {
      link->apply(value);
      // Echo the real state: the app keeps showing the commanded value otherwise, also when the
      // command was refused or did not change anything.
      link->report_current();
      handled = true;
    }
  }
  for (uint8_t id : this->handled_dp_ids_)
    handled = handled || id == dp_id;
  if (!handled)
    ESP_LOGD(TAG, "DP %u has no handler", dp_id);
  this->datapoint_callbacks_.call(dp_id, value);
}

const char *TuyaCloud::status_text_() const {
  if (this->connected_)
    return "connected";
  if (this->activated_ && this->ever_connected_)
    return "disconnected";
  if (this->activated_)
    return "activated";
  if (this->waiting_for_bind_)
    return "waiting_for_bind";
  return "unbound";
}

void TuyaCloud::publish_status_() {
#ifdef USE_BINARY_SENSOR
  if (this->connected_binary_sensor_ != nullptr)
    this->connected_binary_sensor_->publish_state(this->connected_);
  if (this->activated_binary_sensor_ != nullptr)
    this->activated_binary_sensor_->publish_state(this->activated_);
#endif
#ifdef USE_TEXT_SENSOR
  if (this->status_text_sensor_ != nullptr)
    this->status_text_sensor_->publish_state(this->status_text_());
#endif
}

void TuyaCloud::dump_config() {
  ESP_LOGCONFIG(TAG,
                "Tuya Cloud:\n"
                "  Product ID: %s\n"
                "  UUID: %s\n"
                "  Auth key: %.4s****\n"
                "  Software version: %s\n"
                "  Cloud OTA: %s",
                this->product_id_, this->uuid_, this->auth_key_, this->software_version_,
                YESNO(this->ota_enabled_));
}

}  // namespace esphome::tuya_cloud

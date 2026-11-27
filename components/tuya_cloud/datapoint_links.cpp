#include "datapoint_links.h"

#include <string>

#include "esphome/core/log.h"
#include "tuya_cloud.h"

namespace esphome::tuya_cloud {

static const char *const TAG = "tuya_cloud.link";

void DatapointLink::report_(const DpValue &value, bool force) {
  if (this->hub_ != nullptr)
    this->hub_->queue_report(this->dp_id_, value, force);
}

void DatapointLink::warn_read_only_() const { ESP_LOGW(TAG, "DP %u is read-only on this device", this->dp_id_); }

void DatapointLink::warn_unexpected_() const {
  ESP_LOGW(TAG, "DP %u: unexpected type/value from cloud, ignored", this->dp_id_);
}

#ifdef USE_SWITCH
void SwitchLink::attach(TuyaCloud *hub) {
  this->hub_ = hub;
  this->entity_->add_on_state_callback([this](bool state) { this->report_(DpValue::make_bool(state), false); });
}

void SwitchLink::apply(const DpValue &value) {
  auto on = coerce_bool(value);
  if (!on.has_value()) {
    this->warn_unexpected_();
    return;
  }
  if (*on) {
    this->entity_->turn_on();
  } else {
    this->entity_->turn_off();
  }
}

void SwitchLink::report_current() { this->report_(DpValue::make_bool(this->entity_->state), true); }
#endif

#ifdef USE_BINARY_SENSOR
void BinarySensorLink::attach(TuyaCloud *hub) {
  this->hub_ = hub;
  this->entity_->add_on_state_callback([this](bool state) { this->report_(DpValue::make_bool(state), false); });
}

void BinarySensorLink::apply(const DpValue &value) { this->warn_read_only_(); }

void BinarySensorLink::report_current() {
  if (this->entity_->has_state())
    this->report_(DpValue::make_bool(this->entity_->state), true);
}
#endif

#ifdef USE_SENSOR
void SensorLink::attach(TuyaCloud *hub) {
  this->hub_ = hub;
  this->entity_->add_on_state_callback([this](float state) { this->report_state_(state, false); });
}

void SensorLink::apply(const DpValue &value) { this->warn_read_only_(); }

void SensorLink::report_current() {
  if (this->entity_->has_state())
    this->report_state_(this->entity_->state, true);
}

void SensorLink::report_state_(float state, bool force) {
  auto scaled = scale_to_dp(state, this->multiply_);
  if (scaled.has_value())
    this->report_(DpValue::make_int(*scaled), force);
}
#endif

#ifdef USE_NUMBER
void NumberLink::attach(TuyaCloud *hub) {
  this->hub_ = hub;
  this->entity_->add_on_state_callback([this](float state) { this->report_state_(state, false); });
}

void NumberLink::apply(const DpValue &value) {
  auto number = coerce_number(value, this->multiply_);
  if (!number.has_value()) {
    this->warn_unexpected_();
    return;
  }
  auto call = this->entity_->make_call();
  call.set_value(*number);
  call.perform();
}

void NumberLink::report_current() {
  if (this->entity_->has_state())
    this->report_state_(this->entity_->state, true);
}

void NumberLink::report_state_(float state, bool force) {
  auto scaled = scale_to_dp(state, this->multiply_);
  if (scaled.has_value())
    this->report_(DpValue::make_int(*scaled), force);
}
#endif

#ifdef USE_SELECT
void SelectLink::attach(TuyaCloud *hub) {
  this->hub_ = hub;
  this->entity_->add_on_state_callback(
      [this](size_t index) { this->report_(DpValue::make_enum(static_cast<uint32_t>(index)), false); });
}

void SelectLink::apply(const DpValue &value) {
  auto index = coerce_select_index(value, this->entity_->size());
  if (!index.has_value()) {
    this->warn_unexpected_();
    return;
  }
  auto call = this->entity_->make_call();
  call.set_index(*index);
  call.perform();
}

void SelectLink::report_current() {
  auto index = this->entity_->active_index();
  if (index.has_value())
    this->report_(DpValue::make_enum(static_cast<uint32_t>(*index)), true);
}
#endif

#ifdef USE_TEXT_SENSOR
void TextSensorLink::attach(TuyaCloud *hub) {
  this->hub_ = hub;
  this->entity_->add_on_state_callback(
      [this](const std::string &state) { this->report_(DpValue::make_string(state), false); });
}

void TextSensorLink::apply(const DpValue &value) { this->warn_read_only_(); }

void TextSensorLink::report_current() {
  if (this->entity_->has_state())
    this->report_(DpValue::make_string(this->entity_->state), true);
}
#endif

}  // namespace esphome::tuya_cloud

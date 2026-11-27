#pragma once

#include <string>

#include "esphome/core/automation.h"
#include "esphome/core/helpers.h"
#include "esphome/core/log.h"
#include "dp_types.h"
#include "tuya_cloud.h"

namespace esphome::tuya_cloud {

/// on_datapoint: fires with the DP value as `x` when a cloud command for dp_id of the given type arrives.
template<typename T> class DatapointTrigger : public Trigger<T> {
 public:
  DatapointTrigger(TuyaCloud *hub, uint8_t dp_id, DpType type) : dp_id_(dp_id), type_(type) {
    hub->note_datapoint_handler(dp_id);
    hub->add_on_datapoint_callback([this](uint8_t id, const DpValue &value) { this->on_datapoint_(id, value); });
  }

 protected:
  void on_datapoint_(uint8_t id, const DpValue &value) {
    if (id != this->dp_id_)
      return;
    if (value.type != this->type_) {
      ESP_LOGW("tuya_cloud", "DP %u: cloud sent type %u, on_datapoint expects %u; not run", id,
               static_cast<unsigned>(value.type), static_cast<unsigned>(this->type_));
      return;
    }
    this->trigger(dp_get<T>(value));
  }

  uint8_t dp_id_;
  DpType type_;
};

/// tuya_cloud.report: queue a DP value for the cloud.
template<typename ValueT, typename... Ts> class ReportAction : public Action<Ts...> {
  TEMPLATABLE_VALUE(ValueT, value)

 public:
  ReportAction(TuyaCloud *hub, uint8_t dp_id, DpType type) : hub_(hub), dp_id_(dp_id), type_(type) {}

  void play(const Ts &...x) override {
    this->hub_->queue_report(this->dp_id_, make_dp(this->type_, static_cast<ValueT>(this->value_.value(x...))));
  }

 protected:
  TuyaCloud *hub_;
  uint8_t dp_id_;
  DpType type_;
};

class ConnectedTrigger : public Trigger<> {
 public:
  explicit ConnectedTrigger(TuyaCloud *hub) {
    hub->add_on_connected_callback([this]() { this->trigger(); });
  }
};

class DisconnectedTrigger : public Trigger<> {
 public:
  explicit DisconnectedTrigger(TuyaCloud *hub) {
    hub->add_on_disconnected_callback([this]() { this->trigger(); });
  }
};

class ResetTrigger : public Trigger<> {
 public:
  explicit ResetTrigger(TuyaCloud *hub) {
    hub->add_on_reset_callback([this]() { this->trigger(); });
  }
};

class BindStartTrigger : public Trigger<std::string> {
 public:
  explicit BindStartTrigger(TuyaCloud *hub) {
    hub->add_on_bind_start_callback([this](const std::string &url) { this->trigger(url); });
  }
};

class ActivatedTrigger : public Trigger<std::string> {
 public:
  explicit ActivatedTrigger(TuyaCloud *hub) {
    hub->add_on_activated_callback([this](const std::string &device_id) { this->trigger(device_id); });
  }
};

template<typename... Ts> class UnbindAction : public Action<Ts...>, public Parented<TuyaCloud> {
 public:
  void play(const Ts &...x) override { this->parent_->request_unbind(); }
};

template<typename... Ts> class IsConnectedCondition : public Condition<Ts...>, public Parented<TuyaCloud> {
 public:
  bool check(const Ts &...x) override { return this->parent_->is_connected(); }
};

}  // namespace esphome::tuya_cloud

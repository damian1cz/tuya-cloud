#pragma once

#include <cstdint>

#include "esphome/core/defines.h"
#include "dp_types.h"

#ifdef USE_SWITCH
#include "esphome/components/switch/switch.h"
#endif
#ifdef USE_BINARY_SENSOR
#include "esphome/components/binary_sensor/binary_sensor.h"
#endif
#ifdef USE_SENSOR
#include "esphome/components/sensor/sensor.h"
#endif
#ifdef USE_NUMBER
#include "esphome/components/number/number.h"
#endif
#ifdef USE_SELECT
#include "esphome/components/select/select.h"
#endif
#ifdef USE_TEXT_SENSOR
#include "esphome/components/text_sensor/text_sensor.h"
#endif

namespace esphome::tuya_cloud {

class TuyaCloud;

/// Binds one ESPHome entity to one Tuya data point. Runs on the main loop.
class DatapointLink {
 public:
  explicit DatapointLink(uint8_t dp_id) : dp_id_(dp_id) {}
  virtual ~DatapointLink() = default;
  uint8_t get_dp_id() const { return this->dp_id_; }

  /// Subscribe to entity state changes (called from the hub's setup()).
  virtual void attach(TuyaCloud *hub) = 0;
  /// Apply a value commanded from the cloud.
  virtual void apply(const DpValue &value) = 0;
  /// Queue the current state with force = true (after every (re)connect).
  virtual void report_current() = 0;

 protected:
  void report_(const DpValue &value, bool force);
  void warn_read_only_() const;
  void warn_unexpected_() const;

  uint8_t dp_id_;
  TuyaCloud *hub_{nullptr};
};

#ifdef USE_SWITCH
class SwitchLink : public DatapointLink {
 public:
  SwitchLink(uint8_t dp_id, switch_::Switch *entity) : DatapointLink(dp_id), entity_(entity) {}
  void attach(TuyaCloud *hub) override;
  void apply(const DpValue &value) override;
  void report_current() override;

 protected:
  switch_::Switch *entity_;
};
#endif

#ifdef USE_BINARY_SENSOR
class BinarySensorLink : public DatapointLink {
 public:
  BinarySensorLink(uint8_t dp_id, binary_sensor::BinarySensor *entity) : DatapointLink(dp_id), entity_(entity) {}
  void attach(TuyaCloud *hub) override;
  void apply(const DpValue &value) override;
  void report_current() override;

 protected:
  binary_sensor::BinarySensor *entity_;
};
#endif

#ifdef USE_SENSOR
class SensorLink : public DatapointLink {
 public:
  SensorLink(uint8_t dp_id, sensor::Sensor *entity, float multiply)
      : DatapointLink(dp_id), entity_(entity), multiply_(multiply) {}
  void attach(TuyaCloud *hub) override;
  void apply(const DpValue &value) override;
  void report_current() override;

 protected:
  void report_state_(float state, bool force);
  sensor::Sensor *entity_;
  float multiply_;
};
#endif

#ifdef USE_NUMBER
class NumberLink : public DatapointLink {
 public:
  NumberLink(uint8_t dp_id, number::Number *entity, float multiply)
      : DatapointLink(dp_id), entity_(entity), multiply_(multiply) {}
  void attach(TuyaCloud *hub) override;
  void apply(const DpValue &value) override;
  void report_current() override;

 protected:
  void report_state_(float state, bool force);
  number::Number *entity_;
  float multiply_;
};
#endif

#ifdef USE_SELECT
class SelectLink : public DatapointLink {
 public:
  SelectLink(uint8_t dp_id, select::Select *entity) : DatapointLink(dp_id), entity_(entity) {}
  void attach(TuyaCloud *hub) override;
  void apply(const DpValue &value) override;
  void report_current() override;

 protected:
  select::Select *entity_;
};
#endif

#ifdef USE_TEXT_SENSOR
class TextSensorLink : public DatapointLink {
 public:
  TextSensorLink(uint8_t dp_id, text_sensor::TextSensor *entity) : DatapointLink(dp_id), entity_(entity) {}
  void attach(TuyaCloud *hub) override;
  void apply(const DpValue &value) override;
  void report_current() override;

 protected:
  text_sensor::TextSensor *entity_;
};
#endif

}  // namespace esphome::tuya_cloud

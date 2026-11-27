#pragma once

// SDK- and ESPHome-free data point helpers (host unit-tested).

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace esphome::tuya_cloud {

/// Tuya DP value kinds. 0-4 equal the SDK's PROP_BOOL..PROP_BITMAP.
enum class DpType : uint8_t { BOOL = 0, VALUE = 1, STRING = 2, ENUM = 3, BITMAP = 4, RAW = 5 };

struct DpValue {
  DpType type{DpType::BOOL};
  bool b{false};
  int32_t i{0};
  uint32_t u{0};  // ENUM and BITMAP
  std::string s;
  std::vector<uint8_t> raw;

  static DpValue make_bool(bool value);
  static DpValue make_int(int32_t value);
  static DpValue make_enum(uint32_t value);
  static DpValue make_bitmap(uint32_t value);
  static DpValue make_string(std::string value);
  static DpValue make_raw(std::vector<uint8_t> value);

  /// Compares the type and the field that type uses.
  bool operator==(const DpValue &other) const;
};

/// Build a DpValue of `type` from the C++ value an automation produced (tuya_cloud.report).
inline DpValue make_dp(DpType /*type*/, bool value) { return DpValue::make_bool(value); }
inline DpValue make_dp(DpType /*type*/, int32_t value) { return DpValue::make_int(value); }
inline DpValue make_dp(DpType type, uint32_t value) {
  return type == DpType::BITMAP ? DpValue::make_bitmap(value) : DpValue::make_enum(value);
}
inline DpValue make_dp(DpType /*type*/, std::string value) { return DpValue::make_string(std::move(value)); }
inline DpValue make_dp(DpType /*type*/, std::vector<uint8_t> value) { return DpValue::make_raw(std::move(value)); }

/// Read the field of a DpValue that matches the automation argument type T (on_datapoint).
template<typename T> T dp_get(const DpValue &value);
template<> inline bool dp_get<bool>(const DpValue &value) { return value.b; }
template<> inline int32_t dp_get<int32_t>(const DpValue &value) { return value.i; }
template<> inline uint32_t dp_get<uint32_t>(const DpValue &value) { return value.u; }
template<> inline std::string dp_get<std::string>(const DpValue &value) { return value.s; }
template<> inline std::vector<uint8_t> dp_get<std::vector<uint8_t>>(const DpValue &value) { return value.raw; }

/// round(value * multiply) clamped to int32; NaN gives nullopt.
std::optional<int32_t> scale_to_dp(float value, float multiply);

std::optional<bool> coerce_bool(const DpValue &value);
/// VALUE only: value.i / multiply.
std::optional<float> coerce_number(const DpValue &value, float multiply);
/// ENUM only, and only when the index names an existing option.
std::optional<size_t> coerce_select_index(const DpValue &value, size_t option_count);

struct PendingReport {
  uint8_t dp_id;
  DpValue value;
  bool force;  // report even if the SDK thinks the value is unchanged
};

/// Latest value per DP, in first-seen order. Not thread-safe.
class PendingReports {
 public:
  void set(uint8_t dp_id, DpValue value, bool force = false);
  std::vector<PendingReport> take_all();
  bool empty() const { return this->items_.empty(); }
  size_t size() const { return this->items_.size(); }

 protected:
  std::vector<PendingReport> items_;
};

/// Send pending reports: non-RAW DPs in one batch per `force` value, RAW DPs one by one.
/// The SDK rejects a whole batch when one DP does not fit the product schema, so a failed
/// multi-DP batch is retried DP by DP. Returns the ids that still failed.
///   report_objs(const std::vector<const PendingReport *> &batch, bool force) -> bool
///   report_raw(const PendingReport &item) -> bool
template<typename ObjFn, typename RawFn>
std::vector<uint8_t> send_reports(const std::vector<PendingReport> &items, ObjFn report_objs, RawFn report_raw) {
  std::vector<uint8_t> failed;
  for (bool force : {false, true}) {
    std::vector<const PendingReport *> batch;
    for (const auto &item : items) {
      if (item.value.type != DpType::RAW && item.force == force)
        batch.push_back(&item);
    }
    if (batch.empty() || report_objs(batch, force))
      continue;
    if (batch.size() == 1) {
      failed.push_back(batch[0]->dp_id);
      continue;
    }
    for (const auto *item : batch) {
      if (!report_objs(std::vector<const PendingReport *>{item}, force))
        failed.push_back(item->dp_id);
    }
  }
  for (const auto &item : items) {
    if (item.value.type == DpType::RAW && !report_raw(item))
      failed.push_back(item.dp_id);
  }
  return failed;
}

std::string build_bind_url(const std::string &pid, const std::string &uuid);

}  // namespace esphome::tuya_cloud

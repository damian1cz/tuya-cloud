#include "dp_types.h"

#include <cmath>
#include <limits>
#include <utility>

namespace esphome::tuya_cloud {

DpValue DpValue::make_bool(bool value) {
  DpValue v;
  v.type = DpType::BOOL;
  v.b = value;
  return v;
}

DpValue DpValue::make_int(int32_t value) {
  DpValue v;
  v.type = DpType::VALUE;
  v.i = value;
  return v;
}

DpValue DpValue::make_enum(uint32_t value) {
  DpValue v;
  v.type = DpType::ENUM;
  v.u = value;
  return v;
}

DpValue DpValue::make_bitmap(uint32_t value) {
  DpValue v;
  v.type = DpType::BITMAP;
  v.u = value;
  return v;
}

DpValue DpValue::make_string(std::string value) {
  DpValue v;
  v.type = DpType::STRING;
  v.s = std::move(value);
  return v;
}

DpValue DpValue::make_raw(std::vector<uint8_t> value) {
  DpValue v;
  v.type = DpType::RAW;
  v.raw = std::move(value);
  return v;
}

bool DpValue::operator==(const DpValue &other) const {
  if (this->type != other.type)
    return false;
  switch (this->type) {
    case DpType::BOOL:
      return this->b == other.b;
    case DpType::VALUE:
      return this->i == other.i;
    case DpType::ENUM:
    case DpType::BITMAP:
      return this->u == other.u;
    case DpType::STRING:
      return this->s == other.s;
    case DpType::RAW:
      return this->raw == other.raw;
  }
  return false;
}

std::optional<int32_t> scale_to_dp(float value, float multiply) {
  if (std::isnan(value))
    return std::nullopt;
  double scaled = std::round(static_cast<double>(value) * static_cast<double>(multiply));
  if (scaled >= static_cast<double>(std::numeric_limits<int32_t>::max()))
    return std::numeric_limits<int32_t>::max();
  if (scaled <= static_cast<double>(std::numeric_limits<int32_t>::min()))
    return std::numeric_limits<int32_t>::min();
  return static_cast<int32_t>(scaled);
}

std::optional<bool> coerce_bool(const DpValue &value) {
  if (value.type != DpType::BOOL)
    return std::nullopt;
  return value.b;
}

std::optional<float> coerce_number(const DpValue &value, float multiply) {
  if (value.type != DpType::VALUE)
    return std::nullopt;
  return static_cast<float>(value.i) / multiply;
}

std::optional<size_t> coerce_select_index(const DpValue &value, size_t option_count) {
  if (value.type != DpType::ENUM || value.u >= option_count)
    return std::nullopt;
  return static_cast<size_t>(value.u);
}

void PendingReports::set(uint8_t dp_id, DpValue value, bool force) {
  for (auto &item : this->items_) {
    if (item.dp_id == dp_id) {
      item.value = std::move(value);
      item.force = item.force || force;
      return;
    }
  }
  this->items_.push_back(PendingReport{dp_id, std::move(value), force});
}

std::vector<PendingReport> PendingReports::take_all() {
  std::vector<PendingReport> out;
  out.swap(this->items_);
  return out;
}

std::string build_bind_url(const std::string &pid, const std::string &uuid) {
  return "https://smartapp.tuya.com/s/p?p=" + pid + "&uuid=" + uuid + "&v=2.0";
}

}  // namespace esphome::tuya_cloud

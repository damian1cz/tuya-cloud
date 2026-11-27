#pragma once

#include "esphome/core/defines.h"

#ifdef USE_OTA

#include <cstddef>
#include <cstdint>

#include "esphome/components/ota/ota_backend_factory.h"

namespace esphome::tuya_cloud {

class TuyaCloud;

/// OtaSession backend that writes through ESPHome's own OTA backend. The backend takes
/// ESPHome's update lock in begin() and refuses while another OTA (ESPHome, web) is running.
class IdfOtaAdapter {
 public:
  bool begin(size_t size);
  bool write(const uint8_t *data, size_t len);
  bool end();
  void abort();

 protected:
  ota::OTABackendPtr backend_{};
};

/// Register the SDK OTA callbacks (must run before tuya_iot_init).
void install_tuya_ota(TuyaCloud *hub);
/// The SDK reported a download fault.
void tuya_ota_fault();
/// Abort a session that stopped making progress (called from the Tuya task loop).
void tuya_ota_tick();

}  // namespace esphome::tuya_cloud

#endif  // USE_OTA

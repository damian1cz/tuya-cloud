// Tuya cloud OTA -> ESPHome OTA backend. The SDK calls these callbacks on its own `tuya_ota`
// thread (4086-byte stack), so they stay shallow and log the stack high-water mark.

#include "tuya_ota.h"

#ifdef USE_OTA

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "esphome/core/hal.h"
#include "esphome/core/helpers.h"
#include "esphome/core/log.h"
#include "ota_session.h"
#include "tuya_cloud.h"

extern "C" {
#include "core_ota.h"
}

namespace esphome::tuya_cloud {

static const char *const TAG = "tuya_cloud.ota";
// While bytes are outstanding the SDK resumes dropped downloads and itself gives up after 180 s
// in total (reporting a fault); once every byte is in, finish must follow (else the image check failed).
static const uint32_t OTA_STALL_TIMEOUT_MS = 200000;
static const uint32_t OTA_FINISH_TIMEOUT_MS = 60000;

bool IdfOtaAdapter::begin(size_t size) {
  this->backend_ = ota::make_ota_backend();
  if (this->backend_ == nullptr)
    return false;
  auto result = this->backend_->begin(size);
  if (result != ota::OTA_RESPONSE_OK) {
    ESP_LOGW(TAG, "OTA backend refused to start (%d); is another update running?", static_cast<int>(result));
    this->backend_->abort();
    this->backend_.reset();
    return false;
  }
  return true;
}

bool IdfOtaAdapter::write(const uint8_t *data, size_t len) {
  // The backend does not modify the buffer (see the OTABackendContract notes).
  return this->backend_ != nullptr &&
         this->backend_->write(const_cast<uint8_t *>(data), len) == ota::OTA_RESPONSE_OK;
}

bool IdfOtaAdapter::end() {
  // On success the backend keeps the update lock until reboot; keep it alive until then.
  return this->backend_ != nullptr && this->backend_->end() == ota::OTA_RESPONSE_OK;
}

void IdfOtaAdapter::abort() {
  if (this->backend_ != nullptr) {
    this->backend_->abort();
    this->backend_.reset();
  }
}

static TuyaCloud *s_hub = nullptr;                                       // NOLINT
static IdfOtaAdapter s_adapter;                                          // NOLINT
static OtaSession<IdfOtaAdapter> s_session(s_adapter, OTA_STALL_TIMEOUT_MS, OTA_FINISH_TIMEOUT_MS);  // NOLINT
static Mutex s_lock;                                                                                 // NOLINT
static uint32_t s_image_size = 0;                                                                    // NOLINT
static int s_last_decile = -1;                                                                       // NOLINT

static void log_stack_watermark(const char *where) {
  ESP_LOGD(TAG, "Stack high-water mark at %s: %u bytes", where,
           static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)));
}

static OPERATE_RET ota_start_notify(uint32_t image_size, TUYA_OTA_TYPE_E type, TUYA_OTA_PATH_E path) {
  if (type != TUYA_OTA_FULL) {
    ESP_LOGW(TAG, "Only full-image Tuya OTA is supported (got type %d)", static_cast<int>(type));
    return OPRT_NOT_SUPPORTED;
  }
  log_stack_watermark("start");
  LockGuard guard(s_lock);
  bool resuming = s_session.state() == OtaSession<IdfOtaAdapter>::State::ACTIVE && image_size == s_image_size;
  if (resuming) {
    ESP_LOGI(TAG, "Tuya OTA download resuming at %u bytes", static_cast<unsigned>(s_session.written()));
  } else {
    s_image_size = image_size;
    s_last_decile = -1;
    ESP_LOGI(TAG, "Tuya OTA started, %u bytes", static_cast<unsigned>(image_size));
  }
  if (!s_session.start(image_size, millis())) {
    ESP_LOGE(TAG, "Tuya OTA could not start");
    return OPRT_COM_ERROR;
  }
  return OPRT_OK;
}

static OPERATE_RET ota_data_process(TUYA_OTA_DATA_T *pack, uint32_t *remain_len) {
  if (remain_len != nullptr)
    *remain_len = 0;  // every byte handed to us is consumed (or the session failed)
  if (pack == nullptr)
    return OPRT_INVALID_PARM;
  LockGuard guard(s_lock);
  if (!s_session.data(pack->offset, pack->data, pack->len, millis())) {
    ESP_LOGE(TAG, "Tuya OTA write failed at offset %u; aborted", static_cast<unsigned>(pack->offset));
    return OPRT_COM_ERROR;
  }
  if (s_image_size > 0) {
    int decile = static_cast<int>((static_cast<uint64_t>(s_session.written()) * 10) / s_image_size);
    if (decile != s_last_decile) {
      s_last_decile = decile;
      ESP_LOGI(TAG, "Tuya OTA %d%%", decile * 10);
    }
  }
  return OPRT_OK;
}

static OPERATE_RET ota_end_notify(BOOL_T reset) {
  log_stack_watermark("end");
  {
    LockGuard guard(s_lock);
    if (!s_session.finish(millis())) {
      ESP_LOGE(TAG, "Tuya OTA image could not be finalized; aborted");
      return OPRT_COM_ERROR;
    }
  }
  ESP_LOGI(TAG, "Tuya OTA complete");
  if (reset && s_hub != nullptr)
    s_hub->push_inbound({InboundKind::REBOOT_REQUEST});
  return OPRT_OK;
}

static const CORE_OTA_CBS_T OTA_CALLBACKS = {
    .start_notify = ota_start_notify,
    .data_process = ota_data_process,
    .end_notify = ota_end_notify,
};

void install_tuya_ota(TuyaCloud *hub) {
  s_hub = hub;
  core_ota_register_cbs(&OTA_CALLBACKS);
}

void tuya_ota_fault() {
  LockGuard guard(s_lock);
  if (s_session.state() == OtaSession<IdfOtaAdapter>::State::ACTIVE)
    ESP_LOGE(TAG, "Tuya OTA download failed; aborted");
  s_session.fault();
}

void tuya_ota_tick() {
  LockGuard guard(s_lock);
  // Read the clock under the lock so it is never older than the last recorded activity.
  if (s_session.tick(millis()))
    ESP_LOGE(TAG, "Tuya OTA stalled (download stopped, or the image check failed); aborted");
}

}  // namespace esphome::tuya_cloud

#endif  // USE_OTA

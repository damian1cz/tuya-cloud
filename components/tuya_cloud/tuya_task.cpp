// Everything in this file runs on the Tuya task or on SDK threads, never on ESPHome's main loop.

#include "tuya_cloud.h"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "esphome/core/hal.h"
#include "esphome/core/log.h"
#include "log_redact.h"
#include "tuya_ota.h"

#include <mbedtls/threading.h>

extern "C" {
#include "cJSON.h"
#include "core_kv.h"
#include "core_log.h"
#include "core_memory.h"
#include "core_mutex.h"
#include "core_netif.h"
#include "core_network.h"
#include "core_sw_timer.h"
#include "core_time_service.h"
#include "core_workq_service.h"
#include "mqtt_bind.h"
#include "tuya_iot.h"
#include "tuya_iot_dp.h"
}

namespace esphome::tuya_cloud {

static const char *const TAG = "tuya_cloud";

// Encrypts the SDK's KV store on backends that use it (the ESP-IDF NVS port ignores it).
// Fixed forever: changing them would orphan existing activation data.
static const char *const KV_SEED = "esphtuya_kvseed1";
static const char *const KV_KEY = "esphtuya_kv_key1";
static const uint8_t SDK_LOG_OFF = 0xFF;
static const int SDK_LOG_BUFFER = 1024;

TuyaCloud *global_tuya_cloud = nullptr;  // NOLINT(cppcoreguidelines-avoid-non-const-global-variables)

static tuya_iot_client_t s_client;  // NOLINT(cppcoreguidelines-avoid-non-const-global-variables)

// With MBEDTLS_THREADING_ALT, mbedtls mutexes fail until mbedtls_threading_set_alt() runs, and the
// SDK only calls it inside tuya_tls_init(). Install the same implementation (core mutexes, identical
// to tuya_tls.c) from static initialization, so mbedtls contexts created earlier by other components
// get working mutexes that the SDK's later, identical installation keeps working with.
// This file sees ESP-IDF's threading_alt.h (SemaphoreHandle_t field), core sees its own (void *):
// same layout, so the handle is converted explicitly.
static void tls_mutex_init(mbedtls_threading_mutex_t *mutex) {
  if (mutex != nullptr)
    mutex->is_valid = core_mutex_create_init(reinterpret_cast<MUTEX_HANDLE *>(&mutex->mutex)) == OPRT_OK;
}

static void tls_mutex_free(mbedtls_threading_mutex_t *mutex) {
  if (mutex == nullptr || !mutex->is_valid)
    return;
  core_mutex_release(static_cast<MUTEX_HANDLE>(mutex->mutex));
  mutex->is_valid = 0;
}

static int tls_mutex_lock(mbedtls_threading_mutex_t *mutex) {
  if (mutex == nullptr || !mutex->is_valid)
    return MBEDTLS_ERR_THREADING_BAD_INPUT_DATA;
  return core_mutex_lock(static_cast<MUTEX_HANDLE>(mutex->mutex)) == OPRT_OK ? 0 : MBEDTLS_ERR_THREADING_MUTEX_ERROR;
}

static int tls_mutex_unlock(mbedtls_threading_mutex_t *mutex) {
  if (mutex == nullptr || !mutex->is_valid)
    return MBEDTLS_ERR_THREADING_BAD_INPUT_DATA;
  return core_mutex_unlock(static_cast<MUTEX_HANDLE>(mutex->mutex)) == OPRT_OK ? 0
                                                                               : MBEDTLS_ERR_THREADING_MUTEX_ERROR;
}

[[maybe_unused]] static const bool s_tls_threading_installed = [] {
  mbedtls_threading_set_alt(tls_mutex_init, tls_mutex_free, tls_mutex_lock, tls_mutex_unlock);
  return true;
}();

static const uint32_t RAW_REPORT_TIMEOUT_S = 3;

static std::atomic<bool> s_bind_announced{false};  // NOLINT(cppcoreguidelines-avoid-non-const-global-variables)

static void sdk_log_output(const char *str) {
  if (str == nullptr)
    return;
  std::string line(str);
  while (!line.empty() && (line.back() == '\n' || line.back() == '\r'))
    line.pop_back();
  // ESPHome logs reach the API and web server; the SDK prints keys and tokens even at INFO.
  if (!line.empty())
    ESP_LOGI(TAG, "%s", redact_secrets(line).c_str());
}

static DpValue dp_value_from_obj(const dp_obj_t &dp) {
  switch (dp.type) {
    case PROP_BOOL:
      return DpValue::make_bool(dp.value.dp_bool);
    case PROP_VALUE:
      return DpValue::make_int(dp.value.dp_value);
    case PROP_STR:
      return DpValue::make_string(dp.value.dp_str != nullptr ? dp.value.dp_str : "");
    case PROP_ENUM:
      return DpValue::make_enum(dp.value.dp_enum);
    case PROP_BITMAP:
    default:
      return DpValue::make_bitmap(dp.value.dp_bitmap);
  }
}

static void fill_dp_obj(dp_obj_t &obj, uint8_t dp_id, const DpValue &value) {
  obj.id = dp_id;
  obj.type = static_cast<dp_prop_tp_t>(value.type);
  obj.time_stamp = 0;
  switch (value.type) {
    case DpType::BOOL:
      obj.value.dp_bool = value.b;
      break;
    case DpType::VALUE:
      obj.value.dp_value = value.i;
      break;
    case DpType::STRING:
      obj.value.dp_str = const_cast<char *>(value.s.c_str());  // valid for the duration of the report call
      break;
    case DpType::ENUM:
      obj.value.dp_enum = value.u;
      break;
    case DpType::BITMAP:
      obj.value.dp_bitmap = value.u;
      break;
    case DpType::RAW:
      break;
  }
}

static void sdk_link_status(CORE_NETIF_LINK_STAT_E stat) {
  bool up = stat == CORE_NETIF_LINK_UP;
  // Same as the upstream demo: bind outbound sockets and LAN broadcasts to the current IP.
  TUYA_IP_ADDR_T addr = 0;
  if (up) {
    NW_IP_S ip{};
    if (core_netif_get_ip(&ip) == OPRT_OK && ip.ip[0] != '\0')
      addr = core_net_str2addr(ip.ip);
  }
  core_network_set_active_ip(addr);
  if (global_tuya_cloud != nullptr)
    global_tuya_cloud->on_link_change(up);
}

static bool sdk_network_check() { return global_tuya_cloud != nullptr && global_tuya_cloud->link_up(); }

static void sdk_event_handler(tuya_iot_client_t *client, tuya_event_msg_t *event) {
  TuyaCloud *hub = global_tuya_cloud;
  if (hub == nullptr || event == nullptr)
    return;
  ESP_LOGD(TAG, "SDK event %d (%s)", event->id, EVENT_ID2STR(event->id));

  switch (event->id) {
    case TUYA_EVENT_BIND_START:
    case TUYA_EVENT_DIRECT_MQTT_CONNECTED:
      if (!s_bind_announced.exchange(true)) {
        hub->push_inbound(
            {InboundKind::BIND_START, 0, {}, build_bind_url(hub->get_product_id(), hub->get_uuid())});
      }
      break;
    case TUYA_EVENT_ACTIVATE_SUCCESSED: {
      const char *devid = tuya_iot_devid_get(client);
      hub->push_inbound({InboundKind::ACTIVATED, 0, {}, devid != nullptr ? devid : ""});
      break;
    }
    case TUYA_EVENT_MQTT_CONNECTED:
      hub->push_inbound({InboundKind::CONNECTED});
      break;
    case TUYA_EVENT_MQTT_DISCONNECT:
      hub->push_inbound({InboundKind::DISCONNECTED});
      break;
    case TUYA_EVENT_RESET:
      hub->push_inbound({InboundKind::RESET, 0, DpValue::make_int(event->value.asInteger)});
      break;
    case TUYA_EVENT_RESET_COMPLETE:
      hub->push_inbound({InboundKind::RESET_COMPLETE});
      break;
    case TUYA_EVENT_DP_RECEIVE_OBJ: {
      const dp_obj_recv_t *recv = event->value.dpobj;
      if (recv == nullptr)
        break;
      for (uint16_t i = 0; i < recv->dpscnt; i++) {
        const dp_obj_t &dp = recv->dps[i];
        hub->push_inbound({InboundKind::DP, dp.id, dp_value_from_obj(dp)});
      }
      break;
    }
    case TUYA_EVENT_DP_RECEIVE_RAW: {
      const dp_raw_recv_t *recv = event->value.dpraw;
      if (recv == nullptr)
        break;
      std::vector<uint8_t> data(recv->dp.data, recv->dp.data + recv->dp.len);
      hub->push_inbound({InboundKind::DP, recv->dp.id, DpValue::make_raw(std::move(data))});
      break;
    }
    default:
      break;
  }
}

void TuyaCloud::drain_outbound_() {
  if (!tuya_iot_is_connected())
    return;
  std::vector<PendingReport> items;
  {
    LockGuard guard(this->outbound_lock_);
    if (this->outbound_.empty())
      return;
    items = this->outbound_.take_all();
  }

  auto report_objs = [](const std::vector<const PendingReport *> &batch, bool force) {
    std::vector<dp_obj_t> objs(batch.size());
    for (size_t i = 0; i < batch.size(); i++)
      fill_dp_obj(objs[i], batch[i]->dp_id, batch[i]->value);
    int rt = tuya_iot_dp_obj_report(&s_client, nullptr, objs.data(), static_cast<uint16_t>(objs.size()),
                                    force ? DP_REPT_NO_FILTER_FLAG : 0);
    if (rt != OPRT_OK && batch.size() == 1)
      ESP_LOGW(TAG, "DP %u report rejected (%d): check its type/range against the product", batch[0]->dp_id, rt);
    return rt == OPRT_OK;
  };
  auto report_raw = [](const PendingReport &item) {
    std::vector<uint8_t> buf(sizeof(dp_raw_t) + item.value.raw.size());
    auto *raw = reinterpret_cast<dp_raw_t *>(buf.data());
    raw->id = item.dp_id;
    raw->len = static_cast<uint16_t>(item.value.raw.size());
    std::memcpy(raw->data, item.value.raw.data(), item.value.raw.size());
    int rt = tuya_iot_dp_raw_report(&s_client, nullptr, raw, RAW_REPORT_TIMEOUT_S);
    if (rt != OPRT_OK)
      ESP_LOGW(TAG, "Raw DP %u report rejected (%d)", item.dp_id, rt);
    return rt == OPRT_OK;
  };
  // A DP that does not fit the product schema fails the whole batch; send_reports retries per DP.
  send_reports(items, report_objs, report_raw);
}

#ifdef USE_OTA
static void sdk_ota_handler(tuya_ota_msg_t *msg, tuya_ota_event_t *event) {
  (void) msg;
  if (event != nullptr && event->id == TUYA_OTA_EVENT_FAULT)
    tuya_ota_fault();
}
#endif

void TuyaCloud::on_link_change(bool up) {
  // Runs on ESP-IDF's event task (small stack): no logging here.
  this->link_up_.store(up);
}

void TuyaCloud::task_entry_(void *arg) {
  static_cast<TuyaCloud *>(arg)->task_main_();
  vTaskDelete(nullptr);
}

void TuyaCloud::task_main_() {
  cJSON_Hooks hooks{};
  hooks.malloc_fn = core_malloc;
  hooks.free_fn = core_free;
  cJSON_InitHooks(&hooks);

  // The log timestamps itself through the time service, so that comes first.
  core_time_service_init();
  if (this->sdk_log_level_ != SDK_LOG_OFF) {
    core_log_init(static_cast<CORE_LOG_LEVEL_E>(this->sdk_log_level_), SDK_LOG_BUFFER, sdk_log_output);
  }

  core_kv_cfg_t kv_cfg{};
  std::snprintf(kv_cfg.seed, sizeof(kv_cfg.seed), "%s", KV_SEED);
  std::snprintf(kv_cfg.key, sizeof(kv_cfg.key), "%s", KV_KEY);
  core_kv_init(&kv_cfg);
  core_sw_timer_init();
  core_workq_init();

  core_netif_set_link_cb(sdk_link_status);

  tuya_iot_config_t config{};
  config.software_ver = this->software_version_;
  config.productkey = this->product_id_;
  config.uuid = this->uuid_;
  config.authkey = this->auth_key_;
  config.event_handler = sdk_event_handler;
  config.network_check = sdk_network_check;
#ifdef USE_OTA
  // Without registered callbacks the SDK refuses firmware data (OPRT_NOT_SUPPORTED).
  if (this->ota_enabled_) {
    install_tuya_ota(this);
    config.ota_handler = sdk_ota_handler;
  }
#endif

  int rt = tuya_iot_init(&s_client, &config);
  if (rt != OPRT_OK) {
    ESP_LOGE(TAG, "tuya_iot_init failed: %d", rt);
    return;
  }
  if (tuya_iot_activated(&s_client)) {
    const char *devid = tuya_iot_devid_get(&s_client);
    this->push_inbound({InboundKind::ACTIVATED, 0, {}, devid != nullptr ? devid : ""});
  }
  tuya_iot_token_get_port_register(&s_client, mqtt_bind_token_get);
  tuya_iot_start(&s_client);

  for (;;) {
    if (this->unbind_requested_.exchange(false)) {
      ESP_LOGW(TAG, "Removing the Tuya binding");
      tuya_iot_reset(&s_client);
    }
    this->drain_outbound_();
#ifdef USE_OTA
    if (this->ota_enabled_)
      tuya_ota_tick();
#endif
    tuya_iot_yield(&s_client);
  }
}

}  // namespace esphome::tuya_cloud

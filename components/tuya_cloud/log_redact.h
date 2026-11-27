#pragma once

#include <string>

namespace esphome::tuya_cloud {

/// Cut an SDK log line right after the first secret-looking marker (key, token, secret, passw, psk,
/// sign; case-insensitive) and append "<redacted>". ESPHome logs are streamed over the API and web
/// server, and the SDK prints keys and tokens even at INFO level. Over-redaction is accepted.
std::string redact_secrets(const std::string &line);

}  // namespace esphome::tuya_cloud

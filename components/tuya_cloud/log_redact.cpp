#include "log_redact.h"

#include <cctype>

namespace esphome::tuya_cloud {

static const char *const SECRET_MARKERS[] = {"key", "token", "secret", "passw", "psk", "sign"};

std::string redact_secrets(const std::string &line) {
  std::string lower(line);
  for (auto &c : lower)
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

  size_t first = std::string::npos;
  size_t cut = 0;
  for (const char *marker : SECRET_MARKERS) {
    size_t pos = lower.find(marker);
    if (pos < first) {
      first = pos;
      cut = pos + std::char_traits<char>::length(marker);
    }
  }
  if (first == std::string::npos)
    return line;
  return line.substr(0, cut) + "<redacted>";
}

}  // namespace esphome::tuya_cloud

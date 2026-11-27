#pragma once

// SDK- and ESPHome-free Tuya OTA session state machine (host unit-tested).

#include <cstddef>
#include <cstdint>

namespace esphome::tuya_cloud {

/// Drives one firmware write through a Backend with:
///   bool begin(size_t size); bool write(const uint8_t *data, size_t len); bool end(); void abort();
///
/// The SDK's downloader resumes after a dropped connection: it announces the same image size
/// again and continues at the byte offset already received, so a repeated start() with the same
/// size keeps the session, and data() checks each chunk's offset. The SDK calls nothing after a
/// failed image check, so tick() aborts a session that stops making progress, which releases
/// ESPHome's update lock for other OTA methods: after `stall_timeout_ms` without data while bytes
/// are outstanding, or `finish_timeout_ms` after the last byte without finish().
template<typename Backend> class OtaSession {
 public:
  enum class State : uint8_t { IDLE, ACTIVE, FAILED, DONE };

  OtaSession(Backend &backend, uint32_t stall_timeout_ms, uint32_t finish_timeout_ms)
      : backend_(backend), stall_timeout_ms_(stall_timeout_ms), finish_timeout_ms_(finish_timeout_ms) {}

  bool start(size_t image_size, uint32_t now_ms) {
    if (this->state_ == State::ACTIVE) {
      if (image_size == this->image_size_) {
        this->last_activity_ms_ = now_ms;  // resume of the same download
        return true;
      }
      this->backend_.abort();
    }
    return this->begin_(image_size, now_ms);
  }

  bool data(uint32_t offset, const uint8_t *data, size_t len, uint32_t now_ms) {
    if (this->state_ != State::ACTIVE)
      return false;
    if (offset != this->written_) {
      if (offset != 0) {
        this->fail_();  // a gap or overlap the backend cannot handle
        return false;
      }
      this->backend_.abort();  // the download restarted from the beginning
      if (!this->begin_(this->image_size_, now_ms))
        return false;
    }
    this->last_activity_ms_ = now_ms;
    if (!this->backend_.write(data, len)) {
      this->fail_();
      return false;
    }
    this->written_ += len;
    return true;
  }

  bool finish(uint32_t /*now_ms*/) {
    if (this->state_ != State::ACTIVE)
      return false;
    if (!this->backend_.end()) {
      this->fail_();
      return false;
    }
    this->state_ = State::DONE;
    return true;
  }

  void fault() {
    if (this->state_ == State::ACTIVE)
      this->fail_();
  }

  bool tick(uint32_t now_ms) {
    if (this->state_ != State::ACTIVE)
      return false;
    // Signed difference: another thread may have recorded activity after `now_ms` was read.
    int32_t idle_ms = static_cast<int32_t>(now_ms - this->last_activity_ms_);
    uint32_t limit = this->written_ >= this->image_size_ ? this->finish_timeout_ms_ : this->stall_timeout_ms_;
    if (idle_ms <= static_cast<int32_t>(limit))
      return false;
    this->fail_();
    return true;
  }

  State state() const { return this->state_; }
  size_t written() const { return this->written_; }

 protected:
  bool begin_(size_t image_size, uint32_t now_ms) {
    this->image_size_ = image_size;
    this->written_ = 0;
    if (!this->backend_.begin(image_size)) {
      this->state_ = State::IDLE;
      return false;
    }
    this->state_ = State::ACTIVE;
    this->last_activity_ms_ = now_ms;
    return true;
  }

  void fail_() {
    this->backend_.abort();
    this->state_ = State::FAILED;
  }

  Backend &backend_;
  uint32_t stall_timeout_ms_;
  uint32_t finish_timeout_ms_;
  uint32_t last_activity_ms_{0};
  size_t image_size_{0};
  size_t written_{0};
  State state_{State::IDLE};
};

}  // namespace esphome::tuya_cloud

#pragma once

#include <cstdint>

#include <atomic>
#include <chrono>
#include <mutex>
#include <optional>

/* -------------------------------------------------------------------------- */

// Media position, extrapolated between two updates.
// Each value is tagged with a seek serial so that stale ones are ignored.
class PlaybackClock {
  using Clock = std::chrono::steady_clock;

 public:
  void set(int64_t pts_us, uint32_t serial) {
    std::lock_guard lock(mutex_);
    base_us_ = pts_us;
    stamp_ = Clock::now();
    serial_ = serial;
    running_ = true;
  }

  std::optional<int64_t> get(uint32_t serial) const {
    std::lock_guard lock(mutex_);
    if (!running_ || serial != serial_) {
      return std::nullopt;
    }
    return now_us();
  }

  int64_t position() const {
    std::lock_guard lock(mutex_);
    return running_ ? now_us() : base_us_;
  }

  void stop() {
    std::lock_guard lock(mutex_);
    if (running_) {
      base_us_ = now_us();
      running_ = false;
    }
  }

  void reset(int64_t pts_us) {
    std::lock_guard lock(mutex_);
    base_us_ = pts_us;
    running_ = false;
  }

 private:
  int64_t now_us() const {
    return base_us_ + std::chrono::duration_cast<std::chrono::microseconds>(
      Clock::now() - stamp_
    ).count();
  }

  mutable std::mutex mutex_;
  Clock::time_point stamp_{};
  int64_t base_us_{0};
  uint32_t serial_{0};
  bool running_{false};
};

/* -------------------------------------------------------------------------- */

// Shared state between the XR thread, the video thread and the audio thread.
struct PlaybackControl {
  std::atomic<bool> paused{true};
  std::atomic<bool> has_audio{false};
  std::atomic<uint32_t> serial{0};
  std::atomic<int64_t> seek_target_us{0};
  std::atomic<int64_t> duration_us{0};

  PlaybackClock clock{};

  void seek(int64_t target_us) {
    int64_t const last = duration_us - 1'000'000;
    if (target_us > last) target_us = last;
    if (target_us < 0) target_us = 0;
    seek_target_us = target_us;
    clock.reset(target_us);
    ++serial;
  }

  void seek_relative(int64_t delta_us) {
    seek(clock.position() + delta_us);
  }

  void set_paused(bool value) {
    if (paused.exchange(value) != value) {
      clock.stop();
    }
  }
};

/* -------------------------------------------------------------------------- */

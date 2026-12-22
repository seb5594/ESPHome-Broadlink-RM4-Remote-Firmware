#pragma once

// When the level of the data pin has to change while a code is sent.
//
// Like protocol.h it has no dependency on ESPHome and is tested on a PC.

#include <cstddef>
#include <cstdint>
#include <span>

namespace esphome::bl3361 {

/// The end of every pulse, counted from the start of the transmission.
///
/// Switching the pin and reading the clock take a few microseconds per pulse.
/// Waiting for the length of every pulse on its own would make each of them that
/// much longer. Counted from the start, a late edge is made up for by the next one.
class PulseSchedule {
 public:
  explicit PulseSchedule(uint32_t now_us) : end_us_(now_us) {}

  /// To be called right after the level changed. Returns the time at which it has
  /// to change again, `duration_us` later.
  uint32_t next(uint32_t now_us, uint32_t duration_us) {
    // After a longer interruption the schedule starts over from now. The late
    // edge is lost anyway, it must not shorten the pulse behind it as well.
    if (static_cast<int32_t>(now_us - this->end_us_) > MAX_CATCH_UP_US)
      this->end_us_ = now_us;
    this->end_us_ += duration_us;
    return this->end_us_;
  }

 protected:
  static constexpr int32_t MAX_CATCH_UP_US = 20;

  uint32_t end_us_;
};

/// How long it takes to send `code` `repeat` times with `gap_us` in between.
inline uint64_t airtime_us(std::span<const int32_t> code, uint32_t repeat, uint32_t gap_us) {
  uint64_t once_us = 0;
  for (const int32_t pulse : code)
    once_us += static_cast<uint64_t>(pulse < 0 ? -static_cast<int64_t>(pulse) : pulse);
  return repeat == 0 ? 0 : once_us * repeat + static_cast<uint64_t>(gap_us) * (repeat - 1);
}

}  // namespace esphome::bl3361

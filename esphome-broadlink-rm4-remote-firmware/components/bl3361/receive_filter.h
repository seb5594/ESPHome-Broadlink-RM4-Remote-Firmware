#pragma once

// Turns the frames of the framer into what a user wants to hear about: one
// event per transmission of a remote.
//
// A key that is held (or pressed once, many remotes repeat their code several
// times) keeps the line busy with short pauses in between. The framer only
// ends a frame at a pause longer than the idle time or when its pulse limit is
// reached, so one press arrives as several frames that each hold a piece of the
// signal: a long preamble without any pause, then the code, its repeats, and
// the same again in the next frame. This filter
//   - cuts every frame into the single transmissions at the pauses
//     (BurstSplitter in frame_match.h),
//   - drops the piece in front of the first pause of a frame that continues
//     the one before, because it starts in the middle of a signal,
//   - drops what comes after the last pause of a frame, which is no complete
//     transmission,
//   - if wanted, only lets a transmission through once it has been seen a
//     second time (`confirm`). The receiver has no squelch and turns noise into
//     random pulses all day long; noise never repeats, a remote always does,
//   - if wanted, swallows a transmission that is the same as the one just
//     before it, so a repeating key gives one event instead of a dozen,
//   - and, if wanted, never hands out more than a few transmissions per second
//     (`max_rate`), so a noisy spot cannot flood Home Assistant with events.
//
// Learning does not use it, that has its own logic for the repeats.
//
// Noise arrives without a break for as long as the device runs. The filter looks
// at the pieces where they are, inside the frame, and only copies what it has to
// remember into memory it keeps. So noise does not wear out the heap.
//
// Like protocol.h it has no dependency on ESPHome and is tested on a PC.

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "frame_match.h"

namespace esphome::bl3361 {

class ReceiveFilter {
 public:
  /// `frame_limit` is the pulse limit of the framer: a frame that reaches it
  /// was cut off, not ended by silence. `repeat_timeout_ms` is how long the
  /// same transmission is taken as a repeat, 0 passes every transmission.
  ReceiveFilter(size_t frame_limit, size_t min_pulses, uint32_t repeat_timeout_ms, uint32_t min_gap_us = 4000)
      : frame_limit_(frame_limit),
        min_pulses_(min_pulses),
        repeat_timeout_ms_(repeat_timeout_ms),
        min_gap_us_(min_gap_us) {}

  /// Pieces with fewer pulses than this are noise.
  void set_min_pulses(size_t min_pulses) { this->min_pulses_ = min_pulses; }
  /// How long the same transmission is taken as a repeat, 0 passes every one.
  void set_repeat_timeout(uint32_t repeat_timeout_ms) { this->repeat_timeout_ms_ = repeat_timeout_ms; }

  /// How often a transmission has to arrive within `window_ms` before it is
  /// handed out. 1 hands out everything at the first sight.
  void set_confirm(uint8_t count, uint32_t window_ms) {
    this->confirm_ = count == 0 ? 1 : count;
    this->confirm_window_ms_ = window_ms;
  }

  /// At most this many transmissions per second, with a burst of the same size.
  /// 0 switches the limit off.
  void set_max_rate(uint32_t per_second) {
    this->max_rate_ = per_second;
    this->tokens_ = per_second * TOKEN_SCALE;
  }

  /// Feeds one frame, `now_ms` is the time it arrived. Returns the
  /// transmissions to publish, oldest first.
  std::vector<std::vector<int32_t>> push(Pulses frame, uint32_t now_ms) {
    BurstSplitter burst(frame, this->min_gap_us_);
    if (this->continues_)
      burst.next();  // the end of a transmission that began in the frame before
    this->continues_ = frame.size() >= this->frame_limit_;

    std::vector<std::vector<int32_t>> out;
    for (Pulses piece = burst.next(); !piece.empty(); piece = burst.next()) {
      if (piece.size() < this->min_pulses_)
        continue;
      if (this->is_repeat_(piece, now_ms)) {
        this->last_ms_ = now_ms;  // a key that is held keeps the window open
        continue;
      }
      if (!this->is_confirmed_(piece, now_ms)) {
        this->unconfirmed_++;
        continue;
      }
      // Counts as handled even when the rate limit drops it, so the repeats of
      // a dropped transmission do not come through one after another.
      this->last_.assign(piece.begin(), piece.end());
      this->last_ms_ = now_ms;
      this->has_last_ = true;
      if (!this->take_token_(now_ms)) {
        this->rate_limited_++;
        continue;
      }
      out.emplace_back(piece.begin(), piece.end());
    }
    return out;
  }

  /// Forgets what came before, for example after the radio was retuned.
  void reset() {
    this->continues_ = false;
    this->has_last_ = false;
    this->last_.clear();
    for (auto &candidate : this->candidates_)
      candidate.count = 0;
  }

  uint8_t confirm() const { return this->confirm_; }
  uint32_t confirm_window_ms() const { return this->confirm_window_ms_; }
  uint32_t max_rate() const { return this->max_rate_; }

  /// Transmissions that were seen only once and therefore not handed out.
  uint32_t unconfirmed() const { return this->unconfirmed_; }
  /// Transmissions dropped because more arrived than `max_rate` allows.
  uint32_t rate_limited() const { return this->rate_limited_; }

 protected:
  /// Fixed point for the token bucket, so the refill needs no floats.
  static constexpr uint32_t TOKEN_SCALE = 1000;
  /// Different transmissions that wait for their confirmation at the same time.
  static constexpr size_t MAX_CANDIDATES = 4;

  struct Candidate {
    std::vector<int32_t> code;
    uint32_t seen_ms{0};
    uint8_t count{0};
  };

  bool is_repeat_(Pulses piece, uint32_t now_ms) const {
    if (this->repeat_timeout_ms_ == 0 || !this->has_last_)
      return false;
    if (static_cast<uint32_t>(now_ms - this->last_ms_) > this->repeat_timeout_ms_)
      return false;
    return frames_match(this->last_, piece);
  }

  /// Notes the piece and tells whether it has now been seen often enough.
  bool is_confirmed_(Pulses piece, uint32_t now_ms) {
    if (this->confirm_ <= 1)
      return true;
    Candidate *slot = nullptr;
    uint32_t slot_age = 0;
    for (auto &candidate : this->candidates_) {
      const uint32_t age = now_ms - candidate.seen_ms;
      if (candidate.count != 0 && age > this->confirm_window_ms_)
        candidate.count = 0;  // waited too long, that was noise
      if (candidate.count != 0 && frames_match(candidate.code, piece)) {
        candidate.seen_ms = now_ms;
        if (++candidate.count < this->confirm_)
          return false;
        candidate.count = 0;  // handed out, the slot is free again
        return true;
      }
      // Something new takes a free slot, or else the one that waited longest.
      const uint32_t rank = candidate.count == 0 ? UINT32_MAX : age;
      if (slot == nullptr || rank > slot_age) {
        slot = &candidate;
        slot_age = rank;
      }
    }
    slot->code.assign(piece.begin(), piece.end());
    slot->seen_ms = now_ms;
    slot->count = 1;
    return false;
  }

  bool take_token_(uint32_t now_ms) {
    if (this->max_rate_ == 0)
      return true;
    const uint32_t capacity = this->max_rate_ * TOKEN_SCALE;
    const uint32_t elapsed = now_ms - this->refill_ms_;
    this->refill_ms_ = now_ms;
    // max_rate tokens per 1000 ms, in units of 1/TOKEN_SCALE.
    const uint64_t refill = static_cast<uint64_t>(elapsed) * this->max_rate_;
    this->tokens_ = refill >= capacity - this->tokens_ ? capacity : this->tokens_ + static_cast<uint32_t>(refill);
    if (this->tokens_ < TOKEN_SCALE)
      return false;
    this->tokens_ -= TOKEN_SCALE;
    return true;
  }

  size_t frame_limit_;
  size_t min_pulses_;
  uint32_t repeat_timeout_ms_;
  uint32_t min_gap_us_;

  bool continues_{false};
  bool has_last_{false};
  std::vector<int32_t> last_;
  uint32_t last_ms_{0};

  uint8_t confirm_{1};
  uint32_t confirm_window_ms_{1000};
  std::array<Candidate, MAX_CANDIDATES> candidates_{};

  uint32_t max_rate_{0};
  uint32_t tokens_{0};
  uint32_t refill_ms_{0};

  uint32_t unconfirmed_{0};
  uint32_t rate_limited_{0};
};

}  // namespace esphome::bl3361

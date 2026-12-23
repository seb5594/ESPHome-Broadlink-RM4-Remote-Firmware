#pragma once

// The codes of the Broadlink integration ("data packets") and the raw timings
// of this firmware, in both directions.
//
// A Broadlink code is what remote.learn_command stores and remote.send_command
// sends, base64 encoded. Its first bytes say what it is:
//
//   26 rr LL LL  t t t ...        infrared, rr = extra repeats
//   B2 rr LL LL  t t t ...        433 MHz radio, older format (RM Pro)
//   D7 rr LL LL  t t t ...        315 MHz radio, older format (RM Pro)
//   xx C0 LL LL  ff ff ff ff t... radio as an RM4 Pro learns it: ffffffff is the
//                                 carrier in kHz, the frames are written out, and
//                                 xx follows the carrier (0xB1 at 433.92 MHz)
//
// LL LL is the number of bytes after the first four. The timings t alternate
// between signal on and off, starting with on, in units of 8192/269 us (about
// 30.45 us). One byte holds up to 255 units; a longer one is written as 00 and
// two bytes, high byte first.
//
// The rules follow the library that Home Assistant uses (broadlink-async), so a
// code it builds is understood here, and a code learned here reads back there
// as the same signal.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace esphome::broadlink_compat {

enum class SignalKind : uint8_t { INFRARED, RADIO_433, RADIO_315 };

constexpr uint8_t TYPE_INFRARED = 0x26;
constexpr uint8_t TYPE_RADIO_433 = 0xB2;
constexpr uint8_t TYPE_RADIO_315 = 0xD7;
/// Byte 1 of a code in the format of the RM4 Pro.
constexpr uint8_t RM4_RADIO_MARKER = 0xC0;
/// The type byte the RM4 Pro writes for 433.92 MHz.
constexpr uint8_t TYPE_RM4_RADIO_433_92 = 0xB1;

/// The off time that ends a learned infrared code, about 101.5 ms.
constexpr uint32_t INFRARED_TRAILING_GAP_TICKS = 0x0D05;
constexpr uint32_t MAX_TICKS = 0xFFFF;
/// The pause put after a radio transmission that ends with a pulse.
constexpr uint32_t RADIO_DEFAULT_GAP_US = 10000;
/// A learned code goes to the client in one datagram and comes back in one when it
/// is sent. Up to this size the network does not have to split it.
constexpr size_t MAX_LEARNED_CODE_SIZE = 1400;

/// One unit of the timings in microseconds is 8192/269.
inline uint32_t ticks_from_us(uint32_t us) { return static_cast<uint32_t>((static_cast<uint64_t>(us) * 269 + 4096) / 8192); }
inline uint32_t us_from_ticks(uint32_t ticks) { return static_cast<uint32_t>(static_cast<uint64_t>(ticks) * 8192 / 269); }

/// What a code holds, ready for a transmitter.
struct DecodedCode {
  SignalKind kind{SignalKind::INFRARED};
  /// The carrier a radio code names, 0 when the format has none.
  uint32_t carrier_khz{0};
  /// How often the code is sent after the first time.
  uint8_t repeat{0};
  /// Signed microseconds: positive = on, negative = off.
  std::vector<int32_t> timings;
};

namespace detail {

constexpr size_t SHORT_HEADER_SIZE = 4;
constexpr size_t RM4_RADIO_HEADER_SIZE = 8;
constexpr uint32_t RM4_CARRIER_MIN_KHZ = 300000;
constexpr uint32_t RM4_CARRIER_MAX_KHZ = 950000;
/// A carrier below this belongs to the 315 MHz band, at or above it to 433.
constexpr uint32_t BAND_315_BELOW_KHZ = 400000;

inline uint32_t carrier_field(const uint8_t *data) {
  return static_cast<uint32_t>(data[4]) | static_cast<uint32_t>(data[5]) << 8 | static_cast<uint32_t>(data[6]) << 16 |
         static_cast<uint32_t>(data[7]) << 24;
}

/// True if the code has the header of an RM4 Pro radio code, see above.
inline bool is_rm4_radio(const uint8_t *data, size_t size) {
  if (size < RM4_RADIO_HEADER_SIZE)
    return false;
  if (data[0] == TYPE_RM4_RADIO_433_92)
    return true;
  if (data[0] == TYPE_INFRARED || data[1] != RM4_RADIO_MARKER)
    return false;
  if ((data[2] | data[3] << 8) < 4)
    return false;
  const uint32_t khz = carrier_field(data);
  return khz >= RM4_CARRIER_MIN_KHZ && khz <= RM4_CARRIER_MAX_KHZ;
}

inline void append_ticks(std::vector<uint8_t> *out, uint32_t ticks) {
  if (ticks > MAX_TICKS)
    ticks = MAX_TICKS;
  if (ticks == 0)
    ticks = 1;  // a lone 00 would start the long form and shift everything after it
  if (ticks > 0xFF) {
    out->push_back(0x00);
    out->push_back(static_cast<uint8_t>(ticks >> 8));
  }
  out->push_back(static_cast<uint8_t>(ticks));
}

inline void write_length(std::vector<uint8_t> *code) {
  const size_t length = code->size() - SHORT_HEADER_SIZE;
  (*code)[2] = static_cast<uint8_t>(length);
  (*code)[3] = static_cast<uint8_t>(length >> 8);
}

/// Appends the durations of `timings` in units, skipping a leading off time and
/// folding neighbours with the same sign, so on and off always alternate.
inline size_t append_timings(std::vector<uint8_t> *out, std::span<const int32_t> timings) {
  std::vector<uint32_t> durations;
  durations.reserve(timings.size());
  bool last_on = false;
  for (int32_t timing : timings) {
    const bool on = timing > 0;
    const uint32_t us = static_cast<uint32_t>(on ? timing : -static_cast<int64_t>(timing));
    if (timing == 0 || (durations.empty() && !on))
      continue;
    if (!durations.empty() && on == last_on) {
      durations.back() += us;
      continue;
    }
    durations.push_back(us);
    last_on = on;
  }
  for (uint32_t us : durations)
    append_ticks(out, ticks_from_us(us));
  return durations.size();
}

}  // namespace detail

/// Reads a code. Returns false for something too short or of an unknown kind.
inline bool decode_code(const uint8_t *data, size_t size, DecodedCode *code) {
  if (size < detail::SHORT_HEADER_SIZE)
    return false;
  size_t index = detail::SHORT_HEADER_SIZE;
  *code = DecodedCode{};
  if (detail::is_rm4_radio(data, size)) {
    code->carrier_khz = detail::carrier_field(data);
    code->kind = code->carrier_khz < detail::BAND_315_BELOW_KHZ ? SignalKind::RADIO_315 : SignalKind::RADIO_433;
    index = detail::RM4_RADIO_HEADER_SIZE;  // byte 1 is a marker, not a repeat count
  } else if (data[0] == TYPE_INFRARED) {
    code->kind = SignalKind::INFRARED;
    code->repeat = data[1];
  } else if ((data[0] & 0xF0) == 0xB0) {
    code->kind = SignalKind::RADIO_433;
    code->repeat = data[1];
  } else if ((data[0] & 0xF0) == 0xD0) {
    code->kind = SignalKind::RADIO_315;
    code->repeat = data[1];
  } else {
    return false;
  }

  const size_t end = std::min(size, detail::SHORT_HEADER_SIZE + (data[2] | data[3] << 8));
  bool on = true;
  while (index < end) {
    uint32_t ticks = data[index++];
    if (ticks == 0) {
      if (index + 2 > end)
        return false;
      ticks = static_cast<uint32_t>(data[index] << 8 | data[index + 1]);
      index += 2;
    }
    const auto us = static_cast<int32_t>(us_from_ticks(ticks));
    code->timings.push_back(on ? us : -us);
    on = !on;
  }
  return !code->timings.empty();
}

/// An infrared code as the Broadlink learns it. A code that ends with a pulse
/// gets the usual off time after it, so a repeat does not run into it.
inline std::vector<uint8_t> encode_infrared(std::span<const int32_t> timings, uint8_t repeat = 0) {
  std::vector<uint8_t> code = {TYPE_INFRARED, repeat, 0, 0};
  const size_t count = detail::append_timings(&code, timings);
  if (count % 2 == 1)
    detail::append_ticks(&code, INFRARED_TRAILING_GAP_TICKS);
  detail::write_length(&code);
  return code;
}

/// The type byte an RM4 Pro writes for a carrier. Read from its codes on 305,
/// 315, 320, 335, 433.42, 433.92 and 438 MHz: twice the MHz above 255 in the
/// lower band and above 345 in the upper one. Only informative: readers go by
/// the carrier field.
inline uint8_t rm4_radio_type(uint32_t carrier_khz) {
  const uint32_t offset_khz = carrier_khz < detail::BAND_315_BELOW_KHZ ? 255000 : 345000;
  if (carrier_khz <= offset_khz)
    return TYPE_RM4_RADIO_433_92;
  const uint32_t value = (carrier_khz - offset_khz) / 500;
  return value > 0xFF || value == RM4_RADIO_MARKER || value == TYPE_INFRARED ? TYPE_RM4_RADIO_433_92
                                                                               : static_cast<uint8_t>(value);
}

/// A radio code in the format of the RM4 Pro: the carrier in the header and
/// `frames` copies of the transmission written out, because that format has no
/// repeat count. A long transmission gets fewer copies, see MAX_LEARNED_CODE_SIZE.
/// `timings` is one transmission and should end with the pause after it, which
/// then separates the copies.
inline std::vector<uint8_t> encode_rm4_radio(std::span<const int32_t> timings, uint32_t carrier_khz, size_t frames) {
  std::vector<uint8_t> code = {rm4_radio_type(carrier_khz), RM4_RADIO_MARKER, 0, 0};
  for (int i = 0; i < 4; i++)
    code.push_back(static_cast<uint8_t>(carrier_khz >> (8 * i)));
  std::vector<uint8_t> frame;
  if (detail::append_timings(&frame, timings) % 2 == 1)
    detail::append_ticks(&frame, ticks_from_us(RADIO_DEFAULT_GAP_US));
  const size_t fitting = (MAX_LEARNED_CODE_SIZE - code.size()) / std::max<size_t>(1, frame.size());
  frames = std::clamp<size_t>(frames, 1, std::max<size_t>(1, fitting));  // one at least, however long
  code.reserve(code.size() + frames * frame.size());
  for (size_t i = 0; i < frames; i++)
    code.insert(code.end(), frame.begin(), frame.end());
  detail::write_length(&code);
  return code;
}

}  // namespace esphome::broadlink_compat

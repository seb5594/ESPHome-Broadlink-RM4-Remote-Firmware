#pragma once

// A raw code as text, the way the events of rf.yaml hand it to Home Assistant:
// the pulses in microseconds, separated by commas and without spaces, for
// example "300,-300,600,-9000". rf_send_raw takes the same list back.
//
// Like protocol.h it has no dependency on ESPHome and is tested on a PC.

#include <charconv>
#include <cstdint>
#include <string>
#include <vector>

namespace esphome::bl3361 {

inline std::string format_code(const std::vector<int32_t> &code) {
  // A pulse rarely needs more than five digits, a sign and the comma. Reserving
  // once spares the heap of the small chip a dozen reallocations per event.
  constexpr size_t TYPICAL_CHARS_PER_PULSE = 7;
  std::string text;
  text.reserve(code.size() * TYPICAL_CHARS_PER_PULSE);

  char number[12];  // "-2147483648" and room to spare
  for (size_t i = 0; i < code.size(); i++) {
    if (i != 0)
      text += ',';
    const auto result = std::to_chars(number, number + sizeof(number), code[i]);
    text.append(number, result.ptr);
  }
  return text;
}

}  // namespace esphome::bl3361

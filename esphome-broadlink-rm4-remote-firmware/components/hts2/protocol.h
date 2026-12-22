#pragma once

#include <cstddef>
#include <cstdint>

namespace esphome::hts2 {

enum class Model : uint8_t { UNKNOWN, SHTC1, SHTC3, SHT3X };

constexpr uint8_t C_ADDRESS = 0x70;
constexpr uint16_t WAKE = 0x3517;
constexpr uint16_t SLEEP = 0xB098;
constexpr uint16_t READ_ID = 0xEFC8;
constexpr uint16_t C_MEASURE = 0x7866;  // Temperature first, no clock stretching.
constexpr uint16_t X_MEASURE = 0x2400;  // High repeatability, no clock stretching.

inline uint8_t crc8(const uint8_t *data) {
  uint8_t crc = 0xFF;
  for (size_t i = 0; i < 2; ++i) {
    crc ^= data[i];
    for (int bit = 0; bit < 8; ++bit)
      crc = static_cast<uint8_t>((crc & 0x80) ? (crc << 1) ^ 0x31 : crc << 1);
  }
  return crc;
}

inline uint16_t word(const uint8_t *data) {
  return static_cast<uint16_t>((uint16_t(data[0]) << 8) | data[1]);
}

inline Model identify(const uint8_t *data) {
  if (crc8(data) != data[2])
    return Model::UNKNOWN;
  const uint16_t id = word(data);
  if ((id & 0x083F) == 0x0807)
    return Model::SHTC3;
  if ((id & 0x003F) == 0x0007)
    return Model::SHTC1;
  return Model::UNKNOWN;
}

inline bool decode(const uint8_t *data, float &temperature, float &humidity, Model model) {
  if (crc8(data) != data[2] || crc8(data + 3) != data[5])
    return false;
  const float scale = model == Model::SHT3X ? 65535.0f : 65536.0f;
  temperature = -45.0f + 175.0f * word(data) / scale;
  humidity = 100.0f * word(data + 3) / scale;
  return true;
}

inline const char *model_name(Model model) {
  switch (model) {
    case Model::SHTC1: return "SHTC1-compatible";
    case Model::SHTC3: return "SHTC3";
    case Model::SHT3X: return "SHT3x-compatible";
    default: return "unknown";
  }
}

}  // namespace esphome::hts2

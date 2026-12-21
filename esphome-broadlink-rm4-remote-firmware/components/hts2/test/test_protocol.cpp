#include <cassert>
#include <cmath>
#include <iostream>
#include "protocol.h"
using namespace esphome::hts2;
int main() {
  const uint8_t observed_id[] = {0x08, 0x87, 0x5B};
  assert(crc8(observed_id) == 0x5B);
  assert(identify(observed_id) == Model::SHTC3);
  uint8_t c1[] = {0x00, 0x07, 0};
  c1[2] = crc8(c1);
  assert(identify(c1) == Model::SHTC1);
  uint8_t unknown[] = {0x12, 0x34, 0};
  unknown[2] = crc8(unknown);
  assert(identify(unknown) == Model::UNKNOWN);
  const uint8_t bad_id[] = {0x08, 0x87, 0x5A};
  assert(identify(bad_id) == Model::UNKNOWN);
  const uint8_t crc_vector[] = {0xBE, 0xEF};
  assert(crc8(crc_vector) == 0x92);
  uint8_t measurement[] = {0x63, 0x9B, 0, 0x88, 0x78, 0};
  measurement[2] = crc8(measurement);
  measurement[5] = crc8(measurement + 3);
  float t = 0, h = 0;
  assert(decode(measurement, t, h, Model::SHTC3));
  assert(std::fabs(t - 23.09f) < 0.1f);
  assert(std::fabs(h - 53.31f) < 0.1f);
  measurement[2] ^= 1;
  assert(!decode(measurement, t, h, Model::SHTC3));
  measurement[2] ^= 1;
  measurement[5] ^= 1;
  assert(!decode(measurement, t, h, Model::SHTC3));
  uint8_t extremes[] = {0, 0, 0, 0xFF, 0xFF, 0};
  extremes[2] = crc8(extremes);
  extremes[5] = crc8(extremes + 3);
  assert(decode(extremes, t, h, Model::SHT3X));
  assert(t == -45.0f && h == 100.0f);
  assert(decode(extremes, t, h, Model::SHTC1));
  assert(t == -45.0f && h < 100.0f && h > 99.99f);
  std::cout << "Protocol tests PASS\n";
}

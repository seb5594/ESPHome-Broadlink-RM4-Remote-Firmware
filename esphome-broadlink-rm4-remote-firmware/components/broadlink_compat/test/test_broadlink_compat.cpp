// Host tests for the parts of broadlink_compat that need no ESPHome:
//
//   g++ -std=c++20 -Wall -Wextra -I.. test_broadlink_compat.cpp -o test && ./test
//
// The conversation with the real client library of Home Assistant is tested
// by test_with_library.py, which drives host_server.cpp.

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "aes128.h"
#include "code_packet.h"
#include "lan_frame.h"
#include "lan_server.h"

using namespace esphome::broadlink_compat;

static int failures = 0;

#define CHECK(condition)                                                    \
  do {                                                                      \
    if (!(condition)) {                                                     \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);      \
      failures++;                                                           \
    }                                                                       \
  } while (0)

static Bytes from_hex(const char *hex) {
  Bytes out;
  for (size_t i = 0; hex[i] != '\0' && hex[i + 1] != '\0'; i += 2) {
    unsigned value = 0;
    std::sscanf(hex + i, "%2x", &value);
    out.push_back(static_cast<uint8_t>(value));
  }
  return out;
}

static std::string to_hex(const Bytes &data) {
  std::string out;
  char byte[3];
  for (uint8_t value : data) {
    std::snprintf(byte, sizeof(byte), "%02x", value);
    out += byte;
  }
  return out;
}

// FIPS-197, appendix C.1.
static void test_aes_block() {
  const Bytes key = from_hex("000102030405060708090a0b0c0d0e0f");
  Bytes block = from_hex("00112233445566778899aabbccddeeff");
  const Aes128 aes(key.data());
  aes.encrypt_block(block.data());
  CHECK(to_hex(block) == "69c4e0d86a7b0430d8cdb78070b4c55a");
  aes.decrypt_block(block.data());
  CHECK(to_hex(block) == "00112233445566778899aabbccddeeff");
}

// NIST SP 800-38A, F.2.1 and F.2.2 (CBC-AES128), first two blocks.
static void test_aes_cbc() {
  const Bytes key = from_hex("2b7e151628aed2a6abf7158809cf4f3c");
  const Bytes iv = from_hex("000102030405060708090a0b0c0d0e0f");
  Bytes data = from_hex("6bc1bee22e409f96e93d7e117393172aae2d8a571e03ac9c9eb76fac45af8e51");
  const Aes128 aes(key.data());
  aes.cbc_encrypt(iv.data(), data.data(), data.size());
  CHECK(to_hex(data) == "7649abac8119b246cee98e9b12e9197d5086cb9b507219ee95db113a917678b2");
  aes.cbc_decrypt(iv.data(), data.data(), data.size());
  CHECK(to_hex(data) == "6bc1bee22e409f96e93d7e117393172aae2d8a571e03ac9c9eb76fac45af8e51");
}

static void test_checksum() {
  CHECK(checksum(nullptr, 0) == 0xBEAF);
  const uint8_t bytes[] = {0x01, 0x02, 0xFF};
  CHECK(checksum(bytes, sizeof(bytes)) == static_cast<uint16_t>(0xBEAF + 0x102));
}

/// Builds a request the way the client library does.
static Bytes client_request(uint16_t type, uint16_t counter, uint32_t session, const Bytes &payload,
                            const AesKey &key) {
  Bytes frame(HEADER_SIZE, 0);
  std::memcpy(frame.data(), MAGIC, sizeof(MAGIC));
  write_u16(frame.data() + OFFSET_PRODUCT_ID, 0x6026);
  write_u16(frame.data() + OFFSET_TYPE, type);
  write_u16(frame.data() + OFFSET_COUNTER, counter);
  write_u32(frame.data() + OFFSET_SESSION, session);
  write_u16(frame.data() + OFFSET_PAYLOAD_CHECKSUM, checksum(payload.data(), payload.size()));
  Bytes body = payload;
  body.resize((body.size() + 15) / 16 * 16, 0);
  Aes128(key.data()).cbc_encrypt(INITIAL_IV, body.data(), body.size());
  frame.insert(frame.end(), body.begin(), body.end());
  write_u16(frame.data() + OFFSET_CHECKSUM, checksum(frame.data(), frame.size()));
  return frame;
}

static void test_request_round_trip() {
  const Bytes payload = {1, 2, 3, 4, 5};
  const Bytes frame = client_request(PACKET_COMMAND, 0x8123, 77, payload, INITIAL_KEY);
  Request request;
  CHECK(parse_request_header(frame.data(), frame.size(), &request) == ParseResult::OK);
  CHECK(request.type == PACKET_COMMAND);
  CHECK(request.counter == 0x8123);
  CHECK(request.session_id == 77);
  CHECK(decrypt_request(frame.data(), frame.size(), INITIAL_KEY, &request) == ParseResult::OK);
  CHECK(Bytes(request.payload.begin(), request.payload.begin() + 5) == payload);

  AesKey other = INITIAL_KEY;
  other[0] ^= 1;
  CHECK(decrypt_request(frame.data(), frame.size(), other, &request) == ParseResult::WRONG_KEY);

  Bytes broken = frame;
  broken[HEADER_SIZE] ^= 0x40;
  CHECK(parse_request_header(broken.data(), broken.size(), &request) == ParseResult::INVALID);
}

static void test_reply_layout() {
  Identity identity;
  identity.product_id = 0x6026;
  identity.mac = {0xEC, 0x0B, 0xAE, 0x01, 0x02, 0x03};
  Request request;
  request.type = PACKET_COMMAND;
  request.counter = 0x9001;
  const Bytes reply = build_reply(identity, request, 1234, ERROR_NOTHING_LEARNED, {9, 8, 7}, INITIAL_KEY);
  CHECK(reply.size() == HEADER_SIZE + 16);
  CHECK(read_u16(reply.data() + OFFSET_TYPE) == 0x3EE);
  CHECK(read_u16(reply.data() + OFFSET_COUNTER) == 0x9001);
  CHECK(static_cast<int16_t>(read_u16(reply.data() + OFFSET_ERROR)) == -5);
  CHECK(reply[OFFSET_MAC] == 0x03 && reply[OFFSET_MAC + 5] == 0xEC);
  CHECK(read_u16(reply.data() + OFFSET_CHECKSUM) == frame_checksum(reply.data(), reply.size()));

  const uint8_t ip[4] = {192, 168, 1, 50};
  const Bytes hello = build_hello_reply(identity, ip, "Living room", false);
  CHECK(hello.size() == 0x80);
  CHECK(read_u16(hello.data() + 0x34) == 0x6026);
  CHECK(hello[0x3A] == 0x03 && hello[0x3F] == 0xEC);
  CHECK(std::string(reinterpret_cast<const char *>(hello.data() + 0x40)) == "Living room");
  CHECK(hello[0x36] == 50 && hello[0x39] == 192);
}

static void test_infrared_codes() {
  // 9 ms / 4.5 ms leader and one bit, ending with a pulse like ESPHome reports it.
  const std::vector<int32_t> timings = {9000, -4500, 560, -560, 560};
  const Bytes code = encode_infrared(timings);
  // 9000 us = 296 units (long form), 4500 = 148, 560 = 18, then the 0x0D05 tail.
  CHECK(to_hex(code) == "2600" "0a00" "000128" "94" "12" "12" "12" "000d05");

  DecodedCode decoded;
  CHECK(decode_code(code.data(), code.size(), &decoded));
  CHECK(decoded.kind == SignalKind::INFRARED);
  CHECK(decoded.repeat == 0);
  CHECK(decoded.timings.size() == 6);
  CHECK(decoded.timings[0] > 8980 && decoded.timings[0] < 9020);
  CHECK(decoded.timings[1] < -4480 && decoded.timings[1] > -4520);
  CHECK(decoded.timings[5] < -101000);

  // A leading pause is dropped, neighbours of the same sign are joined.
  CHECK(encode_infrared({-100, 300, 300, -600}) == encode_infrared({600, -600}));
}

static void test_radio_codes() {
  const std::vector<int32_t> transmission = {300, -900, 900, -300, 300, -9000};
  const Bytes code = encode_rm4_radio(transmission, 433920, 3);
  CHECK(code[0] == 0xB1);
  CHECK(code[1] == 0xC0);
  CHECK(read_u32(code.data() + 4) == 433920);

  DecodedCode decoded;
  CHECK(decode_code(code.data(), code.size(), &decoded));
  CHECK(decoded.kind == SignalKind::RADIO_433);
  CHECK(decoded.carrier_khz == 433920);
  CHECK(decoded.timings.size() == 18);
  CHECK(decoded.timings[5] < -8980 && decoded.timings[5] > -9020);

  // Type bytes the RM4 Pro writes, see rm4_radio_type().
  CHECK(rm4_radio_type(305000) == 0x64);
  CHECK(rm4_radio_type(315000) == 0x78);
  CHECK(rm4_radio_type(320000) == 0x82);
  CHECK(rm4_radio_type(335000) == 0xA0);
  CHECK(rm4_radio_type(433420) == 0xB0);
  CHECK(rm4_radio_type(433920) == 0xB1);
  CHECK(rm4_radio_type(438000) == 0xBA);

  const Bytes at_315 = encode_rm4_radio(transmission, 315000, 1);
  CHECK(decode_code(at_315.data(), at_315.size(), &decoded));
  CHECK(decoded.kind == SignalKind::RADIO_315);
  CHECK(decoded.carrier_khz == 315000);

  // The older format with a repeat count and no carrier.
  const Bytes old_format = from_hex("b2030400" "0a" "14" "0a" "14");
  CHECK(decode_code(old_format.data(), old_format.size(), &decoded));
  CHECK(decoded.kind == SignalKind::RADIO_433);
  CHECK(decoded.carrier_khz == 0);
  CHECK(decoded.repeat == 3);
  CHECK(decoded.timings.size() == 4);

  const Bytes unknown = from_hex("12000100" "0a");
  CHECK(!decode_code(unknown.data(), unknown.size(), &decoded));
  const Bytes cut = from_hex("26000300" "00" "01");
  CHECK(!decode_code(cut.data(), cut.size(), &decoded));
}

int main() {
  test_aes_block();
  test_aes_cbc();
  test_checksum();
  test_request_round_trip();
  test_reply_layout();
  test_infrared_codes();
  test_radio_codes();
  if (failures == 0)
    std::printf("all tests passed\n");
  return failures == 0 ? 0 : 1;
}

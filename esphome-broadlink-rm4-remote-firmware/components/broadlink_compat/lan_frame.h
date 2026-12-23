#pragma once

// The frames of the Broadlink LAN protocol, as the Broadlink integration of
// Home Assistant (through the library broadlink-async) sends and expects them.
//
// Everything travels as UDP datagrams to port 80 of the device. Two shapes
// exist:
//
//   discovery  a 0x30 byte "hello" with type 6 at 0x26, sent to the broadcast
//              address or straight to the device. The device answers with at
//              least 0x80 bytes that name its product ID, MAC address, name
//              and lock state. Nothing in it is encrypted.
//
//   request    a 0x38 byte header followed by an AES-128-CBC encrypted payload:
//
//                0x00  5A A5 AA 55 5A A5 AA 55   magic
//                0x20  checksum of the whole frame (seed 0xBEAF, the field as 0)
//                0x22  error code of a reply, signed 16 bit, 0 = fine
//                0x24  product ID
//                0x26  packet type: 0x65 handshake, 0x6A command
//                0x28  counter, echoed by the reply so the client can match it
//                0x2A  MAC address, reversed
//                0x30  session ID handed out by the handshake, 0 before it
//                0x34  checksum of the payload before encryption
//                0x38  payload, padded with zeros to a multiple of 16
//
//              A reply has the same header with its own type: the request type
//              plus 0x384 (0x3E9 for the handshake, 0x3EE for commands).
//
// All numbers are little endian.

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

#include "aes128.h"

namespace esphome::broadlink_compat {

using Bytes = std::vector<uint8_t>;
using MacAddress = std::array<uint8_t, 6>;
using AesKey = std::array<uint8_t, Aes128::KEY_SIZE>;

/// The key and IV every Broadlink device and client knows. The handshake is
/// encrypted with this key; it hands out the key for everything after it.
constexpr AesKey INITIAL_KEY = {0x09, 0x76, 0x28, 0x34, 0x3f, 0xe9, 0x9e, 0x23,
                                0x76, 0x5c, 0x15, 0x13, 0xac, 0xcf, 0x8b, 0x02};
constexpr uint8_t INITIAL_IV[Aes128::BLOCK_SIZE] = {0x56, 0x2e, 0x17, 0x99, 0x6d, 0x09, 0x3d, 0x28,
                                                    0xdd, 0xb3, 0xba, 0x69, 0x5a, 0x2e, 0x6f, 0x58};

constexpr uint16_t CHECKSUM_SEED = 0xBEAF;

// Packet types (offset 0x26).
constexpr uint16_t PACKET_PING = 0x0001;
constexpr uint16_t PACKET_HELLO = 0x0006;
constexpr uint16_t PACKET_HELLO_REPLY = 0x0007;
constexpr uint16_t PACKET_AUTH = 0x0065;
constexpr uint16_t PACKET_COMMAND = 0x006A;
constexpr uint16_t REPLY_TYPE_OFFSET = 0x0384;

// Error codes of a reply (offset 0x22), as the library maps them to exceptions.
constexpr int16_t ERROR_NONE = 0;
constexpr int16_t ERROR_AUTHENTICATION = -1;
constexpr int16_t ERROR_NOT_SUPPORTED = -4;
/// "Nothing yet": the answer to check_data while no code was learned.
constexpr int16_t ERROR_NOTHING_LEARNED = -5;
constexpr int16_t ERROR_STRUCTURE = -6;
/// The session key is unknown. The client authenticates again and retries.
constexpr int16_t ERROR_KEY_EXPIRED = -7;
constexpr int16_t ERROR_SEND = -8;

// Header layout.
constexpr size_t HEADER_SIZE = 0x38;
constexpr size_t HELLO_SIZE = 0x30;
constexpr size_t HELLO_REPLY_SIZE = 0x80;
constexpr size_t OFFSET_CHECKSUM = 0x20;
constexpr size_t OFFSET_ERROR = 0x22;
constexpr size_t OFFSET_PRODUCT_ID = 0x24;
constexpr size_t OFFSET_TYPE = 0x26;
constexpr size_t OFFSET_COUNTER = 0x28;
constexpr size_t OFFSET_MAC = 0x2A;
constexpr size_t OFFSET_SESSION = 0x30;
constexpr size_t OFFSET_PAYLOAD_CHECKSUM = 0x34;
constexpr uint8_t MAGIC[8] = {0x5A, 0xA5, 0xAA, 0x55, 0x5A, 0xA5, 0xAA, 0x55};

/// Largest payload a request may carry. A learned RF code is about 530 bytes,
/// a long IR code of an air conditioner about 600, so this leaves room.
constexpr size_t MAX_PAYLOAD_SIZE = 1536;

inline uint16_t read_u16(const uint8_t *data) { return static_cast<uint16_t>(data[0] | data[1] << 8); }
inline uint32_t read_u32(const uint8_t *data) {
  return static_cast<uint32_t>(data[0]) | static_cast<uint32_t>(data[1]) << 8 | static_cast<uint32_t>(data[2]) << 16 |
         static_cast<uint32_t>(data[3]) << 24;
}
inline void write_u16(uint8_t *data, uint16_t value) {
  data[0] = static_cast<uint8_t>(value);
  data[1] = static_cast<uint8_t>(value >> 8);
}
inline void write_u32(uint8_t *data, uint32_t value) {
  for (int i = 0; i < 4; i++)
    data[i] = static_cast<uint8_t>(value >> (8 * i));
}

/// The 16 bit sum the protocol uses for frames and payloads.
inline uint16_t checksum(const uint8_t *data, size_t size) {
  uint32_t sum = CHECKSUM_SEED;
  for (size_t i = 0; i < size; i++)
    sum += data[i];
  return static_cast<uint16_t>(sum);
}

/// The checksum of a received frame, with its own checksum field left out.
inline uint16_t frame_checksum(const uint8_t *frame, size_t size) {
  return static_cast<uint16_t>(checksum(frame, size) - frame[OFFSET_CHECKSUM] - frame[OFFSET_CHECKSUM + 1]);
}

/// What the header of a request says, the payload already decrypted.
struct Request {
  uint16_t type{0};
  uint16_t counter{0};
  /// Of the whole frame, with the counter in it.
  uint16_t checksum{0};
  uint32_t session_id{0};
  /// Decrypted, still padded with the zeros that filled the last block.
  Bytes payload;
};

enum class ParseResult : uint8_t {
  OK,
  /// Not a request of this protocol: wrong size, magic or checksum. Ignored.
  INVALID,
  /// A well formed request whose payload does not check out with the key, for
  /// example one encrypted with a key of a session the device forgot.
  WRONG_KEY,
};

/// Reads the header of a request. Does not decrypt: the session ID in it says
/// which key to use, see decrypt_request().
inline ParseResult parse_request_header(const uint8_t *frame, size_t size, Request *request) {
  if (size < HEADER_SIZE || size > HEADER_SIZE + MAX_PAYLOAD_SIZE)
    return ParseResult::INVALID;
  if ((size - HEADER_SIZE) % Aes128::BLOCK_SIZE != 0)
    return ParseResult::INVALID;
  if (std::memcmp(frame, MAGIC, sizeof(MAGIC)) != 0)
    return ParseResult::INVALID;
  if (read_u16(frame + OFFSET_CHECKSUM) != frame_checksum(frame, size))
    return ParseResult::INVALID;
  request->type = read_u16(frame + OFFSET_TYPE);
  request->counter = read_u16(frame + OFFSET_COUNTER);
  request->checksum = read_u16(frame + OFFSET_CHECKSUM);
  request->session_id = read_u32(frame + OFFSET_SESSION);
  return ParseResult::OK;
}

/// Decrypts the payload of a request whose header was read already.
inline ParseResult decrypt_request(const uint8_t *frame, size_t size, const AesKey &key, Request *request) {
  request->payload.assign(frame + HEADER_SIZE, frame + size);
  Aes128(key.data()).cbc_decrypt(INITIAL_IV, request->payload.data(), request->payload.size());
  // The zeros of the padding add nothing to the sum, so the padded payload
  // must give the checksum the client wrote for the unpadded one.
  if (checksum(request->payload.data(), request->payload.size()) != read_u16(frame + OFFSET_PAYLOAD_CHECKSUM))
    return ParseResult::WRONG_KEY;
  return ParseResult::OK;
}

/// Who the device claims to be in every reply.
struct Identity {
  uint16_t product_id{0};
  MacAddress mac{};
};

/// Builds a reply to `request`: same counter, type plus 0x384, the payload
/// padded and encrypted with `key`.
inline Bytes build_reply(const Identity &identity, const Request &request, uint32_t session_id, int16_t error,
                         const Bytes &payload, const AesKey &key) {
  const size_t padded = (payload.size() + Aes128::BLOCK_SIZE - 1) / Aes128::BLOCK_SIZE * Aes128::BLOCK_SIZE;
  Bytes frame(HEADER_SIZE + padded, 0);
  std::memcpy(frame.data(), MAGIC, sizeof(MAGIC));
  write_u16(frame.data() + OFFSET_ERROR, static_cast<uint16_t>(error));
  write_u16(frame.data() + OFFSET_PRODUCT_ID, identity.product_id);
  write_u16(frame.data() + OFFSET_TYPE, static_cast<uint16_t>(request.type + REPLY_TYPE_OFFSET));
  write_u16(frame.data() + OFFSET_COUNTER, request.counter);
  for (size_t i = 0; i < identity.mac.size(); i++)
    frame[OFFSET_MAC + i] = identity.mac[identity.mac.size() - 1 - i];
  write_u32(frame.data() + OFFSET_SESSION, session_id);
  write_u16(frame.data() + OFFSET_PAYLOAD_CHECKSUM, checksum(payload.data(), payload.size()));

  uint8_t *body = frame.data() + HEADER_SIZE;
  std::copy(payload.begin(), payload.end(), body);
  Aes128(key.data()).cbc_encrypt(INITIAL_IV, body, padded);

  write_u16(frame.data() + OFFSET_CHECKSUM, checksum(frame.data(), frame.size()));
  return frame;
}

/// True for a discovery request ("hello"), which carries no encryption.
inline bool is_hello(const uint8_t *frame, size_t size) {
  return size >= HELLO_SIZE && read_u16(frame + OFFSET_TYPE) == PACKET_HELLO;
}

/// True for the keep-alive the integration sends every two minutes. Stock
/// firmware feeds a watchdog with it; it needs no answer.
inline bool is_ping(const uint8_t *frame, size_t size) {
  return size >= HELLO_SIZE && read_u16(frame + OFFSET_TYPE) == PACKET_PING;
}

/// The answer to a discovery request.
inline Bytes build_hello_reply(const Identity &identity, const uint8_t ip_address[4], const char *name,
                               bool locked) {
  constexpr size_t OFFSET_IP = 0x36;
  constexpr size_t OFFSET_HELLO_MAC = 0x3A;
  constexpr size_t OFFSET_NAME = 0x40;
  constexpr size_t NAME_SIZE = 0x3E;  // up to the lock flag, with room for the terminating zero
  constexpr size_t OFFSET_LOCKED = 0x7F;

  Bytes frame(HELLO_REPLY_SIZE, 0);
  write_u16(frame.data() + OFFSET_TYPE, PACKET_HELLO_REPLY);
  write_u16(frame.data() + 0x34, identity.product_id);
  for (size_t i = 0; i < 4; i++)
    frame[OFFSET_IP + i] = ip_address[3 - i];
  for (size_t i = 0; i < identity.mac.size(); i++)
    frame[OFFSET_HELLO_MAC + i] = identity.mac[identity.mac.size() - 1 - i];
  const size_t name_size = std::min(std::strlen(name), NAME_SIZE);
  std::memcpy(frame.data() + OFFSET_NAME, name, name_size);
  frame[OFFSET_LOCKED] = locked ? 1 : 0;
  write_u16(frame.data() + OFFSET_CHECKSUM, checksum(frame.data(), frame.size()));
  return frame;
}

}  // namespace esphome::broadlink_compat

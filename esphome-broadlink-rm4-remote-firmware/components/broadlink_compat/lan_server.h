#pragma once

// The device side of the Broadlink LAN protocol for a universal remote of the
// RM4 family: what the Broadlink integration of Home Assistant asks, and what
// it gets back.
//
// The server knows nothing about pins, radios or sockets. It takes one received
// datagram, works out the answer and leaves the real work to a RemoteBackend:
// sending a code, learning one, searching a frequency. The ESPHome component
// (broadlink_compat.cpp) connects it to the hardware; the host test connects it
// to a fake and lets the library of Home Assistant talk to it.
//
// Commands of the RM4 family travel inside a 0x6A packet as
//
//   request  LL LL  cc cc cc cc  data...   LL = 4 + size of data, cc = command
//   reply    LL LL  cc cc cc cc  data...
//
//   0x02 send_data         a code to send (see code_packet.h)
//   0x03 enter_learning    learn the next infrared code
//   0x04 check_data        the learned code, or error -5 while there is none
//   0x19 sweep_frequency   search the frequency of a remote whose key is held
//   0x1A check_frequency   1 byte found, 4 bytes frequency in kHz
//   0x1B find_rf_packet    learn the next radio code, optionally on the kHz given
//   0x1E cancel_learning   end learning or a frequency search
//   0x24 check_sensors     temperature and humidity of the HTS2 cable, 0 without
//
// Two requests come without the length in front: the firmware version (a
// single byte 0x68) and the name and lock state (0x50 bytes starting with four
// zeros).

#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "code_packet.h"
#include "lan_frame.h"

namespace esphome::broadlink_compat {

/// What the hardware has to do for the server.
class RemoteBackend {
 public:
  virtual ~RemoteBackend() = default;

  /// Sends a decoded code. False if it can not be sent, for example a radio
  /// code on a device without radio.
  virtual bool send_code(const DecodedCode &code) = 0;
  /// Starts listening for one infrared code. The backend hands it to
  /// LanServer::learned_infrared() when it comes.
  virtual bool start_infrared_learning() = 0;
  /// Starts searching the frequency of a remote whose key is held. The result
  /// goes to LanServer::frequency_found().
  virtual bool start_frequency_search() = 0;
  /// Starts listening for one radio code, on `carrier_khz` or, with 0, on the
  /// frequency the radio is tuned to. The code goes to LanServer::learned_radio().
  virtual bool start_radio_learning(uint32_t carrier_khz) = 0;
  /// Ends learning or a frequency search, whichever runs.
  virtual void cancel_learning() = 0;
  /// Temperature in degrees Celsius and relative humidity in percent. False
  /// without a sensor, which the integration expects to read as 0.
  virtual bool read_climate(float *temperature, float *humidity) = 0;
};

/// The RM4 commands, see the top of this file.
enum class RemoteCommand : uint32_t {
  SEND_DATA = 0x02,
  ENTER_LEARNING = 0x03,
  CHECK_DATA = 0x04,
  SWEEP_FREQUENCY = 0x19,
  CHECK_FREQUENCY = 0x1A,
  FIND_RF_PACKET = 0x1B,
  CANCEL_LEARNING = 0x1E,
  CHECK_SENSORS = 0x24,
};

class LanServer {
 public:
  /// How many clients can hold a session at the same time. Home Assistant
  /// needs one; a second one (the Broadlink app on the side, a script) must not
  /// throw it out.
  static constexpr size_t MAX_SESSIONS = 4;
  /// How many copies of a learned radio transmission a code holds at most.
  /// Receivers often want to see a code more than once before they act.
  static constexpr size_t LEARNED_RADIO_FRAMES = 6;
  /// Fewer timings are no key press but a flash of light on the receiver, or the
  /// short signal many remotes send while a key is held. Real codes start at 14.
  static constexpr size_t MIN_INFRARED_TIMINGS = 10;

  /// `random` gives fresh random numbers for session IDs and keys.
  LanServer(RemoteBackend *backend, std::function<uint32_t()> random)
      : backend_(backend), random_(std::move(random)) {}

  void set_identity(uint16_t product_id, const MacAddress &mac) {
    this->identity_.product_id = product_id;
    this->identity_.mac = mac;
  }
  void set_name(std::string name) { this->name_ = std::move(name); }
  const std::string &name() const { return this->name_; }
  void set_firmware_version(uint16_t version) { this->firmware_version_ = version; }
  bool locked() const { return this->locked_; }

  /// Handles one datagram. Returns true and fills `reply` if it is to be
  /// answered (to the address it came from). `local_ip` is the address of the
  /// device, part of the answer to a discovery.
  bool handle(const uint8_t *data, size_t size, const uint8_t local_ip[4], Bytes *reply) {
    if (is_hello(data, size)) {
      *reply = build_hello_reply(this->identity_, local_ip, this->name_.c_str(), this->locked_);
      return true;
    }
    if (is_ping(data, size))
      return false;

    Request request;
    if (parse_request_header(data, size, &request) != ParseResult::OK)
      return false;
    if (request.type == PACKET_AUTH)
      return this->handle_auth_(data, size, &request, reply);
    if (request.type != PACKET_COMMAND)
      return false;

    Session *session = this->find_session_(request.session_id);
    if (session == nullptr || decrypt_request(data, size, session->key, &request) != ParseResult::OK) {
      // A session the device forgot, after a restart for example. The client
      // answers this error with a new handshake and sends the request again.
      *reply = build_reply(this->identity_, request, request.session_id, ERROR_KEY_EXPIRED, {}, INITIAL_KEY);
      return true;
    }
    session->last_used = ++this->use_counter_;

    if (!session->last.answers(request)) {
      int16_t error = ERROR_NONE;
      const Bytes payload = this->handle_command_(request.payload, &error);
      session->last = Exchange(request, build_reply(this->identity_, request, session->id, error, payload, session->key));
    }
    *reply = session->last.reply;
    return true;
  }

  // ----- Results from the backend -----

  /// An infrared code arrived. True if it is the one the integration waits for,
  /// false if it goes on waiting.
  bool learned_infrared(std::span<const int32_t> timings) {
    if (this->learning_ != Learning::INFRARED || timings.size() < MIN_INFRARED_TIMINGS)
      return false;
    this->learned_ = encode_infrared(timings);
    this->learning_ = Learning::NONE;
    return true;
  }
  /// A radio code arrived, one transmission ending with its pause.
  void learned_radio(std::span<const int32_t> timings, uint32_t carrier_khz) {
    if (this->learning_ != Learning::RADIO)
      return;
    this->learned_ = encode_rm4_radio(timings, carrier_khz, LEARNED_RADIO_FRAMES);
    this->learning_ = Learning::NONE;
  }
  /// The frequency search found a transmitter.
  void frequency_found(uint32_t carrier_khz) {
    if (this->learning_ != Learning::FREQUENCY)
      return;
    this->found_khz_ = carrier_khz;
    this->learning_ = Learning::NONE;
  }

 protected:
  enum class Learning : uint8_t { NONE, INFRARED, FREQUENCY, RADIO };

  /// A request and the reply it got.
  ///
  /// The client repeats a request every second until the reply comes, and the reply
  /// to a code comes when the code is out. The repeats that piled up meanwhile get
  /// the same reply. Carried out again, they would press the key once more.
  struct Exchange {
    uint16_t counter{0};
    uint16_t checksum{0};
    Bytes reply;

    Exchange() = default;
    Exchange(const Request &request, Bytes reply)
        : counter(request.counter), checksum(request.checksum), reply(std::move(reply)) {}

    /// True if `request` is the same request again.
    bool answers(const Request &request) const {
      return !this->reply.empty() && this->counter == request.counter && this->checksum == request.checksum;
    }
  };

  struct Session {
    uint32_t id{0};
    AesKey key{};
    uint32_t last_used{0};
    Exchange last;
  };

  static constexpr uint8_t FIRMWARE_VERSION_REQUEST = 0x68;
  static constexpr size_t SETTINGS_SIZE = 0x50;
  static constexpr size_t SETTINGS_NAME_OFFSET = 0x04;
  static constexpr size_t SETTINGS_LOCK_OFFSET = 0x43;
  static constexpr size_t COMMAND_HEADER_SIZE = 6;

  bool handle_auth_(const uint8_t *data, size_t size, Request *request, Bytes *reply) {
    if (decrypt_request(data, size, INITIAL_KEY, request) != ParseResult::OK) {
      *reply = build_reply(this->identity_, *request, 0, ERROR_AUTHENTICATION, {}, INITIAL_KEY);
      return true;
    }
    if (!this->last_handshake_.answers(*request)) {
      const Session &session = this->new_session_();
      Bytes payload(4 + session.key.size());
      write_u32(payload.data(), session.id);
      std::copy(session.key.begin(), session.key.end(), payload.begin() + 4);
      // The handshake reply still goes out with the initial key, the client
      // switches to the new one after reading it.
      this->last_handshake_ =
          Exchange(*request, build_reply(this->identity_, *request, 0, ERROR_NONE, payload, INITIAL_KEY));
    }
    *reply = this->last_handshake_.reply;
    return true;
  }

  Session *find_session_(uint32_t id) {
    if (id == 0)
      return nullptr;
    for (auto &session : this->sessions_) {
      if (session.id == id)
        return &session;
    }
    return nullptr;
  }

  /// A fresh session in a free slot, or in place of the one unused longest.
  Session &new_session_() {
    Session *slot = &this->sessions_[0];
    for (auto &session : this->sessions_) {
      if (session.id == 0) {
        slot = &session;
        break;
      }
      if (session.last_used < slot->last_used)
        slot = &session;
    }
    do {
      slot->id = this->random_();
    } while (slot->id == 0 || this->find_session_(slot->id) != slot);
    for (size_t i = 0; i < slot->key.size(); i += 4)
      write_u32(slot->key.data() + i, this->random_());
    slot->last_used = ++this->use_counter_;
    slot->last = Exchange();
    return *slot;
  }

  Bytes handle_command_(const Bytes &payload, int16_t *error) {
    // The length in front tells an RM4 command from the two requests without it.
    const uint16_t length = payload.size() >= 2 ? read_u16(payload.data()) : 0;
    const bool framed = length >= 4 && static_cast<size_t>(length) + 2 <= payload.size();

    if (!framed && payload.size() >= SETTINGS_SIZE && read_u32(payload.data()) == 0)
      return this->handle_settings_(payload);
    if (!framed && !payload.empty() && payload[0] == FIRMWARE_VERSION_REQUEST) {
      Bytes reply(16, 0);
      reply[0] = FIRMWARE_VERSION_REQUEST;
      write_u16(reply.data() + 4, this->firmware_version_);
      return reply;
    }
    if (!framed) {
      *error = ERROR_STRUCTURE;
      return {};
    }

    const auto command = static_cast<RemoteCommand>(read_u32(payload.data() + 2));
    const Bytes data(payload.begin() + COMMAND_HEADER_SIZE, payload.begin() + 2 + length);
    Bytes answer;
    *error = this->run_command_(command, data, &answer);

    Bytes reply(COMMAND_HEADER_SIZE + answer.size());
    write_u16(reply.data(), static_cast<uint16_t>(4 + answer.size()));
    write_u32(reply.data() + 2, static_cast<uint32_t>(command));
    std::copy(answer.begin(), answer.end(), reply.begin() + COMMAND_HEADER_SIZE);
    return reply;
  }

  int16_t run_command_(RemoteCommand command, const Bytes &data, Bytes *answer) {
    switch (command) {
      case RemoteCommand::SEND_DATA: {
        DecodedCode code;
        if (!decode_code(data.data(), data.size(), &code))
          return ERROR_STRUCTURE;
        // A send ends any learning, like on the original.
        this->stop_learning_();
        return this->backend_->send_code(code) ? ERROR_NONE : ERROR_SEND;
      }
      case RemoteCommand::ENTER_LEARNING:
        return this->start_learning_(Learning::INFRARED, [this]() { return this->backend_->start_infrared_learning(); });
      case RemoteCommand::CHECK_DATA:
        if (this->learned_.empty())
          return ERROR_NOTHING_LEARNED;
        *answer = this->learned_;
        return ERROR_NONE;
      case RemoteCommand::SWEEP_FREQUENCY:
        this->found_khz_ = 0;
        return this->start_learning_(Learning::FREQUENCY, [this]() { return this->backend_->start_frequency_search(); });
      case RemoteCommand::CHECK_FREQUENCY:
        answer->assign(5, 0);
        (*answer)[0] = this->found_khz_ != 0 ? 1 : 0;
        write_u32(answer->data() + 1, this->found_khz_);
        return ERROR_NONE;
      case RemoteCommand::FIND_RF_PACKET: {
        const uint32_t khz = data.size() >= 4 ? read_u32(data.data()) : 0;
        return this->start_learning_(Learning::RADIO,
                                     [this, khz]() { return this->backend_->start_radio_learning(khz); });
      }
      case RemoteCommand::CANCEL_LEARNING:
        this->stop_learning_();
        return ERROR_NONE;
      case RemoteCommand::CHECK_SENSORS:
        *answer = this->climate_reading_();
        return ERROR_NONE;
    }
    return ERROR_NOT_SUPPORTED;
  }

  int16_t start_learning_(Learning what, const std::function<bool()> &start) {
    this->stop_learning_();
    this->learned_.clear();
    if (!start())
      return ERROR_NOT_SUPPORTED;
    this->learning_ = what;
    return ERROR_NONE;
  }

  void stop_learning_() {
    if (this->learning_ != Learning::NONE)
      this->backend_->cancel_learning();
    this->learning_ = Learning::NONE;
  }

  /// Four bytes: whole degrees and hundredths (both signed), whole percent
  /// and hundredths of the humidity.
  Bytes climate_reading_() {
    float temperature = 0.0f;
    float humidity = 0.0f;
    if (!this->backend_->read_climate(&temperature, &humidity) || std::isnan(temperature) || std::isnan(humidity))
      return Bytes(4, 0);
    const int hundredths_of_degree = static_cast<int>(std::lround(temperature * 100.0f));
    const int hundredths_of_percent = static_cast<int>(std::lround(std::fmin(std::fmax(humidity, 0.0f), 100.0f) * 100.0f));
    return {static_cast<uint8_t>(static_cast<int8_t>(hundredths_of_degree / 100)),
            static_cast<uint8_t>(static_cast<int8_t>(hundredths_of_degree % 100)),
            static_cast<uint8_t>(hundredths_of_percent / 100), static_cast<uint8_t>(hundredths_of_percent % 100)};
  }

  /// Name and lock state, which the app and the integration may set.
  Bytes handle_settings_(const Bytes &payload) {
    const auto *name = reinterpret_cast<const char *>(payload.data() + SETTINGS_NAME_OFFSET);
    size_t name_size = 0;
    while (name_size < SETTINGS_LOCK_OFFSET - SETTINGS_NAME_OFFSET && name[name_size] != '\0')
      name_size++;
    this->name_.assign(name, name_size);
    this->locked_ = payload[SETTINGS_LOCK_OFFSET] != 0;
    return {};
  }

  RemoteBackend *backend_;
  std::function<uint32_t()> random_;
  Identity identity_{};
  std::string name_{"Broadlink"};
  uint16_t firmware_version_{0};
  bool locked_{false};

  std::array<Session, MAX_SESSIONS> sessions_{};
  Exchange last_handshake_;
  uint32_t use_counter_{0};

  Learning learning_{Learning::NONE};
  Bytes learned_;
  uint32_t found_khz_{0};
};

}  // namespace esphome::broadlink_compat

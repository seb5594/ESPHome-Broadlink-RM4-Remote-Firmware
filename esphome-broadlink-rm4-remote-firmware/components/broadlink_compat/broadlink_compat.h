#pragma once

// Answers the Broadlink integration of Home Assistant like an RM4 Pro or RM4
// mini with its stock firmware, so the device can be added there as well (or
// instead): learning and sending codes through `remote.learn_command` and
// `remote.send_command`, and the native infrared and radio frequency entities
// the integration creates for an RM4.
//
// The protocol itself lives in lan_server.h. This class is the glue: a UDP
// socket on port 80, the infrared transmitter and receiver of ESPHome and, on
// an RM4 Pro, the radio component bl3361.

#include <array>
#include <cstdint>
#include <vector>

#include "esphome/components/remote_base/remote_base.h"
#include "esphome/core/component.h"

#ifdef USE_SENSOR
#include "esphome/components/sensor/sensor.h"
#endif

#include "lan_server.h"

namespace esphome::bl3361 {
class BL3361Component;
}  // namespace esphome::bl3361

namespace esphome::broadlink_compat {

class BroadlinkCompat : public Component, public RemoteBackend, public remote_base::RemoteReceiverListener {
 public:
  BroadlinkCompat();

  void setup() override;
  void loop() override;
  void dump_config() override;
  // The socket needs the network stack, not a connection: Wi-Fi comes and goes.
  float get_setup_priority() const override { return setup_priority::AFTER_WIFI; }

  void set_product_id(uint16_t product_id) { this->product_id_ = product_id; }
  void set_device_name(const char *name) { this->server_.set_name(name); }
  void set_firmware_version(uint16_t version) { this->server_.set_firmware_version(version); }
  void set_transmitter(remote_base::RemoteTransmitterBase *transmitter) { this->transmitter_ = transmitter; }
  void set_receiver(remote_base::RemoteReceiverBase *receiver) { this->receiver_ = receiver; }
  void set_radio(bl3361::BL3361Component *radio) { this->radio_ = radio; }
#ifdef USE_SENSOR
  void set_temperature_sensor(sensor::Sensor *sensor) { this->temperature_sensor_ = sensor; }
  void set_humidity_sensor(sensor::Sensor *sensor) { this->humidity_sensor_ = sensor; }
#endif

  // ----- RemoteBackend -----
  bool send_code(const DecodedCode &code) override;
  bool start_infrared_learning() override;
  bool start_frequency_search() override;
  bool start_radio_learning(uint32_t carrier_khz) override;
  void cancel_learning() override;
  bool read_climate(float *temperature, float *humidity) override;

  // ----- RemoteReceiverListener -----
  bool on_receive(remote_base::RemoteReceiveData data) override;

 protected:
  /// The port the integration talks to, it can not be changed there.
  static constexpr uint16_t PORT = 80;
  /// The carrier of the infrared LEDs; Broadlink codes do not name one.
  static constexpr uint32_t INFRARED_CARRIER_HZ = 38000;
  /// The integration gives up learning after 30 s, so the radio listens as long.
  static constexpr uint32_t RADIO_LEARN_TIMEOUT_MS = 30000;
  /// More than this many datagrams in one loop wait for the next one.
  static constexpr int MAX_DATAGRAMS_PER_LOOP = 4;
  static constexpr uint32_t DEFAULT_433_KHZ = 433920;
  static constexpr uint32_t DEFAULT_315_KHZ = 315000;

  bool open_socket_();
  /// Handles the next datagram, false if there is none.
  bool serve_datagram_();
  bool send_infrared_(const DecodedCode &code);
  bool send_radio_(const DecodedCode &code);
  /// The carrier for a radio code that does not name one.
  uint32_t carrier_for_(SignalKind kind) const;
  void on_radio_learn_(const char *phase, uint32_t frequency_khz, const std::vector<int32_t> &code);

  LanServer server_;
  int socket_{-1};
  /// Room for the largest request, kept off the stack of the main loop.
  std::array<uint8_t, HEADER_SIZE + MAX_PAYLOAD_SIZE> datagram_{};
  uint16_t product_id_{0};

  remote_base::RemoteTransmitterBase *transmitter_{nullptr};
  remote_base::RemoteReceiverBase *receiver_{nullptr};
  bl3361::BL3361Component *radio_{nullptr};
#ifdef USE_SENSOR
  sensor::Sensor *temperature_sensor_{nullptr};
  sensor::Sensor *humidity_sensor_{nullptr};
#endif
};

}  // namespace esphome::broadlink_compat

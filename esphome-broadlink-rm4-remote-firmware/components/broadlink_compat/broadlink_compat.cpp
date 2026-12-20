#include "broadlink_compat.h"

#include <cerrno>
#include <cinttypes>

#include <lwip/netif.h>
#include <lwip/sockets.h>

#include "esphome/core/helpers.h"
#include "esphome/core/log.h"

#ifdef USE_BROADLINK_COMPAT_RADIO
#include "esphome/components/bl3361/bl3361.h"
#endif

namespace esphome::broadlink_compat {

static const char *const TAG = "broadlink_compat";

BroadlinkCompat::BroadlinkCompat() : server_(this, []() { return random_uint32(); }) {}

void BroadlinkCompat::setup() {
  MacAddress mac{};
  get_mac_address_raw(mac.data());
  this->server_.set_identity(this->product_id_, mac);

  if (this->receiver_ != nullptr)
    this->receiver_->register_listener(this);
#ifdef USE_BROADLINK_COMPAT_RADIO
  if (this->radio_ != nullptr) {
    this->radio_->add_on_learn_callback([this](const char *phase, uint32_t frequency_khz,
                                               const std::vector<int32_t> &code) {
      this->on_radio_learn_(phase, frequency_khz, code);
    });
  }
#endif
  if (!this->open_socket_())
    this->mark_failed();
}

void BroadlinkCompat::dump_config() {
  ESP_LOGCONFIG(TAG,
                "Broadlink integration compatibility:\n"
                "  Answers as product 0x%04X \"%s\" on UDP port %u\n"
                "  Infrared: send %s, learn %s\n"
                "  Radio: %s",
                this->product_id_, this->server_.name().c_str(), PORT, YESNO(this->transmitter_ != nullptr),
                YESNO(this->receiver_ != nullptr), this->radio_ != nullptr ? "send and learn" : "none");
}

void BroadlinkCompat::loop() {
  for (int i = 0; i < MAX_DATAGRAMS_PER_LOOP; i++)
    this->serve_datagram_();
}

// ---------------------------------------------------------------------------
// Network
// ---------------------------------------------------------------------------

bool BroadlinkCompat::open_socket_() {
  this->socket_ = lwip_socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
  if (this->socket_ < 0) {
    ESP_LOGE(TAG, "Could not create the UDP socket (errno %d)", errno);
    return false;
  }
  const int enable = 1;
  lwip_setsockopt(this->socket_, SOL_SOCKET, SO_REUSEADDR, &enable, sizeof(enable));

  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_port = lwip_htons(PORT);
  address.sin_addr.s_addr = lwip_htonl(INADDR_ANY);
  if (lwip_bind(this->socket_, reinterpret_cast<sockaddr *>(&address), sizeof(address)) != 0) {
    ESP_LOGE(TAG, "Could not listen on UDP port %u (errno %d)", PORT, errno);
    lwip_close(this->socket_);
    this->socket_ = -1;
    return false;
  }
  return true;
}

void BroadlinkCompat::serve_datagram_() {
  uint8_t *buffer = this->datagram_.data();
  sockaddr_in sender{};
  socklen_t sender_size = sizeof(sender);
  const int size = lwip_recvfrom(this->socket_, buffer, this->datagram_.size(), MSG_DONTWAIT,
                                 reinterpret_cast<sockaddr *>(&sender), &sender_size);
  if (size <= 0)
    return;

  // The own address is part of the answer to a discovery.
  uint8_t local_ip[4] = {0, 0, 0, 0};
  if (netif_default != nullptr) {
    const uint32_t ip = ip4_addr_get_u32(netif_ip4_addr(netif_default));
    for (int i = 0; i < 4; i++)
      local_ip[i] = static_cast<uint8_t>(ip >> (8 * i));  // lwIP keeps it in network order
  }

  Bytes reply;
  if (!this->server_.handle(buffer, static_cast<size_t>(size), local_ip, &reply))
    return;
  lwip_sendto(this->socket_, reply.data(), reply.size(), 0, reinterpret_cast<sockaddr *>(&sender), sender_size);
}

// ---------------------------------------------------------------------------
// Sending
// ---------------------------------------------------------------------------

bool BroadlinkCompat::send_code(const DecodedCode &code) {
  if (code.kind == SignalKind::INFRARED)
    return this->send_infrared_(code);
  return this->send_radio_(code);
}

bool BroadlinkCompat::send_infrared_(const DecodedCode &code) {
  if (this->transmitter_ == nullptr) {
    ESP_LOGW(TAG, "Got an infrared code, but there is no infrared transmitter");
    return false;
  }
  ESP_LOGD(TAG, "Sending an infrared code of %u timings, %u times", (unsigned) code.timings.size(),
           (unsigned) code.repeat + 1);
  auto call = this->transmitter_->transmit();
  remote_base::RemoteTransmitData *data = call.get_data();
  data->set_carrier_frequency(INFRARED_CARRIER_HZ);
  data->reserve(code.timings.size());
  for (int32_t timing : code.timings) {
    if (timing > 0)
      data->mark(static_cast<uint32_t>(timing));
    else
      data->space(static_cast<uint32_t>(-timing));
  }
  // The code ends with its own pause, nothing to wait in between.
  call.set_send_times(code.repeat + 1u);
  call.set_send_wait(0);
  call.perform();
  return true;
}

bool BroadlinkCompat::send_radio_(const DecodedCode &code) {
#ifdef USE_BROADLINK_COMPAT_RADIO
  if (this->radio_ != nullptr) {
    const uint32_t carrier_khz = code.carrier_khz != 0 ? code.carrier_khz : this->carrier_for_(code.kind);
    ESP_LOGD(TAG, "Sending a radio code of %u timings at %.3f MHz, %u times", (unsigned) code.timings.size(),
             carrier_khz / 1e3f, (unsigned) code.repeat + 1);
    // The code ends with its own pause, so the repeats need no extra gap.
    return this->radio_->send_raw(code.timings, code.repeat + 1u, 0, carrier_khz);
  }
#endif
  ESP_LOGW(TAG, "Got a radio code, but this device has no radio");
  return false;
}

uint32_t BroadlinkCompat::carrier_for_(SignalKind kind) const {
  const uint32_t fallback = kind == SignalKind::RADIO_315 ? DEFAULT_315_KHZ : DEFAULT_433_KHZ;
#ifdef USE_BROADLINK_COMPAT_RADIO
  // The older format only names the band. If the radio is tuned to that band,
  // the user picked the frequency of the remote there.
  const uint32_t tuned = this->radio_->frequency_khz();
  const bool tuned_to_315 = tuned < 400000;
  if (tuned_to_315 == (kind == SignalKind::RADIO_315))
    return tuned;
#endif
  return fallback;
}

// ---------------------------------------------------------------------------
// Learning
// ---------------------------------------------------------------------------

bool BroadlinkCompat::start_infrared_learning() {
  if (this->receiver_ == nullptr)
    return false;
  ESP_LOGI(TAG, "Learning an infrared code for the Broadlink integration");
  this->learning_infrared_ = true;
  return true;
}

bool BroadlinkCompat::on_receive(remote_base::RemoteReceiveData data) {
  if (!this->learning_infrared_)
    return false;
  std::vector<int32_t> timings;
  for (int32_t timing : data.get_raw_data())
    timings.push_back(timing);
  this->learning_infrared_ = false;
  ESP_LOGI(TAG, "Learned an infrared code of %u timings", (unsigned) timings.size());
  this->server_.learned_infrared(timings);
  return false;  // other listeners, like the IR Receiver entity, get it as well
}

bool BroadlinkCompat::start_frequency_search() {
#ifdef USE_BROADLINK_COMPAT_RADIO
  // The integration passes what was found to find_rf_packet, which tunes then.
  if (this->radio_ != nullptr)
    return this->radio_->find_frequency(false);
#endif
  return false;
}

bool BroadlinkCompat::start_radio_learning(uint32_t carrier_khz) {
#ifdef USE_BROADLINK_COMPAT_RADIO
  if (this->radio_ != nullptr)
    return this->radio_->capture(carrier_khz, RADIO_LEARN_TIMEOUT_MS);
#endif
  return false;
}

void BroadlinkCompat::cancel_learning() {
  this->learning_infrared_ = false;
#ifdef USE_BROADLINK_COMPAT_RADIO
  if (this->radio_ != nullptr)
    this->radio_->cancel();
#endif
}

void BroadlinkCompat::on_radio_learn_(const char *phase, uint32_t frequency_khz, const std::vector<int32_t> &code) {
  const std::string what(phase);
  if (what == "found")
    this->server_.frequency_found(frequency_khz);
  else if (what == "learned")
    this->server_.learned_radio(code, frequency_khz);
}

// ---------------------------------------------------------------------------
// Sensors
// ---------------------------------------------------------------------------

bool BroadlinkCompat::read_climate(float *temperature, float *humidity) {
#ifdef USE_SENSOR
  if (this->temperature_sensor_ == nullptr || !this->temperature_sensor_->has_state())
    return false;
  *temperature = this->temperature_sensor_->state;
  *humidity = this->humidity_sensor_ != nullptr && this->humidity_sensor_->has_state() ? this->humidity_sensor_->state
                                                                                      : 0.0f;
  return true;
#else
  return false;
#endif
}

}  // namespace esphome::broadlink_compat

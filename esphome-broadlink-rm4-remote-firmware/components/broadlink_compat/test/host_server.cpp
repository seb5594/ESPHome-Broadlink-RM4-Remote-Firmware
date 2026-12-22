// The LAN server of broadlink_compat on a PC, with a pretend remote behind it.
//
// test_with_library.py starts it and lets broadlink-async, the library of the
// Broadlink integration of Home Assistant, talk to it like to a real RM4 Pro.
// Everything the pretend remote is asked to send is printed as one JSON line,
// so the test can compare it with what it asked for.
//
//   g++ -std=c++20 -I.. host_server.cpp -o host_server && ./host_server 40080

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <thread>

#include "lan_server.h"

using namespace esphome::broadlink_compat;

namespace {

uint32_t now_ms() {
  using namespace std::chrono;
  return static_cast<uint32_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

/// What a user does with the remote in front of the device, played back a
/// moment after the integration starts learning.
constexpr uint32_t USER_REACTION_MS = 300;
const std::vector<int32_t> REMOTE_INFRARED = {9000, -4500, 560, -560, 560, -1690, 560, -1690, 560, -560, 560};
const std::vector<int32_t> REMOTE_RADIO = {350, -1050, 1050, -350, 350, -1050, 350, -10850};
constexpr uint32_t REMOTE_CARRIER_KHZ = 433920;

class PretendRemote : public RemoteBackend {
 public:
  LanServer *server{nullptr};

  bool send_code(const DecodedCode &code) override {
    const char *kind = code.kind == SignalKind::INFRARED ? "ir" : (code.kind == SignalKind::RADIO_433 ? "rf433" : "rf315");
    std::printf("{\"sent\": \"%s\", \"carrier_khz\": %u, \"repeat\": %u, \"timings\": [", kind,
                static_cast<unsigned>(code.carrier_khz), static_cast<unsigned>(code.repeat));
    for (size_t i = 0; i < code.timings.size(); i++)
      std::printf(i == 0 ? "%d" : ", %d", static_cast<int>(code.timings[i]));
    std::printf("]}\n");
    std::fflush(stdout);
    // The device does nothing else until the code is out.
    int64_t airtime_us = 0;
    for (const int32_t timing : code.timings)
      airtime_us += std::abs(timing);
    std::this_thread::sleep_for(std::chrono::microseconds(airtime_us * (code.repeat + 1)));
    return true;
  }
  bool start_infrared_learning() override { return this->schedule_(Pending::INFRARED, 0); }
  bool start_frequency_search() override { return this->schedule_(Pending::FREQUENCY, 0); }
  bool start_radio_learning(uint32_t carrier_khz) override {
    return this->schedule_(Pending::RADIO, carrier_khz != 0 ? carrier_khz : REMOTE_CARRIER_KHZ);
  }
  void cancel_learning() override { this->pending_ = Pending::NONE; }
  bool read_climate(float *temperature, float *humidity) override {
    *temperature = -3.5f;
    *humidity = 47.25f;
    return true;
  }

  /// Plays the user's part once its time has come.
  void tick() {
    if (this->pending_ == Pending::NONE || static_cast<int32_t>(now_ms() - this->due_ms_) < 0)
      return;
    const Pending what = this->pending_;
    this->pending_ = Pending::NONE;
    if (what == Pending::INFRARED)
      this->server->learned_infrared(REMOTE_INFRARED);
    else if (what == Pending::FREQUENCY)
      this->server->frequency_found(REMOTE_CARRIER_KHZ);
    else
      this->server->learned_radio(REMOTE_RADIO, this->carrier_khz_);
  }

 private:
  enum class Pending { NONE, INFRARED, FREQUENCY, RADIO };

  bool schedule_(Pending what, uint32_t carrier_khz) {
    this->pending_ = what;
    this->carrier_khz_ = carrier_khz;
    this->due_ms_ = now_ms() + USER_REACTION_MS;
    return true;
  }

  Pending pending_{Pending::NONE};
  uint32_t due_ms_{0};
  uint32_t carrier_khz_{0};
};

}  // namespace

int main(int argc, char **argv) {
  const int port = argc > 1 ? std::atoi(argv[1]) : 40080;

  const int sock = socket(AF_INET, SOCK_DGRAM, 0);
  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_port = htons(static_cast<uint16_t>(port));
  address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if (sock < 0 || bind(sock, reinterpret_cast<sockaddr *>(&address), sizeof(address)) != 0) {
    std::perror("bind");
    return 1;
  }

  std::mt19937 generator(std::random_device{}());
  PretendRemote remote;
  LanServer server(&remote, [&generator]() { return static_cast<uint32_t>(generator()); });
  remote.server = &server;
  server.set_identity(0x6026, {0xEC, 0x0B, 0xAE, 0x12, 0x34, 0x56});
  server.set_name("Host test");
  server.set_firmware_version(52079);
  std::printf("{\"listening\": %d}\n", port);
  std::fflush(stdout);

  const uint8_t local_ip[4] = {127, 0, 0, 1};
  uint8_t buffer[2048];
  while (true) {
    pollfd waiting{sock, POLLIN, 0};
    if (poll(&waiting, 1, 20) > 0) {
      sockaddr_in sender{};
      socklen_t sender_size = sizeof(sender);
      const ssize_t size =
          recvfrom(sock, buffer, sizeof(buffer), 0, reinterpret_cast<sockaddr *>(&sender), &sender_size);
      Bytes reply;
      if (size > 0 && server.handle(buffer, static_cast<size_t>(size), local_ip, &reply))
        sendto(sock, reply.data(), reply.size(), 0, reinterpret_cast<sockaddr *>(&sender), sender_size);
    }
    remote.tick();
  }
}

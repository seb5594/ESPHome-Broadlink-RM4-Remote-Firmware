#pragma once

#include <ArduinoPrivate.h>
#include <cmath>
#include "esphome/core/component.h"
#include "esphome/core/gpio.h"
#include "esphome/components/sensor/sensor.h"
#include "protocol.h"

namespace esphome::hts2 {

class HTS2 : public PollingComponent {
 public:
  void set_sda(InternalGPIOPin *pin) { sda_ = pin; }
  void set_scl(InternalGPIOPin *pin) { scl_ = pin; }
  void set_temperature(sensor::Sensor *sensor) { temperature_ = sensor; }
  void set_humidity(sensor::Sensor *sensor) { humidity_ = sensor; }
  void setup() override;
  void dump_config() override;
  void update() override;

 protected:
  InternalGPIOPin *sda_{nullptr};
  InternalGPIOPin *scl_{nullptr};
  sensor::Sensor *temperature_{nullptr};
  sensor::Sensor *humidity_{nullptr};
  Model model_{Model::UNKNOWN};
  uint8_t address_{0};
  uint8_t failures_{0};
  bool busy_{false};
  bool stale_{false};

  static void tick();
  static bool read_pin(InternalGPIOPin *pin);
  static void release(InternalGPIOPin *pin);
  static void low(InternalGPIOPin *pin);
  bool clock_high();
  bool idle();
  bool start();
  bool stop();
  bool recover_bus();
  bool write_byte(uint8_t value);
  bool read_byte(uint8_t &value, bool ack);
  bool send_command(uint8_t address, uint16_t command);
  bool read_data(uint8_t address, uint8_t *data, size_t size);
  void discover();
  void discover_sht3x(uint8_t address);
  void measure(bool awake = false);
  void finish_measurement(uint8_t address, Model model);
  void accept(float temperature, float humidity);
  void fail(const char *reason);
};

}  // namespace esphome::hts2

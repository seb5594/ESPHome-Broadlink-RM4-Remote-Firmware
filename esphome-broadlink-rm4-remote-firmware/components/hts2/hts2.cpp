#include "hts2.h"

#if !LT_RTL8720C
#error "Broadlink HTS2 is only supported on RTL8720C"
#endif
#include "esphome/core/hal.h"
#include "esphome/core/log.h"

namespace esphome::hts2 {

static const char *const TAG = "hts2";
static constexpr uint8_t MAX_FAILURES = 3;

void HTS2::setup() {
  sda_->setup();
  scl_->setup();
  release(sda_);
  release(scl_);
  // Start detection promptly, without blocking startup or waiting one poll.
  this->set_timeout("initial", 50, [this]() { this->update(); });
}

void HTS2::dump_config() {
  ESP_LOGCONFIG(TAG, "Broadlink HTS2 (experimental software I2C)");
  LOG_PIN("  SDA: ", sda_);
  LOG_PIN("  SCL: ", scl_);
  LOG_UPDATE_INTERVAL(this);
}

void HTS2::update() {
  if (busy_)
    return;
  busy_ = true;
  if (!recover_bus()) {
    fail("Bus stuck");
    return;
  }
  if (model_ == Model::UNKNOWN)
    discover();
  else
    measure();
}

void HTS2::discover() {
  // SHTC3 may be asleep. SHTC1 does not require wakeup; its NACK is harmless.
  send_command(C_ADDRESS, WAKE);
  this->set_timeout("wakeup", 5, [this]() {
    uint8_t id[3];
    if (send_command(C_ADDRESS, READ_ID) && read_data(C_ADDRESS, id, sizeof(id))) {
      const Model detected = identify(id);
      if (detected != Model::UNKNOWN) {
        model_ = detected;
        address_ = C_ADDRESS;
        ESP_LOGI(TAG, "Detected %s at 0x%02X (ID 0x%04X)", model_name(model_), address_, word(id));
        measure(true);
        return;
      }
      ESP_LOGD(TAG, "Unrecognized ID or invalid ID CRC at 0x70");
    }
    // Best-effort sleep for an unidentified SHTC3 candidate.
    send_command(C_ADDRESS, SLEEP);
    discover_sht3x(0x44);
  });
}

void HTS2::discover_sht3x(uint8_t address) {
  // No exact SHT30 model claim: a valid measurement identifies an SHT3x-compatible device.
  if (!send_command(address, X_MEASURE)) {
    if (address == 0x44)
      discover_sht3x(0x45);
    else
      fail("No supported sensor detected");
    return;
  }
  this->set_timeout("measurement", 25, [this, address]() {
    uint8_t data[6];
    float t, h;
    if (read_data(address, data, sizeof(data)) && decode(data, t, h, Model::SHT3X)) {
      model_ = Model::SHT3X;
      address_ = address;
      ESP_LOGI(TAG, "Detected %s at 0x%02X", model_name(model_), address_);
      accept(t, h);
    } else if (address == 0x44) {
      discover_sht3x(0x45);
    } else {
      fail("No valid SHT3x measurement");
    }
  });
}

void HTS2::measure(bool awake) {
  const Model model = model_;
  const uint8_t address = address_;
  if (model == Model::SHTC3 && !awake) {
    if (!send_command(address, WAKE)) {
      fail("SHTC3 wakeup failed");
      return;
    }
    this->set_timeout("wakeup", 5, [this]() { measure(true); });
    return;
  }
  if (!send_command(address, model == Model::SHT3X ? X_MEASURE : C_MEASURE)) {
    if (model == Model::SHTC3)
      send_command(address, SLEEP);
    fail("Measurement command failed");
    return;
  }
  this->set_timeout("measurement", 25, [this, address, model]() {
    finish_measurement(address, model);
  });
}

void HTS2::finish_measurement(uint8_t address, Model model) {
  uint8_t data[6];
  float t, h;
  const bool valid = read_data(address, data, sizeof(data)) && decode(data, t, h, model);
  const bool slept = model != Model::SHTC3 || send_command(address, SLEEP);
  if (!valid) {
    fail("Measurement read or CRC failed");
    return;
  }
  if (!slept) {
    fail("SHTC3 sleep command failed");
    return;
  }
  accept(t, h);
}

void HTS2::accept(float t, float h) {
  if (failures_ != 0)
    ESP_LOGI(TAG, "Communication recovered");
  failures_ = 0;
  stale_ = false;
  this->status_clear_warning();
  temperature_->publish_state(t);
  humidity_->publish_state(h);
  ESP_LOGD(TAG, "Temperature %.2f C, humidity %.2f%% (CRC OK)", t, h);
  busy_ = false;
}

void HTS2::fail(const char *reason) {
  if (failures_ < MAX_FAILURES)
    ++failures_;
  if (failures_ == 1)
    ESP_LOGW(TAG, "%s; retry at next poll", reason);
  else
    ESP_LOGD(TAG, "%s (consecutive failures: %u)", reason, failures_);
  this->status_set_warning();
  // Release both lines even if a failed transaction could not produce STOP.
  recover_bus();
  if (failures_ >= MAX_FAILURES) {
    model_ = Model::UNKNOWN;
    address_ = 0;
    if (!stale_) {
      ESP_LOGW(TAG, "Sensor unavailable; rediscovery enabled");
      temperature_->publish_state(NAN);
      humidity_->publish_state(NAN);
      stale_ = true;
    }
  }
  busy_ = false;
}

void HTS2::tick() { delayMicroseconds(50); }

bool HTS2::read_pin(InternalGPIOPin *pin) {
  // Arduino digitalRead() calls pinSetInputMode() on RTL8720C, releasing a driven line.
  // Read the existing HAL GPIO object instead; do not modify the global IR wrapper.
  PinInfo *info = pinInfo(pin->get_pin());
  return info != nullptr && info->data != nullptr && info->data->gpio != nullptr &&
         gpio_read(info->data->gpio) != 0;
}

void HTS2::release(InternalGPIOPin *pin) {
  pin->pin_mode(gpio::FLAG_INPUT | gpio::FLAG_PULLUP);
}

void HTS2::low(InternalGPIOPin *pin) {
  pin->digital_write(false);
  pin->pin_mode(gpio::FLAG_OUTPUT);
  pin->digital_write(false);
}

bool HTS2::clock_high() {
  release(scl_);
  // Bound clock stretching: at most about 1 ms, no unbounded wait.
  for (int i = 0; i < 20; ++i) {
    tick();
    if (read_pin(scl_))
      return true;
  }
  return false;
}

bool HTS2::idle() { return read_pin(sda_) && read_pin(scl_); }

bool HTS2::start() {
  release(sda_);
  if (!clock_high() || !read_pin(sda_))
    return false;
  low(sda_);
  tick();
  low(scl_);
  tick();
  return true;
}

bool HTS2::stop() {
  low(scl_);
  low(sda_);
  tick();
  const bool high = clock_high();
  release(sda_);
  tick();
  return high && idle();
}

bool HTS2::recover_bus() {
  release(sda_);
  if (!clock_high())
    return false;
  if (idle())
    return true;
  // I2C bus clear: clock a stalled slave up to nine times, then STOP.
  for (int i = 0; i < 9 && !read_pin(sda_); ++i) {
    low(scl_);
    tick();
    if (!clock_high()) {
      release(sda_);
      return false;
    }
  }
  return stop();
}

bool HTS2::write_byte(uint8_t value) {
  for (int i = 7; i >= 0; --i) {
    low(scl_);
    if (value & (1 << i))
      release(sda_);
    else
      low(sda_);
    tick();
    if (!clock_high())
      return false;
    low(scl_);
  }
  release(sda_);
  tick();
  if (!clock_high())
    return false;
  const bool ack = !read_pin(sda_);
  low(scl_);
  tick();
  return ack;
}

bool HTS2::read_byte(uint8_t &value, bool ack) {
  value = 0;
  release(sda_);
  for (int i = 0; i < 8; ++i) {
    low(scl_);
    tick();
    if (!clock_high())
      return false;
    value = static_cast<uint8_t>((value << 1) | read_pin(sda_));
    low(scl_);
  }
  if (ack)
    low(sda_);
  else
    release(sda_);
  tick();
  if (!clock_high())
    return false;
  low(scl_);
  release(sda_);
  return true;
}

bool HTS2::send_command(uint8_t address, uint16_t command) {
  const bool ok = start() && write_byte(address << 1) &&
                  write_byte(command >> 8) && write_byte(command & 0xFF);
  const bool stopped = stop();
  return ok && stopped;
}

bool HTS2::read_data(uint8_t address, uint8_t *data, size_t size) {
  bool ok = start() && write_byte((address << 1) | 1);
  for (size_t i = 0; ok && i < size; ++i)
    ok = read_byte(data[i], i + 1 < size);
  const bool stopped = stop();
  return ok && stopped;
}

}  // namespace esphome::hts2

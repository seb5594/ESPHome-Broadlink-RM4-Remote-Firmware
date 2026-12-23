# HTS2 temperature and humidity cable (experimental)

The Broadlink HTS2 accessory exposes temperature and humidity through the RM4.
This optional ESPHome feature uses the cable locally, without the Broadlink
cloud or the native ESPHome I2C component. It does not modify the RF or IR
features or the global `digitalRead` interrupt workaround. With
`feature_broadlink: broadlink` the [Broadlink integration](broadlink-integration.md)
gets the two values as well.

## Compatibility and evidence

| Hardware or sensor | Status |
|---|---|
| RM4 Pro, PCB `RM4_PRO V2.1.6`, RTL8720CF | Pin mapping verified with working v0.4.0 prototype |
| HTS2 with Sensirion SHTC3, ID `0x0887` | Hardware-verified with v0.4.0, ID and both measurement CRCs valid |
| SHTC1-compatible sensors | Protocol implemented; no physical test yet |
| SHT30 / SHT3x-compatible sensors | Protocol implemented; no physical test yet |
| RM4 Mini and RM4C | Not enabled |
| Other RM4 Pro PCB revisions | Pin mapping and hardware behavior unverified; do not enable |
| This refactored driver | [Checked on an RM4 Pro V2.1.6 with an SHTC3 cable](https://github.com/seb5594/ESPHome-Broadlink-RM4-Remote-Firmware/pull/9#issuecomment-7895871836) by Icaro0389, see the [checklist](#tests). Host protocol tests and firmware builds run in the CI |

An RM4 Pro stock flash dump contains `dna_i2csoft_master_init`, `sht30` and
humidity/temperature diagnostic messages. A Thumb initialization sequence at
file offset `0x7E3AC` in the examined image provided GPIO values 17 and 3.
The I2C START sequence suggested SCL=17 and SDA=3. The mapping was then
confirmed empirically on the tested board using an HTS2 cable:

| Signal | GPIO |
|---|---|
| SDA | PA3 |
| SCL | PA17 |

The actual accessory returned ACK at `0x70`, not `0x44` or `0x45`. A read-ID
transaction returned `08 87 5B`, i.e. chip ID `0x0887` and a valid CRC-8. The
prototype read 23.09 °C and 53.31 %RH, with both measurement CRCs passing.
Stock firmware strings alone therefore do not identify the accessory model.
No original firmware, private configuration, MAC address or credentials are
included in this contribution.

## Enabling the feature

The optional package requires ESPHome 2026.11.3 or newer. This conservative
minimum can be lowered if earlier releases are verified.

On the verified board, connect the HTS2 cable with the device unpowered.
In your existing `rm4-pro` YAML, add to `substitutions`:

```yaml
substitutions:
  feature_hts2: hts2
  # Optional (default 60s):
  hts2_update_interval: 60s
```

Keep the rest of the configuration, including name, Wi-Fi, MAC override and
API encryption, unchanged. The two standard ESPHome sensor entities are
named **Temperature** (°C) and **Humidity** (%RH), with measurement state class
and one decimal place in Home Assistant. OTA works as usual. The feature is
opt-in; `feature_hts2: none` (the default) adds nothing. The configuration accepts both `feature_rf: none` and the BL3361 radio.
Do not copy these pin assignments to an unverified board.

For developers using a local component rather than the package:

```yaml
external_components:
  - source:
      type: local
      path: local_components
    components: [hts2]

sensor:
  - platform: hts2
    sda: PA3
    scl: PA17
    temperature:
      name: Temperature
    humidity:
      name: Humidity
    update_interval: 60s
```

Use either the packaged feature or the local sensor configuration, not both.

## Protocol

The RTL8720C is not supported by ESPHome's standard I2C component in the tested
ESPHome version. The driver uses bit-banged I2C with 50 us timing steps,
releasing lines as inputs with pull-ups and driving only low. Actual bus speed
is lower than the nominal 10 kHz due to GPIO overhead. Clock release has a
bounded wait (20 timing steps); there are no unbounded polling loops.

On LibreTiny's RTL8720C implementation, Arduino `digitalRead()` calls
`pinSetInputMode()`, changing a driven output back into an input. Reading
through `gpio_read()` on the existing `PinInfo` GPIO object avoids this side
effect. The component retains ESPHome's GPIO setup, mode and write operations;
it does not patch shared framework files or the global interrupt wrapper.

| Sensor family | Address (7-bit) | ID command | Measurement command | Sleep handling |
|---|---|---|---|---|
| SHTC3 | `0x70` | `0xEFC8`, mask `0x083F` / value `0x0807` | `0x7866` | Wake `0x3517`, sleep `0xB098` |
| SHTC1-compatible | `0x70` | `0xEFC8`, mask `0x003F` / value `0x0007` | `0x7866` | No sleep command required |
| SHT3x-compatible | `0x44`, `0x45` | Valid measurement, not exact part identification | `0x2400` | No sleep command required |

The ID response is two bytes plus a CRC. A measurement is two temperature
bytes, CRC, two humidity bytes, CRC. All CRCs use polynomial `0x31`, initial
value `0xFF`, no final XOR. No values are published if either measurement CRC
fails. Words are big-endian. SHTCx uses a scale of 65536; SHT3x uses 65535.
The formulas are `T = -45 + 175 * rawT / scale` and
`RH = 100 * rawRH / scale`.

Detection runs shortly after setup. The detected model and address are cached
in RAM; normal polling does not re-read the chip ID or scan the bus. The driver
wakes SHTC3 before each sample and puts it back to sleep afterwards. ESPHome
scheduled callbacks allow 5 ms for wakeup and 25 ms for conversion, without
blocking the main loop for those waits. Short software-I2C transactions do
still occupy the CPU; timing and IR/RF coexistence must be tested on-device.

## Errors and recovery

A bus check runs before each poll. If SCL cannot rise, the driver releases the
lines and reports failure. If SDA is held low while SCL can rise, it attempts
up to nine recovery clocks followed by STOP. It retries on the next poll, not
in an unbounded loop. After three consecutive failed polls, cached model and
address are cleared and both sensors publish NaN so stale values are not
silently presented as fresh. Discovery is retried at subsequent polls. A
successful CRC-validated sample clears the warning and restores values.

At INFO level, detection and recovery are logged once per transition. The
first failure and the transition to stale data are warnings. Repeated errors
and successful measurements are DEBUG messages. The ESPHome status LED may
indicate a warning if the feature is enabled without an attached working
sensor. If the cable is not needed, disable the feature rather than ignoring
permanent warnings. If changing a cable, power down first; a normal USB cable
may be used for testing absence, then reconnect HTS2 and power up.

## Tests

Host-side tests (no ESPHome install needed):

```sh
g++ -std=c++20 -Wall -Wextra -Werror \
  -Iesphome-broadlink-rm4-remote-firmware/components/hts2 \
  esphome-broadlink-rm4-remote-firmware/components/hts2/test/test_protocol.cpp \
  -o /tmp/test_hts2
/tmp/test_hts2
```

The test uses the observed ID/CRC, the standard `BE EF -> 92` CRC vector,
synthetic valid measurement frames, corrupt CRCs, unknown IDs and boundary
conversion values. These tests do not emulate the GPIO bus or prove target
compatibility. The ESPHome CI build is separate.

Hardware acceptance checklist for the refactored version. What is ticked was
reported for commit `91f62db` in
[#9](https://github.com/seb5594/ESPHome-Broadlink-RM4-Remote-Firmware/pull/9#issuecomment-7895871836):

- [x] Compile with ESPHome 2026.11.3 / LibreTiny 1.14.0 on RTL8720CF.
- [x] OTA, boot and reconnect to Home Assistant.
- [ ] One detection message for SHTC3 (`0x0887`) after reboot.
- [x] At least 10 consecutive valid temperature/humidity updates.
- [ ] No repeated identification messages in normal operation.
- [x] Boot with an ordinary power cable (HTS2 absent), observe bounded retries
  and no false measurements; power down before reconnecting HTS2.
- [x] Reconnect HTS2 and verify automatic detection at boot.
- [ ] Test live fault/recovery with a safe test fixture, if available; otherwise
  explicitly leave that part unverified (do not hot-unplug the power cable).
- [x] Check RF transmit, RF reception and IR transmission with HTS2 enabled.
- [ ] Check IR reception with HTS2 enabled; verify Wi-Fi/API stability. The report
  saw `Buffer overflow` with and without HTS2, which is fixed since 2.0.0
  ([why](configuration.md#the-clock-fix)) and waits for a new test.
- [x] Report actual flash/RAM footprint: 586,829 bytes of flash (57.8 %) and
  14,185 bytes of static RAM (5.4 %) with the radio and HTS2.

## References

- Sensirion [SHTC1 documentation](https://sensirion.com/file/datasheet_shtc1)
- Sensirion [SHTC3 documentation](https://sensirion.com/media/documents/643F9C8E/63A5A436/Datasheet_SHTC3.pdf)
- Sensirion [SHT3x documentation](https://sensirion.com/media/documents/213E6A3B/63A5A569/Datasheet_SHT3x_DIS.pdf)
- [I2C bus specification UM10204](https://www.nxp.com/docs/en/user-guide/UM10204.pdf), bus clear
- [LibreTiny](https://github.com/libretiny-eu/libretiny), Realtek Arduino GPIO implementation

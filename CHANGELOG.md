# Changelog

## 2.0.0 - 2026-12-22

Infrared reception is fixed at its root, radio codes go out on time, and the
device can answer the Broadlink integration of Home Assistant like a stock RM4.

### Before you update

Configs written for 1.3.0 or newer work as they are, and learned codes stay valid.
One thing changes if something of yours looks at the **raw infrared timings**
(`on_raw` or `dump: raw` of the receiver, or an integration that reads them):
pulses are positive and pauses negative now, as everywhere else in ESPHome. Up to
1.6.0 it was the other way round.

### Added

- **The Broadlink integration of Home Assistant works with the flashed device.**
  With `feature_broadlink: broadlink` the firmware answers the Broadlink LAN
  protocol like a stock RM4 Pro (with the radio) or RM4 mini: the device can be
  added to the original integration, codes learned before keep working, and
  `remote.learn_command` learns infrared and, on the RM4 Pro, 433 and 315 MHz
  codes. With the HTS2 cable the integration gets its temperature and humidity
  too. The protocol is tested in the CI against `broadlink-async`, the library of
  the integration; it has not been tried on a device yet. See
  [Using the Broadlink integration](docs/broadlink-integration.md).
- `bl3361.capture()` learns a code on a given frequency without searching
  first, and `add_on_learn_callback()` lets other components follow learning.

### Fixed

- **An infrared code no longer sets off a flood of `Buffer overflow` and of codes
  nobody sent.** The clock that times the pulses could step back by a millisecond
  in the middle of a code. The receiver of ESPHome then reported its whole buffer
  again and again until the next signal arrived, which is enough to keep Home
  Assistant from responding. The long codes of air conditioners were hit most
  often. The receivers use the microsecond timer of the chip now, see
  [The clock fix](docs/configuration.md#the-clock-fix). ESPHome brings the same fix
  since 2026.12, this one covers the releases before. Thanks to
  [Icaro0389](https://github.com/Icaro0389) for the measurements in
  [#9](https://github.com/seb5594/ESPHome-Broadlink-RM4-Remote-Firmware/pull/9) and
  [#14](https://github.com/seb5594/ESPHome-Broadlink-RM4-Remote-Firmware/pull/14)
  that led to it.
- **The decoders of ESPHome and Home Assistant recognize infrared codes.** The
  receiver pulls its line low during a pulse, but was read as if it did the
  opposite, so pulses and pauses were swapped and no decoder knew a single code.
  Learning and sending with HAIR worked anyway and gives the same codes as before.
- **Radio codes go out on time.** Every pulse was timed on its own and a few
  microseconds too long, which added up over a long code. The pulses follow a
  schedule now, in which such small delays are made up for by the next pulse.
- **Long pauses in a radio code cannot reset the device any more.** The watchdog
  only got its turn between two repeats, but codes learned with the stock firmware
  can have pauses of more than a second in them, see
  [#10](https://github.com/seb5594/ESPHome-Broadlink-RM4-Remote-Firmware/issues/10).
  It gets it during the pauses now. One call sends for 20 s at most, repeats
  included.
- **`rf_set_frequency` and `rf_send_raw_at` tune to the frequency you asked
  for.** Their MHz arrive as a float, and the conversion to kHz cut the digits
  off instead of rounding them: 434.3 MHz became 434.299 MHz, and the module,
  which steps by 100 kHz there, went to 434.2 MHz. 433.05, 433.87 and 315.03 MHz
  ended up 10 kHz too low the same way. The `RF Transmitter` entity and
  `bl3361.send_raw` round now as well.
- After `bl3361.stop` the module goes back to idle once a code is sent. It was left
  in transmit mode.

### Changed

- **The noise of the radio hardly touches the heap any more.** The receiver has no
  squelch, and sorting its noise out took up to 7000 memory allocations a minute,
  day and night. Now it is about 40, both measured with simulated noise on a PC.
  What gets reported is the same as before.
- **Less in the log.** The radio announces `Listening on ...` at `INFO` only when the
  frequency changed, the return to receiving after every transmission is logged at
  `DEBUG`. Lost pulses are reported once a minute, not with every loop.
- `firmware_url`, `firmware_ref` and `firmware_refresh` are set in
  `common/base.yaml` now instead of `features/rf.yaml`, because the RM4 mini
  loads a component from GitHub too when it answers the Broadlink integration.
  Configs that set them keep working unchanged.
- The `code` of the `rf_received` and `rf_learn` events is built by one function
  of the component (`bl3361::format_code`) instead of two copies of the same
  lambda in `rf.yaml`. The text is the same as before.
- The host tests stop at every access outside of a buffer and at undefined
  behaviour, and the CI builds an RM4 Pro with every feature turned on.

### Tested

- The fixes for infrared and the radio were reproduced and checked on a PC, with the
  receiver of ESPHome and the decoders of Home Assistant, not on a device yet. If
  something behaves differently on yours, please open an
  [issue](https://github.com/seb5594/ESPHome-Broadlink-RM4-Remote-Firmware/issues).
- Home Assistant 2026.12 creates the entity for the `RF Receiver` (checked in the
  source of 2026.12.3).

## 1.6.0 - 2026-12-21

### Added

- **Temperature and humidity on the RM4 Pro** with the HTS2 cable, contributed and
  tested on a device by [Icaro0389](https://github.com/Icaro0389) in
  [#9](https://github.com/seb5594/ESPHome-Broadlink-RM4-Remote-Firmware/pull/9).
  Turn it on with `feature_hts2: hts2`, it needs ESPHome 2026.11.3 or newer. See
  [HTS2](docs/hts2.md).

### Documentation

- What owners of an RM4 Pro have confirmed on their devices in
  [#10](https://github.com/seb5594/ESPHome-Broadlink-RM4-Remote-Firmware/issues/10):
  the radio receives, it sends fixed codes to lights and motors, and codes learned
  with the stock firmware can be converted. A short test for `rf_learn` is
  described in
  [Using the radio](docs/rf-home-assistant.md#hardware-test-native-learning).

## 1.5.1 - 2026-12-20

### Fixed

- **The RM4 Pro no longer floods Home Assistant.** The receiver of the radio has
  no squelch and makes random pulses out of an empty band. Every piece of that
  long enough to pass the length check became a log line at `INFO`, an event and
  a report of the `RF Receiver` entity, many times a second, which slowed Home
  Assistant down until it froze. Now
  - a transmission is only reported after it arrived twice within a second
    (`confirm: 2`, `confirm_window: 1s`). Remotes repeat their code, noise never
    does. `confirm: 1` brings back the old behaviour,
  - at most four transmissions per second are reported (`max_rate: 4`, `0` turns
    the limit off), and the log says once a minute if something was dropped,
  - the `Received ... pulses` line is logged at `DEBUG`, so the default `INFO`
    level keeps it out of Home Assistant,
  - the signal strength is read every 30 s instead of every second. Every
    reading holds the main loop for a UART round trip, and every value went into
    the database of Home Assistant.

  See [Troubleshooting](docs/troubleshooting.md) for what to check in Home
  Assistant.

### Changed

- **The CI works out the ESPHome versions by itself.** It builds every device
  with the oldest ESPHome it supports (taken from the `min_version` of the
  project), the newest patch of the last four minor series and the newest
  pre-release, which may fail without failing the run. The list comes from PyPI at
  every run, and the workflow runs every Monday too, so a new ESPHome release is
  tested within a week. See [Releasing](docs/releasing.md).

## 1.5.0 - 2026-11-19

### Changed

- **The radio is two entities of Home Assistant's radio frequency platform now:**
  `RF Transmitter` (sends) and `RF Receiver` (reports what the radio hears).
  Release 1.4.0 had one entity that announced both capabilities. Home Assistant
  and the ESPHome documentation of `ir_rf_proxy` know an entity as a transmitter
  or a receiver, and in the code of Home Assistant 2026.12 an entity with both
  becomes a receiver only, so the transmitter would have gone. The platform takes
  `receiver: true` for the receiving one. If you extended the entity to name its
  frequency, extend `rf_receiver_entity` now (`rf_entity` is the transmitter).
  The ESPHome integration of Home Assistant 2026.11 creates the transmitter only,
  the receiver follows in 2026.12 according to the HAIR 1.2.0 release notes; this
  side has not been tried against that release yet.

### Documentation

- The opening guide for the RM4 Pro has photos, the positions of all three screws
  and the silkscreen names of the `WIFI DEBUG` pads now (T1 to T11), by
  [WStameris4](https://github.com/WStameris4), see pull request #7. The pads are
  flat, so the wires have to be soldered on.

### Fixed

- **The build works with ESPHome 2026.11.** `format_hex_pretty` was renamed there,
  the component has its own formatter for the log output now and does not depend
  on the name any more.
- The CI check for the receiver fix knows that ESPHome 2026.11 reads the interrupt
  pins of the RTL8720C natively. The wrapper of this repository stays for 2026.9
  and 2026.10, where it is still needed.

### Tested

- ESPHome 2026.9.0, 2026.10.0 and 2026.11.0 compile all devices.
- Home Assistant 2026.11.2 is the current release; its ESPHome integration sends
  through `RF Transmitter`.

## 1.4.0 - 2026-11-14

### Added

- **The radio is a receiver of Home Assistant's radio frequency platform too.**
  The `RF Transmitter` entity announces itself as transmitter and receiver, and
  passes every transmission the module receives on to the API as a receive event,
  the same ones that fire `on_receive` (one per transmission, repeats swallowed).
  Home Assistant creates a receiver entity from it, and with that HAIR lists
  `RF-RX` next to `RF-TX`, as soon as its ESPHome integration supports radio
  receivers. The ESPHome integration of Home Assistant 2026.11.1 does not yet: it
  only creates the transmitter. According to the release notes of HAIR 1.2.0 that
  comes with 2026.12. This side has not been tried against such a Home Assistant.
  The events `esphome.<name>_rf_received` stay as they are.
- `frequency:` on the `radio_frequency` platform, optional. It declares one fixed
  frequency instead of the tuning range of the module, which tells receivers like
  HAIR the carrier of the codes. The entity has the ID `rf_entity` now, so your
  config can extend it:
  `radio_frequency: [{id: !extend rf_entity, frequency: 434.3MHz}]`. See
  [Receiving through the platform](docs/rf-home-assistant.md#receiving-through-the-platform).
- Author and address of the project in `common/base.yaml`, as the substitutions
  `project_author` and `project_url` and as the comment of the device, which the
  ESPHome dashboard shows. Your own config can set another `esphome: comment`.

### Changed

- The documentation of HAIR is brought up to date: HAIR knows radio since its
  release 1.2.0 and sends through the `RF Transmitter` of the device.

## 1.3.0 - 2026-11-02

### Changed

- **One event per transmission**: `esphome.<name>_rf_received` used to carry
  whatever the frame buffer held, so one key press gave a dozen events of up to
  512 pulses, cut at random places, with long preambles in between. The device
  now cuts the signal at its pauses and reports each transmission once, without
  the preamble that was cut off and without the rest at the end that is no
  complete transmission. The same code again within `repeat_timeout` (default
  500 ms, restarted by every repeat, so a held key is one event) is taken as a
  repeat and not reported; `repeat_timeout: 0ms` reports every transmission.
  The event keeps its data. Learning is not affected.
- **Modular layout**: one file per Broadlink model in `devices/rm4/`, and the
  functions as features, one file each, which get their pins as substitutions
  from the model:
  - `features/ir.yaml` (was `common/ir-proxy.yaml`): `pin_ir_tx`, `pin_ir_rx`
  - `features/controls.yaml` (was `common/controls.yaml`): `pin_status_led`,
    `pin_button`
  - `features/rf.yaml` (was `devices/rm4/rf.yaml`): `pin_rf_data`
  - `features/none.yaml` stands in for an optional feature that is switched off
  - `common/rtl8720c.yaml` and `common/irq_read.c` (were in
    `platform/rtl8720c/`) next to `common/base.yaml`
  A model puts its pin map into the substitutions and lists the features. How a
  new model is added is in [Adding a model](docs/adding-a-model.md).
- **The radio is a feature of `pro.yaml`** that is on by default. `feature_rf:
  none` in the `substitutions:` of your config leaves it out for an
  infrared-only RM4 Pro, which then needs no ESPHome 2026.10 either (that
  requirement moved from `pro.yaml` into the radio feature).

### Removed

- `broadlink-rm4-mini.yaml` in the root of the repository (release 1.0.0): use
  `devices/rm4/mini.yaml`, as `rm4-mini.example.yaml` does.
- `devices/rm4/pro-ir.yaml` (new in 1.2.0): use `pro.yaml` with
  `feature_rf: none`.
- `devices/rm4-mini/rm4-mini.yaml` and `devices/rm4-pro/` (release 1.1.0): use
  `devices/rm4/mini.yaml` and `devices/rm4/pro.yaml`. The old `rm4-pro.yaml` was
  infrared only, so with it `feature_rf: none` is the same device; the old
  `rf.yaml` next to it is part of `pro.yaml` now and is not listed any more.
- `devices/rm4/rf.yaml`, `common/ir-proxy.yaml`, `common/controls.yaml`,
  `platform/rtl8720c/`: moved as listed above. If you built your own device file
  from them, point it at the new places.

### Fixed

- The frequency search no longer takes a short burst of noise for a transmitter.
  A candidate of the coarse pass is only used if it shows up again when the
  neighbourhood is read in finer steps, otherwise the search goes on. Before, a
  noise peak of the quiet band (322 MHz at 27 against an average of 20) ended the
  search, and the capture then waited 20 s on the wrong frequency. Hold the key
  for the whole search, as the log of `rf_learn` asks.

### Added

- The `repeat_timeout` option of the `bl3361` component.
- Host tests for the receive filter and for noise in the search.
- CI checks the RM4 Pro with the radio switched off as a remote package.
- A release workflow, see [Releasing](docs/releasing.md).

## 1.2.5 - 2026-11-02

### Fixed

- A `button:` entity of your own, such as one that sends a learned code, made the
  configuration invalid: the physical button of the package had the ID `button`,
  which is the name of an ESPHome integration. The ID is now `device_button`.
  (A config that referred to the ID `button` of the package has to use the new
  name.)

### Changed

- The CI configuration of the RM4 Pro contains a lock and a button that send
  codes, so this kind of addition is checked on every change.

## 1.2.4 - 2026-11-02

### Fixed

- **The cause of the cut-short replies**: the receive interrupt of the Arduino
  `Serial` class of the chip does not always run for the last byte of a reply.
  That byte stayed in the receive FIFO until the next reply arrived and showed up
  in front of it (the values `14`, `13`, `27` in front of the frames in the log
  were the signal strengths of the readings before). Every reply looked one byte
  short, the signal strength could not be read, and the frequency search and
  `rf_learn` failed. The module is not at fault, and it does not need a power
  cycle. The component now reads the UART of the chip by polling, through the
  SDK, and no longer depends on the interrupt.
- The attempt of 1.2.2 to bring the module back into step (a frame of zeros after
  a request without an answer) is gone again: the module never lost its framing.
  A request without an answer is sent once more, nothing else.

## 1.2.3 - 2026-11-02

### Fixed

- A module whose replies come without their last bytes (`No valid reply to
  command 0x600 ... 11 bytes arrived`, seen after a frequency search on a
  device) is understood again: a reply without payload counts as complete once
  its length field has arrived. Receiving and sending work in that state. The
  signal strength cannot be read then, because its value is the last byte. This
  state was caused by the serial link of the chip, see 1.2.4.
- A lost signal strength reading no longer holds the main loop for 300 ms every
  second. After a lost reading the sensor waits 30 s before it asks again.

## 1.2.2 - 2026-11-02

### Fixed

- The frequency search no longer ends because the module missed one answer. A
  reading that gets no answer is skipped, the tuning of a window is tried three
  times, and only five lost readings in a row end the search. The log now says
  where it stopped.
- A module that was left in the middle of a frame (a reset of the chip while it
  was writing to the UART) answered every later request with a broken frame. A
  request without an answer is now repeated once after the component has filled
  up such a frame, which lets the module find the start of the next one again.
  If it does not help, unplug the device for ten seconds: that resets the module.

### Added

- The log shows what reset the chip at start (`The chip was last reset by: ...`),
  to tell a crash from a watchdog or a power loss.
- [A car key as a lock](docs/rf-home-assistant.md#a-car-key-as-a-lock): a `lock`
  entity with lock, unlock and trunk (`open`) for a remote with a fixed code.

## 1.2.1 - 2026-11-02

### Fixed

- The dashboard reported `Platform not found: 'radio_frequency.bl3361'` after
  updating from 1.1.0 or an earlier 1.2.0 build. ESPHome keeps its copy of the
  radio component for `refresh: 1d`, and a package that is refreshed on every
  build did not reach that copy. The interval is now the substitution
  `firmware_refresh`; set it to `always` once to fetch the current component, see
  [Troubleshooting](docs/troubleshooting.md).

## 1.2.0 - 2026-11-02

The 433 MHz radio of the RM4 Pro works with a device for the first time: the
module answers and frames are received. The Pro now brings the radio along, the
device files moved, and a shared MAC address of two devices can be fixed.

### Added

- **The radio is part of the RM4 Pro**: `devices/rm4/pro.yaml` includes it, so
  there is no `rf.yaml` to add any more. `devices/rm4/pro-ir.yaml` is the
  infrared-only variant. The radio needs ESPHome 2026.10.0 or newer (the Mini and
  `pro-ir.yaml` stay at 2026.9.0).
- **Native `radio_frequency` entity** `RF Transmitter`: Home Assistant's own
  entity type for sub-GHz transmitters, through which other integrations send via
  the radio. It only sends. ESPHome marks the interface as experimental and it
  changed in 2026.10, which is why the radio needs that release.
- **Frequency entities**: `RF Frequency`, a choice (`315 MHz` and `433.92 MHz`
  by default, `options:` for your own, `Custom` for one that is not in the list)
  and `RF Custom Frequency`, a number for any value in MHz. The last frequency is
  kept over restarts.
- **Learning like the Broadlink app**: the actions `rf_learn`, `rf_find_frequency`
  and `rf_cancel`. The radio sweeps both bands while a key is held (the two
  500 kHz requests of the stock firmware, refined in 100 kHz and 10 kHz steps),
  tunes to what it found and captures a signal that repeats. The steps come as the
  event `esphome.<name>_rf_learn`.
- `rf_send_raw_at` sends on another frequency for one code, `frequency_mhz` is in
  the event `esphome.<name>_rf_received`, and `settle_time` and `sweep_margin` are
  options of `bl3361:`.
- [Using the radio in Home Assistant](docs/rf-home-assistant.md): a step-by-step
  guide with the learning automation, switches and buttons for learned codes,
  your own frequencies, a dashboard card, and what HAIR and the Broadlink
  integration can and cannot do for RF (HAIR is infrared only).
- The `mac_address` substitution. Some BL3357 modules have no MAC address in
  the chip, so the Wi-Fi driver gives every one of them `00:e0:4c:b7:23:00` and
  an RM4 Pro and an RM4C Mini on the same network ended up sharing MAC and IP
  address. With the real address in `mac_address` each device uses its own, see
  [the guide](docs/configuration.md#same-mac-address-on-several-devices).
  Confirmed on an RM4 Pro and an RM4C Mini.
- Host tests for the frequency search, the detection of repeated frames, the
  settle window and the time handling; CI builds every device and the paths of
  earlier releases.

### Changed

- **The device files moved** to `devices/rm4/`: `mini.yaml`, `pro.yaml`,
  `pro-ir.yaml` and `rf.yaml`. The old paths (`devices/rm4-mini/rm4-mini.yaml`,
  `devices/rm4-pro/rm4-pro.yaml`, `devices/rm4-pro/rf.yaml`) and the root file
  `broadlink-rm4-mini.yaml` still work and forward to the new files; the old
  `rm4-pro.yaml` stays infrared only, as it was. The example configs use the new
  paths.
- The packages build with a LibreTiny branch that fixes the MAC address
  handling (`platform/rtl8720c/rtl8720c.yaml`) instead of the latest release.
  This goes back to a release as soon as one contains the fix.
- When the module does not answer, the log says whether nothing or something
  that is no valid frame arrived, and shows the first bytes. `level: VERBOSE`
  also logs every frame sent.

### Fixed

- **The 433 MHz radio of the RM4 Pro never reached the module.** ESPHome's `uart`
  component cannot open UART0 of the RTL8720C on `PA14`/`PA13`: the chip can
  route that UART to two pairs of pins, so LibreTiny leaves the default pins
  undefined and the component fell back to a software serial that does not
  exist (`uart is marked FAILED: SoftwareSerial is not implemented for this
  chip`). The component `bl3361` now opens `Serial0` itself, with the pins and
  the format the stock firmware uses. `rf.yaml` no longer has a `uart:` section;
  a `uart:` of your own for the radio (and `uart_id` in `bl3361:`) has to go.
  The pins and the format are confirmed from the stock firmware dump, see
  [RF module protocol](docs/rf-protocol.md#the-uart-protocol).
- **Frames were cut in two at random places.** The interval between two edges
  sometimes came out negative and was read as 71 minutes, which ended the frame;
  it shows in the log as the marker `+1073741823`. Such an interval counts as 0
  now.
- **Noise right after tuning** produced a handful of frames and events.
  Everything in the first 1.5 s after tuning is dropped (`settle_time`).

## 1.1.0 - 2026-10-23

The repository grows from a single-device project into ESPHome Broadlink RM4,
with a second device and an experimental 433 MHz radio.

### Added

- **Broadlink RM4 Pro** (infrared). All pins are confirmed in the hardware
  profile of the stock firmware, which was read from a flash dump.
- **Experimental 433 MHz radio of the RM4 Pro**: the new external component
  `bl3361` and the optional package `rf.yaml`. It tunes the radio over its UART
  (305-340 MHz and 430-440 MHz), receives raw codes as Home Assistant events
  (`esphome.<name>_rf_received`) and sends them (`rf_send_raw`). Further
  actions: `rf_set_frequency` and `rf_scan`, plus a signal strength sensor.
  Written from the stock firmware, not confirmed on a device yet.
- Documentation: 433 MHz guide (testing without a device, detecting what is on
  the air, rules for transmitting), RF module protocol, a page per device, a
  device table and opening guides in the README.
- CI: host tests for the radio driver, a build of every device and the RF
  config, and a check that every device file works as a remote package.

### Changed

- The configuration is split into packages: `platform/rtl8720c` (chip
  specifics and the receiver fix), `common` (base, controls, IR proxy) and one
  folder per device under `devices`. They all live in the folder
  `esphome-broadlink-rm4-remote-firmware`; the example configs of the devices
  are in the repository root.
- The device file holds only the pin map and the identity, the shared layers
  read the pins from there.
- **Package users:** the RM4 Mini device file is now
  `esphome-broadlink-rm4-remote-firmware/devices/rm4-mini/rm4-mini.yaml`.
  Configs from 1.0.0 keep working: `broadlink-rm4-mini.yaml` in the root of the
  repository forwards to it. New configs should start from
  `rm4-mini.example.yaml`.
- The repository was renamed to `ESPHome-Broadlink-RM4-Remote-Firmware`. GitHub
  redirects the old name.

## 1.0.0 - 2026-10-14

First release.

- Broadlink RM4 Mini / RM4C Mini (board `RM4_MINI-MAIN-V4.0.1`, RTL8720CF) as
  a native Home Assistant IR proxy: IR emitter and IR receiver on the
  `infrared` platform via `ir_rf_proxy`, ready for HAIR and every other
  integration built on that platform.
- Transmitter on ESPHome's own `remote_transmitter` with hardware PWM carrier
  and non-blocking sending, no custom `ir_tx.h` any more.
- Receiver fix for the RTL8720C: `digitalRead()` is wrapped at link time so
  `remote_receiver` keeps its interrupt. Based on the LibreTiny patch from
  [phdindota/broadlink-rm4mini-esphome](https://github.com/phdindota/broadlink-rm4mini-esphome).
- Hardware config as an ESPHome package; a device needs only a few lines of
  YAML (see `example.yaml`).
- Status LED, physical button, fallback hotspot with captive portal.
- Guide for opening the case, UART wiring, stock firmware backup and flashing.
- CI: yamllint, config validation and a full build against ESPHome 2026.9.0
  and the current release, plus a check in the firmware binary that the
  receiver fix is active.

Requires ESPHome 2026.9.0 and Home Assistant 2026.6.0 or newer.

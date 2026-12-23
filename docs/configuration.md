# ESPHome configuration

Every device in this repository is built from the same small parts. A model
file holds the identity and the pin map of one Broadlink and lists the features
it has, everything else comes from the parts below it:

| Layer | File | Purpose |
|---|---|---|
| Your device | [`rm4-mini.example.yaml`](../rm4-mini.example.yaml), [`rm4-pro.example.yaml`](../rm4-pro.example.yaml) | Name, Wi-Fi, API key, hotspot password. Pulls in the model file straight from GitHub. |
| Model | [`devices/rm4/mini.yaml`](../esphome-broadlink-rm4-remote-firmware/devices/rm4/mini.yaml), [`pro.yaml`](../esphome-broadlink-rm4-remote-firmware/devices/rm4/pro.yaml) | One file per Broadlink model: identity, pin map and the list of features. Used as a package and never edited by you. |
| Feature `ir` | [`features/ir.yaml`](../esphome-broadlink-rm4-remote-firmware/features/ir.yaml) | IR receiver, IR transmitter and the Home Assistant `infrared` entities. |
| Feature `rf` (RM4 Pro, experimental) | [`features/rf.yaml`](../esphome-broadlink-rm4-remote-firmware/features/rf.yaml) | The [`bl3361` component](../esphome-broadlink-rm4-remote-firmware/components/bl3361), its entities, the native `radio_frequency` entity and the actions. `features/none.yaml` stands in for a feature that is switched off. |
| Feature `hts2` (RM4 Pro, experimental) | [`features/hts2.yaml`](../esphome-broadlink-rm4-remote-firmware/features/hts2.yaml) | Temperature and humidity of the HTS2 cable. Off by default. |
| Feature `broadlink` (experimental) | [`features/broadlink.yaml`](../esphome-broadlink-rm4-remote-firmware/features/broadlink.yaml) | Answers the Broadlink integration of Home Assistant like a stock RM4. Off by default. |
| Feature `controls` | [`features/controls.yaml`](../esphome-broadlink-rm4-remote-firmware/features/controls.yaml) | Status LED and physical button. |
| Base | [`common/base.yaml`](../esphome-broadlink-rm4-remote-firmware/common/base.yaml) | API, OTA, fallback hotspot, captive portal. |
| Chip | [`common/rtl8720c.yaml`](../esphome-broadlink-rm4-remote-firmware/common/rtl8720c.yaml) | Chip specifics: board, logger, the [receiver fix](#the-receiver-fix) and the [clock fix](#the-clock-fix). |

That keeps your own file at a few lines, and fixes in this repository reach
your device with the next build. `refresh: 1d` makes ESPHome check for a new
version once a day. If you want to stay on a fixed state, replace the `ref`
with a commit hash or tag.

The parts are plain ESPHome packages, so another Broadlink needs only a new
model file: pick the features that fit, set the pins. How that goes is in
[Adding a model](adding-a-model.md).

## Model file

```yaml
substitutions:
  name: broadlink-rm4-mini
  friendly_name: Broadlink RM4 Mini
  pin_ir_tx: PA4
  pin_ir_rx: PA18
  pin_status_led: PA7
  pin_button: PA19

packages:
  rtl8720c: !include ../../common/rtl8720c.yaml
  base: !include ../../common/base.yaml
  controls: !include ../../features/controls.yaml
  ir: !include ../../features/ir.yaml

esphome:
  name: ${name}
  friendly_name: ${friendly_name}
  project:
    name: seb5594.broadlink-rm4-mini
    version: ${project_version}
```

`name` becomes the hostname and the base of all entity IDs, `friendly_name` is
what Home Assistant shows. Your own config can override both. The `pin_*`
substitutions are how a model hands the pins to the features, they are the only
hardware knowledge the features need, and your config can override them too.
`project` shows up in the device info in Home Assistant, so you can see which
version of this config runs on the device.

A feature that is optional is chosen by a substitution that names its file. The
RM4 Pro does it for the radio: `feature_rf: rf` includes `features/rf.yaml`,
`feature_rf: none` includes `features/none.yaml`, which is empty.

## Optional HTS2 feature

On the verified RM4 Pro V2.1.6, `feature_hts2: hts2` enables the
[HTS2 cable driver](hts2.md). It defaults to `none`, is independent of the
RF feature, and adds temperature and humidity sensors.

## Optional Broadlink feature

`feature_broadlink: broadlink` lets every model answer the original Broadlink
integration of Home Assistant, next to ESPHome or instead of it. It defaults to
`none`. See [Using the Broadlink integration](broadlink-integration.md).

## Chip layer

### `esphome`

```yaml
esphome:
  min_version: 2026.9.0
  build_flags:
    - -Wl,--wrap=digitalRead
    - -Wl,--wrap=micros
  includes:
    - irq_read.c
    - micros.c
```

`min_version` stops the build on ESPHome releases older than 2026.9.0, the
ones whose transmitter crashes this chip. `build_flags` and `includes` add the
two fixes for receiving described below. The paths are resolved next to the
package file, so this also works when the package comes straight from GitHub.

### The receiver fix

Without help, the IR receiver on the RTL8720C stays silent. ESPHome's
`remote_receiver` attaches an interrupt to the receiver pin and reads the pin
level inside that interrupt with `digitalRead()`. LibreTiny, however, removes
the plain GPIO mode of a pin as soon as an interrupt is attached, because the
RTL8720C can't use both at once. The next `digitalRead()` call sets the pin up
as a GPIO input again and frees the interrupt on the way, so the receiver sees
the first edge of a code and then nothing at all.

[`irq_read.c`](../esphome-broadlink-rm4-remote-firmware/common/irq_read.c) fixes that
without touching LibreTiny:

- The linker option `-Wl,--wrap=digitalRead` sends every `digitalRead()` call
  of the firmware to `__wrap_digitalRead()` from that file.
- For a pin with an active interrupt, the wrapper reads the level through the
  interrupt object (`gpio_irq_read()`), which leaves the interrupt alone.
- Every other pin, like the button, goes to LibreTiny's original
  `digitalRead()` unchanged.

The idea comes from phdindota, who found the cause and fixed it with a patch
script for LibreTiny's source. That script edits the LibreTiny copy in the
shared PlatformIO folder, so it affects every LibreTiny build on the machine
and needs an absolute path in the ESPHome dashboard. The linker wrap keeps the
fix inside this firmware and works from a GitHub package. The CI of this
repository compiles the firmware and checks in the binary that the receiver
path really calls the wrapper.

ESPHome 2026.11 and newer read such a pin the right way themselves. The wrapper
is for the releases before and does no harm on the newer ones.

### The clock fix

The receivers take the time of every edge with `micros()`, inside the interrupt
of the pin. LibreTiny puts that time together from the count of milliseconds and
a timer that runs within the millisecond. The count is kept by the interrupt with
the lowest priority, which has to wait while an edge is handled. An edge right at
the end of a millisecond therefore reads the timer of the new one with the count
of the old one, and is 1000 µs too early.

For `remote_receiver` a single step back is enough to miss the end of a code. It
then hands out its whole buffer again and again until the next signal arrives:
the log fills up with `Buffer overflow`, and Home Assistant with codes nobody
sent. Long codes, like those of air conditioners, are hit most often because they
have the most edges. The radio of the RM4 Pro only gets a damaged pulse out of it.

[`micros.c`](../esphome-broadlink-rm4-remote-firmware/common/micros.c) replaces
`micros()` the same way as above (`-Wl,--wrap=micros`) with the microsecond timer
of the chip, which runs on its own and needs no interrupt. ESPHome does the same
since 2026.12, and its version is used there.

### `rtl87xx`

```yaml
rtl87xx:
  board: generic-rtl8720cf-2mb-992k
  family: rtl8720c
  framework:
    version: 1.14.0
    source: https://github.com/seb5594/libretiny.git#feat/rtl87xx-real-mac
```

The RTL8720CF runs ESPHome through LibreTiny. The board
`generic-rtl8720cf-2mb-992k` matches the 2 MB flash layout of the BL3357-P
module. `family` is implied by the board; it stays in the file because
ESPHome then refuses a wrong board instead of building something that does
not boot. The framework is LibreTiny 1.14.0 with one addition, the
[real MAC address](#same-mac-address-on-several-devices) of the device. It comes
from a fork until a release of LibreTiny contains it.

### `logger`

```yaml
logger:
  level: INFO
  baud_rate: 0
```

`INFO` keeps the logs short and saves CPU time. `baud_rate: 0` switches off the
hardware UART: logging over it interferes with the receiver interrupts on this
chip. The logs are still available over Wi-Fi in the ESPHome dashboard. For
debugging received codes, set `level: DEBUG` and enable `dump: raw` in the
receiver.

## Base layer

```yaml
api:

ota:
  - platform: esphome
    id: ota_esphome

wifi:
  ap:

captive_portal:
```

The native API connects the device to Home Assistant. The layer leaves keys
and passwords to your own config. The example files add an API encryption key
and switch on OTA encryption, which reuses that key (new in ESPHome 2026.9 and
cheaper on flash than a separate OTA password). The OTA entry has an ID, so your
config extends it with `!extend ota_esphome` instead of creating a second one.

If the device can't reach your Wi-Fi, it opens a fallback hotspot named after
the device. Connect to it and the captive portal lets you enter new Wi-Fi
credentials, so a new router never means opening the case again. Give the
hotspot a password (`fallback_ap_password` in the example), because the portal
also accepts firmware uploads.

## Controls feature

```yaml
status_led:
  pin:
    number: ${pin_status_led}
    inverted: true

binary_sensor:
  - platform: gpio
    id: device_button
    name: Button
    pin:
      number: ${pin_button}
      inverted: true
      mode: INPUT_PULLUP
```

The LED shows the ESPHome status: it blinks while something is wrong (no
Wi-Fi, no API connection) and stays off when everything is fine. The physical
button becomes a binary sensor in Home Assistant and can trigger any
automation.

## IR feature

### `remote_receiver`

```yaml
remote_receiver:
  - id: ir_rx
    pin:
      number: ${pin_ir_rx}
      inverted: true
    filter: 200us
    idle: ${ir_receiver_idle}
```

- `inverted: true` because the receiver pulls the line low while it sees a pulse.
  Without it pulses and pauses are swapped, and the decoders of ESPHome and
  Home Assistant do not recognize a single code.
- `filter: 200us` drops pulses shorter than 200 µs. Ambient light (sun, some
  lamps) causes such short flashes; without the filter they end up as garbage
  codes.
- `idle` is the silence that ends a code. 25 ms separates the presses of TV and
  audio remotes cleanly. Air conditioners send one press as several frames
  with gaps of up to about 35 ms; if such codes arrive split into pieces, set
  `ir_receiver_idle: 80ms` in your own config (HAIR uses the same value).
- `buffer_size` is not set on purpose. ESPHome's default holds 1000 pulses,
  enough for the longest air conditioner codes. A fixed value would mean
  different things depending on the ESPHome version: from ESPHome 2026.10 on
  it counts bytes, 4 per pulse; before that it counted pulses. The
  `buffer_size: 2048` found in older configs therefore shrinks from 2048 to 512
  pulses on new releases.
- `dump: raw` (commented out) prints every received code to the log.

### `remote_transmitter`

```yaml
remote_transmitter:
  - id: ir_tx
    pin: ${pin_ir_tx}
    carrier_duty_percent: 50%
    non_blocking: true
```

The transmitter modulates its output with a 38 kHz carrier at 50 % duty, the
usual value for IR. Since ESPHome 2026.9 the carrier comes from a PWM
peripheral and the timing from a hardware timer. `non_blocking: true` lets the
transmission run in the background, so the API, Wi-Fi and the receiver stay
responsive even while a long air conditioner code goes out.

### `infrared`

```yaml
infrared:
  - platform: ir_rf_proxy
    id: ir_proxy_tx
    name: IR Emitter
    remote_transmitter_id: ir_tx

  - platform: ir_rf_proxy
    id: ir_proxy_rx
    name: IR Receiver
    remote_receiver_id: ir_rx
    receiver_frequency: 38kHz
```

This is what makes the device an IR proxy. Each entry becomes one entity on
Home Assistant's native `infrared` platform: the emitter sends raw timings that
Home Assistant (or an integration such as HAIR) hands over, the receiver passes
every captured code to Home Assistant. Codes are never compiled into the
firmware, so learning new devices needs no reflash. `receiver_frequency` does
not change the hardware, it only tells Home Assistant that the receiver
demodulates 38 kHz signals.

## Radio feature (RM4 Pro, experimental)

[`features/rf.yaml`](../esphome-broadlink-rm4-remote-firmware/features/rf.yaml)
is part of [`pro.yaml`](../esphome-broadlink-rm4-remote-firmware/devices/rm4/pro.yaml),
so the radio needs no line in your own config. It needs ESPHome 2026.10 or
newer. An RM4 Pro that should stay infrared only, or runs an older ESPHome, puts
`feature_rf: none` into the `substitutions:` of its config.

What the package puts into the device:

```yaml
bl3361:                    # external component of this repository
  data_pin: PA20
  frequency: 433.92MHz     # only the very first start, see below
  frequency_select:        # RF Frequency: a choice
  frequency_number:        # RF Custom Frequency: any value in MHz
radio_frequency:           # the native entities, one per direction
  - platform: bl3361       # RF Transmitter: other integrations send through it
  - platform: bl3361       # RF Receiver: reports what the radio hears
    receiver: true
```

There is no `uart:` section: the component opens UART0 itself (TX `PA14`, RX
`PA13`, 115200 baud, even parity). ESPHome's `uart` component cannot do that on
the RTL8720C, see [RF module protocol](rf-protocol.md#how-the-radio-is-wired).

The component loads from this repository through `external_components`, with
`firmware_ref` choosing the branch or tag. Keep it equal to the `ref` of your
package. Adjust it from your own config, for example your frequencies:

```yaml
bl3361:
  frequency_select:
    options: [315MHz, 433.92MHz, 433.42MHz]
```

How much of what the radio hears reaches Home Assistant is set by these
options; the defaults keep noise and busy neighbours out:

```yaml
bl3361:
  # Report a transmission only after it arrived twice within confirm_window.
  # Remotes repeat their code, noise of the receiver never does. 1 reports
  # every transmission at the first sight, as releases up to 1.5.0 did.
  confirm: 2
  confirm_window: 1s
  # Never more than this many reported transmissions per second, 0 = no limit.
  max_rate: 4
  # The same code again within this time is a held key, not a new press.
  repeat_timeout: 500ms
  rssi:
    name: RF Signal Strength
    update_interval: 30s
```

The component has more options (`filter`, `idle`, `min_pulses`, `settle_time`,
`sweep_margin`, `log_frames`, `on_receive`, `on_learn`) and actions
(`bl3361.send_raw`, `bl3361.set_frequency`, `bl3361.scan`,
`bl3361.find_frequency`, `bl3361.learn`, `bl3361.cancel`, `bl3361.start_receive`,
`bl3361.stop`), all described in the [433 MHz guide](433mhz.md) and, for
Home Assistant, in [Using the radio in Home Assistant](rf-home-assistant.md). How
the radio module works is written down in [RF module protocol](rf-protocol.md).

## Same MAC address on several devices

Some of the Wi-Fi modules (BL3357) have no MAC address stored in the chip. The
driver then uses its built-in `00:e0:4c:b7:23:00` for every unit, and two
devices on one network end up with the same MAC and the same IP address. Check
the MAC of your device in the router or in the ESPHome log.

Give such a device its real address, which is printed on its label and shown in
the Broadlink app, with the substitution `mac_address` (twelve hex digits):

```yaml
substitutions:
  mac_address: "ec0bae9e21c1"
```

The address is only held in RAM, nothing is written to the chip, and removing
the line undoes it. The router sees the new address after the next reboot, so
expect a new DHCP lease.

The packages use a LibreTiny build that has this fix, see `framework` in
`common/rtl8720c.yaml`. If the stock firmware is still on the
device, you do not even need the line: LibreTiny reads the address from the
sector the stock firmware keeps it in. Flashing a full image over the stock
firmware erases that sector, so keep the backup of the stock firmware. The real
address is in it, the six bytes at offset `0x4008` (the sector at `0x4000`
starts with the text `CALD`).

Do not set a MAC address through `on_boot` and `WiFi.setMacAddress()` or
`wifi_set_mac_address()` in a lambda. In current LibreTiny releases those write
the address permanently into the chip's eFuse, with the wrong format on top.

## Customizing

Everything in the package can be changed from your own config:

```yaml
substitutions:
  name: rm4-living-room
  friendly_name: RM4 Living Room
  ir_receiver_idle: 80ms        # long air conditioner codes

packages:
  broadlink_rm4_mini:
    url: https://github.com/seb5594/ESPHome-Broadlink-RM4-Remote-Firmware
    ref: main
    files: [esphome-broadlink-rm4-remote-firmware/devices/rm4/mini.yaml]

# Add components ...
sensor:
  - platform: wifi_signal
    name: Wi-Fi signal
    update_interval: 60s

# ... or change existing ones by their ID
binary_sensor:
  - id: !extend device_button
    on_press:
      - logger.log: "Button pressed"
```

`!extend <id>` changes an item of the package, `!remove <id>` drops it.

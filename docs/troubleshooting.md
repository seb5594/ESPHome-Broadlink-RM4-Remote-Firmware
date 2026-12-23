# Troubleshooting

**ltchiptool can't connect**
TX and RX swapped is the most common cause. Then check that the boot pin is
bridged to `3.3V` *before* the RM4 is powered (`IOA0` on the RM4 Mini, see the
device README for other models), that `IOA13` is not pulled to GND and that
the adapter really uses 3.3 V levels.

**The build stops with a `min_version` error**
Your ESPHome is older than 2026.9.0. Update the ESPHome app or
`pip install -U esphome`.

**The device crashes or reboots when sending**
Same cause: firmware built with an ESPHome release before 2026.9.0. Rebuild
with a current version.

**Nothing arrives at the receiver**
Make sure your config still pulls in the whole package, the
[receiver fix](configuration.md#the-receiver-fix) comes with it. Then set `level: DEBUG` in
`logger` and uncomment `dump: raw`, and watch the log while pressing buttons
from about one metre away. If it stays silent, open an issue with the log.

**The log is full of `Buffer overflow`, Home Assistant gets codes nobody sent**
Update to 2.0.0 or newer. Up to 1.6.0 a received infrared code could set this
off, air conditioner remotes most easily: the clock of the receiver stepped back
by a millisecond in the middle of the code, and the receiver then reported its
whole buffer again and again until the next signal arrived. That is enough to
keep Home Assistant busy. The details are in [The clock fix](configuration.md#the-clock-fix).
A single `Buffer overflow` is something else: a code that is longer than the
buffer, or two remotes at the same time.

**Air conditioner codes arrive in pieces**
Raise `ir_receiver_idle` to `80ms`.

**The device doesn't show up after flashing**
It opens a hotspot named after the device when it can't connect. Check the
Wi-Fi credentials in your secrets; only 2.4 GHz networks work.

**Two devices have the same MAC and IP address**
If the router shows `00:e0:4c:b7:23:00` for both, their Wi-Fi modules have no
address of their own and the driver gives every unit the same one. Add the
real address of each device, see
[Same MAC address on several devices](configuration.md#same-mac-address-on-several-devices).

**`Platform not found: 'radio_frequency.bl3361'` (RM4 Pro)**
ESPHome still has the radio component of an older release in its cache and
keeps it for a day (`refresh: 1d`), also when the package itself is refreshed on
every build. Add this to the `substitutions:` of your config, build once and
remove it again if you like:

```yaml
substitutions:
  firmware_refresh: always
```

Alternatively delete the folder `.esphome/external_components` in your ESPHome
config directory.

**The 433 MHz radio does not answer (RM4 Pro)**
The log says `No reply to command 0x60E` or `The RF module does not answer on
the UART`. The line before or after tells which case it is:
`nothing arrived on the UART` means the module said nothing at all, and
`N bytes arrived on the UART` followed by bytes means it answered, but not in a
frame the component understands. Please open an
[issue](https://github.com/seb5594/ESPHome-Broadlink-RM4-Remote-Firmware/issues)
with the log, set `level: VERBOSE` in `logger` to also see every frame that is
sent. The UART pins (`PA14`/`PA13`) are not configurable: they are the ones the
stock firmware uses.

A line `uart is marked FAILED: SoftwareSerial is not implemented for this chip`
comes from an older version of `rf.yaml` that still declared a `uart:` section.
Update the package and remove that section from your own config.

**The module answers, but the log says `No valid reply ... N bytes arrived`**
with a frame such as `A5.A5.5A.5A.B4.C0.01.06.00.00` that is one or two bytes
short, sometimes with an extra byte in front. This is how releases before 1.2.4
lost the last byte of a reply (the interrupt of the serial class of the chip does
not always run for it); the signal strength and with it `rf_learn` and
`rf_find_frequency` failed. Update to 1.2.4 or newer. If the warnings still
appear, open an
[issue](https://github.com/seb5594/ESPHome-Broadlink-RM4-Remote-Firmware/issues)
with the log, and set `level: VERBOSE` in `logger` to see every frame.

**Home Assistant gets slow or freezes, the log is full of the RM4 Pro**
The receiver of the radio has no squelch: without a signal it turns the empty
band into random pulses, and a weather station or a neighbour's sensor adds real
ones. Up to release 1.5.0 every piece of that became a log line at `INFO`, an
`esphome.<name>_rf_received` event and a report of the `RF Receiver` entity, and
the signal strength was read and stored every second. Home Assistant writes all of
it into its database, and with the receiver entity of Home Assistant 2026.12 it
also lands in every integration that listens to receivers.

Update to a release after 1.5.0: a transmission is only reported once it arrived
twice (`confirm`), at most four per second (`max_rate`), the received codes are
logged at `DEBUG` and the signal strength every 30 s. The log tells you once a
minute if the limit had to drop anything. Then check these in Home Assistant:

- **Settings → Devices & services → ESPHome → the device → Configure:** switch
  off *Subscribe to logs from the device* unless you are debugging. With it on,
  every log line of the device is copied into the log of Home Assistant.
- Keep the events out of the database if you do not need their history:

  ```yaml
  recorder:
    exclude:
      event_types:
        - esphome.broadlink-rm4-pro_rf_received
  ```

- If you do not use the radio at all, build with `feature_rf: none`.

**`... pulses were lost in the last minute, the main loop was busy for too long` (RM4 Pro)**
The radio puts its pulses into a buffer for about 1000 of them, and the main loop
has to empty it before the noise of the receiver has filled it, which takes a
fraction of a second. Once in a while a loss is harmless, for example during an
update over the air. If the line shows up every minute, something in your config
holds the loop up; ESPHome names it in the log with
`... took a long time for an operation`.

**`Refusing to send for ... s` (RM4 Pro)**
A single call sends for 20 s at most, repeats and pauses included, because the
device does nothing else meanwhile. Lower `repeat`, or split the code into
several calls.

**`rf_learn` or `rf_find_frequency` finds no transmitter**
Hold the key of the remote about 10 cm from the device for the whole sweep,
which takes a few seconds per pass. Check the log (`level: DEBUG`): every pass
prints its strongest channel and the average. If the strongest channel is only
one or two above the average although the remote is right there, lower
`sweep_margin` in the `bl3361:` section (default 3). A remote that sends only
once per press, with long pauses, is easier to find with `rf_scan` and
`rf_set_frequency`.

**`rf_learn` finds the frequency but no code**
The code has to be seen twice. Press the key briefly, a few times in a row,
once the notification asks for it. A remote that sends a different code every
time (rolling code) never repeats and cannot be learned. A code that is received
but not matched has a different number of pulses or timings each time: look at
the `Received ... pulses` lines.

**The radio answers, but nothing is received**
Test against a known good signal source first, see
[Testing 433 MHz](433mhz.md#testing-without-owning-a-433-mhz-device). The
`rf_scan` action shows whether the radio hears anything at all. If it does but
no code arrives, try `inverted: true` on the `data_pin`.

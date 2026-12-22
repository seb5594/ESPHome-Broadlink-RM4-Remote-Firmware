# Using the Broadlink integration of Home Assistant

The firmware can answer the original
[Broadlink integration](https://www.home-assistant.io/integrations/broadlink/)
of Home Assistant the way the stock firmware does. The device then shows up
there as an RM4 Pro (built with the radio) or an RM4 mini (infrared only), and
everything you built around a Broadlink keeps working after the flash:

- codes you learned before, in `remote.send_command`, scripts and automations,
- `remote.learn_command` for infrared and, on the RM4 Pro, 433 and 315 MHz codes,
  with the same notifications as before,
- the infrared and radio frequency entities the integration creates for an RM4,
- tools built on the integration, and the `broadlink` Python library on your PC.

The ESPHome integration keeps working next to it. Use both, or the Broadlink
integration only and ESPHome just for updates. (Without a connection to the
ESPHome integration a device normally restarts every 15 minutes; with this
feature it does not.)

This is new and has been tested against the library of the integration
(`broadlink-async`), not yet on a device. Please report how it goes in an
[issue](https://github.com/seb5594/ESPHome-Broadlink-RM4-Remote-Firmware/issues).

## Turning it on

Add one line to the substitutions of your device config and install it:

```yaml
substitutions:
  feature_broadlink: broadlink
```

Then, in Home Assistant, **Settings → Devices & services → Add integration →
Broadlink**, and enter the IP address of the device. The name it suggests is
the `friendly_name` of your config.

Home Assistant also finds the device by itself when the router sees the real
MAC address of the RM4: Broadlink addresses start with `EC:0B:AE` or one of the
other prefixes of the integration. If your router shows `00:e0:4c:b7:23:00`
for the device, set `mac_address` as described in
[Configuration](configuration.md); the integration identifies a device by its
MAC address, so a wrong one also confuses it.

## Coming from the stock firmware

The integration remembers a device, and the codes `remote.learn_command`
stored for it, by its MAC address. With the real MAC address set, the flashed
device is the same device to Home Assistant: if the old config entry is still
there, it comes back online with its entities, and the learned codes are found
again even if you remove the entry and add the device anew.

The config entry also keeps the model the device had. If your Broadlink was not
an RM4 pro (0x6026) or RM4 mini (0x610E), set `product_id` to its old one (the
integration shows it in the device info, the library lists all of them in
`SUPPORTED_TYPES`), see Options below.

## What happens on the device

| The integration asks | The device does |
|---|---|
| send a code | infrared at 38 kHz through the IR LEDs; radio through the BL3361 on the frequency the code names, or for older codes without one the frequency the radio is set to (433.92 or 315 MHz when it is on the other band) |
| learn infrared | takes the next code the IR receiver hears |
| search a frequency | runs the same search as `rf_find_frequency`, hold the key of the remote |
| learn radio | tunes to the frequency and waits up to 30 s for a code that comes twice, like `rf_learn` |
| temperature and humidity | the values of the [HTS2 cable](hts2.md) with `feature_hts2: hts2`, or of sensors you name under [Options](#options); otherwise 0, which tells the integration that there is no cable |

A learned radio code holds the transmission up to six times, as receivers often
want to see it more than once. A long one is held fewer times, so that the code
fits into one network packet. The `esphome.<name>_rf_learn` events fire while the
integration learns, so a dashboard card for the radio follows along.

## Things to know

- The device answers on UDP port 80. Discovery uses broadcasts, which do not
  pass between VLANs; enter the IP address then.
- The Broadlink protocol is as safe as it is on the stock firmware: its first
  key is the same on every device, so anyone in your network who can reach the
  device can send codes with it. Leave the feature off if that matters to you.
- Name and lock state set through the app or the integration last until the
  next restart.
- A radio code occupies the device until it is out, for 20 s at most. Infrared
  goes out in the background.
- The firmware version shown by the integration is the version of this project:
  2.0.0 shows as 20000.

## Options

The feature file sets the component up; extend it in your config if needed:

```yaml
broadlink_compat:
  # The name the integration suggests during setup.
  name: Living room
  # Answer as another model of the RM4 family, see SUPPORTED_TYPES of
  # broadlink-async. The default follows the hardware: 0x6026 (RM4 pro) with
  # the radio, 0x610E (RM4 mini) without.
  product_id: 0x520D
  # Feed the sensors of the integration from sensors of your own. The values of
  # the HTS2 cable are taken without this.
  temperature_sensor: my_temperature
  humidity_sensor: my_humidity
```

## How it is tested

The protocol is written without any dependency on ESPHome
(`components/broadlink_compat/lan_server.h` and the headers next to it). The CI
runs it on a PC with a pretend remote behind it and lets `broadlink-async`, the
library of the integration, talk to it as it would to a real RM4 Pro:
discovery, the handshake, firmware version, sensors, sending infrared and radio
codes, learning both, codes that take longer than the library waits for an answer,
and a new session after the device forgot the old one. Damaged and cut off packets
are thrown at it as well, under a memory checker. The firmware is built with the
feature for the RM4 mini and the RM4 Pro.

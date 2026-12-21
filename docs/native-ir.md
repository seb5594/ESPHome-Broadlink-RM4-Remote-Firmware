# Experimental Native IR receiver

Native IR is an optional capture engine for the Realtek
RTL8720C family. The standard ESPHome receiver remains the
default.

## Supported hardware

Hardware testing has been performed on:

- Broadlink RM4 Pro V2.1.6
- RTL8720CF / BL3357-P
- ESPHome 2026.11.3
- LibreTiny 1.14.0
- SHTC3 HTS2 cable

Other board revisions have not been hardware validated.

## Enable Native IR

Add this substitution to the device configuration:

```yaml
substitutions:
  feature_native_ir: native_ir
```

To enable the optional diagnostic sensors:

```yaml
substitutions:
  feature_native_ir: native_ir
  feature_native_ir_diagnostics: native_ir_diagnostics
```

Native IR can also be used together with the optional HTS2
feature. Both features remain independently configurable.

To restore the standard receiver, set `feature_native_ir`
to `none` or remove the substitution.

## Design

- Dedicated capture state machine.
- Bounded capture buffer and RAW payload size.
- Automatic recovery following buffer overflow.
- Discard incomplete captures until the signal becomes idle.
- Dispatch protection.
- RX suspension during IR transmission.
- Optional diagnostic counters and manual RX control.
- Existing IR transmitter, RF and HTS2 implementations retained.

## Hardware validation

Tests performed on upstream commit `23d0b37` (version 1.6.0),
using ESPHome 2026.11.3.

| Test | Result |
| --- | --- |
| Standard receiver, 4800-byte buffer | 8 overflow warnings |
| Native IR stress test | 2 overflows, both recovered |
| Native IR completed frame dispatch | 63 of 63 |
| Native IR with HTS2 enabled | 27 completed frames dispatched |
| IR transmission | 4 requests, 4 completion callbacks |
| Unsupported ESP32 platform | Correctly rejected |
| Differential capture tests | 200,000 steps passed |

The stock warning count and Native IR internal overflow
counter are not directly equivalent. These results are
preliminary and do not establish a normalized loss rate.

HTS2 temperature and humidity updates continued normally
during the combined hardware test.

## Limitations

Native IR remains experimental.

Overflow recovery does not guarantee that the affected
IR command will be captured successfully.

Long-duration testing, additional hardware revisions and
broader remote-control compatibility testing are required.

No claim is made that Native IR prevents every Home
Assistant performance issue.

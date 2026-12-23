# Adding a model

The firmware is built from small parts, so another Broadlink is mostly a new file
that says which parts it has and where its pins are. This page shows how the
parts fit together and what to do for a new model.

- [How the parts fit](#how-the-parts-fit)
- [The pins a feature needs](#the-pins-a-feature-needs)
- [A new model in six steps](#a-new-model-in-six-steps)
- [A feature a model may leave out](#a-feature-a-model-may-leave-out)
- [A new feature or another chip](#a-new-feature-or-another-chip)

## How the parts fit

```text
esphome-broadlink-rm4-remote-firmware/
  devices/rm4/mini.yaml       a model: identity, pin map, list of features
  devices/rm4/pro.yaml
  features/ir.yaml            a feature: one function, with the YAML it needs
  features/rf.yaml
  features/hts2.yaml
  features/broadlink.yaml
  features/controls.yaml
  features/none.yaml          stands in for a feature that is switched off
  common/base.yaml            what every device has: API, OTA, hotspot
  common/rtl8720c.yaml        what every device with this chip has
  components/bl3361/          code that ESPHome does not bring: the radio,
  components/hts2/            the HTS2 cable,
  components/broadlink_compat/  the Broadlink protocol
```

A **model file** is the only place that knows about one piece of hardware. It
sets the pins as substitutions and includes the parts. A **feature** knows
nothing about a model: it reads its pins from the substitutions and works on any
hardware that has the function. ESPHome merges all of it into one configuration,
the user's own file on top.

## The pins a feature needs

Every feature file names the substitutions it expects in its first lines.

| Feature | Substitutions | Notes |
|---|---|---|
| `ir.yaml` | `pin_ir_tx`, `pin_ir_rx` | `ir_receiver_idle` is optional (25 ms). |
| `controls.yaml` | `pin_status_led`, `pin_button` | LED and button are active low. |
| `rf.yaml` | `pin_rf_data`, `name` | Needs the BL3361 module; the UART to it is fixed. |
| `hts2.yaml` | `pin_hts2_sda`, `pin_hts2_scl` | Only for a board whose pins are confirmed with the cable. |
| `broadlink.yaml` | `friendly_name` | No pins. It finds the infrared part, the radio and the HTS2 cable by itself. |

A pin that a feature needs and the model leaves out shows up as a warning that
`${pin_ir_tx}` could not be resolved because `pin_ir_tx` is undefined, followed by
the failed validation; the message names the pin and the feature file.

## A new model in six steps

1. **Copy** [`devices/rm4/mini.yaml`](../esphome-broadlink-rm4-remote-firmware/devices/rm4/mini.yaml)
   to a new file in `devices/<family>/`, for example `devices/rm4/<model>.yaml`.
2. **Set the identity**: `name`, `friendly_name` and `esphome.project.name`
   (`seb5594.broadlink-<model>`).
3. **Set the pins**. Take them from a boot log of the stock firmware or from a
   flash dump, and write down where they came from in the header of the file, as
   [`pro.yaml`](../esphome-broadlink-rm4-remote-firmware/devices/rm4/pro.yaml) does.
4. **List the features** the model has under `packages:`. A model without an
   infrared receiver leaves out `ir`, a model without a button leaves out
   `controls`, and so on. If the chip is another one, the line with
   `rtl8720c.yaml` points at the file of that chip (see below).
5. **Add an example config** like [`rm4-mini.example.yaml`](../rm4-mini.example.yaml)
   for the users, with the path of the new model file.
6. **Add it to the CI**: a config `.github/tests/ci-<model>.yaml` like
   [`ci-rm4-mini.yaml`](../.github/tests/ci-rm4-mini.yaml), and a line for it in
   the `configurations` of the `versions` job and in the `remote-package` matrix of
   [`validate.yml`](../.github/workflows/validate.yml). Then a page in
   `docs/devices/` and a row in the table of the [README](../README.md).

## A feature a model may leave out

A feature that not every owner of a model wants is chosen by a substitution that
names its file. [`pro.yaml`](../esphome-broadlink-rm4-remote-firmware/devices/rm4/pro.yaml)
does it for the radio:

```yaml
substitutions:
  feature_rf: rf

packages:
  rf: !include ../../features/${feature_rf}.yaml
```

`feature_rf: none` in the user's config includes
[`features/none.yaml`](../esphome-broadlink-rm4-remote-firmware/features/none.yaml),
which is empty and serves every optional feature. Constraints that only the feature has, such as the ESPHome
version of the radio, live in the feature file, so leaving it out leaves them out.

## A new feature or another chip

- **A new feature** is one YAML file in `features/`, named after the function. Write the
  substitutions it expects at the top, give everything that is not a pin a default
  under `substitutions:`, and keep model knowledge out of it. If it needs code
  ESPHome does not have, put an external component in `components/`, with host
  tests like the ones of `bl3361` for the parts that do not need the hardware.
- **Another chip** gets its own file next to
  [`common/rtl8720c.yaml`](../esphome-broadlink-rm4-remote-firmware/common/rtl8720c.yaml)
  with the board, the framework and the logger settings (and the files it
  includes, as `irq_read.c` and `micros.c` of the RTL8720C); the model includes
  that instead. The features stay as they are as long as ESPHome offers the same
  platforms on that chip.

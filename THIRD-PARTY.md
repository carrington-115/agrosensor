<!-- SPDX-License-Identifier: CC-BY-4.0 -->

# Third-Party Licences

Dependencies linked into the AgroSensor firmware. Versions and licences below were
**verified against the resolved packages** in `.pio/libdeps/nodemcuv2/`, not taken
from memory.

| Package | Version | Licence | How it arrives |
|---|---|---|---|
| [EspSoftwareSerial](https://github.com/plerup/espsoftwareserial) | 8.2.0 | **LGPL-2.1+** | direct (`lib_deps`) |
| [ghostl](https://github.com/dok-net/ghostl) | 1.0.1 | **LGPL-2.1+** | **transitive**, via EspSoftwareSerial |
| [WiFiManager](https://github.com/tzapu/WiFiManager) | 2.0.17 | MIT | direct (`lib_deps`) |
| ESP8266 Arduino core | framework | LGPL-2.1 (core), mixed | `framework = arduino` |
| Unity | test only | MIT | PlatformIO test runner |

`ArduinoJson` was **removed** rather than used: `lib/Telemetry` builds the
fixed-shape payload with `snprintf`. That drops a dependency, a licence to track,
and per-publish heap churn on a chip where heap is the scarcest resource.

---

## ⚠ The LGPL question — resolve before distributing binaries

`EspSoftwareSerial` is **LGPL-2.1+**, and it pulls in `ghostl`, which is also
LGPL-2.1+. Both are statically linked into `firmware.bin`.

This is not a licence *conflict* — LGPL-2.1 and MIT combine fine, and MIT imposes
nothing that LGPL forbids. But static linking triggers obligations that MIT alone
would not, and they attach to **distributing the firmware binary**, not to using it
yourself:

- Convey the LGPL licence text and the source of the LGPL components with the
  binary.
- Allow a recipient to relink the work against a modified version of the LGPL
  library. In practice, for an open-source project that publishes its full source
  and build configuration, this is already satisfied — anyone can clone, swap the
  library, and rebuild.
- Do not impose additional restrictions on the LGPL portions.

**Practically, for this project:** publishing the full source under MIT with a
working `platformio.ini` satisfies the relinking requirement, because reproducing
and modifying the build is a `pio run` away. What must be added before shipping
prebuilt binaries or a tagged release:

- [ ] Ship `LICENSE` **and** the LGPL-2.1 texts alongside any released
      `firmware.bin`
- [ ] Point recipients at the exact source revision and pinned dependency versions
      used for that build
- [ ] Keep dependency versions pinned in `platformio.ini` (already done via `@^`
      constraints — consider exact pins for releases so a build is reproducible)

**If this becomes awkward** — for instance if AgroSensor is ever embedded in a
closed product — the mitigation is to drop `EspSoftwareSerial`. Options, roughly in
order of effort:

1. The ESP8266 Arduino core's own bundled `SoftwareSerial`. Evaluate its licence
   too; the core is largely LGPL-2.1, so this may not actually help.
2. `Serial.swap()` to remap UART0 to GPIO13/15 for one sensor, plus a
   purpose-written minimal soft-UART for the other. Reintroduces the GPIO15
   boot-strap risk that the current pin map deliberately avoids.
3. Move to an ESP32, which has three hardware UARTs and needs no soft-serial at
   all. New hardware, but the cleanest technical answer.

None of this blocks development. It blocks *distributing prebuilt binaries*, which
is a later problem — but it is cheaper to know now than to discover at release.

---

## Licence texts

Full texts ship with the resolved packages:

```
.pio/libdeps/nodemcuv2/EspSoftwareSerial/LICENSE   (LGPL-2.1)
.pio/libdeps/nodemcuv2/ghostl/LICENSE              (LGPL-2.1)
.pio/libdeps/nodemcuv2/WiFiManager/LICENSE         (MIT, (c) 2015 tzapu)
```

Note that `.pio/` is gitignored, so these are fetched at build time rather than
vendored. A release process that needs to bundle them must copy them out of a
resolved build.

---

## Attribution

- **EspSoftwareSerial** — Dirk Kaar, Peter Lerup
- **ghostl** — Dirk Kaar
- **WiFiManager** — tzapu, tablatronix
- **ESP8266 Arduino core** — ESP8266 Community
- **Unity** — Mike Karlesky, Mark VanderVoord, Greg Williams

## Vendor documentation

`docs/hardware/` reproduces and analyses third-party datasheet material (Sensor
Embedded's 4-in-1 board; the 7-in-1 soil probe manual). Factual specifications —
register maps, baud rates, electrical limits — are not copyrightable; the vendors
retain rights over their own documents. The analysis and commentary are original
work under CC BY 4.0.

---

## Re-checking this file

```bash
pio pkg install
for d in .pio/libdeps/nodemcuv2/*/; do
  grep -i '"license"\|"version"' "$d/library.json"
done
```

Do this whenever `lib_deps` changes, and before any release. Transitive
dependencies are the ones that surprise you — `ghostl` is in this table only
because it was checked, not because anything declared it.

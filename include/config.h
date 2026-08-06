// SPDX-License-Identifier: MIT
//
// Build-time configuration: pin assignments, timings, identity.
//
// Nothing secret belongs here — this file is committed. WiFi credentials and
// the device token live in secrets.h, which is gitignored. Copy
// secrets.example.h to secrets.h to get started.
//
// The pin choices are not arbitrary; see docs/hardware/wiring.md for the
// reasoning and the electrical warnings that go with them.

#ifndef AGROSENSOR_CONFIG_H
#define AGROSENSOR_CONFIG_H

// ---------------------------------------------------------------------------
// Identity
// ---------------------------------------------------------------------------

// The dashboard's Zod schema enforces exactly 7 characters
// (z.string().length(7)) while its mock data uses 14-character IDs. That
// conflict is unresolved upstream — see docs/integration/dashboard-contract.md.
// 7 chars is chosen here because it is what the schema actually validates.
#define AGRO_SENSOR_ID "AGS-001"

#define AGRO_FIRMWARE_VERSION "0.1.0"
#define AGRO_PAYLOAD_VERSION 1

// ---------------------------------------------------------------------------
// Pin map (NodeMCU ESP-12E)
// ---------------------------------------------------------------------------
//
// Both sensors run on SoftwareSerial, which is comfortable at these baud rates
// and leaves UART0 on USB for logging the whole way through. That is why there
// is no Serial.swap() here and no boot-strap-pin risk on D8/GPIO15.
//
// ELECTRICAL WARNING: ESP8266 GPIOs are NOT 5V tolerant (3.6V absolute max).
// Both sensor boards are 5V parts. Every sensor-TX -> ESP-RX line needs a
// divider (~1k series + 2k to GND) or a level shifter, fitted BEFORE first
// power-on. Verify the RS485 converter's logic level; many are 5V.

// 4-in-1 water board — TTL serial, 9600 baud
#define PIN_PH4IN1_RX D5 // GPIO14, receives the board's TX (via divider)
#define PIN_PH4IN1_TX D6 // GPIO12, drives the board's RX

// 7-in-1 soil probe via a bare MAX485 — Modbus RTU, 9600 baud.
//
// The module is a BARE MAX485 BREAKOUT with RO/RE/DE/DI brought out, so the
// firmware owns bus direction. Confirmed on hardware; an earlier revision of
// this file claimed an auto-flow module with no DE/RE, and with nothing driving
// DE the transceiver's driver never turned on and the probe never answered a
// single request. See docs/hardware/npk-7in1-probe.md.
//
// Being a 5V part, its RO output needs a divider into D7 (1k series, 2k to GND).
#define PIN_SOIL_RX D7 // GPIO13, receives the module's RO (via divider)
#define PIN_SOIL_TX D1 // GPIO5, drives the module's DI (3V3 direct, no divider)

// Bus direction control. Comment out for an auto-flow module — the direction
// handling then compiles out entirely and nothing else changes.
//
// D0/GPIO16 is the only sensible choice left: it cannot be a SoftwareSerial RX
// pin (no interrupt) but is fine as a plain output, and unlike D3/D4/D8 it has
// no boot-strap role to conflict with.
//
// WIRING: tie RE and DE together and drive both from this pin — DE is
// active-HIGH and RE active-LOW, so one line does both jobs (HIGH = transmit,
// LOW = receive). Fit a 10k pulldown to GND so the module cannot drive the bus
// while the ESP8266 is resetting and its pins are still inputs.
//
// Grounding RE instead (receiver always on) also works, and is what the bench
// rig does — the driver tolerates either, because the reply is located by CRC
// rather than by position. See PIN_SOIL_RE_GROUNDED below.
#define PIN_SOIL_DE_RE D0 // GPIO16

// Set to 1 when RE is wired to GND rather than to PIN_SOIL_DE_RE.
//
// The receiver then stays enabled through transmit, so the probe's reply is
// preceded by an echo of our own request. modbus::findResponse() skips it —
// this flag exists only to size the read buffer and to document the wiring.
#define PIN_SOIL_RE_GROUNDED 1

// Water-level trace power gate. The interleaved-trace sensor electrolyses and
// corrodes under continuous bias, so it is powered only while sampling.
// If the 4-in-1's onboard MCU owns that rail, this pin has no effect —
// establish which in Phase B.
#define PIN_WATER_LEVEL_POWER D2 // GPIO4

// ---------------------------------------------------------------------------
// Timing
// ---------------------------------------------------------------------------

// Sampling cadence. pH electrodes settle over seconds and the level traces are
// duty-cycled, so there is nothing to gain from sampling faster. Agriculture
// changes slowly; 1 minute is already generous.
#define SAMPLE_INTERVAL_MS 60000UL

// Settling time after energising the water-level traces.
#define WATER_LEVEL_SETTLE_MS 10UL

// Modbus reply window. The probe answers well inside this, but SoftwareSerial
// and the RS485 converter add latency.
#define SOIL_TIMEOUT_MS 1000UL

// The probe needs up to 5 minutes in the soil before its readings are
// trustworthy. Readings inside this window are flagged `stabilising` rather
// than discarded, so you can still watch them settle.
#define STABILISATION_MS 300000UL

// How often to log framing statistics while bringing the 4-in-1 up. A climbing
// discarded-byte count with no completed lines means a baud mismatch.
#define FRAMING_STATS_INTERVAL_MS 10000UL

// ---------------------------------------------------------------------------
// Phase B unknowns
// ---------------------------------------------------------------------------

// Does the 4-in-1 board already temperature-compensate its own pH output?
//
// It bundles a temperature sensor and has an onboard MCU, so it plausibly does.
// If it does and we compensate again, the error doubles instead of cancelling —
// so this defaults to 0 (we compensate) only because an uncompensated reading is
// the more common arrangement, not because it has been verified.
//
// Determine it in Phase B: hold pH constant, change solution temperature, and
// watch whether the reported pH moves. If it stays put, the board compensates
// internally and this must be set to 1.
#define PH4IN1_SELF_COMPENSATES 0

// ---------------------------------------------------------------------------
// Telemetry (Phase F)
// ---------------------------------------------------------------------------

// Develop against a local mock endpoint over plain HTTP first. BearSSL costs
// ~16-22 KB of heap per TLS handshake on top of WiFi and JSON, so prove the
// payload before adding that pressure. The endpoint does not exist yet —
// app/agro-app-backend/ is empty. See docs/integration/dashboard-contract.md.
//
// Run tools/mock-ingest.py on your laptop and point this at it.
#define AGRO_INGEST_URL "http://192.168.1.100:8080/api/ingest"

// How long to wait for the ingest endpoint to answer. Shorter than the sampling
// interval by a wide margin: a publish that outlasts a sample cycle would push
// the scheduler around, and store-and-forward makes giving up cheap.
#define PUBLISH_TIMEOUT_MS 5000UL

// ---------------------------------------------------------------------------
// WiFi (Phase F)
// ---------------------------------------------------------------------------

// Captive-portal SSID raised when no credentials are stored.
#define AGRO_PORTAL_SSID "AgroSensor-Setup"

// How long the portal stays up before the node gives up and gets on with it.
//
// This timeout is the difference between a node that is merely unprovisioned
// and one that is bricked in a field. Without it, WiFiManager blocks in
// autoConnect() forever and the sensors are never read at all. With it, an
// unprovisioned node samples and spools exactly as an offline one does.
#define AGRO_PORTAL_TIMEOUT_S 180

// How often to nudge a dropped association. The SDK auto-reconnects on its own;
// this is the backstop for the cases where it has given up.
#define WIFI_RETRY_INTERVAL_MS 30000UL

// UTC. Timezone handling belongs to the consumer — the payload carries epoch
// seconds and nothing else, so there is no local time for the node to get wrong.
#define NTP_SERVER_PRIMARY "pool.ntp.org"
#define NTP_SERVER_SECONDARY "time.nist.gov"

// ---------------------------------------------------------------------------
// Store-and-forward spool (Phase F)
// ---------------------------------------------------------------------------

// One LittleFS record per buffered reading. Sized to hold a full telemetry
// document (telemetry::kMaxJsonLen) plus its 2-byte length prefix.
#define SPOOL_SLOT_BYTES 514

// One hour of readings at the 1-minute cadence, ~30 KB of flash. When it fills,
// the OLDEST entry is overwritten: a field node must not stop recording the
// present in order to preserve the past. Overwrites are counted and logged.
#define SPOOL_SLOTS 60

// How many backlogged readings to send per cycle, on top of the fresh one.
// Bounded so clearing an hour-long backlog cannot monopolise loop() and starve
// the sensors or the WiFi stack.
#define SPOOL_DRAIN_PER_CYCLE 4

// Retry backoff bounds after a failed publish. The cap sits below the sampling
// interval so a recovered link is noticed within one cycle.
#define BACKOFF_MIN_MS 2000UL
#define BACKOFF_MAX_MS 45000UL

#endif // AGROSENSOR_CONFIG_H

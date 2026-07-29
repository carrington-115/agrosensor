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

// 7-in-1 soil probe via RS485<->TTL converter — Modbus RTU, 4800 baud.
// The supplied converter does automatic direction control, so there is no
// DE/RE pin to manage. Substituting a bare MAX485 brings that back.
#define PIN_SOIL_RX D7 // GPIO13, receives the converter's TX (via divider)
#define PIN_SOIL_TX D1 // GPIO5, drives the converter's RX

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
#define AGRO_INGEST_URL "http://192.168.1.100:8080/api/ingest"

#endif // AGROSENSOR_CONFIG_H

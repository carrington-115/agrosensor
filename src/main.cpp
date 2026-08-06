// SPDX-License-Identifier: MIT
//
// AgroSensor — composition root.
//
// This file owns wiring and scheduling and nothing else. All the logic lives in
// the lib/ modules, which know nothing about each other and are covered by
// host-side tests (`pio test -e native`). If you find yourself adding a
// calculation here, it probably belongs in a module where it can be tested.
//
// Status: Phases A–F. Sensors are read and calibrated, the telemetry document is
// built, and it is delivered over HTTP with a LittleFS spool behind it for when
// delivery fails. TLS and OTA are still outstanding, and the real ingest
// endpoint does not exist — development is against tools/mock-ingest.py.
// See docs/ROADMAP.md and docs/integration/dashboard-contract.md.

#include <Arduino.h>
#include <SoftwareSerial.h>

#include "Backoff.h"
#include "Calibration.h"
#include "CalibrationStore.h"
#include "HttpUplink.h"
#include "NetTypes.h"
#include "Payload.h"
#include "Ph4in1.h"
#include "Ph4in1Port.h"
#include "SoilProbe.h"
#include "SoilProbePort.h"
#include "SpoolStore.h"
#include "TimeSync.h"
#include "Uplink.h"
#include "WifiLink.h"
#include "config.h"

// secrets.h is gitignored, so a fresh clone (and CI) does not have one. Build
// anyway with empty defaults: the node then raises the provisioning portal and
// reports NotConfigured on publish, which is a legible state rather than a
// build failure nobody can reproduce.
#if __has_include("secrets.h")
#include "secrets.h"
#endif
#ifndef WIFI_SSID
#define WIFI_SSID ""
#endif
#ifndef WIFI_PASSWORD
#define WIFI_PASSWORD ""
#endif
#ifndef AGRO_DEVICE_TOKEN
#define AGRO_DEVICE_TOKEN ""
#endif

// ---------------------------------------------------------------------------
// Peripherals
// ---------------------------------------------------------------------------
//
// Two SoftwareSerial ports. Both sensors are <= 9600 baud, which SoftwareSerial
// handles comfortably, and using it for both keeps UART0 on USB for logging —
// no Serial.swap(), no boot-strap-pin risk on D8.
//
// The constraint that shapes the loop below: two SoftwareSerial instances
// cannot reliably receive at the same time. Exactly one has RX enabled at any
// moment, and the code below is careful never to break that.

static SoftwareSerial waterSerial;
static SoftwareSerial soilSerial;

// The soil probe's MAX485 needs its bus direction driven. Undefine
// PIN_SOIL_DE_RE in config.h for an auto-flow module and this collapses to the
// previous behaviour.
#if defined(PIN_SOIL_DE_RE)
static soil::Port soilPort(soilSerial, soil::kDefaultAddress, PIN_SOIL_DE_RE, soil::kBaud);
#else
static soil::Port soilPort(soilSerial, soil::kDefaultAddress, soil::kNoDeRePin, soil::kBaud);
#endif

// Unused in practice: this board emits LABELLED lines
// ("PH:37.61, W: 0, L: 108, T:  28,"), confirmed on hardware, and the labelled
// path is order-independent. Kept only so a board revision that emits bare CSV
// still has somewhere to declare its column order.
static ph4in1::CsvLayout waterLayout;
static ph4in1::Port waterPort(waterSerial, waterLayout);

// Loaded from LittleFS at boot; identity until then.
//
// calib::apply() and calib::applyNutrient() pass values through unchanged for
// an invalid fit, so an uncalibrated node still reports numbers rather than
// nothing — and reports them flagged as uncalibrated, which is the part that
// matters downstream.
static calib::Record calibration;

// ---------------------------------------------------------------------------
// Network
// ---------------------------------------------------------------------------
//
// The composition root holds `Uplink&`, not HttpUplink. Nothing below this
// point names HTTP, which is what makes the transport replaceable: TLS or MQTT
// later is a sibling class and one changed line here. See lib/Net/Uplink.h.

static net::WifiLink wifi(AGRO_PORTAL_SSID, AGRO_PORTAL_TIMEOUT_S);
static net::TimeSync timeSync;
static net::HttpUplink httpUplink(wifi, AGRO_INGEST_URL, AGRO_DEVICE_TOKEN, PUBLISH_TIMEOUT_MS);
static net::Uplink& uplink = httpUplink;

static spool::SpoolStore spoolStore(SPOOL_SLOTS, SPOOL_SLOT_BYTES);

// ---------------------------------------------------------------------------
// Scheduling state
// ---------------------------------------------------------------------------

static uint32_t bootMillis = 0;
static uint32_t nextSampleAt = 0;
static uint32_t nextStatsAt = 0;

/// Consecutive failed publishes, feeding the backoff. Reset by any success.
static uint32_t publishFailures = 0;

/// Earliest millis() at which another publish may be attempted.
static uint32_t nextPublishAt = 0;

/// Latest reading from the free-running 4-in-1 board. Kept between cycles
/// because the board emits on its own schedule, not ours.
static ph4in1::Reading lastWater;
static bool haveWater = false;

// ---------------------------------------------------------------------------
// Water-level power gating
// ---------------------------------------------------------------------------

/// The interleaved-trace level sensor electrolyses and corrodes under
/// continuous bias, so it is energised only around a sample.
///
/// Caveat to settle in Phase B: if the 4-in-1's onboard MCU owns that sensor's
/// power rail, this pin does nothing and the whole board would have to be
/// duty-cycled instead.
static void waterLevelPower(bool on) {
    digitalWrite(PIN_WATER_LEVEL_POWER, on ? HIGH : LOW);
}

// ---------------------------------------------------------------------------
// SoftwareSerial RX arbitration
// ---------------------------------------------------------------------------

/// Gives RX to exactly one port. Never enable both.
static void listenTo(SoftwareSerial& port) {
    waterSerial.enableRx(false);
    soilSerial.enableRx(false);
    port.enableRx(true);
}

// ---------------------------------------------------------------------------
// Sampling
// ---------------------------------------------------------------------------

static void logSoil(const soil::Reading& r) {
    if (!r.valid) {
        Serial.printf("[soil] no reading (%s)\n", modbus::errorName(r.error));
        return;
    }
    Serial.printf("[soil] moisture=%.1f%% temp=%.1fC EC=%.0fuS/cm (%.3f dS/m) pH=%.1f%s\n",
                  r.moisture, r.temperature, r.conductivity, r.salinity, r.ph,
                  r.phInRange ? "" : " (OUT OF DEVICE RANGE 3-9)");
    Serial.printf("[soil] N=%u P=%u K=%u mg/kg  [EC-derived estimate%s]\n", r.nitrogen,
                  r.phosphorus, r.potassium, r.likelyDry ? ", soil reads DRY" : "");
}

static void logWater(const ph4in1::Reading& r) {
    if (!r.valid) {
        Serial.printf("[water] unparsed line (%s): \"%s\"\n", ph4in1::parseErrorName(r.error),
                      waterPort.lastLine());
        return;
    }
    Serial.printf("[water] raw=\"%s\" fields=%u\n", waterPort.lastLine(), r.fieldCount);
    if (r.hasPh) {
        // Raw, not pH — the board reads ~37.6 in air. Logged as-is so the
        // uncalibrated figure is visible rather than looking like a bad pH.
        Serial.printf("[water] pH(raw)=%.2f%s\n", r.ph, r.phRawSane ? "" : " (NOT A NUMBER)");
    }
    if (r.hasTemperature) {
        Serial.printf("[water] temp=%.1fC\n", r.temperatureC);
    }
    if (r.hasLight) {
        Serial.printf("[water] light=%.0f (relative, NOT lux)\n", r.light);
    }
    if (r.hasWaterLevel) {
        Serial.printf("[water] level=%.0f (non-linear, coarse)\n", r.waterLevel);
    }
}

/// Clamps a fitted nutrient concentration into the payload's uint16_t.
///
/// A least-squares fit has no idea that a negative nitrogen concentration is
/// meaningless, and will happily produce one at low EC if the lab pairs
/// extrapolate that way. Clamping at zero is the honest floor; the alternative
/// is a wrapped uint16_t reporting 65000 mg/kg.
static uint16_t toMgPerKg(float value) {
    if (!(value > 0.0f)) { // also catches NaN
        return 0;
    }
    if (value > 65535.0f) {
        return 65535;
    }
    return static_cast<uint16_t>(value + 0.5f);
}

/// Maps driver readings onto the neutral telemetry Snapshot.
///
/// Deliberately explicit rather than hidden inside Telemetry: this mapping is
/// where hardware semantics meet the wire contract, and it is the thing most
/// likely to need changing when the backend firms up.
static telemetry::Snapshot buildSnapshot(const soil::Reading& s, bool haveW,
                                         const ph4in1::Reading& w) {
    telemetry::Snapshot snap;
    snap.sensorId = AGRO_SENSOR_ID;
    snap.firmware = AGRO_FIRMWARE_VERSION;
    snap.uptimeSeconds = (millis() - bootMillis) / 1000UL;

    // 0 until SNTP lands, which tells the server to stamp arrival time rather
    // than trust a clock we know is wrong. TimeSync refuses to report anything
    // implausible, so this is never a confident 1970.
    snap.epoch = timeSync.epoch();

    if (wifi.connected()) {
        snap.rssi = wifi.rssi();
        snap.hasRssi = true;
    }

    if (s.valid) {
        snap.soilTemperature = s.temperature;
        snap.hasSoilTemperature = true;
        snap.moisture = s.moisture;
        snap.hasMoisture = true;
        snap.salinity = s.salinity;
        snap.hasSalinity = true;
        snap.hasNpk = true;
        snap.soilDry = s.likelyDry;

        // N/P/K, and the one flag the dashboard is contractually required to
        // respect.
        //
        // The probe hands back three numbers that are all the same conductivity
        // measurement wearing different scaling factors. If lab-derived
        // per-soil fits have been loaded, apply them to EC directly — that is
        // what the fits were derived from, and it is closer to the measurement
        // than rescaling the probe's own guess would be.
        //
        // npkEstimated then follows from whether a fit exists, rather than
        // being hardcoded true as it was. Flipping it means "these came from a
        // laboratory", and docs/integration/dashboard-contract.md says nobody
        // may build fertiliser recommendations while it is set.
        const bool calibrated = calibration.nitrogen.valid && calibration.phosphorus.valid &&
                                calibration.potassium.valid;

        if (calibrated) {
            snap.nitrogen = toMgPerKg(calib::applyNutrient(calibration.nitrogen, s.conductivity));
            snap.phosphorus =
                toMgPerKg(calib::applyNutrient(calibration.phosphorus, s.conductivity));
            snap.potassium = toMgPerKg(calib::applyNutrient(calibration.potassium, s.conductivity));
        } else {
            snap.nitrogen = s.nitrogen;
            snap.phosphorus = s.phosphorus;
            snap.potassium = s.potassium;
        }
        snap.npkEstimated = !calibrated;

        // Only publish soil pH when it is inside the device's real 3–9 window.
        // Outside it the number is not trustworthy, and omitting beats
        // publishing something the consumer cannot evaluate.
        if (s.phInRange) {
            snap.soilPh = s.ph;
            snap.hasSoilPh = true;
        }
    }

    if (haveW && w.valid) {
        if (w.hasTemperature) {
            snap.waterTemperature = w.temperatureC;
            snap.hasWaterTemperature = true;
        }
        // Water pH: calibrate FIRST, then judge whether the result is a pH.
        //
        // The order matters and used to be wrong. The board emits a raw figure
        // (~37.6 in air, confirmed on hardware), and the old code tested that
        // raw value against 0-14 before calibrating — so it failed every time
        // and phWater was never published at all. Mapping raw onto the real
        // scale is exactly what calib::apply() is for; the range check only
        // means anything on its output.
        if (w.hasPh && w.phRawSane) {
            float ph = calib::apply(calibration.ph, w.ph);

            // Nernst compensation, but only if the board is not already doing
            // it — double-compensating is worse than not compensating. The
            // board emitting an uncalibrated raw value is good evidence it is
            // not; see PH4IN1_SELF_COMPENSATES.
#if !PH4IN1_SELF_COMPENSATES
            if (w.hasTemperature) {
                ph = calib::compensate(ph, w.temperatureC);
            }
#endif

            // An uncalibrated node has an identity fit, so `ph` is still the
            // raw number and this correctly omits the field. Once a two-point
            // calibration is loaded the same path starts publishing — which is
            // the whole point of doing the check here rather than upstream.
            if (ph >= ph4in1::kPhMin && ph <= ph4in1::kPhMax) {
                snap.waterPh = ph;
                snap.hasWaterPh = true;
            }
        }
        if (w.hasLight) {
            snap.light = w.light;
            snap.hasLight = true;
        }
        if (w.hasWaterLevel) {
            snap.waterLevel = w.waterLevel;
            snap.hasWaterLevel = true;
        }
    }

    // The probe needs up to 5 minutes in the soil to settle. Flag rather than
    // discard, so you can watch it converge instead of staring at nothing.
    snap.stabilising = (millis() - bootMillis) < STABILISATION_MS;

    return snap;
}

// ---------------------------------------------------------------------------
// Delivery
// ---------------------------------------------------------------------------

/// Buffers a reading that could not be delivered.
///
/// A node with no working spool degrades to send-or-drop rather than pretending
/// otherwise — but it says so, because silently discarding field data is the
/// kind of failure that is only discovered months later in a gap on a chart.
static void spoolReading(const char* json, size_t len) {
    if (!spoolStore.ready()) {
        Serial.println(F("[spool] unavailable — reading DROPPED"));
        return;
    }
    if (!spoolStore.push(json, len)) {
        Serial.println(F("[spool] write failed — reading DROPPED"));
        return;
    }
    Serial.printf("[spool] buffered (%u queued", static_cast<unsigned>(spoolStore.count()));
    if (spoolStore.overwritten() > 0) {
        // A climbing count means the uplink is not keeping up and the oldest
        // readings are being lost. Worth seeing every time, not just once.
        Serial.printf(", %lu overwritten", static_cast<unsigned long>(spoolStore.overwritten()));
    }
    Serial.println(")");
}

/// Sends part of the backlog, oldest first.
///
/// Bounded per cycle: clearing an hour-long spool in one pass would monopolise
/// loop(), starve the 4-in-1's serial buffer and risk a watchdog reset. A
/// backlog that takes several cycles to clear is the correct trade.
static void drainSpool() {
    if (!spoolStore.ready() || spoolStore.empty()) {
        return;
    }

    char buf[telemetry::kMaxJsonLen];
    for (int i = 0; i < SPOOL_DRAIN_PER_CYCLE && !spoolStore.empty(); ++i) {
        const size_t len = spoolStore.peek(buf, sizeof(buf));
        if (len == 0) {
            // Unreadable slot. Drop it rather than let the queue wedge behind
            // one bad record forever.
            Serial.println(F("[spool] unreadable record discarded"));
            spoolStore.pop();
            continue;
        }

        const net::PublishResult r = uplink.publish(buf, len);
        if (r.ok()) {
            spoolStore.pop();
        } else if (!net::retryable(r.error)) {
            Serial.printf("[spool] record rejected permanently (%s) — discarded\n",
                          net::errorName(r.error));
            spoolStore.pop();
        } else {
            // The link went away again mid-drain. Keep the rest for next time.
            break;
        }
        yield();
    }

    if (!spoolStore.empty()) {
        Serial.printf("[spool] %u still queued\n", static_cast<unsigned>(spoolStore.count()));
    }
}

/// Publishes one freshly-built document, or buffers it.
///
/// The distinction that matters is retryable() — see lib/Net/NetTypes.h. A
/// server that refused this payload will refuse it again, so spooling it would
/// consume a slot forever and eventually evict readings that would have been
/// delivered.
static void deliver(const char* json, size_t len) {
    const uint32_t now = millis();

    // Rollover-safe, like every other deadline here.
    if (static_cast<int32_t>(now - nextPublishAt) < 0) {
        Serial.println(F("[net] backing off — not attempting"));
        spoolReading(json, len);
        return;
    }

    const net::PublishResult r = uplink.publish(json, len);

    if (r.ok()) {
        Serial.printf("[net] published (%d)\n", r.status);
        publishFailures = 0;
        drainSpool(); // the link is up; spend the rest of the budget on backlog
        return;
    }

    Serial.printf("[net] publish failed: %s (status=%d)\n", net::errorName(r.error), r.status);

    if (!net::retryable(r.error)) {
        Serial.println(F("[net] not retryable — reading DROPPED"));
        return;
    }

    const uint32_t wait = net::backoffDelayMs(publishFailures, BACKOFF_MIN_MS, BACKOFF_MAX_MS);
    nextPublishAt = now + wait;
    ++publishFailures;
    Serial.printf("[net] retry in %lu ms (failure %lu)\n", static_cast<unsigned long>(wait),
                  static_cast<unsigned long>(publishFailures));

    spoolReading(json, len);
}

static void sampleCycle() {
    // --- 4-in-1 board: energise the level traces, then take the freshest line
    waterLevelPower(true);
    listenTo(waterSerial);

    const uint32_t settleUntil = millis() + WATER_LEVEL_SETTLE_MS;
    while (static_cast<int32_t>(settleUntil - millis()) > 0) {
        yield();
    }

    // Drain whatever the free-running board has queued, keeping the last
    // complete line.
    for (int i = 0; i < 16; ++i) {
        if (!waterPort.pump()) {
            break;
        }
        lastWater = waterPort.last();
        haveWater = true;
    }
    waterLevelPower(false);

    // --- soil probe: hand RX over, then run one Modbus transaction
    listenTo(soilSerial);
    const soil::Reading soilReading = soilPort.poll(SOIL_TIMEOUT_MS);

    // Give RX back to the free-running board so we do not miss its lines
    // between cycles.
    listenTo(waterSerial);

    logSoil(soilReading);
    if (haveWater) {
        logWater(lastWater);
    } else {
        Serial.println("[water] no complete line received yet");
    }

    const telemetry::Snapshot snap = buildSnapshot(soilReading, haveWater, lastWater);

    char json[telemetry::kMaxJsonLen];
    const size_t n = telemetry::buildJson(json, sizeof(json), snap);
    if (n == 0) {
        Serial.println("[telemetry] payload build FAILED (buffer too small)");
    } else {
        // Still logged as well as sent: the contract is being reviewed against
        // a mock endpoint, and the serial line is the only view of what the
        // node actually believes.
        Serial.printf("[telemetry] %s\n", json);
        deliver(json, n);
    }

    Serial.printf("[diag] heap=%u frag=%u%%\n", ESP.getFreeHeap(), ESP.getHeapFragmentation());
}

// ---------------------------------------------------------------------------
// Arduino entry points
// ---------------------------------------------------------------------------

void setup() {
    Serial.begin(MONITOR_SPEED);
    delay(200); // let the USB serial settle before the banner
    Serial.println();
    Serial.println(F("AgroSensor " AGRO_FIRMWARE_VERSION " (" AGRO_SENSOR_ID ")"));
    Serial.println(F("NodeMCU ESP-12E | 4-in-1 water board @9600 | soil probe @9600 Modbus"));

    pinMode(PIN_WATER_LEVEL_POWER, OUTPUT);
    waterLevelPower(false);

    // Both sensors run at 9600 — the soil probe's rate was confirmed on
    // hardware and differs from its manual, which says 4800.
    waterSerial.begin(ph4in1::kBaud, SWSERIAL_8N1, PIN_PH4IN1_RX, PIN_PH4IN1_TX);
    soilSerial.begin(soil::kBaud, SWSERIAL_8N1, PIN_SOIL_RX, PIN_SOIL_TX);
    soilPort.begin(); // drives DE/RE low — receive — before anything transmits
    listenTo(waterSerial);

    // Spool before WiFi: a node that cannot associate still has readings to
    // keep, and mounting first means the very first cycle can buffer.
    if (spoolStore.begin()) {
        Serial.printf("[spool] ready — %u slots, %u recovered\n",
                      static_cast<unsigned>(SPOOL_SLOTS),
                      static_cast<unsigned>(spoolStore.count()));

        // Same volume, so this only works once LittleFS is mounted above.
        if (calib::CalibrationStore::load(calibration)) {
            Serial.printf("[calib] loaded — pH %s, NPK %s\n",
                          calibration.ph.valid ? "fitted" : "identity",
                          calibration.nitrogen.valid ? "fitted" : "identity");
        } else {
            Serial.println(F("[calib] none stored — running uncalibrated"));
        }
    } else {
        Serial.println(F("[spool] LittleFS unavailable — running send-or-drop"));
        Serial.println(F("[calib] no filesystem — running uncalibrated"));
    }

    // Bounded by AGRO_PORTAL_TIMEOUT_S. Coming back false is normal and not a
    // failure: sampling proceeds, readings spool, and the SDK keeps retrying.
    if (wifi.begin(WIFI_SSID, WIFI_PASSWORD)) {
        Serial.printf("[wifi] connected, %s (%d dBm)\n", wifi.address(), wifi.rssi());
    } else {
        Serial.println(F("[wifi] not connected — sampling and spooling regardless"));
    }
    timeSync.begin(NTP_SERVER_PRIMARY, NTP_SERVER_SECONDARY);

    bootMillis = millis();
    nextSampleAt = millis() + 2000UL; // first reading shortly after boot
    nextStatsAt = millis() + FRAMING_STATS_INTERVAL_MS;

    Serial.printf("[init] sampling every %lu s; probe settles for %lu s\n",
                  SAMPLE_INTERVAL_MS / 1000UL, STABILISATION_MS / 1000UL);
    Serial.printf("[init] ingest %s\n", AGRO_INGEST_URL);
    if (AGRO_DEVICE_TOKEN[0] == '\0') {
        // Worth shouting about: without it every publish reports NotConfigured
        // and nothing is ever delivered, which otherwise looks like a network
        // fault rather than a missing file.
        Serial.println(F("[init] WARNING: no AGRO_DEVICE_TOKEN — publishing disabled."));
        Serial.println(F("[init] copy include/secrets.example.h to include/secrets.h"));
    }
}

void loop() {
    // Keep pumping the free-running 4-in-1 board between cycles so lines are
    // not lost to buffer overrun.
    if (waterPort.pump()) {
        lastWater = waterPort.last();
        haveWater = true;
    }

    const uint32_t now = millis();

    // Non-blocking: nudges a dropped association at most every
    // WIFI_RETRY_INTERVAL_MS, and does nothing at all while connected.
    wifi.poll(now, WIFI_RETRY_INTERVAL_MS);

    // Signed comparison so millis() rollover after ~49 days does not wedge the
    // scheduler.
    if (static_cast<int32_t>(now - nextSampleAt) >= 0) {
        nextSampleAt = now + SAMPLE_INTERVAL_MS;
        sampleCycle();
    }

    if (static_cast<int32_t>(now - nextStatsAt) >= 0) {
        nextStatsAt = now + FRAMING_STATS_INTERVAL_MS;
        const ph4in1::LineAssembler& f = waterPort.framing();
        // A climbing discarded count with lines == 0 is the signature of a baud
        // mismatch or a binary stream. Worth seeing during bring-up.
        Serial.printf("[framing] lines=%lu discarded=%lu overflows=%lu\n",
                      static_cast<unsigned long>(f.lineCount()),
                      static_cast<unsigned long>(f.discardedBytes()),
                      static_cast<unsigned long>(f.overflowCount()));
    }

    yield(); // never delay() here — the SDK must run to service WiFi
}

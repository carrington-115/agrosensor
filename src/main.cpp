// SPDX-License-Identifier: MIT
//
// AgroSensor — composition root.
//
// This file owns wiring and scheduling and nothing else. All the logic lives in
// the lib/ modules, which know nothing about each other and are covered by
// host-side tests (`pio test -e native`). If you find yourself adding a
// calculation here, it probably belongs in a module where it can be tested.
//
// Status: Phases A–E. Sensors are read, calibrated, and the telemetry document
// is built and logged. Phase F (WiFiManager provisioning, NTP, LittleFS
// store-and-forward, HTTP POST, OTA) is not wired up yet — the ingest endpoint
// does not exist. See the plan and docs/integration/dashboard-contract.md.

#include <Arduino.h>
#include <SoftwareSerial.h>

#include "Calibration.h"
#include "Payload.h"
#include "Ph4in1.h"
#include "Ph4in1Port.h"
#include "SoilProbe.h"
#include "SoilProbePort.h"
#include "config.h"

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

static soil::Port soilPort(soilSerial, soil::kDefaultAddress);

// CSV column order is a GUESS until Phase B confirms it. Left at defaults with
// expectedCount == 0 so exploration is not blocked by a count check. Once the
// real format is known, set it here — or delete it, if the board emits labels.
static ph4in1::CsvLayout waterLayout;
static ph4in1::Port waterPort(waterSerial, waterLayout);

// Identity until a two-point calibration has been performed and loaded.
// calib::apply() passes values through unchanged for an invalid fit, so an
// uncalibrated node still reports numbers rather than nothing.
static calib::Linear phCalibration = calib::identity();

// ---------------------------------------------------------------------------
// Scheduling state
// ---------------------------------------------------------------------------

static uint32_t bootMillis = 0;
static uint32_t nextSampleAt = 0;
static uint32_t nextStatsAt = 0;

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
        Serial.printf("[water] pH=%.2f%s\n", r.ph, r.phPlausible ? "" : " (IMPLAUSIBLE)");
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

    // epoch stays 0 until NTP is wired up in Phase F, which tells the server to
    // stamp arrival time rather than trust a clock we know is wrong.
    snap.epoch = 0;

    if (s.valid) {
        snap.soilTemperature = s.temperature;
        snap.hasSoilTemperature = true;
        snap.moisture = s.moisture;
        snap.hasMoisture = true;
        snap.salinity = s.salinity;
        snap.hasSalinity = true;
        snap.hasNpk = true;
        snap.nitrogen = s.nitrogen;
        snap.phosphorus = s.phosphorus;
        snap.potassium = s.potassium;
        snap.npkEstimated = s.npkEstimated;
        snap.soilDry = s.likelyDry;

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
        if (w.hasPh && w.phPlausible) {
            float ph = calib::apply(phCalibration, w.ph);

            // Nernst compensation, but only if the board is not already doing
            // it — double-compensating is worse than not compensating. Which it
            // does is a Phase B question; see PH4IN1_SELF_COMPENSATES.
#if !PH4IN1_SELF_COMPENSATES
            if (w.hasTemperature) {
                ph = calib::compensate(ph, w.temperatureC);
            }
#endif
            snap.waterPh = ph;
            snap.hasWaterPh = true;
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
        Serial.printf("[telemetry] %s\n", json);
        // Phase F: POST this. Until the ingest endpoint exists it is logged so
        // the contract can be reviewed against the real thing.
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
    Serial.println(F("NodeMCU ESP-12E | 4-in-1 water board @9600 | soil probe @4800 Modbus"));

    pinMode(PIN_WATER_LEVEL_POWER, OUTPUT);
    waterLevelPower(false);

    // Note the differing baud rates. Getting these the wrong way round is the
    // single most common cause of a silent sensor.
    waterSerial.begin(ph4in1::kBaud, SWSERIAL_8N1, PIN_PH4IN1_RX, PIN_PH4IN1_TX);
    soilSerial.begin(soil::kBaud, SWSERIAL_8N1, PIN_SOIL_RX, PIN_SOIL_TX);
    listenTo(waterSerial);

    bootMillis = millis();
    nextSampleAt = millis() + 2000UL; // first reading shortly after boot
    nextStatsAt = millis() + FRAMING_STATS_INTERVAL_MS;

    Serial.printf("[init] sampling every %lu s; probe settles for %lu s\n",
                  SAMPLE_INTERVAL_MS / 1000UL, STABILISATION_MS / 1000UL);
}

void loop() {
    // Keep pumping the free-running 4-in-1 board between cycles so lines are
    // not lost to buffer overrun.
    if (waterPort.pump()) {
        lastWater = waterPort.last();
        haveWater = true;
    }

    const uint32_t now = millis();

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

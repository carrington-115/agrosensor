// SPDX-License-Identifier: MIT
//
// Phase B protocol sniffer — a throwaway tool, not part of the firmware.
//
//   pio run -e sniffer -t upload && pio device monitor -e sniffer
//
// The 4-in-1 board's serial format is not documented by the vendor, and nothing
// in lib/Ph4in1's field parser can be trusted until it is known. This dumps the
// raw stream as hex and ASCII side by side, with gap markers that reveal frame
// boundaries.
//
// WHAT TO DO WITH IT
//
//  1. Wire the board (see docs/hardware/wiring.md) and confirm the divider on
//     its TX line first. The ESP8266 is not 5V tolerant.
//  2. Watch the dump. Answer, in order:
//       - Text or binary? (printable ASCII, or arbitrary bytes?)
//       - Where do frames end? (\r, \n, \r\n, fixed length, or a long gap?)
//       - Labelled fields ("pH:7.02") or bare positional CSV ("7.02,24.8,...")?
//       - Free-running, or silent until asked? If silent, set kProbeTx below.
//       - How many values per frame, and to how many decimal places?
//  3. Perturb ONE channel at a time and note which value moves:
//       - cover the LDR                 -> light
//       - dip the probe in pH 4 buffer  -> pH
//       - warm the temperature sensor   -> temperature
//       - bridge the level traces       -> water level
//     This is the only way to establish column order. Do not skip it — a pH
//     value read out of the light column looks entirely reasonable.
//  4. Record the findings in docs/hardware/ph-4in1-protocol.md, set
//     ph4in1::CsvLayout in src/main.cpp, and copy representative frames into
//     test/fixtures/ as regression tests.
//
// If the dump is garbage at 9600, set kSweepBaud to try other rates before
// suspecting the wiring.

#include <Arduino.h>
#include <SoftwareSerial.h>

#include "config.h"

// Baud rates to try, most likely first. The vendor datasheet says 9600.
static const uint32_t kBauds[] = {9600, 4800, 19200, 38400, 57600, 115200};
static constexpr size_t kBaudCount = sizeof(kBauds) / sizeof(kBauds[0]);

// Set true to cycle through kBauds until something readable appears.
static constexpr bool kSweepBaud = false;

// Seconds per baud rate when sweeping.
static constexpr uint32_t kSweepSeconds = 8;

// If the board turns out to be request-response rather than free-running, put
// the request bytes here and set kProbeTxLen to sizeof(kProbeTx); they will then
// be sent once per second. (A zero-length array is not valid ISO C++, hence the
// placeholder byte and the separate length.)
static const uint8_t kProbeTx[] = {0x00};
static constexpr size_t kProbeTxLen = 0;

// A gap longer than this almost certainly means a frame boundary, which is the
// most reliable framing clue when there is no visible terminator.
static constexpr uint32_t kGapMarkerMs = 50;

static constexpr size_t kBytesPerRow = 16;

static SoftwareSerial sensor;

static uint8_t row[kBytesPerRow];
static size_t rowLen = 0;
static uint32_t lastByteAt = 0;
static uint32_t totalBytes = 0;
static size_t baudIndex = 0;
static uint32_t baudStartedAt = 0;
static uint32_t nextProbeAt = 0;

/// Prints one hex/ASCII row, the classic side-by-side dump.
static void flushRow() {
    if (rowLen == 0) {
        return;
    }

    Serial.printf("%06lu  ", static_cast<unsigned long>(totalBytes - rowLen));

    for (size_t i = 0; i < kBytesPerRow; ++i) {
        if (i < rowLen) {
            Serial.printf("%02X ", row[i]);
        } else {
            Serial.print("   ");
        }
        if (i == 7) {
            Serial.print(' ');
        }
    }

    Serial.print(" |");
    for (size_t i = 0; i < rowLen; ++i) {
        const uint8_t b = row[i];
        Serial.print((b >= 0x20 && b <= 0x7E) ? static_cast<char>(b) : '.');
    }
    Serial.println('|');

    rowLen = 0;
}

static void startBaud(size_t index) {
    flushRow();
    sensor.end();
    sensor.begin(kBauds[index], SWSERIAL_8N1, PIN_PH4IN1_RX, PIN_PH4IN1_TX);
    sensor.enableRx(true);
    baudStartedAt = millis();
    Serial.println();
    Serial.printf("=== listening at %lu baud 8N1 on RX=GPIO%d ===\n",
                  static_cast<unsigned long>(kBauds[index]), PIN_PH4IN1_RX);
}

void setup() {
    Serial.begin(MONITOR_SPEED);
    delay(200);
    Serial.println();
    Serial.println(F("AgroSensor Phase B sniffer - 4-in-1 board protocol discovery"));
    Serial.println(F("Offset  hex bytes                                        |ascii|"));
    Serial.println(F("Gaps >50ms are marked; they usually indicate frame boundaries."));
    if (kProbeTxLen == 0) {
        Serial.println(F("TX: nothing sent (assuming the board free-runs)."));
    }
    Serial.println();

    startBaud(0);
    lastByteAt = millis();
}

void loop() {
    const uint32_t now = millis();

    // Optional request, for a board that only answers when asked.
    if (kProbeTxLen > 0 && static_cast<int32_t>(now - nextProbeAt) >= 0) {
        nextProbeAt = now + 1000UL;
        sensor.write(kProbeTx, kProbeTxLen);
        flushRow();
        Serial.println("--- request sent ---");
    }

    while (sensor.available() > 0) {
        const int b = sensor.read();
        if (b < 0) {
            break;
        }

        // Mark an inter-byte gap. With no visible terminator this is often the
        // only way to see where one frame ends and the next begins.
        if (rowLen > 0 && (now - lastByteAt) > kGapMarkerMs) {
            flushRow();
            Serial.printf("        --- gap %lu ms ---\n", static_cast<unsigned long>(now - lastByteAt));
        }
        lastByteAt = now;

        row[rowLen++] = static_cast<uint8_t>(b);
        ++totalBytes;
        if (rowLen == kBytesPerRow) {
            flushRow();
        }
    }

    // Flush a partial row once the stream goes quiet, so the last frame is not
    // left invisible waiting for a 16th byte that never arrives.
    if (rowLen > 0 && (now - lastByteAt) > (kGapMarkerMs * 4)) {
        flushRow();
    }

    if (kSweepBaud && (now - baudStartedAt) > (kSweepSeconds * 1000UL)) {
        Serial.printf("(%lu bytes at %lu baud)\n", static_cast<unsigned long>(totalBytes),
                      static_cast<unsigned long>(kBauds[baudIndex]));
        baudIndex = (baudIndex + 1) % kBaudCount;
        totalBytes = 0;
        startBaud(baudIndex);
    }

    yield();
}

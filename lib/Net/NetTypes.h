// SPDX-License-Identifier: MIT
//
// NetTypes — how a publish attempt can fail, and what to do about it.
//
// Pure: no Arduino.h, no network, no globals. The transport layer is a thin
// wrapper that calls into here, which is what keeps the decisions testable on
// the host while the socket code stays untestable and uninteresting.
//
// The distinction this module exists to draw: a failed publish is not one
// thing. "The server is down" and "the server read our payload and refused it"
// demand opposite responses. Retrying a rejected payload forever fills the
// spool with something that will never be accepted, and eventually pushes out
// readings that would have been. So failure is a typed enum with an explicit
// retryable() predicate, not a bool.
//
// See docs/integration/dashboard-contract.md.

#ifndef AGROSENSOR_NET_TYPES_H
#define AGROSENSOR_NET_TYPES_H

#include <stddef.h>
#include <stdint.h>

namespace net {

/// Why a publish did not succeed.
enum class PublishError : uint8_t {
    None = 0,      ///< accepted by the server
    NotConfigured, ///< no ingest URL or no device token
    Offline,       ///< no WiFi association; nothing was attempted
    Transport,     ///< connect/DNS/socket failure, or a negative client code
    Timeout,       ///< connected, but no reply inside the window
    Rejected,      ///< server understood and refused it (4xx)
    ServerError,   ///< server failed or asked us to slow down (5xx, 408, 429)
    TooLarge,      ///< payload exceeds what we are willing to send
};

/// Outcome of one attempt. `status` is the HTTP code when there was one, 0
/// otherwise — kept for logging, never for control flow.
struct PublishResult {
    PublishError error = PublishError::Offline;
    int status = 0;

    bool ok() const { return error == PublishError::None; }
};

/// Human-readable name for logging. Returns a static string, never null.
const char* errorName(PublishError e);

/// Maps an HTTP status (or a negative client error code) onto PublishError.
///
/// Lives here rather than in the transport so the mapping is host-testable and
/// the ARDUINO-guarded layer stays free of branching logic.
///
/// 408 and 429 are deliberately ServerError rather than Rejected: both mean
/// "try again", not "this payload is unacceptable".
PublishError classifyStatus(int httpCode);

/// Earliest Unix epoch this firmware will believe: 2020-01-01T00:00:00Z.
/// Anything below it is an unsynced clock, not a date.
constexpr uint32_t kMinPlausibleEpoch = 1577836800UL;

/// Whether `epoch` looks like a real synced clock rather than a boot-time zero
/// or a half-initialised SNTP value.
///
/// This gates the `ts` field. The contract says an absent `ts` means "server,
/// stamp this on arrival" — which is correct and useful. A *wrong* ts is worse
/// than no ts, because it silently misplaces the reading in the time series and
/// nothing downstream can detect it. Buffered readings make this sharper still:
/// a spooled entry carries its original ts precisely so an outage does not
/// collapse an hour of data onto one timestamp.
bool epochIsPlausible(uint32_t epoch);

/// Whether a failed payload is worth keeping.
///
/// False for Rejected, TooLarge and NotConfigured — retrying those changes
/// nothing, and spooling them costs a slot that a future reading needs. True
/// for the transient failures, which is the whole point of store-and-forward.
bool retryable(PublishError e);

} // namespace net

#endif // AGROSENSOR_NET_TYPES_H

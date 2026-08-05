#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Local stand-in for the AgroSmart ingest endpoint.

The real backend does not exist yet -- app/agro-app-backend/ is empty, there are
no API routes and no database schema (see docs/integration/dashboard-contract.md).
Phase F still has to be developed and, more importantly, *failure-tested*, so
this is the thing the node talks to in the meantime.

Its job is not to be a server. Its job is to misbehave on demand: the interesting
firmware paths are the ones that only run when delivery fails, and those are
exactly the paths nobody exercises if the endpoint always returns 200.

Usage
-----
    python tools/mock-ingest.py                     # always accept
    python tools/mock-ingest.py --fail-rate 0.5     # refuse half, 503
    python tools/mock-ingest.py --mode reject       # always 400 (permanent)
    python tools/mock-ingest.py --mode down         # accept, then hang up
    python tools/mock-ingest.py --latency 8         # answer slowly, trip timeouts
    python tools/mock-ingest.py --token secret123   # enforce X-Device-Token

Then point AGRO_INGEST_URL in include/config.h at this machine, e.g.
    #define AGRO_INGEST_URL "http://192.168.1.42:8080/api/ingest"
Use the LAN address, not localhost -- the request comes from the ESP8266.

What to check
-------------
  * a POST arrives with Content-Type: application/json and X-Device-Token
  * --mode reject       -> the node must NOT spool it (permanent failure)
  * --fail-rate / down  -> the node MUST spool it, and backoff must grow
  * restart after down  -> backlog drains oldest-first, each with its OWN ts
  * --latency 8         -> publish times out cleanly, no watchdog reset
"""

import argparse
import json
import random
import sys
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

ARGS = None
STATS = {"accepted": 0, "refused": 0, "unauthorised": 0, "first_seen": None}


def _summarise(body: bytes) -> str:
    """One line per reading, so a long soak is readable."""
    try:
        doc = json.loads(body)
    except (ValueError, UnicodeDecodeError):
        return f"  <unparseable {len(body)} bytes> {body[:120]!r}"

    readings = doc.get("readings", {})
    quality = doc.get("quality", {})
    diag = doc.get("diag", {})

    ts = doc.get("ts")
    when = time.strftime("%H:%M:%S", time.gmtime(ts)) + "Z" if ts else "no-ts(server-stamped)"

    flags = [k for k, v in quality.items() if v is True]
    npk = readings.get("npk", {})

    return (
        f"  v{doc.get('v')} {doc.get('sensorId')} {when}"
        f"  moist={readings.get('moisture')}"
        f"  temp={readings.get('temperature')}"
        f"  phSoil={readings.get('phSoil')}"
        f"  phWater={readings.get('phWater')}"
        f"  N/P/K={npk.get('nitrogen')}/{npk.get('phosphorus')}/{npk.get('potassium')}"
        f"  rssi={diag.get('rssi')}"
        f"  up={diag.get('uptime')}"
        f"  [{','.join(flags) if flags else '-'}]"
    )


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, fmt, *args):  # noqa: A003 - silence default access log
        pass

    def do_POST(self):  # noqa: N802 - name fixed by BaseHTTPRequestHandler
        length = int(self.headers.get("Content-Length", 0))
        body = self.rfile.read(length) if length else b""

        if STATS["first_seen"] is None:
            STATS["first_seen"] = time.time()

        token = self.headers.get("X-Device-Token", "")
        stamp = time.strftime("%H:%M:%S")

        if ARGS.latency:
            time.sleep(ARGS.latency)

        # Auth first: an unauthenticated write is the failure mode the whole
        # token scheme exists to prevent, so it must be visible in the log.
        if ARGS.token and token != ARGS.token:
            STATS["unauthorised"] += 1
            print(f"[{stamp}] 401 bad token {token!r}")
            self._reply(401, {"error": "bad token"})
            return

        if ARGS.mode == "down":
            STATS["refused"] += 1
            print(f"[{stamp}] --- hanging up mid-request (simulated outage)")
            self.close_connection = True
            return

        if ARGS.mode == "reject":
            STATS["refused"] += 1
            print(f"[{stamp}] 400 rejecting (permanent - node must NOT spool this)")
            self._reply(400, {"error": "rejected by mock"})
            return

        if ARGS.fail_rate and random.random() < ARGS.fail_rate:
            STATS["refused"] += 1
            print(f"[{stamp}] 503 refusing (transient - node MUST spool this)")
            self._reply(503, {"error": "try again"})
            return

        STATS["accepted"] += 1
        print(f"[{stamp}] 200 accepted  (token={'ok' if token else 'MISSING'})")
        print(_summarise(body))
        self._reply(200, {"ok": True})

    def do_GET(self):  # noqa: N802
        """Health check, so you can confirm reachability from a browser."""
        self._reply(200, {"ok": True, "stats": STATS})

    def _reply(self, code, payload):
        body = json.dumps(payload).encode()
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)


def main():
    global ARGS

    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--host", default="0.0.0.0",
                        help="bind address (default: all interfaces)")
    parser.add_argument("--port", type=int, default=8080)
    parser.add_argument("--mode", choices=["accept", "reject", "down"], default="accept",
                        help="accept=200, reject=400 permanent, down=hang up")
    parser.add_argument("--fail-rate", type=float, default=0.0,
                        help="probability of a transient 503 (0.0-1.0)")
    parser.add_argument("--latency", type=float, default=0.0,
                        help="seconds to stall before replying, to trip PUBLISH_TIMEOUT_MS")
    parser.add_argument("--token", default="",
                        help="require this exact X-Device-Token; empty disables the check")
    ARGS = parser.parse_args()

    server = ThreadingHTTPServer((ARGS.host, ARGS.port), Handler)
    print(f"mock ingest listening on http://{ARGS.host}:{ARGS.port}/  mode={ARGS.mode}"
          f" fail-rate={ARGS.fail_rate} latency={ARGS.latency}s"
          f" token={'enforced' if ARGS.token else 'not checked'}")
    print("point AGRO_INGEST_URL at this machine's LAN address, not localhost\n")

    try:
        server.serve_forever()
    except KeyboardInterrupt:
        print(f"\naccepted={STATS['accepted']} refused={STATS['refused']}"
              f" unauthorised={STATS['unauthorised']}")
        return 0


if __name__ == "__main__":
    sys.exit(main())

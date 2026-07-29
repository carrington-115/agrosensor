// SPDX-License-Identifier: MIT
//
// Template for secrets.h. Copy it, fill it in, and never commit the copy:
//
//   cp include/secrets.example.h include/secrets.h
//
// include/secrets.h is gitignored. This template is committed so a fresh clone
// knows what it needs.
//
// Note on WiFi credentials: WiFiManager provisions them at runtime through a
// captive portal, so in normal operation you do NOT need to hardcode them here.
// The defines below exist for bench work where a portal is a nuisance. Leaving
// them empty is the better default.

#ifndef AGROSENSOR_SECRETS_H
#define AGROSENSOR_SECRETS_H

// Optional bench-only WiFi credentials. Leave empty to use WiFiManager.
#define WIFI_SSID ""
#define WIFI_PASSWORD ""

// Per-device shared secret for the ingest endpoint.
//
// The device must NOT write directly to Supabase PostgREST with the app's
// publishable/anon key: no RLS policies exist on that project yet, so any
// open table would be world-writable. The intended shape is an ingest route
// that validates this token server-side and writes with a service-role key.
#define AGRO_DEVICE_TOKEN ""

#endif // AGROSENSOR_SECRETS_H

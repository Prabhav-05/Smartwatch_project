#pragma once

// =============================================================================
// secrets.example.h — template for your private WiFi credentials
// =============================================================================
// Copy this file to `secrets.h` (same directory) and fill in your own values:
//
//     cp secrets.example.h secrets.h
//
// `secrets.h` is git-ignored and must NEVER be committed. If you ever pushed
// real credentials, rotate the network password — a pushed secret is public.
//
// config.h includes secrets.h automatically when it exists and falls back to
// "CHANGE_ME" placeholders otherwise, so a fresh clone still compiles (it just
// cannot join WiFi).
// =============================================================================

#define WIFI_SSID     "your-network-name"
#define WIFI_PASSWORD "your-network-password"

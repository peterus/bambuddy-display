#pragma once
// Copy this file to include/secrets.h (gitignored) and fill in your values.
//
//   cp include/secrets.example.h include/secrets.h

/// Wi-Fi network (2.4 GHz only: the ESP32-S3 radio has no 5 GHz).
#define POCKET_WIFI_SSID "my-wifi"
#define POCKET_WIFI_PASSWORD "change-me"

/// Static IPv4: NOT used by the Zephyr firmware yet (planned). Skips DHCP
/// on every wake. Only use an address outside your router's DHCP pool. All
/// four or none.
// #define POCKET_WIFI_STATIC_IP "192.168.1.50"
// #define POCKET_WIFI_STATIC_GATEWAY "192.168.1.1"
// #define POCKET_WIFI_STATIC_SUBNET "255.255.255.0"
// #define POCKET_WIFI_STATIC_DNS "192.168.1.1"

/// Bambuddy base URL without trailing slash. Plain HTTP on the LAN is the
/// default; HTTPS works in principle but is slow and memory-hungry.
#define POCKET_BAMBUDDY_URL "http://192.168.1.10:8000"

/// Bambuddy API key (Settings → API keys). Read-only permissions suffice.
#define POCKET_BAMBUDDY_API_KEY "bb_xxxxxxxxxxxxxxxxxxxxxxxx"

/// Firmware update over Wi-Fi: NOT used by the Zephyr firmware yet (an
/// MCUboot-based update is planned; docs/ota.md). URL of the update
/// manifest, plain HTTP on the LAN.
// #define POCKET_OTA_URL "http://192.168.1.10:8080/pocket/manifest.json"
/// Public key for signed updates (recommended; ECDSA P-256, PEM). With it,
/// only manifests signed with the matching private key are installed.
// #define POCKET_OTA_PUBKEY "-----BEGIN PUBLIC KEY-----\nMFkw...\n-----END PUBLIC KEY-----\n"
/// Without a key, updates are only accepted with this explicit opt-in
/// (SHA-256 checks integrity, not who built the image).
// #define POCKET_OTA_ALLOW_UNSIGNED

#pragma once
// OPTIONAL developer seed of the device config. Not needed: the firmware
// builds without it and the device is configured on the device itself
// (serial shell `pocket config set ...`, docs/zephyr.md "Device
// configuration"; later the GUI).
//
// If include/secrets.h exists (gitignored), its values are saved as the
// device config on the first boot of an EMPTY config store only. A stored
// config is never overwritten: to re-seed, `pocket config reset` is not
// enough (it stores an empty config); erase the settings partition or
// change the values with `pocket config set`.
//
//   cp include/secrets.example.h include/secrets.h
//
// The seed is used only if Wi-Fi, URL and key are all set and valid; a
// value the device rejects is named (never shown) in the boot log.

/// Wi-Fi network (2.4 GHz only: the ESP32-S3 radio has no 5 GHz).
#define POCKET_WIFI_SSID "my-wifi"
#define POCKET_WIFI_PASSWORD "change-me"

/// Bambuddy base URL without trailing slash. Plain HTTP on the LAN.
#define POCKET_BAMBUDDY_URL "http://192.168.1.10:8000"

/// Bambuddy API key (Settings → API keys). Read-only permissions suffice.
#define POCKET_BAMBUDDY_API_KEY "bb_xxxxxxxxxxxxxxxxxxxxxxxx"

/// Optional: SNTP server and IANA time zone (defaults in include/config.h;
/// a known European zone also sets the UTC offset and the DST rule).
// #define POCKET_NTP_SERVER "pool.ntp.org"
// #define POCKET_TIME_ZONE "Europe/Vienna"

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

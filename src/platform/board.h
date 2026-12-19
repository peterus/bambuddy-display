#pragma once
// The board the firmware is built for: one set of type names per board, so
// src/main.cpp wires every board the same way. Selected by build flag
// (POCKET_BOARD_CYD; a CrowPanel adds its own block). Device builds only.

#include <stddef.h>
#include <stdint.h>

#if defined(POCKET_BOARD_CYD)

#include "platform/esp32/cyd/cyd_board.h"

namespace pocket {
namespace board {

using Power = cyd::CydPower;
using Clock = esp32::Esp32Clock;
using StateStore = esp32::Esp32RtcStore;
using Touch = cyd::CydTouch;
using Buzzer = cyd::CydBuzzer;
using Battery = esp32::NoBattery;
using Light = cyd::CydLight;
using NorFlash = esp32::Esp32PartitionFlash;
using Wifi = esp32::Esp32Wifi;
using StaticIp = esp32::StaticIp;
using TimeSync = esp32::Esp32TimeSync;
using TcpConnection = esp32::Esp32TcpConnection;
using OtaInstaller = esp32::Esp32OtaInstaller;
using SignatureVerifier = esp32::Esp32SignatureVerifier;

constexpr esp32::FlashRegion kSettingsFlash = esp32::FlashRegion::Settings;
constexpr esp32::FlashRegion kPowerLogFlash = esp32::FlashRegion::PowerLog;
constexpr esp32::FlashRegion kOtaStageFlash = esp32::FlashRegion::OtaStage;
constexpr uint32_t kMaxImageSize = esp32::kMaxImageSize;
/// The CYD has an LDR (auto brightness) but no accelerometer.
constexpr bool kHasLightSensor = true;
constexpr bool kHasMotion = false;
/// Bytes the persisted app state may use.
constexpr size_t kStateStoreBytes = esp32::kRtcStoreBytes;

/// Board setup after Power::begin().
inline void begin() { cyd::begin(); }
/// Every loop pass.
inline void loop(uint32_t nowMs) { esp32::confirmFirmware(nowMs); }
/// Heap figures for the info page.
inline void heapStats(uint32_t& freeBytes, uint32_t& largest, uint32_t& minFree) {
  esp32::heapStats(freeBytes, largest, minFree);
}

}  // namespace board
}  // namespace pocket

#else
#error "No board selected: build one of the envs in platformio.ini (e.g. -e cyd)"
#endif

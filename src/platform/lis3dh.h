#pragma once
// LIS3DH(TR) register values for wake by motion (no I/O here, so the values
// are host-tested; the Wio driver in platform/wio/wio_power.cpp writes them).
//
// Detector: low-power mode, 25 Hz, ±2 g, all three axes; interrupt
// generator 1 on the high-pass filtered signal (gravity and slow drift
// removed), OR of the X/Y/Z "high" events, latched, routed to INT1 (push-pull,
// active high). See docs/power.md "Wake by motion" for the sources.

#include <stddef.h>
#include <stdint.h>

#include "core/motion.h"

namespace pocket {
namespace lis3dh {

/// 7-bit I2C addresses: SDO/SA0 low, then high. The Wio's is not documented
/// consistently, so the driver probes both (WHO_AM_I).
constexpr uint8_t kAddresses[] = {0x18, 0x19};

constexpr uint8_t kWhoAmI = 0x0F;
constexpr uint8_t kWhoAmIValue = 0x33;
constexpr uint8_t kCtrlReg1 = 0x20;
constexpr uint8_t kCtrlReg2 = 0x21;
constexpr uint8_t kCtrlReg3 = 0x22;
constexpr uint8_t kCtrlReg4 = 0x23;
constexpr uint8_t kCtrlReg5 = 0x24;
constexpr uint8_t kCtrlReg6 = 0x25;
/// Reading it resets the high-pass filter (normal HP mode).
constexpr uint8_t kReference = 0x26;
constexpr uint8_t kInt1Cfg = 0x30;
/// Reading it clears the latched interrupt.
constexpr uint8_t kInt1Src = 0x31;
constexpr uint8_t kInt1Ths = 0x32;
constexpr uint8_t kInt1Duration = 0x33;

/// CTRL_REG1: ODR 25 Hz (0011), LPen, Z/Y/X enabled.
constexpr uint8_t kCtrlReg1LowPower25Hz = 0x3F;
/// CTRL_REG1: ODR 0 = power-down.
constexpr uint8_t kCtrlReg1PowerDown = 0x00;
/// CTRL_REG2: normal HP mode, lowest cut-off (HPCF 00), filter on IA1 only.
constexpr uint8_t kCtrlReg2HpIa1 = 0x01;
/// CTRL_REG3: I1_IA1, interrupt generator 1 on the INT1 pin.
constexpr uint8_t kCtrlReg3Ia1 = 0x40;
/// CTRL_REG5: LIR_INT1, INT1 stays high until INT1_SRC is read.
constexpr uint8_t kCtrlReg5LatchInt1 = 0x08;
/// INT1_CFG: OR of ZHIE, YHIE, XHIE (AOI = 0, 6D = 0).
constexpr uint8_t kInt1CfgMotion = 0x2A;
/// Output data rate of the detector (duration LSB = 1 / ODR).
constexpr uint16_t kOdrHz = 25;
/// INT1_THS LSB at ±2 g.
constexpr uint16_t kThsLsbMg = 16;

struct RegWrite {
  uint8_t reg;
  uint8_t value;
};

/// INT1 threshold and minimum duration of one sensitivity.
struct Int1Threshold {
  uint8_t ths;       ///< LSB = kThsLsbMg
  uint8_t duration;  ///< samples (LSB = 1 / kOdrHz); 0 = one sample suffices
};

/// Unknown values map to Medium.
Int1Threshold thresholdFor(MotionSensitivity s);

constexpr size_t kMotionSetupCount = 9;

/// Register writes, in order, that configure the detector with the interrupt
/// still disabled (INT1_CFG 0 first). The driver then resets the high-pass
/// filter (read kReference), writes kInt1CfgMotion and clears the latch
/// (read kInt1Src).
void motionSetup(MotionSensitivity s, RegWrite (&out)[kMotionSetupCount]);

// --- Driver state across resets (kept in the Wio's wake marker) ---------------

constexpr uint8_t kStateOn = 0x01;      ///< the sensor may be running
constexpr uint8_t kStateBusy = 0x02;    ///< I2C with the sensor in progress
constexpr uint8_t kStateFailed = 0x04;  ///< I2C hung once: no more tries until power-on

enum class ResetKind : uint8_t {
  PowerOn,   ///< power-on / brown-out
  Watchdog,  ///< watchdog reset
  Other,     ///< wake reset, reset button, flashing
};

/// State after a reset. A watchdog reset during I2C (Busy) latches Failed,
/// so a stuck bus costs one reset and the device still sleeps afterwards.
/// Every other reset drops a stale Busy; power-on also clears Failed.
uint8_t stateAfterReset(uint8_t state, ResetKind reset);

enum class Action : uint8_t {
  None,       ///< no I2C at all
  Arm,        ///< configure the motion detector
  PowerDown,  ///< it may still be running from an earlier sleep
};

/// What the driver does before a sleep.
Action actionFor(uint8_t state, bool motionWanted);

/// Detector off, INT1 released, sensor in power-down.
constexpr RegWrite kPowerDown[] = {
    {kInt1Cfg, 0},
    {kCtrlReg3, 0},
    {kCtrlReg1, kCtrlReg1PowerDown},
};

}  // namespace lis3dh
}  // namespace pocket

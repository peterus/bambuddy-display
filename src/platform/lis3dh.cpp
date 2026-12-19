#include "platform/lis3dh.h"

namespace pocket {
namespace lis3dh {

Int1Threshold thresholdFor(MotionSensitivity s) {
  // Lifting a handheld is a push of a few hundred mg over a few hundred ms;
  // table vibrations (a printer on the same desk) are short and small.
  switch (s) {
    case MotionSensitivity::Low:
      return {16, 3};  // 256 mg for 120 ms
    case MotionSensitivity::High:
      return {4, 1};   // 64 mg for 40 ms
    case MotionSensitivity::Medium:
    case MotionSensitivity::End:
      break;
  }
  return {8, 2};       // 128 mg for 80 ms
}

void motionSetup(MotionSensitivity s, RegWrite (&out)[kMotionSetupCount]) {
  const Int1Threshold t = thresholdFor(s);
  out[0] = {kInt1Cfg, 0};
  out[1] = {kCtrlReg1, kCtrlReg1LowPower25Hz};
  out[2] = {kCtrlReg2, kCtrlReg2HpIa1};
  out[3] = {kCtrlReg3, kCtrlReg3Ia1};
  out[4] = {kCtrlReg4, 0};  // ±2 g, no BDU, no self-test
  out[5] = {kCtrlReg5, kCtrlReg5LatchInt1};
  out[6] = {kCtrlReg6, 0};  // INT pins active high
  out[7] = {kInt1Ths, t.ths};
  out[8] = {kInt1Duration, t.duration};
}

uint8_t stateAfterReset(uint8_t state, ResetKind reset) {
  switch (reset) {
    case ResetKind::PowerOn:
      return static_cast<uint8_t>(state & kStateOn);
    case ResetKind::Watchdog:
      if ((state & kStateBusy) != 0) return kStateOn | kStateFailed;
      return state;
    case ResetKind::Other:
      break;
  }
  return static_cast<uint8_t>(state & ~kStateBusy);
}

Action actionFor(uint8_t state, bool motionWanted) {
  if ((state & kStateFailed) != 0) return Action::None;
  if (motionWanted) return Action::Arm;
  if ((state & kStateOn) != 0) return Action::PowerDown;
  return Action::None;
}

}  // namespace lis3dh
}  // namespace pocket

#pragma once
// Serial shell commands for the device config (CONFIG_POCKET_SHELL,
// docs/zephyr.md "Device configuration"):
//
//   pocket config list | get <key> | set <key> [<value>] | reset
//   pocket wifi scan
//
// The commands run on the shell thread and only talk to the ConfigService
// (src/app/config_service.h); the app thread applies, saves and scans.

#include "app/config_service.h"

namespace pocket {
namespace zp {

#ifdef CONFIG_POCKET_SHELL
/// Hands the config to the shell commands (before that they answer "not
/// ready").
void shellAttach(ConfigService& config);
#else
inline void shellAttach(ConfigService& /*config*/) {}
#endif

}  // namespace zp
}  // namespace pocket

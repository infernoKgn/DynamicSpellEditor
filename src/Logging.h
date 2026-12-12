#pragma once

#include <string>

namespace DSE::Logging {

// Rotating debug log for field troubleshooting (audit item P2-7).
//
// spdlog with a rotating file sink: 5 MiB per file, 3 files kept
// (DSE_debug.log, DSE_debug.log.1, DSE_debug.log.2) so a long session cannot
// fill the disk. Default level is *info*: lifecycle events, hook status,
// errors and hotkey results. When the user switches on verbose logging in the
// menu, the level drops to *debug*, which additionally records per-cast
// bookkeeping (cost overrides, reserve ticks, magicka drops, despawned
// summons).
//
// Init() must run once from SKSEPluginLoad before the first log statement.
// Repeated calls are no-ops, so misuse cannot crash the plugin.
void Init(bool a_verbose);

// Switch between info and debug level at runtime (menu checkbox).
void SetVerbose(bool a_verbose);

// Path of the active log file; empty if no writable location was found
// (logging then goes nowhere silently instead of failing the load).
const std::string& LogFilePath();

}  // namespace DSE::Logging
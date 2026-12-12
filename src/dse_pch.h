// Force-included into every translation unit of the plugin (see /FI in
// CMakeLists.txt). CommonLibSSE's auto-generated __<target>Plugin.cpp uses
// string_view literals ("..."sv) at global scope, but CommonLibSSE only
// imports std::literals inside its own namespaces (SKSE/RE/REL). This header
// makes those literals available globally so the generated file compiles.
#pragma once

// SKSE.h -> Impl/PCH.h sets up the stl/WinAPI aliases and the base includes
// (<windows.h>, <span>) that CommonLibSSE's public headers (e.g. REL/Relocation.h)
// rely on. The auto-generated __<target>Plugin.cpp includes REL/Relocation.h before
// SKSE/SKSE.h, which would otherwise fail to compile; force-including SKSE.h here
// guarantees the base is ready first (the generated file's later includes become
// harmless no-ops thanks to #pragma once).
#include <SKSE/SKSE.h>

#include <string_view>
#include <cstdint>

using namespace std::literals;
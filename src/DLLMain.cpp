#include <SKSE/SKSE.h>

#include <filesystem>  // std::filesystem::path
#include <fstream>     // std::ifstream / std::ofstream
#include <string>      // std::string
#include <vector>      // std::vector

#include "CastHandler.h"
#include "Config.h"
#include "Logging.h"
#include "MenuUI.h"

#include <spdlog/spdlog.h>

// Fallback for builds that did not pass the version define from CMakeLists.
#ifndef DSE_VERSION_STRING
#define DSE_VERSION_STRING "unknown"
#endif


namespace {

    // The framework bakes Cyrillic / Chinese glyphs into the fonts it loads
    // only when the matching glyph-range flags are enabled in its ini. Our DLL
    // loads before the framework (alphabetical order), so flipping the flags
    // here is picked up by the framework's config load in the same launch.
    // Users who want the ranges off can re-disable them in the framework's own
    // settings; the flags are re-enabled on the next launch of this plugin.
    void EnsureFrameworkGlyphFlags()
    {
        const std::filesystem::path iniPath("Data/SKSE/Plugins/SKSEMenuFramework.ini");
        std::ifstream in(iniPath);
        if (!in) {
            return;  // framework not installed: nothing to configure
        }

        std::vector<std::string> lines;
        std::string line;
        while (std::getline(in, line)) {
            lines.push_back(line);
        }
        in.close();

        auto trimmed = [](const std::string& a_line) {
            std::size_t begin = a_line.find_first_not_of(" \t");
            if (begin == std::string::npos) {
                return std::string();
            }
            std::size_t end = a_line.find_last_not_of(" \t\r");
            return a_line.substr(begin, end - begin + 1);
        };

        // Locate the [Fonts] section header.
        std::size_t headerIdx = std::string::npos;
        for (std::size_t i = 0; i < lines.size(); ++i) {
            if (trimmed(lines[i]) == "[Fonts]") {
                headerIdx = i;
                break;
            }
        }

        if (headerIdx == std::string::npos) {
            lines.push_back("");
            lines.push_back("[Fonts]");
            lines.push_back("EnableCyrillic = true");
            lines.push_back("EnableChinese = true");
        } else {
            // Scan the section body, remembering where it ends so missing keys
            // can be appended inside it.
            bool haveCyrillic = false;
            bool haveChinese = false;
            std::size_t lastInSection = headerIdx;
            for (std::size_t i = headerIdx + 1; i < lines.size(); ++i) {
                const std::string t = trimmed(lines[i]);
                if (!t.empty() && t.front() == '[') {
                    break;
                }
                lastInSection = i;
                if (t.rfind("EnableCyrillic", 0) == 0) {
                    haveCyrillic = true;
                } else if (t.rfind("EnableChinese", 0) == 0) {
                    haveChinese = true;
                }
            }
            if (!haveChinese) {
                lines.insert(lines.begin() + static_cast<long>(lastInSection) + 1, "EnableChinese = true");
            }
            if (!haveCyrillic) {
                lines.insert(lines.begin() + static_cast<long>(headerIdx) + 1, "EnableCyrillic = true");
            }

            // Force both flags on (see comment above).
            for (std::string& l : lines) {
                const std::string t = trimmed(l);
                if (t.rfind("EnableCyrillic", 0) == 0) {
                    l = "EnableCyrillic = true";
                } else if (t.rfind("EnableChinese", 0) == 0) {
                    l = "EnableChinese = true";
                }
            }
        }

        std::ofstream out(iniPath, std::ios::trunc);
        if (!out) {
            return;
        }
        for (const std::string& l : lines) {
            out << l << '\n';
        }
    }

    void MessagingListener(SKSE::MessagingInterface::Message* a_msg)
    {
        if (!a_msg) {
            return;
        }
        switch (a_msg->type) {
        case SKSE::MessagingInterface::kPostLoadGame:
        case SKSE::MessagingInterface::kNewGame:
        case SKSE::MessagingInterface::kDataLoaded:
            // Consumed by the frame loop on the main thread.
            DSE::RequestSpellRefresh();
            break;
        default:
            break;
        }
    }

    // Runs once on the main thread after every plugin has loaded (SKSE tasks are
    // dispatched after SKSEPluginLoad for all DLLs). Registers the menu, then
    // starts the per-frame loop. SKSE's AddTask is one-shot, so it cannot drive a
    // per-frame loop itself; the frame loop lives on the menu framework's render
    // event (see DSE::StartFrameLoop). If the framework somehow is not loaded yet,
    // re-queue this bootstrap for a bounded number of retries.
    void BootstrapTask()
    {
        static int attempts = 0;

        // Install the exact-cost vtable hook once, on the main thread, after the
        // address library is up. Managed mode-B spells will then display and
        // charge exactly their configured drainAmount (see CastHandler.cpp).
        DSE::InstallSpellCostHook();

        if (DSE::RegisterMenu()) {
            DSE::StartFrameLoop();
            return;
        }

        if (++attempts < 60) {
            if (auto* task = SKSE::GetTaskInterface()) {
                task->AddTask(&BootstrapTask);
            }
        }
    }

}  // namespace

SKSEPluginLoad(const SKSE::LoadInterface* a_skse)
{
    // Initializes REL and loads the address library (versionlib-*.bin). This is
    // a hard requirement: without the matching .bin the process terminates.
    SKSE::Init(a_skse);

    // Load any existing configuration.
    DSE::Config::GetSingleton()->Load();

    // Rotating debug log for troubleshooting (see Logging.h). Initialized here,
    // before any spdlog call; the verbose flag lives in the config file, so the
    // setting survives restarts. The banner makes a user report matchable to
    // the exact build and shows where the log lives.
    DSE::Logging::Init(DSE::Config::GetSingleton()->IsVerboseLogging());
    spdlog::info("DynamicSpellEditor {} loaded (SKSE plugin)", DSE_VERSION_STRING);
    if (!DSE::Logging::LogFilePath().empty()) {
        spdlog::info("debug log: {}", DSE::Logging::LogFilePath());
    }

    // Enable the framework's Cyrillic / Chinese glyph ranges so the bundled
    // language fonts render (see EnsureFrameworkGlyphFlags).
    EnsureFrameworkGlyphFlags();

    // React to game load / new game events.
    if (auto* messaging = SKSE::GetMessagingInterface()) {
        messaging->RegisterListener(&MessagingListener);
    }

    // Defer menu registration + frame-loop startup to the first main-thread tick,
    // by which point SKSE Menu Framework (if installed) has finished loading.
    if (auto* task = SKSE::GetTaskInterface()) {
        task->AddTask(&BootstrapTask);
    }

    return true;
}
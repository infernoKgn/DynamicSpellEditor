#include "Logging.h"

#include <spdlog/sinks/null_sink.h>
#include <spdlog/sinks/rotating_file_sink.h>
#include <spdlog/spdlog.h>

#include <windows.h>

#include <chrono>
#include <filesystem>
#include <memory>
#include <string>

namespace DSE::Logging {

namespace {
    constexpr std::string_view kLogFileName = "DSE_debug.log";
    constexpr std::size_t kMaxFileSize = 5 * 1024 * 1024;  // 5 MiB per file
    constexpr int kMaxFiles = 3;                           // .log + .1 + .2

    std::shared_ptr<spdlog::logger> g_logger;
    std::string g_logPath;

    // The previous hand-rolled logger preferred <game folder>/Data/SKSE/logs
    // (the process CWD is the game folder when Skyrim is started through
    // skse64_loader) and fell back to a folder next to the DLL. Keep the same
    // resolution order so the log stays where users already look for it.
    std::string ResolveLogPath()
    {
        std::error_code ec;

        // 1) CWD-relative: Data/SKSE/logs/DSE_debug.log.
        std::filesystem::path candidate = std::filesystem::path("Data/SKSE/logs") / kLogFileName;
        std::filesystem::create_directories(candidate.parent_path(), ec);
        if (!ec) {
            return candidate.string();
        }

        // 2) Relative to this DLL: <...>/Data/SKSE/Plugins -> <...>/Data/SKSE/logs.
        HMODULE module = nullptr;
        if (GetModuleHandleExW(
                GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                reinterpret_cast<LPCWSTR>(&ResolveLogPath),
                &module) &&
            module != nullptr) {
            wchar_t pathBuf[MAX_PATH] = {};
            if (GetModuleFileNameW(module, pathBuf, MAX_PATH) != 0) {
                std::filesystem::path dir =
                    std::filesystem::path(pathBuf).parent_path().parent_path() / "logs" / kLogFileName;
                std::filesystem::create_directories(dir.parent_path(), ec);
                if (!ec) {
                    return dir.string();
                }
            }
        }

        return {};
    }
}  // namespace

void Init(bool a_verbose)
{
    if (g_logger != nullptr) {
        return;  // already initialized; later calls are no-ops
    }

    g_logPath = ResolveLogPath();

    try {
        if (g_logPath.empty()) {
            // No writable location found: log nowhere rather than fail the load.
            g_logger =
                std::make_shared<spdlog::logger>("DSE", std::make_shared<spdlog::sinks::null_sink_mt>());
        } else {
            auto sink = std::make_shared<spdlog::sinks::rotating_file_sink_mt>(
                g_logPath, kMaxFileSize, kMaxFiles);
            g_logger = std::make_shared<spdlog::logger>("DSE", sink);
        }
    } catch (const spdlog::spdlog_ex&) {
        // Sink creation failed after all (locked file, permissions, ...).
        g_logger =
            std::make_shared<spdlog::logger>("DSE", std::make_shared<spdlog::sinks::null_sink_mt>());
        g_logPath.clear();
    }

    g_logger->set_pattern("%Y-%m-%d %H:%M:%S.%e [%l] %v");
    g_logger->set_level(a_verbose ? spdlog::level::debug : spdlog::level::info);
    g_logger->flush_on(spdlog::level::warn);  // errors/warnings hit the disk immediately

    spdlog::set_default_logger(g_logger);
    spdlog::flush_every(std::chrono::seconds(2));  // bounded loss window for debug lines
}

void SetVerbose(bool a_verbose)
{
    if (g_logger == nullptr) {
        return;  // Init() not called yet: nothing to retune
    }
    g_logger->set_level(a_verbose ? spdlog::level::debug : spdlog::level::info);
}

const std::string& LogFilePath()
{
    return g_logPath;
}

}  // namespace DSE::Logging
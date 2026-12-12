#include "Config.h"

#include <nlohmann/json.hpp>

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

namespace DSE {

namespace {
    // Relative to the game folder (SKSE's working directory).
    constexpr const char* kConfigRelPath = "Data/SKSE/Plugins/DynamicSpellEditor/config.json";
    constexpr auto kSaveDebounce = std::chrono::milliseconds(1000);
}  // namespace

std::string FormIDToKey(std::uint32_t formID)
{
    // 8 uppercase hex digits, e.g. 0x000135A2 -> "000135A2".
    char buf[9];
    std::snprintf(buf, sizeof(buf), "%08X", formID);
    return std::string(buf);
}

bool KeyToFormID(const std::string& key, std::uint32_t& out)
{
    if (key.size() != 8) {
        return false;
    }
    std::uint32_t value = 0;
    for (char c : key) {
        std::uint32_t digit = 0;
        if (c >= '0' && c <= '9') {
            digit = static_cast<std::uint32_t>(c - '0');
        } else if (c >= 'A' && c <= 'F') {
            digit = static_cast<std::uint32_t>(c - 'A' + 10);
        } else if (c >= 'a' && c <= 'f') {
            digit = static_cast<std::uint32_t>(c - 'a' + 10);
        } else {
            return false;
        }
        value = (value << 4) | digit;
    }
    out = value;
    return true;
}

Config* Config::GetSingleton()
{
    static Config instance;
    return &instance;
}

bool Config::Find(std::uint32_t formID, SpellConfig& out) const
{
    std::lock_guard lock(m_mutex);
    auto it = m_spells.find(FormIDToKey(formID));
    if (it == m_spells.end()) {
        return false;
    }
    out = it->second;
    return true;
}

bool Config::IsManaged(std::uint32_t formID) const
{
    std::lock_guard lock(m_mutex);
    auto it = m_spells.find(FormIDToKey(formID));
    return it != m_spells.end() && it->second.enabled;
}

bool Config::IsVanillaExcluded() const
{
    std::lock_guard lock(m_mutex);
    return m_excludeVanilla;
}

int Config::GetResetHotkey() const
{
    std::lock_guard lock(m_mutex);
    return m_resetHotkeyVk;
}

int Config::GetLanguage() const
{
    std::lock_guard lock(m_mutex);
    return m_language;
}

bool Config::IsShowAllSpells() const
{
    std::lock_guard lock(m_mutex);
    return m_showAllSpells;
}

bool Config::IsLearnSpells() const
{
    std::lock_guard lock(m_mutex);
    return m_learnSpells;
}

void Config::SetSpell(std::uint32_t formID, const SpellConfig& cfg)
{
    {
        std::lock_guard lock(m_mutex);
        m_spells[FormIDToKey(formID)] = cfg;
        m_dirty = true;
        m_dirtyTime = std::chrono::steady_clock::now();
    }
}

void Config::RemoveSpell(std::uint32_t formID)
{
    {
        std::lock_guard lock(m_mutex);
        m_spells.erase(FormIDToKey(formID));
        m_dirty = true;
        m_dirtyTime = std::chrono::steady_clock::now();
    }
}

void Config::SetVanillaExcluded(bool v)
{
    {
        std::lock_guard lock(m_mutex);
        m_excludeVanilla = v;
        m_dirty = true;
        m_dirtyTime = std::chrono::steady_clock::now();
    }
}

void Config::SetResetHotkey(int vk)
{
    {
        std::lock_guard lock(m_mutex);
        m_resetHotkeyVk = vk;
        m_dirty = true;
        m_dirtyTime = std::chrono::steady_clock::now();
    }
}

void Config::SetLanguage(int v)
{
    {
        std::lock_guard lock(m_mutex);
        if (v < 0 || v > 2) {
            v = 0;
        }
        m_language = v;
        m_dirty = true;
        m_dirtyTime = std::chrono::steady_clock::now();
    }
}

void Config::SetShowAllSpells(bool v)
{
    {
        std::lock_guard lock(m_mutex);
        m_showAllSpells = v;
        m_dirty = true;
        m_dirtyTime = std::chrono::steady_clock::now();
    }
}

void Config::SetLearnSpells(bool v)
{
    {
        std::lock_guard lock(m_mutex);
        m_learnSpells = v;
        m_dirty = true;
        m_dirtyTime = std::chrono::steady_clock::now();
    }
}

bool Config::IsReserveMana() const
{
    std::lock_guard lock(m_mutex);
    return m_reserveMana;
}

void Config::SetReserveMana(bool v)
{
    {
        std::lock_guard lock(m_mutex);
        m_reserveMana = v;
        m_dirty = true;
        m_dirtyTime = std::chrono::steady_clock::now();
    }
}

bool Config::IsApplyCostReductions() const
{
    std::lock_guard lock(m_mutex);
    return m_applyCostReductions;
}

void Config::SetApplyCostReductions(bool v)
{
    {
        std::lock_guard lock(m_mutex);
        m_applyCostReductions = v;
        m_dirty = true;
        m_dirtyTime = std::chrono::steady_clock::now();
    }
}

bool Config::IsVerboseLogging() const
{
    std::lock_guard lock(m_mutex);
    return m_verboseLogging;
}

void Config::SetVerboseLogging(bool v)
{
    {
        std::lock_guard lock(m_mutex);
        m_verboseLogging = v;
        m_dirty = true;
        m_dirtyTime = std::chrono::steady_clock::now();
    }
}

void Config::MarkDirty()
{
    std::lock_guard lock(m_mutex);
    m_dirty = true;
    m_dirtyTime = std::chrono::steady_clock::now();
}

bool Config::Load()
{
    std::lock_guard lock(m_mutex);
    const auto path = std::filesystem::path(kConfigRelPath);
    std::ifstream file(path);
    if (!file.is_open()) {
        return false;
    }

    try {
        nlohmann::json j;
        file >> j;

        m_spells.clear();
        m_excludeVanilla = j.value("excludeVanilla", false);
        m_resetHotkeyVk = j.value("resetHotkey", 0);
        m_language = j.value("language", 0);
        if (m_language < 0 || m_language > 2) {
            m_language = 0;
        }
        m_showAllSpells = j.value("showAllSpells", false);
        m_learnSpells = j.value("learnSpells", false);
        m_reserveMana = j.value("reserveMana", false);
        m_applyCostReductions = j.value("applyCostReductions", false);
        m_verboseLogging = j.value("verboseLogging", false);

        if (j.contains("spells") && j["spells"].is_object()) {
            for (auto& [key, value] : j["spells"].items()) {
                if (!value.is_object()) {
                    continue;
                }
                std::uint32_t formID = 0;
                if (!KeyToFormID(key, formID)) {
                    continue;
                }
                SpellConfig cfg;
                cfg.enabled = value.value("enabled", false);
                cfg.mode = static_cast<SpellMode>(value.value("mode", 0));
                cfg.drainAmount = value.value("drainAmount", 0.0f);
                cfg.durationOverride = value.value("durationOverride", -1.0f);
                m_spells[key] = cfg;
            }
        }
        m_dirty = false;
        return true;
    } catch (const std::exception&) {
        // Corrupt file: start fresh rather than crashing.
        m_spells.clear();
        m_excludeVanilla = false;
        m_resetHotkeyVk = 0;
        m_language = 0;
        m_showAllSpells = false;
        m_learnSpells = false;
        m_reserveMana = false;
        m_applyCostReductions = false;
        m_verboseLogging = false;
        return false;
    }
}

void Config::Save()
{
    std::lock_guard lock(m_mutex);
    SaveImpl();
    m_dirty = false;
}

void Config::TickSave()
{
    std::lock_guard lock(m_mutex);
    if (!m_dirty) {
        return;
    }
    if (std::chrono::steady_clock::now() - m_dirtyTime < kSaveDebounce) {
        return;
    }
    SaveImpl();
    m_dirty = false;
}

std::string Config::GetConfigPath() const
{
    return std::string(kConfigRelPath);
}

void Config::SaveImpl()
{
    // Build the JSON document.
    nlohmann::json j;
    j["excludeVanilla"] = m_excludeVanilla;
    j["resetHotkey"] = m_resetHotkeyVk;
    j["language"] = m_language;
    j["showAllSpells"] = m_showAllSpells;
    j["learnSpells"] = m_learnSpells;
    j["reserveMana"] = m_reserveMana;
    j["applyCostReductions"] = m_applyCostReductions;
    j["verboseLogging"] = m_verboseLogging;


    auto& spellsJson = j["spells"];
    for (const auto& [key, cfg] : m_spells) {
        spellsJson[key] = {
            { "enabled", cfg.enabled },
            { "mode", static_cast<int>(cfg.mode) },
            { "drainAmount", cfg.drainAmount },
            { "durationOverride", cfg.durationOverride },
        };
    }

    // Ensure the directory exists, then write.
    try {
        const auto path = std::filesystem::path(kConfigRelPath);
        if (path.has_parent_path()) {
            std::filesystem::create_directories(path.parent_path());
        }
        std::ofstream file(path, std::ios::trunc);
        if (!file.is_open()) {
            return;
        }
        file << j.dump(4);
    } catch (const std::exception&) {
        // If the disk write fails there's nothing useful we can do.
    }
}

}  // namespace DSE
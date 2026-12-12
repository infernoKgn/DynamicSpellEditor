#pragma once

#include <chrono>
#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>

namespace DSE {

// Behaviour mode for a managed spell.
enum class SpellMode : int {
    // Mode A: leave the spell completely alone (standard magicka cost).
    kStandard = 0,
    // Mode B: the spell's magicka cost is overridden to the configured amount
    // (the game charges it natively on every cast, affordability check
    // included). With the reserve option on, the amount additionally stays
    // reserved while the effect is active.
    kDrain = 1,
};

// Per-spell user configuration, keyed by FormID in the JSON file.
struct SpellConfig {
    bool enabled = false;              // is this spell managed at all?
    SpellMode mode = SpellMode::kStandard;
    float drainAmount = 0.0f;          // the spell's magicka cost in mode B (charged on every cast)
    float durationOverride = -1.0f;    // seconds; -1 = keep vanilla duration

    bool valid() const {
        return drainAmount >= 0.0f && (durationOverride >= 0.0f || durationOverride < -0.5f);
    }
};

// Helpers to convert a FormID <-> JSON object key ("0x135A2" style, 8 hex).
std::string FormIDToKey(std::uint32_t formID);
bool KeyToFormID(const std::string& key, std::uint32_t& out);

// Singleton holding the whole configuration. Thread-safe for reads/writes;
// persistence is debounced (see TickSave) so rapid menu edits don't thrash disk.
class Config {
public:
    static Config* GetSingleton();

    // --- Queries (take the lock) ---
    bool Find(std::uint32_t formID, SpellConfig& out) const;
    bool IsManaged(std::uint32_t formID) const;   // entry exists && enabled
    bool IsVanillaExcluded() const;

    // Virtual-key code (Win32 GetAsyncKeyState namespace) of the "reset all
    // active spells" hotkey; 0 = unbound.
    int GetResetHotkey() const;

    // Interface language: 0 = English, 1 = Russian, 2 = Chinese.
    int GetLanguage() const;

    // When true the spell list also includes sustained spells the player has
    // not learned yet (enumerated from all loaded mods).
    bool IsShowAllSpells() const;

    // When true, unlearned spells listed in the menu get a "Learn" button that
    // adds them to the player's spellbook straight from the menu (via the
    // game's own AddSpell API) — a testing aid for tuning mod spells.
    bool IsLearnSpells() const;

    // When true, the configured cost of active mode-B spells is *reserved*:
    // the player's magicka is clamped to (max - reserved), so regeneration
    // stops at the cap and the cap is released when the effect ends.
    bool IsReserveMana() const;

    // When false (default) a managed mode-B spell's final magicka cost is forced
    // to exactly drainAmount (the exact-cost hook overrides the game's
    // adjustments). When true the game's own cost calculation stands, i.e. the
    // caster's cost reductions (perks / gear / effects) are applied on top of the
    // configured base — the "vanilla" recalculation.
    bool IsApplyCostReductions() const;

    // When true, CastHandler writes per-cast bookkeeping (cost overrides,
    // reserve ticks, magicka drops) to the rotating debug log at debug level
    // (see Logging.h). Off by default; also toggled from the menu.
    bool IsVerboseLogging() const;

    // --- Mutations (mark dirty -> debounced save) ---
    void SetSpell(std::uint32_t formID, const SpellConfig& cfg);
    void RemoveSpell(std::uint32_t formID);
    void SetVanillaExcluded(bool v);
    void SetResetHotkey(int vk);
    void SetLanguage(int v);
    void SetShowAllSpells(bool v);
    void SetLearnSpells(bool v);
    void SetReserveMana(bool v);
    void SetApplyCostReductions(bool v);
    void SetVerboseLogging(bool v);

    // --- Persistence ---
    bool Load();          // load from disk at startup (returns false if absent)
    void Save();          // immediate save
    void MarkDirty();     // flag pending changes
    void TickSave();      // call every frame; saves once edits settle (~1s)
    std::string GetConfigPath() const;

private:
    Config() = default;
    void SaveImpl();      // write JSON; caller must hold the lock

    mutable std::mutex m_mutex;
    std::unordered_map<std::string, SpellConfig> m_spells;
    bool m_excludeVanilla = false;
    int m_resetHotkeyVk = 0;
    int m_language = 0;
    bool m_showAllSpells = false;
    bool m_learnSpells = false;
    bool m_reserveMana = false;
    bool m_applyCostReductions = false;
    bool m_verboseLogging = false;
    bool m_dirty = false;
    std::chrono::steady_clock::time_point m_dirtyTime{};
};

}  // namespace DSE
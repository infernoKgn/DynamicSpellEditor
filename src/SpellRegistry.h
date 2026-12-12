#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include <RE/S/SpellItem.h>

#include "Lang.h"

namespace DSE {

// A single sustained spell, resolved once at (re)load time. In "show all"
// mode the list also contains spells the player has not learned yet.
struct SpellInfo {
    RE::SpellItem* spell = nullptr;
    std::uint32_t formID = 0;
    std::string name;      // display name
    std::string modName;   // source mod file name (e.g. "MyMod.esp")
    bool vanilla = false;  // true if it comes from Skyrim.esm
    bool learned = true;   // false when listed in "show all" mode but unlearned
    School school = School::kMisc;              // magic-school category
    SubCategory subCategory = SubCategory::kNone;  // heuristic subdivision
};

// Enumerates sustained spells, filters them, and classifies each into a magic
// school plus a heuristic subcategory. Rebuilt on game load and whenever the
// known-spell count changes.
class SpellRegistry {
public:
    static SpellRegistry* GetSingleton();

    // Re-enumerate. Call on new game / load / data loaded.
    void Refresh();

    // Cheap per-frame change detection: if the player's known-spell list grew
    // or shrank (a spell was learned or unlearned mid-session), rebuild the
    // registry so new spells show up without a save/load cycle.
    void Tick();

    // Flat list, sorted by school, then subcategory, then name (the menu
    // renders the tree as these runs change).
    const std::vector<SpellInfo>& GetSpells() const { return m_spells; }

private:
    SpellRegistry() = default;

    std::vector<SpellInfo> m_spells;

    // Known-spell count at the time of the last Refresh(); compared by Tick().
    std::uint32_t m_lastSpellCount = 0;
};

}  // namespace DSE
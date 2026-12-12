#pragma once

// Localization for the Dynamic Spell Editor menu: English, Russian and
// Simplified Chinese. Every user-facing string goes through T()/TF(); the
// table lives in Lang.cpp. The active language is stored in the config
// ("language" field: 0 = English, 1 = Russian, 2 = Chinese).

#include <string>

namespace DSE {

// Interface languages, matching the config "language" field values.
enum class Language : int {
    kEnglish = 0,
    kRussian = 1,
    kChinese = 2,
};

// Magic-school categories used to group the spell tree. A spell belongs to the
// school of its first effect that has an associated magic skill; spells whose
// effects have none (abilities, powers, most mod additions) land in kMisc.
enum class School : int {
    kAlteration = 0,
    kConjuration = 1,
    kDestruction = 2,
    kIllusion = 3,
    kRestoration = 4,
    kMisc = 5,
    kCount = 6,
};

// Heuristic subcategories within a school (classification rules live in
// SpellRegistry.cpp). kNone = flat list, used for the Misc school.
enum class SubCategory : int {
    kNone = 0,
    kHealing,        // restoration: restore health
    kCuring,         // restoration: cure disease / poison / paralysis / addiction
    kTurnUndead,     // restoration: turn undead
    kWards,          // restoration: ward effects (primary AV = ward deflection/power)
    kDamage,         // destruction: detrimental effects
    kSummoning,      // conjuration: summon creature/familiar
    kReanimation,    // conjuration: reanimate corpses
    kBoundWeapons,   // conjuration: bound weapons
    kBanish,         // conjuration: banish
    kCalm,           // illusion: calm
    kFrenzy,         // illusion: frenzy
    kDemoralize,     // illusion: demoralize
    kInvisibility,   // illusion: invisibility
    kRally,          // illusion: rally
    kTelekinesis,    // alteration: telekinesis
    kUtility,        // alteration: locks, opens, light, detect life, ...
    kOther,          // school without a more specific match
    kCount,
};

namespace Lang {

// The language currently selected in the config.
Language Get();

// Localized string for a key. Falls back to English, then to the key itself.
std::string T(const char* a_key);

// Same, with a single %s placeholder replaced by a_arg.
std::string TF(const char* a_key, const char* a_arg);

// Native endonym of a language ("English", "Русский", "简体中文").
const char* NativeName(Language a_lang);

}  // namespace Lang
}  // namespace DSE
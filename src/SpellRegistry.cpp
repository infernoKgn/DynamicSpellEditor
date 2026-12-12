#include <SKSE/SKSE.h>

#include "SpellRegistry.h"

#include "Config.h"

#include <algorithm>
#include <cstdio>
#include <string>
#include <unordered_set>

#include <RE/A/Actor.h>
#include <RE/A/ActorValues.h>
#include <RE/E/Effect.h>
#include <RE/E/EffectArchetypes.h>
#include <RE/E/EffectSetting.h>
#include <RE/P/PlayerCharacter.h>
#include <RE/T/TESDataHandler.h>

namespace DSE {

namespace {

    // Resolve the source-mod file name for a FormID (top byte = mod index).
    std::string GetModName(std::uint32_t formID)
    {
        auto* dataHandler = RE::TESDataHandler::GetSingleton();
        if (!dataHandler) {
            return {};
        }
        const auto modIndex = static_cast<std::uint8_t>(formID >> 24);
        const auto* file = dataHandler->LookupLoadedModByIndex(modIndex);
        if (!file) {
            return {};
        }
        return std::string(file->GetFilename());
    }

    // A spell counts as "sustained" if at least one of its effects has a
    // duration (i.e. is not flagged kNoDuration). Instantaneous / no-duration
    // spells are irrelevant to the drain-and-restore mechanic.
    bool IsSustained(RE::SpellItem* spell)
    {
        if (!spell) {
            return false;
        }
        constexpr auto kNoDuration =
            static_cast<std::uint32_t>(RE::EffectSetting::EffectSettingData::Flag::kNoDuration);

        auto& effects = spell->effects;
        const std::uint32_t count = effects.size();
        for (std::uint32_t i = 0; i < count; ++i) {
            auto* effect = effects[i];
            if (!effect) {
                continue;
            }
            auto* base = effect->baseEffect;
            if (!base) {
                continue;
            }
            const auto flags = base->data.flags.underlying();
            if ((flags & kNoDuration) == 0) {
                return true;  // has a duration -> sustained
            }
        }
        return false;
    }

    std::string GetSpellName(RE::SpellItem* spell, std::uint32_t formID)
    {
        if (spell) {
            if (const auto* name = spell->GetFullName()) {
                if (*name != '\0') {
                    return std::string(name);
                }
            }
        }
        char buf[24];
        std::snprintf(buf, sizeof(buf), "Spell %08X", formID);
        return buf;
    }

    // Map an effect's associated magic skill to a school category.
    School SchoolFromSkill(RE::ActorValue a_skill)
    {
        switch (a_skill) {
        case RE::ActorValue::kAlteration:
            return School::kAlteration;
        case RE::ActorValue::kConjuration:
            return School::kConjuration;
        case RE::ActorValue::kDestruction:
            return School::kDestruction;
        case RE::ActorValue::kIllusion:
            return School::kIllusion;
        case RE::ActorValue::kRestoration:
            return School::kRestoration;
        default:
            return School::kMisc;
        }
    }

    // The school of a spell is the school of its first effect that has an
    // associated magic skill; spells without any (abilities, powers, most raw
    // mod additions) land in Misc.
    School SchoolOfSpell(RE::SpellItem* spell)
    {
        if (spell) {
            auto& effects = spell->effects;
            const std::uint32_t count = effects.size();
            for (std::uint32_t i = 0; i < count; ++i) {
                auto* effect = effects[i];
                if (!effect) {
                    continue;
                }
                auto* base = effect->baseEffect;
                if (!base) {
                    continue;
                }
                const School school = SchoolFromSkill(base->GetMagickSkill());
                if (school != School::kMisc) {
                    return school;
                }
            }
        }
        return School::kMisc;
    }

    // Heuristic signals collected from all effects of a spell, used to pick a
    // subcategory. This is best-effort: the game stores no explicit
    // "subcategory", so archetypes / primary actor values are interpreted.
    struct EffectSignals {
        bool healing = false;
        bool curing = false;
        bool turnUndead = false;
        bool ward = false;
        bool damage = false;
        bool summon = false;
        bool reanimate = false;
        bool boundWeapon = false;
        bool banish = false;
        bool calm = false;
        bool frenzy = false;
        bool demoralize = false;
        bool invisibility = false;
        bool rally = false;
        bool telekinesis = false;
        bool utility = false;
    };

    EffectSignals CollectSignals(RE::SpellItem* spell)
    {
        EffectSignals signals;
        if (!spell) {
            return signals;
        }
        using Arch = RE::EffectArchetypes::ArchetypeID;

        auto& effects = spell->effects;
        const std::uint32_t count = effects.size();
        for (std::uint32_t i = 0; i < count; ++i) {
            auto* effect = effects[i];
            if (!effect) {
                continue;
            }
            auto* base = effect->baseEffect;
            if (!base) {
                continue;
            }

            const auto primaryAV = base->data.primaryAV;
            // Restoration: healing restores health without being detrimental.
            if (primaryAV == RE::ActorValue::kHealth && !base->IsDetrimental()) {
                signals.healing = true;
            }
            // Wards have no archetype; their effects target the ward actor values.
            if (primaryAV == RE::ActorValue::kWardDeflection ||
                primaryAV == RE::ActorValue::kWardPower) {
                signals.ward = true;
            }
            if (base->IsDetrimental()) {
                signals.damage = true;
            }

            switch (base->GetArchetype()) {
            case Arch::kCureDisease:
            case Arch::kCureParalysis:
            case Arch::kCurePoison:
            case Arch::kCureAddiction:
                signals.curing = true;
                break;
            case Arch::kTurnUndead:
                signals.turnUndead = true;
                break;
            case Arch::kSummonCreature:
                signals.summon = true;
                break;
            case Arch::kReanimate:
                signals.reanimate = true;
                break;
            case Arch::kBoundWeapon:
                signals.boundWeapon = true;
                break;
            case Arch::kBanish:
                signals.banish = true;
                break;
            case Arch::kCalm:
                signals.calm = true;
                break;
            case Arch::kFrenzy:
                signals.frenzy = true;
                break;
            case Arch::kDemoralize:
                signals.demoralize = true;
                break;
            case Arch::kInvisibility:
                signals.invisibility = true;
                break;
            case Arch::kRally:
                signals.rally = true;
                break;
            case Arch::kTelekinesis:
                signals.telekinesis = true;
                break;
            case Arch::kLock:
            case Arch::kOpen:
            case Arch::kGuide:
            case Arch::kLight:
            case Arch::kNightEye:
            case Arch::kDetectLife:
                signals.utility = true;
                break;
            default:
                break;
            }
        }
        return signals;
    }

    // Pick the subcategory for a school given the collected effect signals.
    SubCategory SubCategoryOf(School a_school, const EffectSignals& a_signals)
    {
        using SC = SubCategory;
        switch (a_school) {
        case School::kRestoration:
            if (a_signals.healing) {
                return SC::kHealing;
            }
            if (a_signals.curing) {
                return SC::kCuring;
            }
            if (a_signals.turnUndead) {
                return SC::kTurnUndead;
            }
            if (a_signals.ward) {
                return SC::kWards;
            }
            return SC::kOther;
        case School::kDestruction:
            return a_signals.damage ? SC::kDamage : SC::kOther;
        case School::kConjuration:
            if (a_signals.summon) {
                return SC::kSummoning;
            }
            if (a_signals.reanimate) {
                return SC::kReanimation;
            }
            if (a_signals.boundWeapon) {
                return SC::kBoundWeapons;
            }
            if (a_signals.banish) {
                return SC::kBanish;
            }
            return SC::kOther;
        case School::kIllusion:
            if (a_signals.calm) {
                return SC::kCalm;
            }
            if (a_signals.frenzy) {
                return SC::kFrenzy;
            }
            if (a_signals.demoralize) {
                return SC::kDemoralize;
            }
            if (a_signals.invisibility) {
                return SC::kInvisibility;
            }
            if (a_signals.rally) {
                return SC::kRally;
            }
            return SC::kOther;
        case School::kAlteration:
            if (a_signals.telekinesis) {
                return SC::kTelekinesis;
            }
            if (a_signals.utility) {
                return SC::kUtility;
            }
            return SC::kOther;
        default:
            return SC::kNone;  // Misc: flat list, no subcategories.
        }
    }

    // Fill the classification fields of one registry entry.
    void Classify(SpellInfo& a_info)
    {
        a_info.school = SchoolOfSpell(a_info.spell);
        a_info.subCategory = SubCategoryOf(a_info.school, CollectSignals(a_info.spell));
    }

}  // namespace

SpellRegistry* SpellRegistry::GetSingleton()
{
    static SpellRegistry instance;
    return &instance;
}

void SpellRegistry::Refresh()
{
    m_spells.clear();

    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player) {
        return;
    }

    auto& runtime = player->GetActorRuntimeData();
    auto& addedSpells = runtime.addedSpells;
    const std::uint32_t knownCount = addedSpells.size();

    const bool showAll = Config::GetSingleton()->IsShowAllSpells();
    const bool excludeVanilla = Config::GetSingleton()->IsVanillaExcluded();

    // Known-form set: marks "learned" entries in show-all mode and prevents
    // duplicates when enumerating the full form array.
    std::unordered_set<std::uint32_t> known;
    known.reserve(knownCount * 2);
    for (std::uint32_t i = 0; i < knownCount; ++i) {
        if (addedSpells[i]) {
            known.insert(addedSpells[i]->GetFormID());
        }
    }

    // Pass 1: spells the player knows.
    for (std::uint32_t i = 0; i < knownCount; ++i) {
        auto* spell = addedSpells[i];
        if (!spell || !IsSustained(spell)) {
            continue;
        }

        const std::uint32_t formID = spell->GetFormID();
        auto modName = GetModName(formID);
        if (modName.empty()) {
            modName = "(unknown)";
        }
        const bool vanilla = (modName == "Skyrim.esm");
        if (vanilla && excludeVanilla) {
            continue;
        }

        SpellInfo info;
        info.spell = spell;
        info.formID = formID;
        info.name = GetSpellName(spell, formID);
        info.modName = std::move(modName);
        info.vanilla = vanilla;
        info.learned = true;
        Classify(info);
        m_spells.push_back(std::move(info));
    }

    // Pass 2 (show-all mode): every other sustained spell form in the load
    // order, learned or not. The config is keyed by FormID, so pre-configuring
    // an unlearned spell works the same as a learned one.
    if (showAll) {
        auto* dataHandler = RE::TESDataHandler::GetSingleton();
        if (dataHandler) {
            auto& allSpells = dataHandler->GetFormArray<RE::SpellItem>();
            const std::uint32_t count = allSpells.size();
            for (std::uint32_t i = 0; i < count; ++i) {
                auto* spell = allSpells[i];
                if (!spell) {
                    continue;
                }
                const std::uint32_t formID = spell->GetFormID();
                if (known.count(formID) != 0) {
                    continue;  // already listed in pass 1
                }
                if (!IsSustained(spell)) {
                    continue;
                }

                auto modName = GetModName(formID);
                if (modName.empty()) {
                    modName = "(unknown)";
                }
                const bool vanilla = (modName == "Skyrim.esm");
                if (vanilla && excludeVanilla) {
                    continue;
                }

                SpellInfo info;
                info.spell = spell;
                info.formID = formID;
                info.name = GetSpellName(spell, formID);
                info.modName = std::move(modName);
                info.vanilla = vanilla;
                info.learned = false;
                Classify(info);
                m_spells.push_back(std::move(info));
            }
        }
    }

    // School first, then subcategory, then name: the menu renders contiguous
    // runs as tree nodes.
    std::sort(m_spells.begin(), m_spells.end(), [](const SpellInfo& a, const SpellInfo& b) {
        if (a.school != b.school) {
            return static_cast<int>(a.school) < static_cast<int>(b.school);
        }
        if (a.subCategory != b.subCategory) {
            return static_cast<int>(a.subCategory) < static_cast<int>(b.subCategory);
        }
        return a.name < b.name;
    });

    // Remember the count so Tick() can detect later learn/unlearn changes.
    m_lastSpellCount = knownCount;
}

void SpellRegistry::Tick()
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player) {
        return;
    }
    const std::uint32_t count = player->GetActorRuntimeData().addedSpells.size();
    if (count != m_lastSpellCount) {
        Refresh();  // Refresh() resyncs m_lastSpellCount.
    }
}

}  // namespace DSE
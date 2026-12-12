// DynamicSpellEditor — in-game configuration menu.
//
// This translation unit includes the SKSE Menu Framework "fat header", which
// pulls in <windows.h> and references RE::InputEvent. <SKSE/SKSE.h> is included
// first so the RE / REL / SKSE infrastructure, the standard library, fmt/spdlog
// and the `sv` literal are all set up; the few extra headers the fat header
// needs (<atomic>, <cfloat>, <filesystem>, <cstddef>) and a forward declaration
// of RE::InputEvent are provided just before it.

#include <SKSE/SKSE.h>  // Must be first: RE/REL/SKSE + STL + fmt/spdlog + literals.

#include <atomic>      // std::atomic — used by the menu framework's WindowInterface.
#include <cfloat>      // FLT_MIN — used by the menu framework's default arguments.
#include <cstddef>     // std::size_t.
#include <cstdint>     // std::uint32_t and friends.
#include <cstdio>      // std::snprintf — hotkey label formatting.
#include <filesystem>  // std::filesystem — used by the menu framework's IsInstalled().
#include <string>      // std::string.

namespace RE {
class InputEvent;  // The menu framework's InputEventCallback takes RE::InputEvent*.
}  // namespace RE

#include <SKSEMenuFramework.h>

#include <RE/P/PlayerCharacter.h>  // PlayerCharacter::GetSingleton + Actor::AddSpell (learn button).

#include "CastHandler.h"
#include "Config.h"
#include "Lang.h"
#include "Logging.h"
#include "MenuUI.h"
#include "SpellRegistry.h"

namespace DSE {
namespace {

// Set once menu registration has succeeded. RegisterMenu() is gated on the
// framework module being loaded, so callers retry until this returns true.
bool g_registered = false;

// Set by RequestSpellRefresh() (called from the SKSE messaging listener, which
// may run off the main thread); consumed by FrameTick() on the main thread.
std::atomic<bool> g_refreshNeeded{ false };

// The framework render-event subscription that drives FrameTick(). Held for the
// process lifetime (SKSE plugins are never unloaded); the Model::Event destructor
// would unregister it, which we intentionally never invoke.
SKSEMenuFramework::Model::Event* g_frameEvent = nullptr;

// Per-frame main-thread tick, invoked by the menu framework's render event.
// Does everything the plugin needs on the main thread: rebuild the spell list
// on game-load events and whenever the known-spell count changes (learned /
// unlearned mid-session), poll the reset hotkey + maintain the drain / restore
// reconcile, and flush debounced config edits to disk.
void __stdcall FrameTick(SKSEMenuFramework::Model::EventType a_eventType)
{
    (void)a_eventType;

    if (g_refreshNeeded.exchange(false)) {
        SpellRegistry::GetSingleton()->Refresh();
        CastHandler::GetSingleton()->OnGameLoaded();
    }
    SpellRegistry::GetSingleton()->Tick();
    CastHandler::GetSingleton()->Tick();
    Config::GetSingleton()->TickSave();
}

// Human-readable name for a virtual-key code (best effort).
const char* VKName(int a_vk)
{
    static char buf[8];
    switch (a_vk) {
    case 0x09: return "Tab";
    case 0x1B: return "Esc";
    case 0x20: return "Space";
    case 0x21: return "PageUp";
    case 0x22: return "PageDown";
    case 0x23: return "End";
    case 0x24: return "Home";
    case 0x25: return "Left";
    case 0x26: return "Up";
    case 0x27: return "Right";
    case 0x28: return "Down";
    case 0x2D: return "Insert";
    case 0x2E: return "Delete";
    default: break;
    }
    if (a_vk >= 0x41 && a_vk <= 0x5A) {  // A-Z
        buf[0] = static_cast<char>(a_vk);
        buf[1] = '\0';
        return buf;
    }
    if (a_vk >= 0x30 && a_vk <= 0x39) {  // 0-9
        buf[0] = static_cast<char>(a_vk);
        buf[1] = '\0';
        return buf;
    }
    if (a_vk >= 0x70 && a_vk <= 0x7E) {  // F1-F15
        std::snprintf(buf, sizeof(buf), "F%d", a_vk - 0x70 + 1);
        return buf;
    }
    std::snprintf(buf, sizeof(buf), "0x%02X", a_vk);
    return buf;
}

// ---------------------------------------------------------------------------
// Fonts
//
// The framework's default font is ASCII-only: Cyrillic and Chinese would
// render as '?'. We deliberately do NOT touch the framework's font atlas from
// here: raw ImFont* pointers dangle whenever the framework rebuilds its atlas
// (that is what crashed 1.0.5/1.0.6). Instead we use the framework's own font
// pipeline: font files shipped in Data/SKSE/Plugins/Fonts are registered by
// the framework at startup, and PushFont(name)/Pop() switch the current font
// by name through its registry. Glyph coverage (Cyrillic / Chinese ranges) is
// controlled by SKSEMenuFramework.ini, which EnsureFrameworkGlyphFlags()
// enables on plugin load. If a font file is missing we keep the framework
// default — degraded but never broken.
// ---------------------------------------------------------------------------

// Font file names as registered by the framework (Data/SKSE/Plugins/Fonts).
const char* GetLanguageFontName()
{
    switch (Lang::Get()) {
    case Language::kRussian:
        return "DSE-Cyrillic.ttf";
    case Language::kChinese:
        return "DSE-CJK.ttf";
    default:
        return nullptr;  // framework default font
    }
}

// Pushes the language font for the scope's lifetime and pops it afterwards.
// PushFont/Pop are framework exports operating on its font registry by name;
// an unregistered name only logs a warning inside the framework and leaves the
// default font in place.
struct LanguageFontScope {
    bool active;

    explicit LanguageFontScope(const char* a_fontName) : active(a_fontName != nullptr)
    {
        if (active) {
            SKSEMenuFramework::PushFont(a_fontName);
        }
    }
    ~LanguageFontScope()
    {
        if (active) {
            // The fat header exposes the framework's "Pop" export (font-stack
            // clean) under the FontAwesome namespace.
            FontAwesome::Pop();
        }
    }
    LanguageFontScope(const LanguageFontScope&) = delete;
    LanguageFontScope& operator=(const LanguageFontScope&) = delete;
};

// Localization key for a school / subcategory.
const char* SchoolKey(School a_school)
{
    switch (a_school) {
    case School::kAlteration:
        return "schoolAlteration";
    case School::kConjuration:
        return "schoolConjuration";
    case School::kDestruction:
        return "schoolDestruction";
    case School::kIllusion:
        return "schoolIllusion";
    case School::kRestoration:
        return "schoolRestoration";
    default:
        return "schoolMisc";
    }
}

const char* SubCategoryKey(SubCategory a_sub)
{
    switch (a_sub) {
    case SubCategory::kHealing:
        return "subHealing";
    case SubCategory::kCuring:
        return "subCuring";
    case SubCategory::kTurnUndead:
        return "subTurnUndead";
    case SubCategory::kWards:
        return "subWards";
    case SubCategory::kDamage:
        return "subDamage";
    case SubCategory::kSummoning:
        return "subSummoning";
    case SubCategory::kReanimation:
        return "subReanimation";
    case SubCategory::kBoundWeapons:
        return "subBoundWeapons";
    case SubCategory::kBanish:
        return "subBanish";
    case SubCategory::kCalm:
        return "subCalm";
    case SubCategory::kFrenzy:
        return "subFrenzy";
    case SubCategory::kDemoralize:
        return "subDemoralize";
    case SubCategory::kInvisibility:
        return "subInvisibility";
    case SubCategory::kRally:
        return "subRally";
    case SubCategory::kTelekinesis:
        return "subTelekinesis";
    case SubCategory::kUtility:
        return "subUtility";
    default:
        return "subOther";
    }
}

// Draws the settings for a single spell. `cfg` is owned by the caller and
// updated in place; the return value reports whether anything changed so the
// caller can persist it with one Config::SetSpell() call.
bool RenderSpellSettings(const SpellInfo& spell, SpellConfig& cfg)
{
    bool changed = false;

    char hex[16];
    std::snprintf(hex, sizeof(hex), "%08X", spell.formID);
    ImGuiMCP::TextDisabled(Lang::TF("formID", hex).c_str());
    ImGuiMCP::TextDisabled(Lang::TF("modSource", spell.modName.c_str()).c_str());
    if (!spell.learned) {
        ImGuiMCP::TextDisabled(Lang::T("notLearnedHint").c_str());
        // Optional "learn from menu" action (gated by the learnSpells option):
        // adds the spell to the player's spellbook through the game's own
        // AddSpell API. SpellRegistry::Tick() notices the known-spell count
        // change and rebuilds the list on the next frame, so the "(not
        // learned)" tag and this button disappear on their own. We must NOT
        // refresh the registry here: the spell list is being iterated by the
        // caller, and rebuilding it mid-iteration would dangle that reference.
        if (Config::GetSingleton()->IsLearnSpells() && spell.spell) {
            if (ImGuiMCP::Button(Lang::T("learnSpell").c_str())) {
                if (auto* player = RE::PlayerCharacter::GetSingleton()) {
                    player->AddSpell(spell.spell);
                }
            }
        }
    }

    if (ImGuiMCP::Checkbox(Lang::T("enabled").c_str(), &cfg.enabled)) {
        changed = true;
    }

    // Behaviour mode: standard magicka cost vs. fixed (configured) cost.
    int mode = static_cast<int>(cfg.mode);
    if (ImGuiMCP::RadioButton(
            Lang::T("standardCost").c_str(), &mode, static_cast<int>(SpellMode::kStandard))) {
        cfg.mode = SpellMode::kStandard;
        changed = true;
    }
    ImGuiMCP::SameLine();
    if (ImGuiMCP::RadioButton(
            Lang::T("drainOnCast").c_str(), &mode, static_cast<int>(SpellMode::kDrain))) {
        cfg.mode = SpellMode::kDrain;
        changed = true;
    }

    // The fixed cost is only meaningful in fixed-cost mode.
    if (cfg.mode == SpellMode::kDrain) {
        ImGuiMCP::SetNextItemWidth(160.0f);
        if (ImGuiMCP::DragFloat(
                Lang::T("drainAmount").c_str(), &cfg.drainAmount, 5.0f, 0.0f, 1000.0f, "%.0f")) {
            changed = true;
        }
        ImGuiMCP::SameLine();
        ImGuiMCP::TextDisabled(Lang::T("magickaPerCast").c_str());
    }

    // Optional duration override (applies to both modes).
    bool hasDuration = cfg.durationOverride >= 0.0f;
    if (ImGuiMCP::Checkbox(Lang::T("overrideDuration").c_str(), &hasDuration)) {
        if (hasDuration) {
            if (cfg.durationOverride < 0.0f) {
                cfg.durationOverride = 10.0f;
            }
        } else {
            cfg.durationOverride = -1.0f;
        }
        changed = true;
    }
    if (hasDuration) {
        ImGuiMCP::SetNextItemWidth(160.0f);
        if (ImGuiMCP::DragFloat(
                Lang::T("duration").c_str(), &cfg.durationOverride, 0.5f, 0.0f, 3600.0f, "%.1f")) {
            changed = true;
        }
        ImGuiMCP::SameLine();
        ImGuiMCP::TextDisabled(Lang::T("seconds").c_str());
    }

    return changed;
}

// One spell row in the tree (leaf node + settings pane).
void RenderSpellNode(const SpellInfo& spell, int a_nodeId, Config* a_config)
{
    std::string label = spell.name;
    if (!spell.learned) {
        label += " (";
        label += Lang::T("unlearnedTag");
        label += ")";
    }
    char nodeLabel[384];
    std::snprintf(nodeLabel, sizeof(nodeLabel), "%s##spell%d", label.c_str(), a_nodeId);
    if (ImGuiMCP::TreeNode(nodeLabel)) {
        ImGuiMCP::Indent();

        SpellConfig cfg;
        a_config->Find(spell.formID, cfg);
        if (RenderSpellSettings(spell, cfg)) {
            a_config->SetSpell(spell.formID, cfg);
        }

        ImGuiMCP::Unindent();
        ImGuiMCP::TreePop();
    }
}

// Draws the whole spell list. The menu framework calls this inside its own
// window context, so widgets are emitted directly (no Begin/End here).
void __stdcall RenderSpellsMenu()
{
    Config* config = Config::GetSingleton();
    SpellRegistry* registry = SpellRegistry::GetSingleton();

    const LanguageFontScope font(GetLanguageFontName());

    ImGuiMCP::TextUnformatted(Lang::T("intro1").c_str());
    ImGuiMCP::TextDisabled(Lang::T("intro2").c_str());
    ImGuiMCP::Separator();

    // --- Interface language ---
    {
        ImGuiMCP::TextUnformatted(Lang::T("language").c_str());
        // ASCII labels on purpose: the framework's default font is ASCII-only,
        // so native-script labels would show as "????" until a language font
        // is loaded (and the selector must stay readable in every language).
        const int lang = static_cast<int>(Lang::Get());
        if (ImGuiMCP::RadioButton("English", lang == 0)) {
            config->SetLanguage(0);
        }
        ImGuiMCP::SameLine();
        if (ImGuiMCP::RadioButton("Russian", lang == 1)) {
            config->SetLanguage(1);
        }
        ImGuiMCP::SameLine();
        if (ImGuiMCP::RadioButton("Chinese", lang == 2)) {
            config->SetLanguage(2);
        }
    }
    ImGuiMCP::Separator();

    // --- Reset hotkey: dispel everything, including summons ---
    {
        CastHandler* handler = CastHandler::GetSingleton();
        const int vk = config->GetResetHotkey();

        ImGuiMCP::TextUnformatted(Lang::T("hotkeyTitle").c_str());
        ImGuiMCP::TextDisabled(Lang::T("hotkeyHint").c_str());
        if (handler->IsHotkeyCapturing()) {
            ImGuiMCP::TextDisabled(Lang::T("capturing").c_str());
        } else if (vk > 0) {
            ImGuiMCP::TextUnformatted(Lang::TF("currentKey", VKName(vk)).c_str());
        } else {
            ImGuiMCP::TextDisabled(Lang::T("notSet").c_str());
        }

        if (handler->IsHotkeyCapturing()) {
            if (ImGuiMCP::Button(Lang::T("cancel").c_str())) {
                handler->CancelHotkeyCapture();
            }
        } else {
            const std::string bindLabel = Lang::T(vk > 0 ? "rebind" : "setHotkey");
            if (ImGuiMCP::Button(bindLabel.c_str())) {
                handler->BeginHotkeyCapture();
            }
            ImGuiMCP::SameLine();
            if (vk > 0 && ImGuiMCP::Button(Lang::T("clear").c_str())) {
                config->SetResetHotkey(0);
            }
        }
    }
    ImGuiMCP::Separator();

    // Global toggle: hide vanilla spells from the list.
    bool excludeVanilla = config->IsVanillaExcluded();
    if (ImGuiMCP::Checkbox(Lang::T("hideVanilla").c_str(), &excludeVanilla)) {
        config->SetVanillaExcluded(excludeVanilla);
        registry->Refresh();  // Rebuild the list; it is redrawn on the next frame.
        return;
    }

    // Global toggle: list every sustained spell from all loaded mods, even
    // unlearned ones, so mod spells can be pre-configured before learning.
    bool showAll = config->IsShowAllSpells();
    if (ImGuiMCP::Checkbox(Lang::T("showAll").c_str(), &showAll)) {
        config->SetShowAllSpells(showAll);
        registry->Refresh();
        return;
    }
    if (showAll) {
        ImGuiMCP::TextDisabled(Lang::T("showAllHint").c_str());
    }

    // Global option: let unlearned spells be learned straight from the menu
    // (a "Learn" button appears on them). Testing aid for mod spells; works
    // together with "show all spells", which is what lists the unlearned ones.
    bool learnSpells = config->IsLearnSpells();
    if (ImGuiMCP::Checkbox(Lang::T("learnSpells").c_str(), &learnSpells)) {
        config->SetLearnSpells(learnSpells);
        return;
    }
    if (learnSpells) {
        ImGuiMCP::TextDisabled(Lang::T("learnSpellsHint").c_str());
    }

    // Global option: reserve magicka while managed drain spells are active.
    bool reserveMana = config->IsReserveMana();
    if (ImGuiMCP::Checkbox(Lang::T("reserveMana").c_str(), &reserveMana)) {
        config->SetReserveMana(reserveMana);
        return;
    }
    if (reserveMana) {
        ImGuiMCP::TextDisabled(Lang::T("reserveManaHint").c_str());
    }

    // Global option: let the game's own cost calculation stand for managed spells
    // (so the caster's cost reductions apply) instead of forcing the exact
    // configured amount. Off by default = exact drainAmount.
    bool applyCostReductions = config->IsApplyCostReductions();
    if (ImGuiMCP::Checkbox(Lang::T("applyCostReductions").c_str(), &applyCostReductions)) {
        config->SetApplyCostReductions(applyCostReductions);
        return;
    }
    if (applyCostReductions) {
        ImGuiMCP::TextDisabled(Lang::T("applyCostReductionsHint").c_str());
    }

    // Global option: verbose debug logging (see Logging.h). Writes per-cast
    // bookkeeping to the rotating log file for troubleshooting; off by default.
    bool verboseLogging = config->IsVerboseLogging();
    if (ImGuiMCP::Checkbox(Lang::T("verboseLogging").c_str(), &verboseLogging)) {
        config->SetVerboseLogging(verboseLogging);
        Logging::SetVerbose(verboseLogging);
    }
    if (verboseLogging) {
        ImGuiMCP::TextDisabled(Lang::T("verboseLoggingHint").c_str());
        if (!Logging::LogFilePath().empty()) {
            // Show where the file actually is (the CWD-relative path may have
            // failed and the DLL-relative one won).
            ImGuiMCP::TextDisabled(fmt::format("  {}", Logging::LogFilePath()).c_str());
        }
    }

    ImGuiMCP::Separator();

    // The load-time refresh can run before the player's spell list is populated
    // (or not at all if no load event reached this plugin), which would leave the
    // list empty forever. Rebuild it lazily here — while the menu is actually being
    // viewed the player is guaranteed to be fully loaded, so the list self-heals.
    if (registry->GetSpells().empty()) {
        registry->Refresh();
    }

    // Manual rebuild safety net; the list also auto-refreshes whenever the
    // known-spell count changes (SpellRegistry::Tick), so learned spells show
    // up without a save/load cycle.
    if (ImGuiMCP::Button(Lang::T("refreshList").c_str())) {
        registry->Refresh();
    }

    const std::vector<SpellInfo>& spells = registry->GetSpells();
    if (spells.empty()) {
        ImGuiMCP::TextDisabled(Lang::T("noSpells").c_str());
        return;
    }

    // The list is sorted by school, then subcategory, then name, so each group
    // is one contiguous run: school -> subcategory -> spell.
    std::size_t i = 0;
    const std::size_t count = spells.size();
    int nodeId = 0;
    while (i < count) {
        const School school = spells[i].school;
        std::size_t schoolEnd = i;
        while (schoolEnd < count && spells[schoolEnd].school == school) {
            ++schoolEnd;
        }

        char schoolLabel[192];
        std::snprintf(
            schoolLabel, sizeof(schoolLabel), "%s##school%d",
            Lang::T(SchoolKey(school)).c_str(), nodeId++);
        if (ImGuiMCP::TreeNode(schoolLabel)) {
            std::size_t j = i;
            while (j < schoolEnd) {
                const SubCategory sub = spells[j].subCategory;
                if (sub == SubCategory::kNone) {
                    // Misc school: flat list, no subcategory node.
                    RenderSpellNode(spells[j], nodeId++, config);
                    ++j;
                } else {
                    std::size_t subEnd = j;
                    while (subEnd < schoolEnd && spells[subEnd].subCategory == sub) {
                        ++subEnd;
                    }
                    char subLabel[192];
                    std::snprintf(
                        subLabel, sizeof(subLabel), "%s##sub%d",
                        Lang::T(SubCategoryKey(sub)).c_str(), nodeId++);
                    if (ImGuiMCP::TreeNode(subLabel)) {
                        for (std::size_t k = j; k < subEnd; ++k) {
                            RenderSpellNode(spells[k], nodeId++, config);
                        }
                        ImGuiMCP::TreePop();
                    }
                    j = subEnd;
                }
            }
            ImGuiMCP::TreePop();
        }

        i = schoolEnd;
    }
}

}  // namespace

bool RegisterMenu() {
    if (g_registered) {
        return true;
    }
    // The framework may load after this plugin; callers retry until it's up.
    if (::GetMenuFrameworkModule() == nullptr) {
        return false;
    }

    SKSEMenuFramework::SetSection("Dynamic Spell Editor");
    SKSEMenuFramework::AddSectionItem("Spells", &RenderSpellsMenu);
    g_registered = true;
    return true;
}

void RequestSpellRefresh() {
    g_refreshNeeded.store(true);
}

void StartFrameLoop() {
    if (g_frameEvent != nullptr) {
        return;  // already started
    }
    // Hook the framework's once-per-frame render event. This is the main-thread
    // tick that SKSE's one-shot task interface cannot provide.
    g_frameEvent = SKSEMenuFramework::AddEvent(&FrameTick, 0.0f);
    if (g_frameEvent == nullptr) {
        return;
    }
    // Run the tick immediately so a pending refresh / hook install doesn't wait
    // for the next rendered frame.
    FrameTick(SKSEMenuFramework::Model::EventType::kNone);
}

}  // namespace DSE
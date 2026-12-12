#include <SKSE/SKSE.h>

#include <windows.h>  // GetAsyncKeyState / GetForegroundWindow / VK_* for reset-hotkey polling.

#include "CastHandler.h"

#include "Config.h"
#include "Logging.h"
#include "SpellRegistry.h"

#include <fmt/format.h>
#include <spdlog/spdlog.h>

#include <chrono>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>
#include <unordered_set>

#include <RE/A/Actor.h>
#include <RE/A/ActiveEffect.h>
#include <RE/A/ActorValueOwner.h>
#include <RE/B/BSTList.h>
#include <RE/M/MagicItem.h>
#include <RE/M/MagicTarget.h>
#include <RE/P/PlayerCharacter.h>
#include <RE/P/ProcessLists.h>
#include <RE/A/ActorValues.h>
#include <RE/S/ScriptEventSourceHolder.h>
#include <RE/Offsets_RTTI.h>
#include <RE/Offsets_VTABLE.h>
#include <RE/S/SpellItem.h>
#include <RE/U/UI.h>

namespace DSE {

namespace {
    constexpr auto kReconcileInterval = std::chrono::milliseconds(500);

    // ---- Exact-cost hook (v1.2.9) ----
    // The game computes a spell's magicka cost as a base (our costOverride) and
    // then runs SpellItem::AdjustCost, which applies the caster's cost
    // reductions (perks / gear / active effects). That is why a spell configured
    // for 20 was displayed and charged as ~17. Hooking AdjustCost lets us force
    // the final cost to the configured drainAmount for managed mode-B spells, so
    // the tooltip and the charge both show exactly that value; with the reserve
    // cap equal to drainAmount the cast becomes a single deduction (no "step").
    // Free-function signature matching the vtable slot's calling convention
    // (this in the first argument). Stored/called as a plain function pointer
    // because reinterpret_cast cannot produce a pointer-to-member from an
    // integer.
    using AdjustCostFreeFn = void (*)(const RE::SpellItem*, float&, RE::Actor*);
    std::uintptr_t g_origAdjustCostAddr = 0;
    bool g_costHookFired = false;

    void HookedAdjustCost(const RE::SpellItem* a_self, float& a_cost, RE::Actor* a_actor)
    {
        // Run the game's own adjustment first so non-managed spells (and any
        // side effects) behave exactly as vanilla.
        if (a_self && g_origAdjustCostAddr) {
            const auto orig = reinterpret_cast<AdjustCostFreeFn>(g_origAdjustCostAddr);
            orig(a_self, a_cost, a_actor);
        }
        if (!g_costHookFired) {
            g_costHookFired = true;
            spdlog::debug("cost hook: AdjustCost fired");
        }
        // For managed mode-B spells, override the final cost with drainAmount —
        // unless the user opted into the game's own cost reductions (the "vanilla"
        // recalculation), in which case the adjustment computed above stands.
        if (a_self && !Config::GetSingleton()->IsApplyCostReductions()) {
            SpellConfig cfg;
            if (Config::GetSingleton()->Find(a_self->GetFormID(), cfg) &&
                cfg.enabled && cfg.mode == SpellMode::kDrain) {
                a_cost = cfg.drainAmount;
            }
        }
    }

    // Virtual-key codes that must never be accepted as a standalone binding:
    // mouse buttons, undefined codes, and modifier/system keys (binding one of
    // these alone would be indistinguishable from normal use).
    bool IsUnbindableVK(int a_vk)
    {
        switch (a_vk) {
        case 0x01:  // VK_LBUTTON
        case 0x02:  // VK_RBUTTON
        case 0x03:  // VK_CANCEL
        case 0x04:  // VK_MBUTTON
        case 0x05:  // VK_XBUTTON1
        case 0x06:  // VK_XBUTTON2
        case 0x07:  // undefined
        case 0x08:  // undefined
        case 0x10:  // VK_SHIFT
        case 0x11:  // VK_CONTROL
        case 0x12:  // VK_MENU (Alt)
        case 0x14:  // VK_CAPITAL
        case 0x5B:  // VK_LWIN
        case 0x5C:  // VK_RWIN
        case 0x90:  // VK_NUMLOCK
        case 0x91:  // VK_SCROLL
            return true;
        default:
            return false;
        }
    }

    // True while the given virtual key is physically held down.
    bool IsKeyDown(int a_vk)
    {
        return (GetAsyncKeyState(a_vk) & 0x8000) != 0;
    }
}  // namespace

CastHandler* CastHandler::GetSingleton()
{
    static CastHandler instance;
    return &instance;
}

void CastHandler::Tick()
{
    // Register the spell-cast event sink once the ScriptEventSourceHolder is
    // available. It may not exist on the very first frames after a load, so
    // this is retried every frame until it sticks (m_eventSinkRegistered).
    if (!m_eventSinkRegistered) {
        if (auto* sources = RE::ScriptEventSourceHolder::GetSingleton()) {
            sources->AddEventSink<RE::TESSpellCastEvent>(this);
            m_eventSinkRegistered = true;
            spdlog::info("spell-cast event sink registered");
        }
    }

    // Hotkey polling runs every frame (edge detection needs per-frame samples);
    // the cost-override sync and the reconcile pass stay throttled. The reserve
    // clamp runs every frame so regeneration cannot overshoot the reserved cap
    // between ticks.
    PollHotkey();
    SyncSpellCosts();
    UpdateReserve();

    const auto now = std::chrono::steady_clock::now();
    if (now - m_lastReconcile >= kReconcileInterval) {
        m_lastReconcile = now;
        Reconcile();
    }
}

void CastHandler::BeginHotkeyCapture()
{
    // Swallow whatever is currently held so the binding press doesn't leak
    // into the action state.
    m_hotkeyWasDown = true;
    m_capturing = true;
}

void CastHandler::CancelHotkeyCapture()
{
    m_capturing = false;
    m_hotkeyWasDown = true;
}

void CastHandler::PollHotkey()
{
    if (m_capturing) {
        // Esc cancels the capture instead of being bound.
        if (IsKeyDown(VK_ESCAPE)) {
            CancelHotkeyCapture();
            return;
        }
        for (int vk = 0x01; vk <= 0xFE; ++vk) {
            if (IsUnbindableVK(vk)) {
                continue;
            }
            if (IsKeyDown(vk)) {
                Config::GetSingleton()->SetResetHotkey(vk);
                m_capturing = false;
                m_hotkeyWasDown = true;  // the binding press must not also fire
                return;
            }
        }
        return;
    }

    const int vk = Config::GetSingleton()->GetResetHotkey();
    if (vk <= 0) {
        return;
    }
    const bool down = IsKeyDown(vk);

    // Gate the action on game state. GetAsyncKeyState reads the physical
    // keyboard no matter which window has focus, so without this gate a press
    // would dispel even while another application is in front or a game menu
    // is open (the menu consumes keys itself; dispelling behind the pause menu
    // or on the title screen would surprise the player). The plugin's own menu
    // is an ImGui overlay inside the game window, so it neither counts as a
    // game menu nor blocks the gate — and capture (handled above) is ungated.
    // Focus is decided by process id, not by handle comparison:
    // GetModuleHandle() returns an HINSTANCE (the EXE's base address) while
    // GetForegroundWindow() returns an HWND — different handle spaces that can
    // never be equal, so the old direct comparison gated the hotkey off
    // forever (the 1.3.2 regression this replaces).
    HWND fgWindow = GetForegroundWindow();
    DWORD fgPid = 0;
    if (fgWindow) {
        GetWindowThreadProcessId(fgWindow, &fgPid);
    }
    const bool gameInFocus = fgWindow != nullptr && fgPid == GetCurrentProcessId();
    bool gameMenuOpen = false;
    if (auto* ui = RE::UI::GetSingleton()) {
        gameMenuOpen = ui->GameIsPaused() || ui->IsShowingMenus();
    }
    if (!gameInFocus || gameMenuOpen) {
        // Swallow presses that happen while gated and keep the edge detector
        // synced, so a key held through the gate does not fire the moment the
        // gate lifts.
        m_hotkeyWasDown = down;
        return;
    }

    if (down && !m_hotkeyWasDown) {
        DispelAllSpells();
    }
    m_hotkeyWasDown = down;
}

void CastHandler::DispelAllSpells()
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player) {
        return;
    }

    // 1) Dispel every spell-derived active effect on the player. Dispel()
    //    removes the effect from the list, so collect the pointers first.
    //    Non-spell effects (diseases, script-applied effects) are left alone.
    int dispelled = 0;
    if (auto* magicTarget = player->AsMagicTarget()) {
        if (auto* effectList = magicTarget->GetActiveEffectList()) {
            std::vector<RE::ActiveEffect*> effects;
            for (auto* effect : *effectList) {
                if (effect && effect->spell) {
                    effects.push_back(effect);
                }
            }
            for (auto* effect : effects) {
                effect->Dispel(true);
                ++dispelled;
            }
        }
    }

    // 2) Despawn summoned creatures that are still loaded. Vanilla-style
    //    summons are normally removed by the effect dispel above (the summon
    //    effect's cleanup dismisses its creature); this catches stragglers.
    //    Collect first, then act — disabling an actor mutates the process
    //    lists being iterated.
    int despawned = 0;
    if (auto* processLists = RE::ProcessLists::GetSingleton()) {
        std::vector<RE::Actor*> summons;
        processLists->ForAllActors([&summons, player](RE::Actor& a_actor) {
            if (&a_actor != player && !a_actor.IsDead() && a_actor.IsSummoned()) {
                summons.push_back(&a_actor);
            }
            return RE::BSContainer::ForEachResult::kContinue;
        });
        for (auto* actor : summons) {
            if (actor && !actor->IsDisabled()) {
                actor->Disable();
                ++despawned;
            }
        }
    }

    // Hotkey results are a lifecycle event: always logged (info level), so a
    // user report can confirm the reset actually ran and what it removed.
    if (dispelled > 0 || despawned > 0) {
        spdlog::info("reset hotkey: dispelled {} effect(s), despawned {} summon(s)",
                     dispelled, despawned);
    }
}

void CastHandler::OnGameLoaded()
{
    // Forget previous-session state. Cost snapshots are dropped so the next
    // SyncSpellCosts() pass re-snapshots the freshly loaded form data and
    // re-applies the configured cost overrides.
    m_costSnapshots.clear();
    m_reserved = 0.0f;
}

void CastHandler::Reconcile()
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player) {
        return;
    }
    auto* magicTarget = player->AsMagicTarget();
    if (!magicTarget) {
        return;
    }
    auto* effectList = magicTarget->GetActiveEffectList();
    if (!effectList) {
        return;
    }

    // Duration overrides for managed spells, applied idempotently. Magicka
    // costs are no longer handled here: mode-B spells carry a native cost
    // override (see SyncSpellCosts), so the game itself charges exactly the
    // configured amount on every cast and nothing is refunded or re-charged.
    for (auto* effect : *effectList) {
        if (!effect || !effect->spell) {
            continue;
        }
        const std::uint32_t spellFormID = effect->spell->GetFormID();

        SpellConfig cfg;
        if (!Config::GetSingleton()->Find(spellFormID, cfg)) {
            continue;
        }
        if (!cfg.enabled) {
            continue;
        }

        // Duration override (both modes), applied idempotently.
        if (cfg.durationOverride >= 0.0f && std::abs(effect->duration - cfg.durationOverride) > 0.01f) {
            effect->duration = cfg.durationOverride;
        }
    }
}

void CastHandler::SyncSpellCosts()
{
    const auto now = std::chrono::steady_clock::now();
    if (now - m_lastCostSync < kReconcileInterval) {
        return;
    }
    m_lastCostSync = now;

    auto* registry = SpellRegistry::GetSingleton();
    auto* config = Config::GetSingleton();

    for (const auto& info : registry->GetSpells()) {
        auto* spell = info.spell;
        if (!spell) {
            continue;
        }

        SpellConfig cfg;
        const bool managed = config->Find(info.formID, cfg) &&
                             cfg.enabled && cfg.mode == SpellMode::kDrain;

        if (managed) {
            // Mode-B: the game must charge exactly drainAmount, not the spell's
            // own (much larger) native cost. Write the native cost override so
            // the game's own cost calculation uses drainAmount — this is the
            // single deduction per cast.
            //
            // History: v1.2.4 wrote this override AND charged manually on the
            // cast event ("40 per cast" = 20 native + 20 manual). v1.2.5 then
            // cleared the override to keep only the manual charge, which let the
            // game fall back to the spell's full native cost (~89) on top of it.
            // v1.2.6 keeps the override and removes the manual charge instead.
            const std::int32_t desiredCost = static_cast<std::int32_t>(cfg.drainAmount);
            if (!spell->data.flags.any(RE::SpellItem::SpellFlag::kCostOverride) ||
                spell->data.costOverride != desiredCost) {
                const std::int32_t oldCost = spell->data.costOverride;
                spell->data.costOverride = desiredCost;
                spell->data.flags.set(RE::SpellItem::SpellFlag::kCostOverride);
                spdlog::debug(fmt::format("cost override set: spell={:08X} cost {} -> {}",
                                          info.formID, oldCost, desiredCost));
            }
        } else {
            // No longer managed (disabled, switched to standard mode or removed
            // from the config): put the original cost data back.
            auto it = m_costSnapshots.find(info.formID);
            if (it != m_costSnapshots.end()) {
                spell->data.costOverride = it->second.originalCost;
                spell->data.flags = static_cast<RE::SpellItem::SpellFlag>(it->second.originalFlags);
                spdlog::debug(fmt::format("cost override restored: spell={:08X} cost={}",
                                          info.formID, it->second.originalCost));
                m_costSnapshots.erase(it);
            }
        }
    }
}

void CastHandler::UpdateReserve()
{
    m_reserved = 0.0f;

    // Per-frame magicka drop watcher: records every significant decrease with
    // its exact delta, so the log shows how much the game actually charged on
    // each cast (and whether anything pushes the value below zero). Runs even
    // when the reserve option is off, so casts are always traced.
    if (auto* watcherPlayer = RE::PlayerCharacter::GetSingleton()) {
        if (auto* watcherOwner = watcherPlayer->AsActorValueOwner()) {
            const float watcherCurrent = watcherOwner->GetActorValue(RE::ActorValue::kMagicka);
            if (m_lastMagicka > 0.0f && watcherCurrent < m_lastMagicka - 1.0f) {
                spdlog::debug(fmt::format("magicka drop: {:.1f} -> {:.1f} (delta {:.1f})",
                                          m_lastMagicka, watcherCurrent, watcherCurrent - m_lastMagicka));
            }
            m_lastMagicka = watcherCurrent;
        }
    }

    auto* config = Config::GetSingleton();
    if (!config->IsReserveMana()) {
        return;
    }
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player) {
        return;
    }
    auto* avOwner = player->AsActorValueOwner();
    auto* magicTarget = player->AsMagicTarget();
    if (!magicTarget) {
        return;
    }
    auto* effectList = magicTarget->GetActiveEffectList();
    if (!effectList) {
        return;
    }

    // Reserved amount = sum of the configured costs of enabled mode-B spells
    // whose effect is currently active on the player. The cost itself is
    // charged natively by the game on cast (cost override, see
    // SyncSpellCosts); this pass only holds the reserved cap.
    //
    // A spell contributes its drainAmount ONCE, no matter how many magic
    // effects it carries: a multi-effect spell produces one ActiveEffect per
    // effect, and summing per effect would reserve drainAmount x effectCount
    // (the "configured 20 but 40 reserved" bug seen with two-effect spells).
    // Dedupe by spell FormID so each managed spell reserves a single amount.
    float reserved = 0.0f;
    std::unordered_set<std::uint32_t> reservedSpells;
    for (auto* effect : *effectList) {
        if (!effect || !effect->spell) {
            continue;
        }
        const std::uint32_t spellFormID = effect->spell->GetFormID();
        if (!reservedSpells.insert(spellFormID).second) {
            continue;  // this spell already contributed its reserve
        }
        SpellConfig cfg;
        if (!config->Find(spellFormID, cfg)) {
            continue;
        }
        if (!cfg.enabled || cfg.mode != SpellMode::kDrain) {
            continue;
        }
        reserved += cfg.drainAmount;
    }

    m_reserved = reserved;

    // Throttled diagnostic: print the reserve state once per second so the log
    // shows why the clamp does or does not fire — reserved=0 means no managed
    // effect is currently active on the player; magicka at/below cap means
    // there is nothing to clamp this frame.
    const auto nowReserve = std::chrono::steady_clock::now();
    if (avOwner && nowReserve - m_lastReserveLog >= std::chrono::milliseconds(1000)) {
        m_lastReserveLog = nowReserve;
        const float pMax = avOwner->GetPermanentActorValue(RE::ActorValue::kMagicka);
        const float cur = avOwner->GetActorValue(RE::ActorValue::kMagicka);
        spdlog::debug(fmt::format("reserve tick: reserved={:.1f} permMax={:.1f} cap={:.1f} magicka={:.1f}",
                                  reserved, pMax, pMax - reserved, cur));
    }

    if (reserved <= 0.0f || !avOwner) {
        return;
    }

    // Reserve clamp (re-added in v1.2.5, safely): while a managed mode-B
    // spell's effect is active, hold the player's magicka at or below
    // (permanent max - reserved) so regeneration stops at the reserve border
    // and the reserved sum stays frozen. When the effects are gone, reserved
    // drops to 0, the clamp stops applying and magicka regenerates freely.
    //
    // This must NOT use ModActorValue: on magicka it attaches a persistent
    // modifier that lowers the PERMANENT maximum, which caused the old
    // "mana drains to 0 and the maximum drops to 16" feedback-loop bug (each
    // clamp lowered the max -> lower cap -> current above cap again -> clamp
    // again). Instead the clamp goes through the game's own damage path
    // (RestoreActorValue(kDamage, ...)), which only lowers the current value —
    // the same damage path the game itself uses when charging a cast.
    // GetPermanentActorValue is the stable base maximum and is untouched by
    // that bug, so the cap can never drift downward.
    //
    // The clamp only fires when regeneration actually pushes the current value
    // above the border, so it is bounded and cannot run away; small per-frame
    // overshoots are applied silently and only significant drops are logged.
    const float permanentMax =
        avOwner->GetPermanentActorValue(RE::ActorValue::kMagicka);
    const float cap = permanentMax - reserved;
    if (cap <= 0.0f) {
        // Reserved sum meets or exceeds the maximum: nothing sensible to hold.
        return;
    }
    const float current = avOwner->GetActorValue(RE::ActorValue::kMagicka);
    if (current > cap + 0.01f) {
        const float excess = current - cap;
        avOwner->RestoreActorValue(
            RE::ACTOR_VALUE_MODIFIER::kDamage, RE::ActorValue::kMagicka, -excess);
        if (excess >= 1.0f) {
            spdlog::debug(fmt::format("reserve clamp: magicka {:.1f} -> {:.1f} (cap {:.1f}, reserved {:.1f})",
                                      current, current - excess, cap, reserved));
        }
    }
}

RE::BSEventNotifyControl CastHandler::ProcessEvent(
    const RE::TESSpellCastEvent* a_event,
    RE::BSTEventSource<RE::TESSpellCastEvent>* /*a_eventSource*/)
{
    if (!a_event) {
        return RE::BSEventNotifyControl::kContinue;
    }

    // Verbose-level diagnostic: note that the game raised a spell-cast event
    // for a managed spell, so the log can tell "event fired but caster was not
    // the player" apart from "event never fired at all". The plugin does not
    // charge here — the cost override written in SyncSpellCosts makes the game
    // charge natively — so this is pure troubleshooting data.
    SpellConfig probe;
    if (Config::GetSingleton()->Find(a_event->spell, probe) && probe.enabled) {
        std::uint32_t casterFormID = 0;
        if (const auto* caster = a_event->object.get()) {
            casterFormID = static_cast<std::uint32_t>(caster->GetFormID());
        }
        spdlog::debug("spell-cast event: spell={:08X} caster={:08X}",
                      static_cast<std::uint32_t>(a_event->spell), casterFormID);
    }

    // Only charge for the player's own casts. The event's object is the caster;
    // compare it against the player singleton.
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player || a_event->object.get() != static_cast<RE::TESObjectREFR*>(player)) {
        return RE::BSEventNotifyControl::kContinue;
    }

    // Only the player's own casts matter. The deduction itself is done by the
    // game natively through the cost override written in SyncSpellCosts, so
    // there is no manual charge here anymore — a second deduction on top of
    // the override would double-charge (the v1.2.4 "40 per cast" bug).
    return RE::BSEventNotifyControl::kContinue;
}

void InstallSpellCostHook()
{
    if (g_origAdjustCostAddr) {
        return;  // already installed
    }
    // SpellItem has several vtables (multiple inheritance: MagicItem,
    // BGSEquipType, BGSMenuDisplayObject, TESDescription). AdjustCost is a
    // MagicItem virtual and MagicItem is the primary base, so it lives in the
    // primary vtable (VTABLE[0]) at slot 0x63 (see SpellItem.h).
    REL::Relocation<std::uintptr_t> vtable(RE::SpellItem::VTABLE[0]);
    const std::uintptr_t orig = vtable.get();

    // Sanity check before overwriting the slot: the resolved function must be a
    // valid address inside the game module. The address library already
    // guarantees the game version (a mismatch terminates the process at startup),
    // but if the slot ever resolved to garbage, installing the hook would crash
    // on the first cast — skip the hook and log loudly instead. The module size
    // is read from the module's own PE headers (winnt.h is always available, so
    // this needs no extra library, unlike Psapi's GetModuleInformation).
    const auto* gameModule = reinterpret_cast<const std::uint8_t*>(GetModuleHandle(nullptr));
    std::uintptr_t moduleEnd = 0;
    bool moduleValid = false;
    if (gameModule != nullptr) {
        const auto* dosHeader = reinterpret_cast<const IMAGE_DOS_HEADER*>(gameModule);
        if (dosHeader->e_magic == IMAGE_DOS_SIGNATURE) {
            const auto* ntHeaders =
                reinterpret_cast<const IMAGE_NT_HEADERS64*>(gameModule + dosHeader->e_lfanew);
            if (ntHeaders->Signature == IMAGE_NT_SIGNATURE) {
                moduleEnd = reinterpret_cast<std::uintptr_t>(gameModule) +
                            ntHeaders->OptionalHeader.SizeOfImage;
                moduleValid = true;
            }
        }
    }
    if (!moduleValid || orig < reinterpret_cast<std::uintptr_t>(gameModule) || orig >= moduleEnd) {
        spdlog::error("cost hook NOT installed: vtable slot 0x63 resolves outside the game module (orig={:#x})",
                      orig);
        return;
    }

    g_origAdjustCostAddr =
        vtable.write_vfunc(0x63, reinterpret_cast<std::uintptr_t>(&HookedAdjustCost));
    spdlog::info("cost hook installed: slot=0x63 orig={:#x}", g_origAdjustCostAddr);
}

}  // namespace DSE
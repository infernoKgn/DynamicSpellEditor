#pragma once

#include <chrono>
#include <cstdint>
#include <unordered_map>

#include <RE/B/BSTEvent.h>
#include <RE/T/TESSpellCastEvent.h>

#include "Config.h"

namespace DSE {

// Installs a one-time vtable hook on SpellItem::AdjustCost so managed mode-B
// spells display and charge exactly their configured drainAmount, overriding
// the game's cost reductions (perks / gear / effects). Safe to call repeatedly.
void InstallSpellCostHook();

// Implements the mode-B mechanic. Mode-B costs are charged by the game itself:
// SyncSpellCosts writes the native cost override (SpellItem SPIT data:
// costOverride = drainAmount + kCostOverride flag) so every cast of a managed
// spell deducts exactly drainAmount through the game's own cost calculation.
//
// History: v1.2.4 wrote the override AND charged manually on the cast event,
// double-charging ("40 per cast"). v1.2.5 cleared the override to keep only the
// manual charge, which let the game fall back to the spell's full native cost
// (~89) on top of it. v1.2.6 keeps the override and drops the manual charge,
// so there is exactly one deduction per cast. Duration overrides are applied
// to the live ActiveEffect for both modes (see Reconcile).
class CastHandler : public RE::BSTEventSink<RE::TESSpellCastEvent> {
public:
    static CastHandler* GetSingleton();

    // Call every frame: polls the reset hotkey (edge-detected), syncs the
    // spell cost overrides (throttled), runs the per-frame reserve clamp and
    // the throttled (~0.5s) reconcile pass.
    void Tick();

    // Reset state on new game / load. Cost snapshots are dropped so the next
    // sync re-snapshots the freshly loaded form data.
    void OnGameLoaded();

    // --- "Reset all active spells" hotkey ---
    // While capturing, the next non-modifier key press is stored as the reset
    // hotkey; Esc cancels. The menu calls BeginHotkeyCapture() when the user
    // clicks the bind button.
    void BeginHotkeyCapture();
    void CancelHotkeyCapture();
    bool IsHotkeyCapturing() const { return m_capturing; }

    // Dispel every spell-derived active effect on the player and despawn any
    // summoned creatures that are still loaded. Magicka is not refunded: the
    // cast already charged drainAmount natively; the reserved cap lifts
    // automatically once the effects are gone. Bound to the reset hotkey.
    void DispelAllSpells();

    // Magicka currently reserved by the "reserve mana" option: the sum of the
    // configured costs of all enabled mode-B spells whose effect is active.
    // Zero when the option is off.
    float GetReservedMagicka() const { return m_reserved; }

    // --- BSTEventSink<TESSpellCastEvent> ---
    // Fired by the game on every spell cast (the same event source that drives
    // the Papyrus OnSpellCast hook). Used only for diagnostic logging now: the
    // actual deduction happens natively via the cost override (SyncSpellCosts),
    // so this sink no longer charges anything.
    RE::BSEventNotifyControl ProcessEvent(
        const RE::TESSpellCastEvent* a_event,
        RE::BSTEventSource<RE::TESSpellCastEvent>* a_eventSource) override;

private:
    CastHandler() = default;

    void PollHotkey();
    void Reconcile();

    // LEGACY (unused since v1.2.6): manual per-cast charge for mode-B spells.
    // Kept for reference only — the native cost override (SyncSpellCosts) is
    // now the single deduction; calling this on top would double-charge.
    bool ChargeManagedCast(std::uint32_t a_formID);

    // Per-frame pass for the "reserve mana" option: sums the configured costs
    // of active managed mode-B spells and clamps the player's magicka to
    // (permanent max - reserved) so regeneration stops at the reserved cap.
    // The clamp is applied through RestoreActorValue(kDamage, ...) — never
    // ModActorValue, which would lower the permanent maximum.
    void UpdateReserve();

    // Throttled pass that keeps the native cost overrides in sync with the
    // config. Managed mode-B spells get costOverride = drainAmount with the
    // kCostOverride flag set (the game then charges exactly drainAmount per
    // cast); unmanaged spells that we previously overrode get their original
    // cost data restored from the snapshots.
    void SyncSpellCosts();

    // Original SPIT cost data of a spell before we overrode it, so the vanilla
    // cost can be restored when the spell stops being managed.
    struct CostSnapshot {
        std::int32_t originalCost = 0;
        std::uint32_t originalFlags = 0;
    };

    // Managed mode-B spells we currently carry a cost override for, mapped to
    // their original cost data (see SyncSpellCosts).
    std::unordered_map<std::uint32_t, CostSnapshot> m_costSnapshots;
    std::chrono::steady_clock::time_point m_lastCostSync{};

    // Magicka reserved by active managed mode-B spells (see UpdateReserve).
    float m_reserved = 0.0f;

    // LEGACY (unused since v1.2.6): debounce for the old manual charge. The
    // game can raise TESSpellCastEvent more than once for a single cast, but
    // the native cost override has no such problem.
    std::unordered_map<std::uint32_t, std::chrono::steady_clock::time_point> m_lastChargeTime;

    // Previous frame's magicka value, used by the per-frame drop watcher in
    // UpdateReserve() to log every significant decrease (e.g. the game's own
    // cast deduction) with its exact delta. Diagnostics for the "-3/100" report.
    float m_lastMagicka = 0.0f;

    // Throttled timestamp for the per-second reserve diagnostic in
    // UpdateReserve() (prints reserved/permMax/cap/magicka so the log shows
    // why the clamp does or does not fire).
    std::chrono::steady_clock::time_point m_lastReserveLog{};

    std::chrono::steady_clock::time_point m_lastReconcile{};

    // Hotkey state. m_hotkeyWasDown suppresses auto-repeat and swallows the
    // press that completes a binding so it cannot immediately fire the action.
    bool m_capturing = false;
    bool m_hotkeyWasDown = false;

    // Set once the TESSpellCastEvent sink has been registered with the
    // ScriptEventSourceHolder (registration is retried from Tick until the
    // holder exists, e.g. right after a load).
    bool m_eventSinkRegistered = false;
};

}  // namespace DSE
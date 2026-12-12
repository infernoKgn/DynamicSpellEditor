#pragma once

namespace DSE {

// Attempts to register the in-game configuration menu with SKSE Menu Framework.
// Gated on the framework module being loaded, so it is safe to call repeatedly
// until it succeeds. Returns true once the menu item is registered (idempotent:
// once true, it stays true).
bool RegisterMenu();

// Starts the per-frame update loop — spell-list refresh on game-load events,
// cast-hook maintenance, and debounced config saves — by hooking the menu
// framework's render event (which fires once per frame on the main thread).
// Call once after RegisterMenu() has returned true. Idempotent.
//
// This replaces the previous SKSE task-loop design: SKSE's TaskInterface::AddTask
// runs a task exactly once (then disposes it), so it cannot drive a per-frame
// loop. The framework's render event is the reliable once-per-frame main-thread
// tick available to this plugin.
void StartFrameLoop();

// Flags the spell registry for a rebuild on the next frame. Safe to call from
// any thread (the SKSE messaging listener does); consumed by the frame loop.
void RequestSpellRefresh();

}  // namespace DSE
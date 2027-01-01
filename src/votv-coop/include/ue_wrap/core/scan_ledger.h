// ue_wrap/core/scan_ledger.h -- what the mod finds in the game's code by searching it, and whether it was
// found: one row per REQUIREMENT, not per signature. The AOB signatures of sdk_profile.h, the script loop's inline
// one and its code walk, AActor::EndPlay's code walk and the audio device's two listener calls are here; the two DirectX
// present signatures are not: they serve developer runs only, and engine/present_seam logs them.
//
// Each site records its outcome once, where it decides today; nothing here searches, and nothing here says
// what a miss costs -- that is the report writer's (harness/compat_boot), so the engine layer holds no
// feature policy (principle 7). The report lists every row: found, missed, or not tried yet, so a miss is
// never only a log line (docs/versioning.md, "Which game is running"). Not every row is tried in every session: the
// present is looked for only when a developer's frame reader asks, the listener calls only with echo cancellation on.
//
// Any thread, lock-free and log-free: the loader's call records too (actor_end_play, script_gate and
// save_to_slot_hook patch there), before the boot thread exists.

#pragma once

#include <cstdint>

namespace ue_wrap::scan_ledger {

enum class Scan : uint8_t {
    GUObjectArray,   // reflection::Resolve
    FNameToString,   // reflection::Resolve
    FNameCtor,       // fname_utils::ResolveNative: found by the code under Conv_StringToName, proven by a selftest
    ProcessEvent,   // reflection::Resolve
    WorldTick,       // world_tick::Patch: UWorld::Tick, by a stretch of its body
    FMemoryRealloc,  // ResolveEngineHeap
    ScriptGate,      // script_gate::Patch: GNatives' dispatch site, then the VM loop found by code from it
    SaveGameToSlot,  // save_to_slot_hook::Patch
    ActorEndPlay,    // actor_end_play::Patch, by code
    VulkanPresent,   // vulkan_rhi::ResolvePresent, when a frame reader hooks the present: FVulkanViewport::Present, by a
                     // stretch of its body
    SubmixListener,  // game_mix_tap::Acquire: the audio device's listener calls, by their body and the names they load
    kCount
};

enum class State : uint8_t { NotTried, Found, Missed };

// What is searched for, for the report: "GUObjectArray", "ProcessEvent".
const char* Name(Scan scan);

// The site's outcome. A later record replaces an earlier one.
void Record(Scan scan, bool found);

State StateOf(Scan scan);

// Moves whenever a record changes a row's state: the report's writer rewrites its section when it moved.
uint32_t Version();

}  // namespace ue_wrap::scan_ledger

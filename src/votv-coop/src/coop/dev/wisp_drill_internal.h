// coop/dev/wisp_drill_internal.h -- what the wisp drill's halves share. See coop/dev/wisp_drill.h.
//
// The turns (numbered commands, the guest's answers, the host's one verdict) are drill_turns.h's, under the tag
// `wisps` and the signal stem `wisp`.

#pragma once

#include "drill_turns.h"  // the two-peer turns (src-local)

#include "coop/creatures/wisp_touch.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/types.h"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <string>

namespace coop::dev::wisp_drill::detail {

constexpr const char* kTag = "wisps";
using drill_turns::OnGT;
using drill_turns::Poll;

// How often a watched event happened on this machine since the drill's watches went in.
struct Watched {
    std::atomic<uint32_t> punches{0};  // mainPlayer_C::punch bodies run on this machine's own player
    std::atomic<uint32_t> rewinds{0};  // daynightCycle_C::rewind bodies run
    std::atomic<uint32_t> saves{0};    // mainGamemode_C::save bodies run
    std::atomic<uint32_t> departed{0};  // guests whose slot departed (counted after the touch lane's own handler)
};
Watched& Watches();

// False when a watch or the quit hook was refused, which leaves a count that cannot move. Not on the game thread.
bool InstrumentsIn();

// The host's wisp that is to have the guest, and whether it still stood as he departed. Game thread to set.
void SetHeldWisp(void* wisp);
bool HeldAtDeparture();

// The wisp whose QuitGame the drill refuses (null: none), and what became of it.
void SetQuitWisp(void* wisp);
bool QuitRefused();
bool QuitRefusedWhileRunning();  // ... with the session still running: nothing had stopped it before the quit

// What a peer holds before a touch, for what the touch must change and must not.
struct Base {
    coop::wisp_touch::Counters touch;
    uint32_t applied = 0;   // explosions applied from the host
    uint64_t asked = 0;     // explosion requests sent
    float    health = 0.f;
    uint32_t punches = 0, rewinds = 0, saves = 0;
    uint64_t dataSav = 0;
    ue_wrap::FVector pos{};
    float    gravity = 1.f;
    bool     mirrorSetting = false;
    bool     mirrored = false;
};

// A hash of this machine's data.sav (0 for a file that does not exist). False when it exists and does not read. Any
// thread once the save folder is known.
bool DataSavHash(uint64_t& out);

// The guest's command loop, and the host's steps (the comma list).
void RunGuest();
void RunHost(const std::string& steps);

}  // namespace coop::dev::wisp_drill::detail

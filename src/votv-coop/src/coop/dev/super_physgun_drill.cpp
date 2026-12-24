// coop/dev/super_physgun_drill.cpp -- see coop/dev/super_physgun_drill.h.

#include "coop/dev/super_physgun_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/props/super_physgun_guard.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/actors/item_spawn.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/game_mode.h"

#include <windows.h>

#include <cstdint>

namespace coop::dev::super_physgun_drill {
namespace {

namespace R  = ue_wrap::reflection;
namespace RV = coop::rig_verdict;
namespace sg = ue_wrap::script_gate;

constexpr const char* kTag = "superphys";
constexpr const wchar_t* kGun = L"prop_physgun_s_C";
constexpr uint8_t kSlot = 1;
constexpr uint64_t kClientMs = 10000, kHostMs = 25000;  // the world ready to the gun
constexpr uint64_t kJudgeMs = 5000;                     // the gun to the verdict
constexpr unsigned long kSayMs = 2500;                  // the verdict reaches the log before the game closes
constexpr int kTagEnd = 0x53504744;                     // 'SPGD'
UE_FACT_FN(kRowEnd, "dev.super_physgun_drill", L"lib_C", L"End", Declared);

enum class Step : uint8_t { Await, Made, Over };
Step g_step = Step::Await;
uint64_t g_since = 0;
uint32_t g_refusedBefore = 0;
bool g_watched = false;

// End calls itself: a call inside a running End says the outer one's body runs. The nested call is cut, and the game's
// own QuitGame ends the process as the outer one returns.
sg::Verdict OnEndPre(const sg::Call& call) {
    if (!sg::IsBodyActive(call.function)) return sg::Verdict::Run;
    static bool s_said = false;
    if (!s_said) {
        s_said = true;
        RV::Say(kTag, RV::Outcome::Fail, "lib_C::End ran for a super physgun: this machine's game closes");
        ::Sleep(kSayMs);
    }
    return sg::Verdict::Cancel;
}

int LiveGuns() {
    int n = 0;
    for (void* gun : R::FindObjectsByClass(kGun))
        if (gun && R::IsLive(gun) && !R::NameStartsWith(R::NameOf(gun), L"Default__")) ++n;
    return n;
}

void Over(RV::Outcome outcome, const char* why, int guns) {
    RV::Say(kTag, outcome, "%s; %d super physgun(s) live here", why, guns);
    g_step = Step::Over;
}

}  // namespace

void Tick(coop::net::Session* session) {
    static const bool on = coop::config::ResolveFlag(::coop::config_registry::rows::super_physgun_drill);
    if (!on || !session || g_step == Step::Over || !session->running()) return;
    auto& reg = coop::players::Registry::Get();
    const bool host = session->role() == coop::net::Role::Host;
    void* const me = reg.Local();
    if (!me || (!host && reg.LocalPeerId() != kSlot)) return;
    if (!g_watched) {
        g_watched = true;
        sg::WatchName(kRowEnd, kTagEnd, &OnEndPre, nullptr);
    }
    const uint64_t now = ::GetTickCount64();
    if (g_step == Step::Await) {
        if (!g_since) {
            if (host ? session->IsSlotWorldReady(kSlot) : coop::net_pump::IsWorldSettled()) g_since = now;
            return;
        }
        if (now - g_since < (host ? kHostMs : kClientMs)) return;
        bool sandbox = false;
        ue_wrap::FVector at{};
        if (!ue_wrap::game_mode::CheatsAllowed(sandbox) || sandbox || !ue_wrap::engine::TryGetActorLocation(me, at)) {
            Over(RV::Outcome::Invalid, "the world is Sandbox, or its mode or this player did not read", LiveGuns());
            return;
        }
        g_refusedBefore = coop::super_physgun_guard::Refused();
        UE_LOGI("[SUPERPHYS] making a super physgun beside this player");
        g_step = Step::Made;
        g_since = now;
        if (!ue_wrap::item_spawn::Spawn(kGun, ue_wrap::FVector{at.X, at.Y, at.Z + 60.f}))
            Over(RV::Outcome::Invalid, "the gun was not made", LiveGuns());
        return;
    }
    if (now - g_since < kJudgeMs) return;
    const int guns = LiveGuns();
    if (coop::super_physgun_guard::Refused() == g_refusedBefore)
        Over(RV::Outcome::Invalid, "the gun never asked to close the game", guns);
    else
        Over(guns == 0 ? RV::Outcome::Pass : RV::Outcome::Fail, "the gun's End was refused and the game runs", guns);
}

void OnDisconnect() {
    g_step = Step::Await;
    g_since = 0;
}

}  // namespace coop::dev::super_physgun_drill

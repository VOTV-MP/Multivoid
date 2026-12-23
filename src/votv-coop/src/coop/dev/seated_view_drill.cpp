// coop/dev/seated_view_drill.cpp -- see coop/dev/seated_view_drill.h.

#include "coop/dev/seated_view_drill.h"

#include "atv_seat.h"  // co-located private header: the game's own seat verb
#include "ping_drill_detail.h"  // co-located private header: the camera's turn to the ground

#include "coop/comms/ping.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/interactables/atv_sync.h"
#include "coop/net/session.h"
#include "coop/player/nameplate.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/session/rig_verdict.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/devices/atv.h"
#include "ue_wrap/engine/engine_pawn.h"

#include <windows.h>

#include <cstdint>

namespace coop::dev::seated_view_drill {
namespace {

namespace RV = coop::rig_verdict;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;

constexpr const char* kTag = "seated_view";
constexpr int kSearchTicks = 60;             // between two looks for an ATV: the look walks the object array
constexpr int kReadTicks = 5;                // the plates are made anew every frame, so a few ticks after an edge they are its own
constexpr uint64_t kPeerBoundMs = 300000;    // the other player's join, its body and an ATV; INVALID
constexpr uint64_t kPingBoundMs = 15000;     // the seated ping's own mark; INVALID
constexpr uint64_t kSeatBoundMs = 40000;     // the seat verb's tries and the seat's grant; INVALID

enum class Step { OnFoot, Sit, Seated, SeatedPing, OffAgain, Done };

Step                      g_step = Step::OnFoot;
uint64_t                  g_stepMs = 0;
int                       g_ticks = 0;
ue_wrap::CachedObjRef     g_atv;
atv_seat::SitTry          g_sit;

void Go(Step s) {
    g_step = s;
    g_stepMs = ::GetTickCount64();
    g_ticks = 0;
}

void End(RV::Outcome o, const char* why) {
    RV::Say(kTag, o, "%s", why);
    Go(Step::Done);
}

// How many plates were made, which is what is judged; how many of them are in view, and gray behind something, is only said.
int Plates(const char* where, void* me) {
    static coop::nameplate::Snapshot snap;
    coop::nameplate::GetSnapshot(snap);
    int inView = 0, gray = 0;
    for (int i = 0; i < snap.count; ++i) {
        inView += snap.plates[i].onScreen ? 1 : 0;
        gray += snap.plates[i].occluded ? 1 : 0;
    }
    UE_LOGI("[SEATED-VIEW] %s: %d plate(s) made, %d in view, %d gray; the body's controller %s", where, snap.count, inView, gray,
            E::GetController(me) ? "reads" : "is none");
    return snap.count;
}

bool OtherPlayerHere() {
    for (int s = 0; s < static_cast<int>(coop::players::kMaxPeers); ++s) {
        coop::RemotePlayer* const p = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(s));
        if (p && p->valid()) return true;
    }
    return false;
}

// Ends the run with nobody left in the seat.
void EndSeated(void* atv, RV::Outcome o, const char* why) {
    if (atv) ue_wrap::atv::Dismount(atv);
    End(o, why);
}

void* AnAtv() {
    for (void* o : R::FindObjectsByClass(L"ATV_C"))
        if (o && R::IsLive(o) && ue_wrap::atv::IsAtv(o) && coop::atv_sync::AnnounceableAtvKey(ue_wrap::atv::GetKeyString(o)))
            return o;
    return nullptr;
}

}  // namespace

void Tick(coop::net::Session* session) {
    static const bool s_on = coop::config::ResolveFlag(::coop::config_registry::rows::seated_view_drill);
    if (!s_on || g_step == Step::Done || !session || session->role() != coop::net::Role::Host) return;
    auto& reg = coop::players::Registry::Get();
    void* const me = reg.Local();
    if (!me) return;
    if (g_stepMs == 0) g_stepMs = ::GetTickCount64();
    const uint64_t inStep = ::GetTickCount64() - g_stepMs;
    ++g_ticks;
    switch (g_step) {
        case Step::OnFoot: {
            if (g_ticks % kSearchTicks != 0) return;
            void* const atv = OtherPlayerHere() ? AnAtv() : nullptr;
            if (atv && Plates("on foot", me) > 0) {
                g_atv.Set(atv);
                g_sit = {};
                return Go(Step::Sit);
            }
            if (inStep > kPeerBoundMs) End(RV::Outcome::Invalid, "no other player, no ATV or no plate on foot");
            return;
        }
        case Step::Sit: {
            void* const atv = g_atv.Get();
            if (!atv) return End(RV::Outcome::Invalid, "the ATV is gone before the seat was taken");
            if (!atv_seat::TrySit(me, atv, g_sit)) {
                if (inStep > kSeatBoundMs) End(RV::Outcome::Invalid, "the seat was never granted");
                return;
            }
            if (coop::atv_sync::ActorSeatedBy(reg.LocalPeerId()) != atv)
                return End(RV::Outcome::Invalid, "the seat verb did not seat the player");
            return Go(Step::Seated);
        }
        case Step::Seated: {
            if (g_ticks < kReadTicks) return;
            void* const atv = g_atv.Get();
            const int plates = Plates("seated", me);
            if (!OtherPlayerHere()) return EndSeated(atv, RV::Outcome::Invalid, "the other player left during the ride");
            if (E::GetController(me)) return EndSeated(atv, RV::Outcome::Invalid, "the body keeps its controller in the seat");
            if (plates == 0) return EndSeated(atv, RV::Outcome::Fail, "no plate from the seat while the other player is there");
            return Go(Step::SeatedPing);
        }
        case Step::SeatedPing: {
            void* const atv = g_atv.Get();
            coop::dev::ping_drill::detail::AimDown(0.f);
            if (g_ticks == coop::dev::ping_drill::detail::kAimTicks) coop::ping::Ask();
            float at[3];
            if (g_ticks <= coop::dev::ping_drill::detail::kAimTicks || !coop::ping::LiveAt(0, at)) {
                if (inStep > kPingBoundMs) EndSeated(atv, RV::Outcome::Invalid, "the seated host's ping made no mark");
                return;
            }
            if (coop::ping::Current().count == 0)
                return EndSeated(atv, RV::Outcome::Fail, "the host's mark is live and nothing of it is drawn from the seat");
            UE_LOGI("[SEATED-VIEW] seated: a ping's mark stands at (%.0f,%.0f,%.0f)", at[0], at[1], at[2]);
            if (!ue_wrap::atv::Dismount(atv)) return End(RV::Outcome::Invalid, "the ATV's dismount did not run");
            return Go(Step::OffAgain);
        }
        case Step::OffAgain: {
            if (g_ticks < kReadTicks) return;
            const int plates = Plates("off again", me);
            if (!OtherPlayerHere()) return End(RV::Outcome::Invalid, "the other player left after the ride");
            if (!E::GetController(me)) return End(RV::Outcome::Invalid, "the body has no controller after the dismount");
            if (plates == 0) return End(RV::Outcome::Fail, "no plate after the seat was left");
            return End(RV::Outcome::Pass, "a plate is made on foot, in the seat and after it, and a ping is seen from the seat");
        }
        case Step::Done: return;
    }
}

void OnDisconnect() {
    g_step = Step::OnFoot;
    g_stepMs = 0;
    g_ticks = 0;
    g_atv.Reset();
    g_sit = {};
}

}  // namespace coop::dev::seated_view_drill

// coop/dev/seated_view_drill.cpp -- see coop/dev/seated_view_drill.h.

#include "coop/dev/seated_view_drill.h"

#include "atv_seat.h"  // co-located private header: the game's own seat verb

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/interactables/atv_sync.h"
#include "coop/net/session.h"
#include "coop/player/nameplate.h"
#include "coop/player/players_registry.h"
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
constexpr uint64_t kSeatBoundMs = 40000;     // the seat verb's tries and the seat's grant; INVALID

enum class Step { OnFoot, Sit, Seated, OffAgain, Done };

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

int Plates() {
    static coop::nameplate::Snapshot snap;
    coop::nameplate::GetSnapshot(snap);
    return snap.count;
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
            const int plates = Plates();
            if (plates > 0 && g_ticks % kSearchTicks == 0) {
                if (void* const atv = AnAtv()) {
                    UE_LOGI("[SEATED-VIEW] on foot: %d plate(s), the body's controller %s", plates,
                            E::GetController(me) ? "reads" : "is none");
                    g_atv.Set(atv);
                    g_sit = {};
                    Go(Step::Sit);
                    return;
                }
            }
            if (inStep > kPeerBoundMs)
                End(RV::Outcome::Invalid, plates > 0 ? "the world holds no ATV" : "no plate on foot: no other player to see");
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
            const int plates = Plates();
            const bool own = E::GetController(me) != nullptr;
            UE_LOGI("[SEATED-VIEW] seated: %d plate(s), the body's controller %s", plates, own ? "reads" : "is none");
            if (own) return End(RV::Outcome::Invalid, "the body keeps its controller in the seat: nothing to judge");
            if (plates == 0) return End(RV::Outcome::Fail, "no plate from the seat while the other player is there");
            if (!ue_wrap::atv::Dismount(g_atv.Get())) return End(RV::Outcome::Invalid, "the ATV's dismount did not run");
            return Go(Step::OffAgain);
        }
        case Step::OffAgain: {
            if (g_ticks < kReadTicks) return;
            const int plates = Plates();
            UE_LOGI("[SEATED-VIEW] off again: %d plate(s), the body's controller %s", plates,
                    E::GetController(me) ? "reads" : "is none");
            if (plates == 0) return End(RV::Outcome::Fail, "no plate after the seat was left");
            return End(RV::Outcome::Pass, "the plates stand on foot, in the seat and after it");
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

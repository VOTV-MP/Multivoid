// coop/dev/skin_muffle_drill.cpp -- see coop/dev/skin_muffle_drill.h.

#include "coop/dev/skin_muffle_drill.h"

#include "atv_seat.h"  // co-located private header: the game's own seat verb

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/interactables/atv_sync.h"
#include "coop/net/session.h"
#include "coop/player/local_body.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/actors/puppet.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/devices/atv.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/engine/engine_skel_physics.h"

#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <string>

namespace coop::dev::skin_muffle_drill {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace CR = ue_wrap::class_resolve;
namespace RV = coop::rig_verdict;

constexpr const char* kTag = "skin-muffle";
constexpr const char* kSkin = "kerfur_omega";
constexpr const wchar_t* kAtv = L"ATV_C";
constexpr uint8_t kSlot = 1;
constexpr uint8_t kOcclusionChannel = 14;  // the ATV sounds' OcclusionTraceChannel (att_default)
constexpr uint8_t kQueries = 6;            // the trace queries a line is asked over: any of them finds a body
constexpr int kBlock = 2;                  // ECollisionResponse
constexpr uint64_t kStartMs = 20000;       // slot 1's world ready to the skin and the ATV
constexpr uint64_t kSettleMs = 5000;       // each of: the skin put on, the ATV landed, the seat taken
constexpr uint64_t kLookMs = 2000;         // one look, judged at its end
constexpr uint64_t kAwaitMs = 180000;      // the seat, on either peer
constexpr float kTurnedDeg = 40.f;         // the looks' pitch must differ by at least this

struct Look {
    const char* name;
    float pitch, yaw;
};
constexpr Look kLooks[] = {{"down", -80.f, 0.f}, {"ahead", 0.f, 0.f}, {"up", 60.f, 0.f}, {"side", 0.f, 90.f}, {"back", 0.f, 180.f}};
constexpr int kLookCount = static_cast<int>(sizeof(kLooks) / sizeof(kLooks[0]));

enum class Step : uint8_t { Await, Dress, Sit, Looks, Over };
Step g_step = Step::Await;
uint64_t g_since = 0;
std::string g_ownSkin;  // the player's own choice, empty while it is worn
coop::dev::atv_seat::SitTry g_try;
int g_look = 0, g_onLine = 0, g_blocked = 0;
float g_pitchMin = 0.f, g_pitchMax = 0.f;

void* ObjectOf(void* o, const wchar_t* name) {
    const int32_t off = o ? R::FindPropertyOffset(R::ClassOf(o), name) : -1;
    void* const v = off >= 0 ? *reinterpret_cast<void* const*>(static_cast<const char*>(o) + off) : nullptr;
    return v && R::IsLive(v) ? v : nullptr;
}

void* AnyAtv() {
    for (void* atv : R::FindObjectsByClass(kAtv))
        if (atv && R::IsLive(atv) && !R::NameStartsWith(R::NameOf(atv), L"Default__")) return atv;
    return nullptr;
}

void Go(Step step, uint64_t now) {
    g_step = step;
    g_since = now;
}

void Over(RV::Outcome outcome, const std::string& why) {
    if (!g_ownSkin.empty()) coop::local_body::RequestSkin(g_ownSkin);
    g_ownSkin.clear();
    RV::Say(kTag, outcome, "%s", why.c_str());
    g_step = Step::Over;
}

// What stands between the camera and the engine sound. The ATV is skipped, as the engine skips a sound's own actor.
void JudgeLook(void* me, void* atv, void* loop, const char* name) {
    const ue_wrap::FVector eye = E::GetCameraLocation(), at = E::GetComponentLocation(loop);
    const float pitch = E::GetCameraRotation().Pitch;
    g_pitchMin = g_look ? (std::min)(g_pitchMin, pitch) : pitch;
    g_pitchMax = g_look ? (std::max)(g_pitchMax, pitch) : pitch;
    bool mine = false, blocked = false;
    for (uint8_t q = 0; q < kQueries; ++q) {
        void* ignore[6] = {atv};
        int n = 1;
        ue_wrap::trace::Hit h;
        while (n < 6 && ue_wrap::trace::LineHitChannel(atv, eye, at, q, ignore, n, &h) && h.blocked && h.actor) {
            const int resp = h.component ? E::GetCollisionResponseToChannel(h.component, kOcclusionChannel) : -1;
            if (h.actor == me) mine = true;
            if (h.actor == me && resp == kBlock) blocked = true;
            UE_LOGI("[SKIN-MUFFLE]   query %u: '%ls' of '%ls'%s, occlusion response %d", q,
                    h.component ? R::ToString(R::NameOf(h.component)).c_str() : L"-", R::ToString(R::NameOf(h.actor)).c_str(),
                    h.actor == me ? " (this player)" : "", resp);
            ignore[n++] = h.actor;
            h = {};
        }
    }
    if (mine) ++g_onLine;
    if (blocked) ++g_blocked;
    UE_LOGI("[SKIN-MUFFLE] look '%s', camera pitch %.0f: this body on the line=%d, blocks sound=%d", name, pitch, mine ? 1 : 0,
            blocked ? 1 : 0);
}

void HostTick(coop::net::Session& session, void* me, uint64_t now) {
    if (g_step == Step::Await) {
        if (!session.IsSlotWorldReady(kSlot)) return;
        if (!g_since) g_since = now;
        if (now - g_since < kStartMs) return;
        g_ownSkin = coop::local_body::LocalSkinName();
        coop::local_body::RequestSkin(kSkin);
        if (!AnyAtv()) {
            ue_wrap::FVector at{};
            const CR::Resolved rc = CR::ResolveClass(kAtv, CR::AnyFamily(), CR::Load::Immediate);
            const bool made = rc.cls && E::TryGetActorLocation(me, at) &&
                              E::SpawnActor(rc.cls, ue_wrap::FVector{at.X + 400.f, at.Y, at.Z});
            UE_LOGI("[SKIN-MUFFLE] the world held no ATV; one made=%d", made ? 1 : 0);
        }
        Go(Step::Dress, now);
        return;
    }
    void* const atv = AnyAtv();
    void* const loop = ObjectOf(atv, L"audio_car_drive_loop");
    if (g_step == Step::Dress) {
        if (now - g_since < kSettleMs) return;
        if (!loop || coop::local_body::BodySkin() != kSkin) {
            Over(RV::Outcome::Invalid, loop ? "the kerfur skin was not put on" : "no ATV with an engine sound stands here");
            return;
        }
        Go(Step::Sit, now);
        return;
    }
    if (!loop) {
        Over(RV::Outcome::Invalid, "the ATV went");
        return;
    }
    if (g_step == Step::Sit) {
        if (coop::dev::atv_seat::TrySit(me, atv, g_try)) {
            if (coop::atv_sync::ActorSeatedBy(0) == atv) Go(Step::Looks, now + kSettleMs);
            else Over(RV::Outcome::Invalid, "the seat was not taken");
        } else if (now - g_since > kAwaitMs) {
            Over(RV::Outcome::Invalid, "the seat was not taken in time");
        }
        return;
    }
    // The view turned as the seat turns it: the ATV's own camera arm, written each tick.
    E::SetComponentRelativeRotation(ObjectOf(atv, L"lagrot"), ue_wrap::FRotator{kLooks[g_look].pitch, kLooks[g_look].yaw, 0.f});
    if (now < g_since + kLookMs) return;
    JudgeLook(me, atv, loop, kLooks[g_look].name);
    g_since = now;
    if (++g_look < kLookCount) return;
    ue_wrap::atv::Dismount(atv);
    const std::string counts = std::to_string(g_blocked) + " of " + std::to_string(kLookCount) + " looks muffled by this body, " +
                               std::to_string(g_onLine) + " with it on the line";
    if (g_pitchMax - g_pitchMin < kTurnedDeg) Over(RV::Outcome::Invalid, "the view did not turn; " + counts);
    else if (!g_onLine) Over(RV::Outcome::Invalid, "this body never stood on the line, so nothing was tested");
    else Over(g_blocked ? RV::Outcome::Fail : RV::Outcome::Pass, counts);
}

// The host's body as this peer sees it, once it is seated: a driver's body stands between a passenger and the engine too.
void ClientTick(uint64_t now) {
    if (g_step == Step::Await) {
        if (!g_since) g_since = now;
        if (coop::atv_sync::ActorSeatedBy(0)) Go(Step::Looks, now);
        else if (now - g_since > kAwaitMs) Over(RV::Outcome::Invalid, "the host was never seated");
        return;
    }
    if (now - g_since < kSettleMs) return;
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(0);
    void* const body = rp ? rp->GetActor() : nullptr;
    void* const comps[2] = {body ? ue_wrap::puppet::GetMeshPlayerVisibleComponent(body) : nullptr,
                            body ? ue_wrap::puppet::GetNativeBodyMeshComponent(body) : nullptr};
    int resp[2] = {-1, -1};
    for (int i = 0; i < 2; ++i)
        if (comps[i]) resp[i] = E::GetCollisionResponseToChannel(comps[i], kOcclusionChannel);
    const std::string said = "the host's body answers the channel " + std::to_string(resp[0]) + " and " + std::to_string(resp[1]);
    if (resp[0] < 0 && resp[1] < 0) Over(RV::Outcome::Invalid, "the host's body did not read");
    else Over(resp[0] == kBlock || resp[1] == kBlock ? RV::Outcome::Fail : RV::Outcome::Pass, said);
}

}  // namespace

void Tick(coop::net::Session* session) {
    static const bool on = coop::config::ResolveFlag(::coop::config_registry::rows::skin_muffle_drill);
    if (!on || !session || g_step == Step::Over || !session->running()) return;
    auto& reg = coop::players::Registry::Get();
    void* const me = reg.Local();
    if (!me) return;
    if (session->role() == coop::net::Role::Host) HostTick(*session, me, ::GetTickCount64());
    else if (reg.LocalPeerId() == kSlot && coop::net_pump::IsWorldSettled()) ClientTick(::GetTickCount64());
}

void OnDisconnect() {
    if (!g_ownSkin.empty()) coop::local_body::RequestSkin(g_ownSkin);
    g_ownSkin.clear();
    g_step = Step::Await;
    g_since = 0;
    g_try = {};
    g_look = g_onLine = g_blocked = 0;
}

}  // namespace coop::dev::skin_muffle_drill

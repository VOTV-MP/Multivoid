// coop/dev/kerfur_hold_drill.cpp -- see coop/dev/kerfur_hold_drill.h.

#include "coop/dev/kerfur_hold_drill.h"

#include "harness/autotest.h"  // IsClientRole
#include "harness/autotest/peer_signal.h"
#include "harness/session_runtime.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_props.h"
#include "coop/dev/spawn_npc.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/hand_carry.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_key_index.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/actors/inventory.h"
#include "ue_wrap/actors/kerfur.h"
#include "ue_wrap/actors/kerfur_hold.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_mainplayer.h"

#include <atomic>
#include <cmath>
#include <cstdlib>
#include <string>

namespace coop::dev::kerfur_hold_drill {
namespace {

namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace K  = ue_wrap::kerfur;
namespace KH = ue_wrap::kerfur_hold;
namespace PS = harness::autotest::peer_signal;
namespace R  = ue_wrap::reflection;
namespace RV = coop::rig_verdict;

constexpr const char*    kTag      = "kerfur-hold";
constexpr const wchar_t* kDisc     = L"prop_floppyDisc_R_C";
constexpr int            kStepSec  = 120;    // a bound on the other peer's step: INVALID only
constexpr int            kJudgeSec = 12;     // the time a state is given to arrive after the other peer's mark, then it is judged
constexpr int            kArmsMs   = 3000;   // the arms' raise, over on both peers before the heights are read
constexpr float          kHeightCm = 15.f;   // the heights may differ by this: each copy breathes to its own animation
constexpr float          kBesideCm = 110.f;  // the Omega from the client's body: inside a press's reach

bool Stay() { return coop::config::ResolveEnum(coop::config_registry::rows::kerfur_hold_drill) == "stay"; }

template <class Fn>
void OnGT(Fn&& fn) {
    if (ue_wrap::game_thread::RunAndWait([&fn](std::atomic<int>& d) { fn(); d.store(1); }) != 1)
        UE_LOGE("kerfur-hold-drill: a game-thread task faulted -- what it was to read stays unread");
}

// Poll `pred` on the game thread every 100 ms for at most `seconds`. With `judged`, a miss is the caller's to judge.
template <class Pred>
bool WaitGT(const char* what, int seconds, Pred pred, bool judged = false) {
    return PS::WaitFor(what, seconds, [&] {
        bool ok = false;
        OnGT([&] { ok = pred(); });
        return ok;
    }, !judged);
}

std::string Narrow(const std::wstring& w) {
    std::string s;
    for (const wchar_t c : w) s.push_back(c < 0x80 ? static_cast<char>(c) : '?');
    return s;
}

void* HeldBy(void* omega) {
    void* held = nullptr;
    KH::ReadHeld(omega, held);
    return held;
}

// The carried prop's height over the Omega's origin, kNoHeight when unread: the two peers' must agree.
constexpr float kNoHeight = -9999.f;
float Height(void* omega, void* prop) {
    ue_wrap::FVector o{}, p{};
    return E::TryGetActorLocation(omega, o) && E::TryGetActorLocation(prop, p) ? p.Z - o.Z : kNoHeight;
}

// ---- the host ----

void RunHost() {
    if (!WaitGT("the host's world settled and the object index caught up", 360, [] {
            return coop::players::Registry::Get().Local() && coop::host_world_settle::Settled() &&
                   ue_wrap::object_index::IsSeeded() && ue_wrap::object_index::Backlog() == 0;
        }))
        return;
    std::string key;
    if (!PS::AwaitText("client_ready", key, 480)) return;  // its hand holds a disc the host can see
    if (!WaitGT("the client's slot world-ready", kStepSec,
                [] { return harness::session_runtime::Session().IsSlotWorldReady(1); }))
        return;
    std::wstring wkey;

    ue_wrap::CachedObjRef omega;
    uint32_t eid = 0;
    if (!WaitGT("an Omega beside the client", kStepSec, [&] {
            if (!omega.Get()) {
                coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(1);
                void* const body = rp && rp->valid() && rp->HasPose() ? rp->GetActor() : nullptr;
                ue_wrap::FVector at{};
                float floorZ = 0.f;
                if (!body || !E::TryGetActorLocation(body, at) ||
                    !coop::dev::drill_props::FloorAt(body, at.X + kBesideCm, at.Y, at.Z + 50.f, 400.f, 20.f, &floorZ))
                    return false;
                omega.Set(coop::dev::spawn_npc::SpawnAt(L"kerfurOmega_C", ue_wrap::FVector{at.X + kBesideCm, at.Y, floorZ + 95.f}));
                if (omega.Get()) K::RunActionName(omega.Get(), coop::players::Registry::Get().Local(), L"idle");
            }
            const EL::ElementId id = omega.Get() ? EL::Registry::Get().EidForActor(omega.Get()) : EL::kInvalidId;
            eid = id == EL::kInvalidId ? 0u : static_cast<uint32_t>(id);
            return eid != 0;
        }))
        return;
    PS::Mark("omega", std::to_string(eid));

    if (!PS::Await("given", 2 * kStepSec)) return;
    uint32_t heldEid = 0;
    const bool carried = WaitGT("the Omega carrying the client's disc", kJudgeSec, [&] {
        void* const held = HeldBy(omega.Get());
        if (!held || R::ClassNameOf(held) != kDisc) return false;
        wkey = ue_wrap::prop::GetInteractableKeyString(held);   // the host's own: a client's record names no prop
        const EL::ElementId id = EL::Registry::Get().EidForActor(held);
        heldEid = id == EL::kInvalidId ? 0u : static_cast<uint32_t>(id);
        return heldEid != 0;
    }, true);
    if (!carried) {
        PS::Mark("held", "-");
        RV::Say(kTag, RV::Outcome::Fail, "the client's take_object left the host's Omega without the disc in its hands");
        return;
    }
    ::Sleep(kArmsMs);
    float height = kNoHeight;
    OnGT([&] { height = Height(omega.Get(), HeldBy(omega.Get())); });
    key = Narrow(wkey);
    PS::Mark("held", std::to_string(heldEid) + " " + std::to_string(static_cast<int>(height)) + " " + key);

    std::string word;
    if (!PS::AwaitText("seen", word, kStepSec)) return;
    if (word != "ok") {
        UE_LOGI("kerfur-hold-drill: HOST the client has judged");
        return;
    }
    bool still = false;
    OnGT([&] { still = HeldBy(omega.Get()) != nullptr; });
    if (!still) {   // the client's own disc ended with the answer: its end must not reach the Omega's
        PS::Mark("take", "-");
        RV::Say(kTag, RV::Outcome::Fail, "the Omega's disc '%s' ended with the client's own", key.c_str());
        return;
    }
    if (Stay()) {
        PS::Mark("take", "-");
        RV::Say(kTag, RV::Outcome::Pass, "the Omega carries the client's disc '%s' on both peers, and keeps it", key.c_str());
        return;
    }
    PS::Mark("take", "go");
    if (!PS::AwaitText("back", word, kStepSec)) return;
    if (word != "ok") {
        UE_LOGI("kerfur-hold-drill: HOST the client has judged");
        return;
    }
    const bool gone = WaitGT("the disc gone from the host's world", kJudgeSec,
                             [&] { return !HeldBy(omega.Get()) && !coop::prop_key_index::Find(wkey); }, true);
    RV::Say(kTag, gone ? RV::Outcome::Pass : RV::Outcome::Fail,
            gone ? "the disc '%s' went to the Omega's hands on both peers and back to the client's inventory"
                 : "the client has the disc '%s' and the host still holds one",
            key.c_str());
}

// ---- the client ----

// This player's take_object on its copy of the Omega. False when the call could not run.
bool Press(ue_wrap::CachedObjRef& mirror) {
    bool ran = false;
    OnGT([&] { ran = mirror.Get() && K::RunActionName(mirror.Get(), coop::players::Registry::Get().Local(), L"take_object"); });
    if (!ran) RV::Say(kTag, RV::Outcome::Invalid, "take_object could not run on this client's copy");
    return ran;
}

void RunClient() {
    if (!WaitGT("this client's join complete", 480, [] {
            coop::RemotePlayer* const host = coop::players::Registry::Get().Puppet(0);
            return harness::session_runtime::Session().connected() && coop::net_pump::HasAnnouncedWorldReady() &&
                   coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle && host && host->valid();
        }))
        return;
    std::string key;
    OnGT([&] {
        void* const me = coop::players::Registry::Get().Local();
        void* const cls = R::FindClass(kDisc);
        ue_wrap::FVector at{};
        if (!me || !cls || !E::TryGetActorLocation(me, at)) return;
        void* const disc = E::SpawnActor(cls, ue_wrap::FVector{at.X, at.Y + 80.f, at.Z});
        bool collected = false;
        if (!disc || !E::CallMainPlayerHoldObject(me, disc, collected) || !collected) return;
        if (void* const held = coop::hand_carry::LocalHeld()) key = Narrow(ue_wrap::prop::GetInteractableKeyString(held));
    });
    if (key.empty() || key == "None") {
        RV::Say(kTag, RV::Outcome::Invalid, "this client's disc did not come into its hand with a key");
        return;
    }
    if (!WaitGT("this client's hand announced", kStepSec, [] { return coop::hand_item::OwnAnnounced(kDisc); })) return;
    PS::Mark("client_ready", key);

    std::string text;
    if (!PS::AwaitText("omega", text, 2 * kStepSec)) return;
    const auto eid = static_cast<EL::ElementId>(std::strtoul(text.c_str(), nullptr, 10));
    ue_wrap::CachedObjRef mirror;
    if (!WaitGT("the Omega's copy on this client", kStepSec, [&] {
            if (void* const a = EL::LiveActorOfType(eid, EL::ElementType::Npc)) mirror.Set(a);
            return mirror.Get() != nullptr;
        }))
        return;
    if (!Press(mirror)) return;
    PS::Mark("given");
    if (!PS::AwaitText("held", text, kStepSec) || text == "-") return;

    const auto heldEid = static_cast<EL::ElementId>(std::strtoul(text.c_str(), nullptr, 10));
    const size_t gap = text.find(' '), last = text.rfind(' ');
    const float hostHeight = gap == std::string::npos ? kNoHeight : static_cast<float>(std::atoi(text.c_str() + gap + 1));
    key = last == std::string::npos ? std::string() : text.substr(last + 1);
    bool copy = false, hung = false, empty = false;
    WaitGT("the carried disc on this client", kJudgeSec, [&] {
        void* const prop = EL::LivePropActor(heldEid);
        void* parent = nullptr;
        copy = prop != nullptr;
        hung = prop && E::GetAttachParentActor(prop, parent) && parent == mirror.Get();
        empty = coop::hand_carry::LocalHeld() == nullptr;
        return hung && empty;
    }, true);
    if (!hung || !empty) {
        PS::Mark("seen", "-");
        RV::Say(kTag, RV::Outcome::Fail, "on this client: the carried disc's copy=%d, attached to the Omega=%d, this hand empty=%d",
                copy ? 1 : 0, hung ? 1 : 0, empty ? 1 : 0);
        return;
    }
    ::Sleep(kArmsMs);
    float height = kNoHeight;
    OnGT([&] { height = Height(mirror.Get(), EL::LivePropActor(heldEid)); });
    UE_LOGI("kerfur-hold-drill: CLIENT the carried disc is %.0f cm over the Omega's origin here, %.0f on the host", height, hostHeight);
    if (height == kNoHeight || std::fabs(height - hostHeight) > kHeightCm) {
        PS::Mark("seen", "-");
        RV::Say(kTag, RV::Outcome::Fail, "the carried disc hangs %.0f cm over the Omega's origin here and %.0f on the host", height,
                hostHeight);
        return;
    }
    PS::Mark("seen", "ok");
    if (!PS::AwaitText("take", text, kStepSec) || text == "-") return;

    if (!Press(mirror)) return;
    const std::wstring wkey(key.begin(), key.end());
    const bool back = WaitGT("the disc in this client's inventory", kJudgeSec, [&] {
        ue_wrap::save_record::SaveRecord rec;
        return ue_wrap::inventory::ReadByKey(wkey, rec);
    }, true);
    PS::Mark("back", back ? "ok" : "-");
    if (!back) RV::Say(kTag, RV::Outcome::Fail, "the disc '%s' did not come back into this client's inventory", key.c_str());
}

}  // namespace

DWORD WINAPI Thread(LPVOID /*arg*/) {
    if (!PS::Begin(kTag)) return 0;
    if (harness::autotest::IsClientRole()) RunClient();
    else RunHost();
    return 0;
}

}  // namespace coop::dev::kerfur_hold_drill

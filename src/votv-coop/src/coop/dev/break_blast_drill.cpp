// coop/dev/break_blast_drill.cpp -- see coop/dev/break_blast_drill.h.

#include "coop/dev/break_blast_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_hold.h"
#include "coop/dev/drill_marker.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/container_break.h"
#include "coop/props/prop_drive_host.h"
#include "coop/props/prop_element_tracker.h"
#include "coop/props/prop_syncer.h"
#include "coop/props/remote_prop.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/explosion_sync.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <string>

namespace coop::dev::break_blast_drill {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace P  = ue_wrap::profile;
namespace CB = coop::props::container_break;
namespace DM = coop::dev::drill_marker;
namespace RV = coop::rig_verdict;
namespace XS = coop::explosion_sync;

constexpr const char* kVerdict = "break_blast";
constexpr const char* kTag = "[BREAK-BLAST]";
constexpr DM::Tag kMark = DM::Tag::kBreakBlast;
constexpr int kGuest = 1;
constexpr uint64_t kBoundMs = 30000;      // a step that waits on the other peer; past it, INVALID
constexpr uint64_t kJoinMs = 480000;
constexpr uint64_t kRestMs = 3000;        // after a break: a second blast would show, and the players stand up again
constexpr float kLethal = 100000.f;
constexpr float kFullCan = 100.f;         // a gas can blasts from 25 up
constexpr float kLiftCm = 1500.f;         // the far leg: how high the guest takes its can, at a speed a throw flies
constexpr float kLiftCmS = 1000.f;
constexpr float kFarCm = 1200.f;          // the host's can this far from the guest's body is past a held break's reach

struct Leg {
    const char* name;
    const wchar_t* path;
    bool fire;
    bool carried = false;   // broken far from the guest's body, while its row stands on the can
};
constexpr Leg kLegs[] = {
    {"bomb barrel", L"/Game/objects/prop_bombBarrel.prop_bombBarrel_C", false},
    {"gas can", L"/Game/objects/prop_gascan.prop_gascan_C", false},
    {"gas can far away", L"/Game/objects/prop_gascan.prop_gascan_C", false, true},
    {"burned gas can", L"/Game/objects/prop_gascan.prop_gascan_C", true},
    {"bomb bottle", L"/Game/objects/prop_bombBottle.prop_bombBottle_C", false},
    {"crystal", L"/Game/objects/prop_crystal_explode.prop_crystal_explode_C", false},
    {"explosive drive", L"/Game/objects/prop_drive_explosive.prop_drive_explosive_C", false},
    {"burned balloon", L"/Game/objects/prop_balloon_h.prop_balloon_h_C", true},
};
constexpr int kLegCount = static_cast<int>(std::size(kLegs));

// A step's word in the top byte, an element id, a count or a reason below it.
enum class Word : uint32_t { Grab = 1, Hit, Burn, Read, NoGrab, NoHit, Blasts, CopyStands, Over, Push, Lift, Refused };
constexpr uint32_t kBody = 0x00FFFFFFu;

enum class Step : uint8_t { Join, Lay, Bind, Held, Lifted, Broken, Rest, Answer, Done };
Step g_step = Step::Join;
uint64_t g_stepMs = 0;
int g_leg = 0;
uint32_t g_eid = 0, g_was = 0, g_markBase = 0, g_read = 0;
ue_wrap::CachedObjRef g_prop;   // HOST: the leg's prop
uint32_t g_grabEid = 0;         // GUEST: the copy to grab once it is here
uint64_t g_grabMs = 0;
uint32_t g_pushEid = 0;         // GUEST: the copy to claim by a push once it is here
uint32_t g_liftEid = 0;         // GUEST: the copy it holds up, until it is gone
uint64_t g_liftMs = 0;
ue_wrap::FVector g_liftFrom{};
bool g_awaitBreak = false;      // GUEST: its lethal call is out; a refusal of it is told to the host
uint32_t g_refusedWas = 0;
int g_invinc = -1;

bool On() {
    static const bool on = coop::config::ResolveFlag(::coop::config_registry::rows::break_blast_drill);
    return on;
}

uint64_t Now() { return ::GetTickCount64(); }
void Next(Step s) { g_step = s; g_stepMs = Now(); }
void* Me() { return coop::players::Registry::Get().Local(); }

void Send(coop::net::Session& s, Word w, uint32_t body = 0) {
    if (!DM::Send(s, kMark, (static_cast<uint32_t>(w) << 24) | (body & kBody)))
        UE_LOGW("%s word %u refused by the send", kTag, static_cast<unsigned>(w));
}

bool Hear(Word& w, uint32_t& body) {
    if (DM::Count(kMark) - g_markBase <= g_read) return false;
    const uint32_t t = DM::TokenAt(kMark, g_markBase + g_read++);
    w = static_cast<Word>(t >> 24);
    body = t & kBody;
    return true;
}

void End(coop::net::Session& s, RV::Outcome o, const char* why) {
    if (g_leg < kLegCount) RV::Say(kVerdict, o, "%s: %s", kLegs[g_leg].name, why);
    else RV::Say(kVerdict, o, "%s", why);
    Send(s, Word::Over);
    Next(Step::Done);
}

uint32_t Applied() {
    const XS::Counters c = XS::GetCounters();
    return c.applied[0] + c.applied[1] + c.applied[2];
}

// The game's own lethal call on the prop's physicsImpact component, as a hard impact or a fire makes it.
bool Lethal(void* prop, bool fire) {
    const int32_t off = R::FindPropertyOffset(R::ClassOf(prop), L"physicsImpact");
    void* const comp = off >= 0 ? *reinterpret_cast<void**>(static_cast<uint8_t*>(prop) + off) : nullptr;
    void* const fn = comp && R::IsLive(comp)
                         ? R::FindDispatchFunction(R::ClassOf(comp), fire ? L"fireDamage" : L"impactDamage", nullptr)
                         : nullptr;
    ue_wrap::ParamFrame f(fn);
    if (!fn || !f.valid()) return false;
    f.Set<float>(L"damage", kLethal);
    if (!fire) f.Set<void*>(L"actor", Me());
    return ue_wrap::Call(comp, f);
}

// The guest's own physics grab on its copy where it lies, as a player's grab holds a prop: it authors the prop then.
bool Grab(void* prop) {
    void* const me = Me();
    void* const mesh = ue_wrap::prop::GetStaticMesh(prop);
    void* const handle = me ? E::ReadMainPlayerGrabHandle(me) : nullptr;
    void* const cls = R::FindClass(P::name::PhysicsHandleComponentClass);
    void* const fn = cls ? R::FindFunction(cls, P::name::GrabComponentAtLocationFn) : nullptr;
    ue_wrap::FVector at{};
    if (!mesh || !handle || !fn || !E::TryGetActorLocation(prop, at)) return false;
    ue_wrap::ParamFrame f(fn);
    f.Set<void*>(L"Component", mesh);
    f.Set<ue_wrap::FVector>(L"GrabLocation", at);
    return f.valid() && ue_wrap::Call(handle, f) && E::WriteMainPlayerGrabbingPair(me, prop, mesh) &&
           E::IsMainPlayerGrabbing(me, prop);
}

// HOST: the leg's prop, laid 2.5 m ahead of the guest.
bool Lay() {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(kGuest);
    void* const body = rp && rp->valid() ? rp->GetActor() : nullptr;
    void* const cls = ue_wrap::asset_load::LoadObjectByPath(kLegs[g_leg].path);
    ue_wrap::FVector at{};
    if (!body || !cls || !E::TryGetActorLocation(body, at)) return false;
    const ue_wrap::FVector f = E::GetActorForwardVector(body);
    void* const prop = E::SpawnActor(cls, {at.X + f.X * 250.f, at.Y + f.Y * 250.f, at.Z + 40.f});
    if (!prop) return false;
    g_prop.Set(prop);
    return true;
}

// HOST: how far the host's copy stands from the guest's body; below 0 when either does not read.
float FromGuest(void* prop) {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(kGuest);
    void* const body = rp && rp->valid() ? rp->GetActor() : nullptr;
    ue_wrap::FVector at{}, by{};
    if (!body || !E::TryGetActorLocation(prop, at) || !E::TryGetActorLocation(body, by)) return -1.f;
    const float dx = at.X - by.X, dy = at.Y - by.Y, dz = at.Z - by.Z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

void FillCan(void* prop) {
    const int32_t off = R::FindPropertyOffset(R::ClassOf(prop), L"amount");
    if (off >= 0) std::memcpy(static_cast<uint8_t*>(prop) + off, &kFullCan, sizeof(kFullCan));
}

void HostTick(coop::net::Session& s) {
    if (g_step == Step::Done) return;
    const uint64_t in = Now() - g_stepMs;
    if (in > (g_step == Step::Join ? kJoinMs : kBoundMs)) {
        static constexpr const char* kWaits[] = {"the guest never came in", "the prop could not be laid",
                                                 "the prop took no element id", "the guest's hold was never admitted",
                                                 "the guest's can never got far", "the prop was never broken", "",
                                                 "the guest never answered"};
        return End(s, RV::Outcome::Invalid, kWaits[static_cast<int>(g_step)]);
    }
    if (g_step != Step::Join && !s.IsSlotWorldReady(kGuest)) return End(s, RV::Outcome::Invalid, "the guest left");
    Word w{};
    uint32_t body = 0;
    const bool heard = Hear(w, body);
    if (heard && w == Word::NoGrab) return End(s, RV::Outcome::Invalid, "the guest could not take its copy");
    if (heard && w == Word::NoHit) return End(s, RV::Outcome::Invalid, "the guest's lethal call did not run");
    if (heard && w == Word::Refused) {
        UE_LOGI("%s %s: the host refused the guest's break, reason %u", kTag, kLegs[g_leg].name, body);
        return End(s, RV::Outcome::Fail, "the host refused the guest's break of it");
    }
    void* const prop = g_prop.Alive() ? g_prop.Get() : nullptr;
    switch (g_step) {
    case Step::Join: {
        coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(kGuest);
        if (!coop::host_world_settle::Settled() || !s.IsSlotWorldReady(kGuest) || !rp || !rp->valid() || !rp->HasPose()) return;
        return Next(Step::Lay);
    }
    case Step::Lay:
        if (in >= kRestMs && Lay()) Next(Step::Bind);
        return;
    case Step::Bind: {
        const auto eid = prop ? coop::prop_element_tracker::GetPropElementIdForActor(prop) : coop::element::kInvalidId;
        if (eid == coop::element::kInvalidId) return;
        g_eid = static_cast<uint32_t>(eid);
        Send(s, kLegs[g_leg].carried ? Word::Push : Word::Grab, g_eid);
        return Next(Step::Held);
    }
    case Step::Held: {
        if (!prop) return End(s, RV::Outcome::Invalid, "the prop was gone before the hit");
        const bool row = coop::prop_drive_host::ClientSyncerOf(g_eid) == kGuest;
        if (!row && (kLegs[g_leg].carried || !coop::remote_prop::IsDrivenBy(prop, kGuest))) return;
        FillCan(prop);
        g_was = XS::GetCounters().captured;
        if (kLegs[g_leg].carried) {
            Send(s, Word::Lift, g_eid);
            return Next(Step::Lifted);
        }
        Send(s, kLegs[g_leg].fire ? Word::Burn : Word::Hit, g_eid);
        return Next(Step::Broken);
    }
    case Step::Lifted:
        if (!prop) return End(s, RV::Outcome::Invalid, "the prop was gone before the hit");
        if (coop::prop_drive_host::ClientSyncerOf(g_eid) != kGuest)
            return End(s, RV::Outcome::Invalid, "the guest's row ended before its can was far");
        if (FromGuest(prop) < kFarCm) return;
        UE_LOGI("%s %s: the host's can stands %.0f cm from the guest's body", kTag, kLegs[g_leg].name,
                static_cast<double>(FromGuest(prop)));
        Send(s, Word::Hit, g_eid);
        return Next(Step::Broken);
    case Step::Broken:
        if (!prop) Next(Step::Rest);
        return;
    case Step::Rest:
        if (in < kRestMs) return;
        Send(s, Word::Read, g_eid);
        return Next(Step::Answer);
    case Step::Answer: {
        if (!heard || (w != Word::Blasts && w != Word::CopyStands)) return;
        const uint32_t made = XS::GetCounters().captured - g_was;
        UE_LOGI("%s %s: the host made %u blast(s), the guest saw %u, its copy %s", kTag, kLegs[g_leg].name, made, body,
                w == Word::Blasts ? "is gone" : "stands");
        if (made == 0) return End(s, RV::Outcome::Fail, "the prop is gone and the host made no blast");
        if (made > 1) return End(s, RV::Outcome::Fail, "the host made more than one blast");
        if (body != 1) return End(s, RV::Outcome::Fail, "the guest did not see the one blast once");
        if (w == Word::CopyStands) return End(s, RV::Outcome::Fail, "the guest's copy still stands");
        if (++g_leg == kLegCount) return End(s, RV::Outcome::Pass, "every prop blasted once, on both peers");
        return Next(Step::Lay);
    }
    default:
        return;
    }
}

// GUEST: the copy of `eid` once it is here with its key, else null.
void* Copy(uint32_t eid) {
    void* const copy = coop::element::LivePropActor(static_cast<coop::element::ElementId>(eid));
    const std::wstring key = copy ? ue_wrap::prop::GetInteractableKeyString(copy) : std::wstring();
    return !key.empty() && key != L"None" ? copy : nullptr;
}

// GUEST: the take of the leg's copy, by a grab or by a push's claim, retried until it is here; the can it holds up.
void GuestHands(coop::net::Session& s) {
    if (g_grabEid != 0 || g_pushEid != 0) {
        void* const copy = Copy(g_grabEid ? g_grabEid : g_pushEid);
        const bool took = copy && (g_grabEid ? Grab(copy)
                                             : coop::prop_syncer::Claim(copy, coop::net::PropSyncReason::BodyPush));
        if (took) {
            UE_LOGI("%s the guest %s eid=%u", kTag, g_grabEid ? "holds" : "claimed", g_grabEid ? g_grabEid : g_pushEid);
            g_grabEid = g_pushEid = 0;
        } else if (Now() - g_grabMs > kBoundMs / 2) {
            g_grabEid = g_pushEid = 0;
            Send(s, Word::NoGrab);
        }
    }
    if (g_liftEid != 0) {
        void* const copy = Copy(g_liftEid);
        if (!copy) {
            g_liftEid = 0;
        } else {
            const float rise = kLiftCmS * static_cast<float>(Now() - g_liftMs) / 1000.f;
            const float up = rise < kLiftCm ? rise : kLiftCm;
            E::SetActorLocation(copy, {g_liftFrom.X, g_liftFrom.Y, g_liftFrom.Z + up});
        }
    }
    if (g_awaitBreak && CB::RefusedAnswerCount() > g_refusedWas) {
        g_awaitBreak = false;
        Send(s, Word::Refused, CB::LastRefusalReason());
    }
}

void GuestTick(coop::net::Session& s) {
    GuestHands(s);
    Word w{};
    uint32_t body = 0;
    if (!Hear(w, body)) return;
    void* const copy = coop::element::LivePropActor(static_cast<coop::element::ElementId>(body));
    switch (w) {
    case Word::Grab:
        g_grabEid = body;
        g_grabMs = Now();
        return;
    case Word::Push:
        g_pushEid = body;
        g_grabMs = Now();
        return;
    case Word::Lift:
        if (!copy || !E::TryGetActorLocation(copy, g_liftFrom)) return Send(s, Word::NoHit);
        g_liftEid = body;
        g_liftMs = Now();
        return;
    case Word::Hit:
    case Word::Burn:
        g_was = Applied();
        g_refusedWas = CB::RefusedAnswerCount();
        g_awaitBreak = true;
        if (!copy || !Lethal(copy, w == Word::Burn)) Send(s, Word::NoHit);
        return;
    case Word::Read:
        g_awaitBreak = false;
        g_liftEid = 0;
        return Send(s, copy ? Word::CopyStands : Word::Blasts, Applied() - g_was);
    default:
        return;
    }
}

}  // namespace

void Tick(coop::net::Session* s) {
    if (!On() || !s || !s->running() || !Me()) return;
    if (!g_stepMs) {
        g_stepMs = Now();
        DM::Enable();
    }
    if (!s->connected()) {
        if (s->role() == coop::net::Role::Host && g_step == Step::Join) g_stepMs = Now();
        return;
    }
    coop::dev::drill_hold::Hold(Me(), L"startInvinc", g_invinc, 0, kTag);
    if (s->role() == coop::net::Role::Host) HostTick(*s);
    else GuestTick(*s);
}

void OnDisconnect() {
    if (!On()) return;
    coop::dev::drill_hold::Put(Me(), L"startInvinc", g_invinc, kTag);
    g_step = Step::Join;
    g_stepMs = 0;
    g_leg = 0;
    g_eid = g_was = g_grabEid = g_pushEid = g_liftEid = 0;
    g_grabMs = g_liftMs = 0;
    g_awaitBreak = false;
    g_prop.Reset();
    g_markBase = DM::Count(kMark);
    g_read = 0;
}

}  // namespace coop::dev::break_blast_drill

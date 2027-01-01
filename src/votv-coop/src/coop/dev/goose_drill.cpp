// coop/dev/goose_drill.cpp -- see coop/dev/goose_drill.h.

#include "coop/dev/goose_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/creatures/creature_class.h"
#include "coop/creatures/npc_world_enum.h"
#include "coop/creatures/rufus_hunt.h"
#include "coop/dev/drill_hold.h"
#include "coop/dev/drill_marker.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/player_hit.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/shelter_spot.h"
#include "coop/props/container_break.h"
#include "coop/props/prop_drive_host.h"
#include "coop/props/prop_element_tracker.h"
#include "coop/props/remote_prop.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/rig_verdict.h"
#include "coop/session/teleport_client.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/facts/function_row.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace coop::dev::goose_drill {
namespace {

namespace CB = coop::props::container_break;
namespace DM = coop::dev::drill_marker;
namespace E  = ue_wrap::engine;
namespace P  = ue_wrap::profile;
namespace R  = ue_wrap::reflection;
namespace RV = coop::rig_verdict;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowHurt, "goose_drill", nullptr, L"Add Player Damage", AnyClass);
constexpr int kTagHurt = 0x47534401;  // 'GSD' 1

constexpr const char* kVerdict = "goose";
constexpr const char* kTag = "[GOOSE]";
constexpr DM::Tag kMark = DM::Tag::kGoose;
constexpr int kGuest = 1;
constexpr uint64_t kBoundMs = 30000;  // a step that waits on an event; past it, INVALID
constexpr uint64_t kJoinMs = 480000;
constexpr int kBorn = 100;            // what one goose bears
constexpr int kBornAtLeast = 90;      // some places of the ring may be inside a hill
// Hurts by the host's word before the PASS. Three that hold run about a hundred a second and a copy that wrongly thinks looks
// every 0.3 s, so the copies have looked more than once by then (the red mirror_brain_red).
constexpr uint32_t kHurts = 100;
constexpr uint32_t kAsked = kHurts * 4;  // hurts of a held guest run on the host before the guest is asked
constexpr uint32_t kLooks = 3 * 20;   // polls of the three with no hold: each has looked many times
constexpr int kStandTicks = 15;       // the guest's body stands: the same place this many ticks apart
constexpr float kStandCm = 2.f;
constexpr float kApartCm = 2000.f;    // the host must not be one a Rufus beside the guest could go for
constexpr float kRingCm = 120.f;

enum class Word : uint32_t { Grab = 1, Hit, Tell, Seen, Hurts, Hurt, OwnHurts, Left, LeftIs, NoGrab, NoHit, Refused, Over };
constexpr uint32_t kBody = 0x00FFFFFFu;

enum class Step : uint8_t { Join, Lay, Bind, Held, Born, Count, Clear, Ring, Hurt, EndAnswer, Done };
Step g_step = Step::Join;
uint64_t g_stepMs = 0;
uint32_t g_markBase = 0, g_read = 0;
ue_wrap::CachedObjRef g_goose;
int g_most = 0;                // the most Rufus that stood here at once since the hit
bool g_counting = false;
uint32_t g_grabEid = 0;        // GUEST: the copy to grab once it is here
uint64_t g_grabMs = 0;
bool g_awaitBreak = false;     // GUEST: its lethal call is out; a refusal of it is told to the host
uint32_t g_refusedWas = 0;
uint32_t g_sentHurts = 0;      // calls of the hurt on this machine's player that the host's word made
uint32_t g_ownHurts = 0;       // and those a Rufus of this machine made
bool g_toldHurts = false;      // GUEST: the host has been told that kHurts came by its word
bool g_toldOwn = false;        // GUEST: and that a copy of this machine hurt it
bool g_held = false;           // HOST: a Rufus held someone
uint32_t g_guestHurts = 0;     // HOST: the most hurts by its word the guest has said
bool g_askedHurts = false;     // HOST: the ask behind kAsked hurts is sent
uint32_t g_idleBase = 0, g_askedBase = 0;  // HOST: the hunt's counts when the three were laid
ue_wrap::FVector g_standAt{};  // HOST: where the guest's body was, and the ticks since
int g_standTicks = 0;
int g_invinc = -1;

bool On() {
    static const bool on = coop::config::ResolveFlag(::coop::config_registry::rows::goose_drill);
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
    RV::Say(kVerdict, o, "%s", why);
    Send(s, Word::Over);
    Next(Step::Done);
}

std::vector<void*> Rufuses() {
    std::vector<void*> out;
    void* const cls = ue_wrap::object_index::ClassByName(P::name::NpcClass_Rufus);
    if (!cls) return out;
    ue_wrap::object_index::ForEachInstanceOfKind(
        cls,
        [](void* ctx, void* obj, int32_t) {
            if (R::IsLive(obj) && !R::NameStartsWith(R::NameOf(obj), L"Default__"))
                static_cast<std::vector<void*>*>(ctx)->push_back(obj);
        },
        &out);
    return out;
}

// Each hurt a Rufus, or the host's word of one, runs on this machine's own player.
sg::Verdict OnHurtPre(const sg::Call& c) {
    if (!c.object || !coop::players::Registry::Get().IsLocal(c.object)) return sg::Verdict::Run;
    if (coop::player_hit::InApply()) ++g_sentHurts;
    else if (coop::creature_class::IsRufus(c.callerObject)) ++g_ownHurts;
    return sg::Verdict::Run;
}

// The game's own lethal call on the prop's physicsImpact component, as a hard impact makes it.
bool Lethal(void* prop) {
    const int32_t off = R::FindPropertyOffset(R::ClassOf(prop), L"physicsImpact");
    void* const comp = off >= 0 ? *reinterpret_cast<void**>(static_cast<uint8_t*>(prop) + off) : nullptr;
    void* const fn = comp && R::IsLive(comp) ? R::FindDispatchFunction(R::ClassOf(comp), L"impactDamage", nullptr) : nullptr;
    ue_wrap::ParamFrame f(fn);
    if (!fn || !f.valid()) return false;
    f.Set<float>(L"damage", 100000.f);
    f.Set<void*>(L"actor", Me());
    return ue_wrap::Call(comp, f);
}

// The guest's own physics grab on its copy where it lies: it authors the prop then.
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

void* GuestBody() {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(kGuest);
    return rp && rp->valid() && rp->HasPose() ? rp->GetActor() : nullptr;
}

bool Lay() {
    void* const body = GuestBody();
    void* const cls = ue_wrap::asset_load::LoadObjectByPath(L"/Game/objects/prop_goose.prop_goose_C");
    ue_wrap::FVector at{};
    if (!body || !cls || !E::TryGetActorLocation(body, at)) return false;
    const ue_wrap::FVector f = E::GetActorForwardVector(body);
    void* const prop = E::SpawnActor(cls, {at.X + f.X * 200.f, at.Y + f.Y * 200.f, at.Z + 40.f});
    if (!prop) return false;
    g_goose.Set(prop);
    return true;
}

float Distance(const ue_wrap::FVector& a, const ue_wrap::FVector& b) {
    return std::sqrt((a.X - b.X) * (a.X - b.X) + (a.Y - b.Y) * (a.Y - b.Y) + (a.Z - b.Z) * (a.Z - b.Z));
}

// HOST: how far its own player stands from the guest's body; below 0 when either does not read.
float Apart() {
    ue_wrap::FVector a{}, b{};
    void* const body = GuestBody();
    if (!body || !Me() || !E::TryGetActorLocation(body, a) || !E::TryGetActorLocation(Me(), b)) return -1.f;
    return Distance(a, b);
}

// HOST: true once the guest's body reads in the same place kStandTicks ticks apart.
bool GuestStands() {
    void* const body = GuestBody();
    ue_wrap::FVector at{};
    if (!body || !E::TryGetActorLocation(body, at)) {
        g_standTicks = 0;
        return false;
    }
    if (++g_standTicks < kStandTicks) return false;
    g_standTicks = 0;
    const bool still = Distance(at, g_standAt) <= kStandCm;
    g_standAt = at;
    return still;
}

// HOST: to the floor beside the base's bed, far from the KPP gate, where both players of a fresh game begin.
bool HostToBed() {
    const coop::shelter_spot::Target bed = coop::shelter_spot::Choose(Me());
    return bed.kind == coop::shelter_spot::Kind::Bed &&
           coop::teleport_client::ApplyLocally({bed.x, bed.y, bed.z, 0.f, 0.f, 0.f});
}

int LayRing() {
    void* const body = GuestBody();
    void* const cls = ue_wrap::object_index::ClassByName(P::name::NpcClass_Rufus);
    ue_wrap::FVector at{};
    if (!body || !cls || !E::TryGetActorLocation(body, at)) return 0;
    int made = 0;
    for (int i = 0; i < 3; ++i) {
        const float a = 2.0944f * static_cast<float>(i);
        if (E::SpawnActor(cls, {at.X + kRingCm * std::cos(a), at.Y + kRingCm * std::sin(a), at.Z + 20.f})) ++made;
    }
    return made;
}

bool AnyHolds() {
    for (void* rufus : Rufuses()) {
        int32_t off = -1;
        uint8_t mask = 0;
        if (R::FindBoolProperty(R::ClassOf(rufus), L"grabb", off, mask) &&
            (static_cast<const uint8_t*>(rufus)[off] & mask) != 0)
            return true;
    }
    return false;
}

void EndAll() {
    for (void* rufus : Rufuses()) E::DestroyActor(rufus);
}

void CountHere() {
    if (g_counting) g_most = (std::max)(g_most, static_cast<int>(Rufuses().size()));
}

// HOST: what never came, for the bound of the step it waits in.
const char* Waited() {
    switch (g_step) {
    case Step::Join: return "the guest never came in";
    case Step::Lay: return "the guest never stood, or the goose could not be laid";
    case Step::Bind: return "the goose took no element id";
    case Step::Held: return "the guest's hold was never admitted";
    case Step::Born: return "the goose was never broken, or its births never went out";
    case Step::Count: return "the guest never said its count";
    case Step::Clear: return "the first Rufus never went";
    case Step::Ring: return "the three could not be laid";
    case Step::Hurt:
        if (!g_held) return "no Rufus took hold of the guest, and the looks of the three never added up";
        return g_askedHurts ? "the guest's hurts never reached the number" : "the held guest's hurts never came";
    case Step::EndAnswer: return "the guest never said what is left";
    default: return "";
    }
}

void HostTick(coop::net::Session& s) {
    if (g_step == Step::Done) return;
    if (Now() - g_stepMs > (g_step == Step::Join ? kJoinMs : kBoundMs))
        return End(s, RV::Outcome::Invalid, Waited());
    if (g_step != Step::Join && !s.IsSlotWorldReady(kGuest)) return End(s, RV::Outcome::Invalid, "the guest left");
    Word w{};
    uint32_t body = 0;
    const bool heard = Hear(w, body);
    if (heard && w == Word::NoGrab) return End(s, RV::Outcome::Invalid, "the guest could not take the goose");
    if (heard && w == Word::NoHit) return End(s, RV::Outcome::Invalid, "the guest's lethal call did not run");
    if (heard && w == Word::Refused) return End(s, RV::Outcome::Fail, "the host refused the guest's break of the goose");
    if (heard && w == Word::OwnHurts) return End(s, RV::Outcome::Fail, "the guest's own copies hurt the guest");
    CountHere();
    void* const goose = g_goose.Alive() ? g_goose.Get() : nullptr;
    switch (g_step) {
    case Step::Join:
        if (!coop::host_world_settle::Settled() || !s.IsSlotWorldReady(kGuest) || !GuestBody()) return;
        if (!HostToBed()) return End(s, RV::Outcome::Invalid, "the host could not go to the base's bed");
        Next(Step::Lay);
        return;
    case Step::Lay:
        if (!GuestStands()) return;
        if (Apart() < kApartCm) return End(s, RV::Outcome::Invalid, "the host stands too near the guest");
        if (!Rufuses().empty()) return End(s, RV::Outcome::Invalid, "a Rufus stood in the world already");
        if (Lay()) Next(Step::Bind);
        return;
    case Step::Bind: {
        const auto eid = goose ? coop::prop_element_tracker::GetPropElementIdForActor(goose) : coop::element::kInvalidId;
        if (eid == coop::element::kInvalidId) return;
        Send(s, Word::Grab, static_cast<uint32_t>(eid));
        return Next(Step::Held);
    }
    case Step::Held: {
        if (!goose) return End(s, RV::Outcome::Invalid, "the goose was gone before the hit");
        const auto eid = coop::prop_element_tracker::GetPropElementIdForActor(goose);
        if (coop::prop_drive_host::ClientSyncerOf(eid) != kGuest && !coop::remote_prop::IsDrivenBy(goose, kGuest)) return;
        g_counting = true;
        Send(s, Word::Hit, static_cast<uint32_t>(eid));
        return Next(Step::Born);
    }
    case Step::Born:
        // The births are one loop of the goose's graph, run before it ends; each is enrolled and sent by the birth
        // catch's drain, so the marker below goes behind them on the ordered lane once nothing waits for the drain.
        if (goose || coop::npc_world_enum::PendingExSpawnCount() != 0) return;
        g_counting = false;
        UE_LOGI("%s the host bore %d Rufus", kTag, g_most);
        if (g_most < kBornAtLeast || g_most > kBorn)
            return End(s, RV::Outcome::Fail, "the guest broke the goose and the host did not bear its Rufus");
        Send(s, Word::Tell);
        return Next(Step::Count);
    case Step::Count:
        if (!heard || w != Word::Seen) return;
        UE_LOGI("%s the guest saw %u Rufus", kTag, body);
        if (static_cast<int>(body) != g_most) return End(s, RV::Outcome::Fail, "the guest did not see the host's Rufus");
        EndAll();
        return Next(Step::Clear);
    case Step::Clear:
        if (Rufuses().empty()) Next(Step::Ring);
        return;
    case Step::Ring:
        g_ownHurts = 0;
        g_idleBase = coop::rufus_hunt::IdlePolls();
        g_askedBase = coop::rufus_hunt::HurtsAsked();
        if (const int made = LayRing(); made > 0) {
            UE_LOGI("%s %d Rufus laid round the guest, the host %.0f cm away", kTag, made, static_cast<double>(Apart()));
            Next(Step::Hurt);
        }
        return;
    case Step::Hurt:
        if (g_ownHurts != 0) return End(s, RV::Outcome::Fail, "a Rufus beside the guest hurt the host");
        g_held = g_held || AnyHolds();
        if (heard && w == Word::Hurt) {
            UE_LOGI("%s held=%d; the guest says %u hurts by the host's word", kTag, g_held ? 1 : 0, body);
            if (body == 0) return End(s, RV::Outcome::Fail, "a Rufus held the guest and its hurt did not reach it");
            g_guestHurts = (std::max)(g_guestHurts, body);
        }
        if (g_held && g_guestHurts >= kHurts) {
            EndAll();
            Send(s, Word::Left);  // behind the destroys, so the guest answers after them
            return Next(Step::EndAnswer);
        }
        if (!g_held && coop::rufus_hunt::IdlePolls() - g_idleBase >= kLooks)
            return End(s, RV::Outcome::Fail, "no Rufus took hold of the guest beside it");
        if (g_held && !g_askedHurts && coop::rufus_hunt::HurtsAsked() - g_askedBase >= kAsked) {
            g_askedHurts = true;
            UE_LOGI("%s %u hurts run on the held guest -- asking it", kTag, coop::rufus_hunt::HurtsAsked() - g_askedBase);
            Send(s, Word::Hurts);
        }
        return;
    case Step::EndAnswer:
        if (!heard || w != Word::LeftIs) return;
        if (body != 0) return End(s, RV::Outcome::Fail, "the host's Rufus ended and the guest's stand");
        return End(s, RV::Outcome::Pass, "the host bears them, the guest sees them, and they hurt whom they hold");
    default:
        return;
    }
}

void GuestTick(coop::net::Session& s) {
    CountHere();
    if (g_grabEid != 0) {
        void* const copy = coop::element::LivePropActor(static_cast<coop::element::ElementId>(g_grabEid));
        const std::wstring key = copy ? ue_wrap::prop::GetInteractableKeyString(copy) : std::wstring();
        if (!key.empty() && key != L"None" && Grab(copy)) {
            g_grabEid = 0;
        } else if (Now() - g_grabMs > kBoundMs / 2) {
            g_grabEid = 0;
            Send(s, Word::NoGrab);
        }
    }
    if (g_awaitBreak && CB::RefusedAnswerCount() > g_refusedWas) {
        g_awaitBreak = false;
        Send(s, Word::Refused, CB::LastRefusalReason());
    }
    // What the host's verdict waits for, each told once, as soon as it is so.
    if (g_ownHurts != 0 && !g_toldOwn) {
        g_toldOwn = true;
        Send(s, Word::OwnHurts, g_ownHurts);
    }
    if (g_sentHurts >= kHurts && !g_toldHurts) {
        g_toldHurts = true;
        Send(s, Word::Hurt, g_sentHurts);
    }
    Word w{};
    uint32_t body = 0;
    if (!Hear(w, body)) return;
    switch (w) {
    case Word::Grab:
        g_grabEid = body;
        g_grabMs = Now();
        return;
    case Word::Hit: {
        void* const copy = coop::element::LivePropActor(static_cast<coop::element::ElementId>(body));
        g_refusedWas = CB::RefusedAnswerCount();
        g_awaitBreak = true;
        g_most = 0;
        g_counting = true;
        if (!copy || !Lethal(copy)) Send(s, Word::NoHit);
        return;
    }
    case Word::Tell:
        g_awaitBreak = g_counting = false;
        Send(s, Word::Seen, static_cast<uint32_t>(g_most));
        g_sentHurts = 0;  // from here on the hurts are the three's
        g_toldHurts = false;
        return;
    case Word::Hurts:
        return Send(s, Word::Hurt, g_sentHurts);
    case Word::Left:
        return Send(s, Word::LeftIs, static_cast<uint32_t>(Rufuses().size()));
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
        if (!sg::WatchName(kRowHurt, kTagHurt, &OnHurtPre, nullptr)) UE_LOGE("%s the hurt is not watched", kTag);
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
    g_most = 0;
    g_counting = g_awaitBreak = g_held = g_askedHurts = g_toldHurts = g_toldOwn = false;
    g_grabEid = 0;
    g_sentHurts = g_ownHurts = g_guestHurts = 0;
    g_standAt = ue_wrap::FVector{};
    g_standTicks = 0;
    g_goose.Reset();
    g_markBase = DM::Count(kMark);
    g_read = 0;
}

}  // namespace coop::dev::goose_drill

// coop/props/self_end_client.cpp -- the guest's half of coop/props/self_end: its copy of a prop the host owns never
// runs its own ending. A flare grenade's or a comet's hit and a lithium's blast are cancelled and the host is told
// where; a landmine's step-off and an impostor's tick are cancelled alone, since the host's copy feels those itself. A
// contact waits in a row, one an actor, for the copy's element id: told at most once a second, three times in all. MTA:
// the client that made a blast authors it (CGame.cpp:2831-2930); here the host's world owns it, so the guest tells why.
#include "coop/props/self_end.h"
#include "self_end_internal.h"  // co-located private header (src tree, not include/)

#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/props/active_drive.h"          // NowMs
#include "coop/props/prop_act_families.h"     // SharedTarget
#include "coop/props/prop_damage_gate.h"      // AuthoredHere
#include "coop/props/prop_drop_intent.h"      // StateOf
#include "coop/props/prop_throw.h"            // SeqFor
#include "coop/props/remote_prop.h"           // ResolveLiveActorByEid
#include "coop/session/net_pump.h"            // IsInAnnouncedWorld

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/facts/function_row.h"

namespace coop::self_end {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace sg = ue_wrap::script_gate;
using ThrowState = coop::prop_drop_intent::ThrowState;

UE_FACT_FN(kRowFlare, "self_end", L"prop_flareGren_C",
           L"BndEvt__prop_flareGren_StaticMesh_K2Node_ComponentBoundEvent_0_ComponentHitSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowComet, "self_end", L"prop_comet_C",
           L"BndEvt__prop_comet_StaticMesh_K2Node_ComponentBoundEvent_0_ComponentHitSignature__DelegateSignature", Declared);
UE_FACT_FN(kRowLithium, "self_end", L"prop_lithium_C", L"ExecuteUbergraph_prop_lithium", Declared);
UE_FACT_FN(kRowMineEnd, "self_end", L"prop_landmine_C",
           L"BndEvt__prop_landmine_Cylinder_K2Node_ComponentBoundEvent_1_ComponentEndOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowImpostor, "self_end", L"prop_impostor_C", L"ReceiveTick", Declared);
constexpr int kTagBase = 0x53454E00;  // "SEN" + the watch's place

constexpr int kRows = 8;
constexpr int kSaid = 64;  // the lines a session says of one kind, at most
constexpr uint8_t kTells = 3;
constexpr uint64_t kTellEveryMs = 1000;

// What shows a fresh grab or throw of a row's actor.
struct Episode {
    bool authored = false;
    bool grabbed = false;
    uint16_t seq = 0;
};

struct Pending {
    bool used = false;
    ue_wrap::CachedObjRef actor;
    ue_wrap::FVector place{};  // where the copy was at the first contact not yet told
    bool untold = false;
    uint64_t toldAtMs = 0;
    uint8_t tellsLeft = 0;
    bool waited = false;       // a tick saw it before its element id came
    bool mute = false;         // the no_tell red said its line
    uint32_t born = 0;         // the row's order, for a full table
    Episode spent{};           // a spent row: its actor's episode at the last tick
};
Pending g_rows[kRows];
int g_used = 0;
uint32_t g_born = 0;
ue_wrap::CachedObjRef g_said[kSaid];  // the actors whose cancel was said
uint64_t g_answered[kSaid] = {};      // the (eid, answer) pairs said
int g_answeredCount = 0;

bool IsClient() {
    N::Session* const s = detail::Session();
    return s && s->connected() && s->role() == N::Role::Client;
}

uint32_t EidOf(void* actor) {
    const EL::ElementId eid = EL::Registry::Get().EidForActor(actor);
    return eid == EL::kInvalidId ? 0u : static_cast<uint32_t>(eid);
}

// A copy the host ends. The one exception is this player's own: no element, no throw of ours waiting for the host's
// answer, in the world this client announced.
bool HostEndsCopy(void* actor) {
    if (EL::Registry::Get().EidForActor(actor) != EL::kInvalidId) return true;
    return !(coop::prop_drop_intent::StateOf(actor) == ThrowState::None && coop::net_pump::IsInAnnouncedWorld(actor));
}

bool Cancels(void* actor) {
    return actor && IsClient() && detail::Red() != dev::Red::LocalEnd && HostEndsCopy(actor);
}

// Once an actor: a contact fires every physics step while it lasts. A slot is free again when its actor is gone; with
// none free, nothing more is said.
void SayCancelled(void* actor) {
    ue_wrap::CachedObjRef* spare = nullptr;
    for (ue_wrap::CachedObjRef& ref : g_said) {
        if (ref.Is(actor)) return;
        if (!spare && !ref.Alive()) spare = &ref;
    }
    if (!spare) return;
    spare->Set(actor);
    ++detail::Tallies().cancelled;
    UE_LOGI("self_end: CLIENT cancelled the ending of a %ls (eid %u)", R::ClassNameOf(actor).c_str(), EidOf(actor));
}

void Drop(Pending& r) {
    r = Pending{};
    --g_used;
}

// A contact: a new row for this actor, or the place of its first contact not yet told. A lasting contact calls this every
// physics step, so a row that waits is left before anything is read of the actor. A bound copy this player does not author
// gets no row: the host's copy or its author has the word.
void Note(void* actor) {
    for (const Pending& r : g_rows)
        if (r.used && r.untold && r.actor.Is(actor)) return;
    ue_wrap::FVector at{};
    if (EidOf(actor) != 0 && !coop::props::prop_damage_gate::AuthoredHere(actor)) return;
    if (!E::TryGetActorLocation(actor, at)) return;
    Pending* spare = nullptr;
    Pending* oldest = nullptr;
    for (Pending& r : g_rows) {
        if (!r.used) {
            if (!spare) spare = &r;
            continue;
        }
        if (r.actor.Is(actor)) {
            r.place = at;
            r.untold = true;
            return;
        }
        if (!oldest || r.born < oldest->born) oldest = &r;
    }
    if (!spare) {
        ++detail::Tallies().evicted;
        Drop(*oldest);
        spare = oldest;
    }
    ++g_used;
    spare->used = true;
    spare->actor.Set(actor);
    spare->place = at;
    spare->untold = true;
    spare->tellsLeft = kTells;
    spare->born = ++g_born;
}

sg::Verdict PreHit(const sg::Call& c) {
    if (!Cancels(c.object)) return sg::Verdict::Run;
    SayCancelled(c.object);
    Note(c.object);
    return sg::Verdict::Cancel;
}

// The lithium's blast alone, by the graph's entry: every other entry runs.
sg::Verdict PreLithium(const sg::Call& c) {
    static sg::EntryReader s_entry;
    if (s_entry.Of(c) != detail::kLithiumBlastEntry) return sg::Verdict::Run;
    return PreHit(c);
}

// A landmine's step-off and an impostor's tick: cancelled alone.
sg::Verdict PreQuiet(const sg::Call& c) {
    if (!Cancels(c.object)) return sg::Verdict::Run;
    SayCancelled(c.object);
    return sg::Verdict::Cancel;
}

Episode EpisodeOf(void* actor) {
    Episode ep;
    ep.authored = coop::props::prop_damage_gate::AuthoredHere(actor);
    void* const me = coop::players::Registry::Get().Local();
    ep.grabbed = me && E::IsMainPlayerGrabbing(me, actor);
    ep.seq = coop::prop_throw::SeqFor(actor);
    return ep;
}

bool FreshEpisode(const Episode& was, const Episode& now) {
    return (now.authored && !was.authored) || (now.grabbed && !was.grabbed) || (now.seq != 0 && now.seq != was.seq);
}

void Tell(Pending& r, void* actor, uint32_t eid, uint64_t nowMs) {
    r.toldAtMs = nowMs;
    if (detail::Red() == dev::Red::NoTell) {
        if (!r.mute) UE_LOGI("self_end: CLIENT [dev] no_tell: eid %u cancelled, bound, never told", eid);
        detail::Tallies().tellSkipped += r.mute ? 0u : 1u;
        r.mute = true;
        return;
    }
    N::PropSelfEndPayload p{};
    p.eid = eid;
    p.word = static_cast<uint8_t>(N::PropSelfEndWord::Contact);
    p.place[0] = r.place.X, p.place[1] = r.place.Y, p.place[2] = r.place.Z;
    if (!detail::Session()->SendReliable(N::ReliableKind::PropSelfEnd, &p, sizeof(p))) return;  // retried in a second
    r.untold = false;
    --r.tellsLeft;
    ++detail::Tallies().told;
    if (r.waited) ++detail::Tallies().toldLate;
    UE_LOGI("self_end: CLIENT told the host: a %ls eid %u touched at (%.0f,%.0f,%.0f)%s", R::ClassNameOf(actor).c_str(), eid,
            r.place.X, r.place.Y, r.place.Z, r.waited ? " (waited for its id)" : "");
    if (r.tellsLeft == 0) r.spent = EpisodeOf(actor);
}

}  // namespace

void Install(coop::net::Session* session) {
    detail::SetSession(session);
    detail::InstallHost({kRowFlare.Name(), kRowComet.Name(), kRowLithium.Name()});
    static bool s_watched = false;
    if (s_watched || !sg::IsInstalled()) return;
    s_watched = true;
    const struct {
        const ue_wrap::facts::Function& row;
        sg::PreFn pre;
    } watches[] = {{kRowFlare, &PreHit},     {kRowComet, &PreHit},      {kRowLithium, &PreLithium},
                   {kRowMineEnd, &PreQuiet}, {kRowImpostor, &PreQuiet}};
    int ok = 0, i = 0;
    for (const auto& w : watches)
        if (sg::WatchName(w.row, kTagBase + i++, w.pre, nullptr)) ++ok;
    if (ok != i) UE_LOGE("self_end: %d of %d watches registered -- a guest's copy of the rest ends by itself", ok, i);
}

void Tick() {
    if (g_used == 0 || !IsClient()) return;
    const uint64_t nowMs = coop::active_drive::NowMs();
    for (Pending& r : g_rows) {
        if (!r.used) continue;
        void* const actor = r.actor.Get();
        if (!actor) {
            Drop(r);
            continue;
        }
        EL::ElementId eid = EL::kInvalidId;
        if (!coop::prop_act_families::SharedTarget(actor, EL::ElementType::Prop, eid)) {
            // A throw no longer waiting for the host's answer: the next contact ends that copy here.
            if (coop::prop_drop_intent::StateOf(actor) == ThrowState::None) Drop(r);
            else r.waited = true;
            continue;
        }
        if (r.tellsLeft == 0) {
            // Spent: it stays, so a bouncing thing is not told again, until the actor is grabbed or thrown anew.
            const Episode now = EpisodeOf(actor);
            if (FreshEpisode(r.spent, now)) Drop(r);
            else r.spent = now;
            continue;
        }
        if (!coop::props::prop_damage_gate::AuthoredHere(actor)) {
            Drop(r);
            continue;
        }
        if (nowMs - r.toldAtMs >= kTellEveryMs) Tell(r, actor, static_cast<uint32_t>(eid), nowMs);
    }
}

void OnClientMessage(const coop::net::PropSelfEndPayload& p) {
    if (!IsClient()) return;
    void* const actor = coop::remote_prop::ResolveLiveActorByEid(p.eid);
    const bool seen = actor && detail::SeenHere(actor);
    N::PropSelfEndPayload answer{};
    answer.eid = p.eid;
    answer.word = static_cast<uint8_t>(seen ? N::PropSelfEndWord::Seen : N::PropSelfEndWord::Unseen);
    const bool sent = detail::Session()->SendReliable(N::ReliableKind::PropSelfEnd, &answer, sizeof(answer));
    ++(seen ? detail::Tallies().answeredSeen : detail::Tallies().answeredUnseen);
    // The host asks at each of the impostor's ticks it does not see it: each answer is said once an eid.
    const uint64_t said = (static_cast<uint64_t>(p.eid) << 1) | (seen ? 1u : 0u);
    for (int i = 0; i < g_answeredCount; ++i)
        if (g_answered[i] == said) return;
    if (g_answeredCount == kSaid) return;
    g_answered[g_answeredCount++] = said;
    UE_LOGI("self_end: CLIENT asked about eid %u: %s (sent=%d)", p.eid, seen ? "seen" : "unseen", sent ? 1 : 0);
}

void OnDisconnect() {
    for (Pending& r : g_rows) r = Pending{};
    g_used = 0;
    for (ue_wrap::CachedObjRef& ref : g_said) ref.Reset();
    g_answeredCount = 0;
    detail::ResetShared();
}

}  // namespace coop::self_end

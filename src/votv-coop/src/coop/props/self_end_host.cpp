// coop/props/self_end_host.cpp -- see coop/props/self_end.h: the host's half, and the state the two halves share.
// A guest's contact runs the game's own body on the host's copy, checked to be the sender's prop, so the blast is the
// host's birth and the end its destroy. An impostor's tick the host does not see is cancelled and every world-ready
// guest asked: a seen closes the question, the last unseen ends the impostor as its own graph does.

#include "coop/props/self_end.h"
#include "self_end_internal.h"  // co-located private header (src tree, not include/)

#include "coop/element/death_seam.h"
#include "coop/element/element.h"
#include "coop/net/intent_bucket.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/roster_ledger.h"
#include "coop/props/active_drive.h"          // NowMs
#include "coop/props/prop_element_tracker.h"  // GetPropElementIdForActor
#include "coop/props/prop_syncer_host.h"      // AuthorsOrJustDid
#include "coop/props/remote_prop.h"           // ResolveLiveActorByEid, IsDrivenBy
#include "coop/requester_feedback/requester_feedback.h"
#include "prop_act_kit.h"                     // co-located private header: IsKind, a property by name

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/engine/hit_result.h"
#include "ue_wrap/facts/function_row.h"

#include <cmath>
#include <string>

namespace coop::self_end {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace K  = coop::prop_act_kit;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowImpostorHost, "self_end", L"prop_impostor_C", L"ReceiveTick", Declared);
constexpr int kTagImpostor = 0x53454E80;

constexpr N::IntentBudget kContactBudget{8.f, 4.f};
constexpr float kPlaceSlackCm = 300.f;
constexpr float kRenderedWithinS = 5.f;
constexpr float kSeenWithinCm = 5000.f;
constexpr int kQuestions = 16;
constexpr int kSaidEids = 32;

N::Session* g_session = nullptr;
Counts g_counts;
detail::Bodies g_bodies;
dev::Red g_red = dev::Red::None;
bool g_refusalSaid[static_cast<int>(Refusal::Count)] = {};
coop::roster_ledger::PerSlotState<N::IntentBucket> g_buckets;

struct Question {
    bool used = false;
    ue_wrap::CachedObjRef imp;
    uint32_t eid = 0;
    uint32_t waiting = 0;  // a bit per peer slot still to answer
    bool say = false;      // this eid's first question of the session: its lines are said
};
Question g_questions[kQuestions];
uint32_t g_askedEids[kSaidEids] = {};
int g_askedCount = 0;

// An impostor a guest keeps in sight is asked about at each tick (300 s): its lines are said for its first question only.
bool FirstQuestionOf(uint32_t eid) {
    for (int i = 0; i < g_askedCount; ++i)
        if (g_askedEids[i] == eid) return false;
    if (g_askedCount == kSaidEids) return false;
    g_askedEids[g_askedCount++] = eid;
    return true;
}

float Dist(const ue_wrap::FVector& a, const ue_wrap::FVector& b) {
    const float dx = a.X - b.X, dy = a.Y - b.Y, dz = a.Z - b.Z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

Question* FindQuestion(uint32_t eid) {
    for (Question& q : g_questions)
        if (q.used && q.eid == eid) return &q;
    return nullptr;
}

// Every asked guest said it does not see it: the impostor's own end, its destroy alone. It stands when the host has come
// to see it since the question.
void EndImpostor(Question& q) {
    void* const    imp = q.imp.Get();
    const uint32_t eid = q.eid;
    q = Question{};
    if (!imp || detail::SeenHere(imp)) return;
    const bool ran = ue_wrap::CallGraphEntry(imp, L"ExecuteUbergraph_prop_impostor", detail::kImpostorEndEntry);
    if (ran) ++g_counts.removed;
    UE_LOGI("self_end: HOST impostor eid %u removed, no guest sees it (ran=%d)", eid, ran ? 1 : 0);
}

uint32_t ReadyGuests(N::Session& s) {
    uint32_t mask = 0;
    for (int slot = 1; slot < N::kMaxPeers; ++slot)
        if (s.IsSlotWorldReady(slot)) mask |= 1u << slot;
    return mask;
}

// Send `look` to the guests of `ready`; a full table asks nothing, and the next tick asks.
void Ask(N::Session& s, void* imp, uint32_t eid, uint32_t ready) {
    Question* q = nullptr;
    for (Question& each : g_questions)
        if (!each.used) {
            q = &each;
            break;
        }
    if (!q) return;
    N::PropSelfEndPayload p{};
    p.eid = eid;
    p.word = static_cast<uint8_t>(N::PropSelfEndWord::Look);
    uint32_t asked = 0;
    for (int slot = 1; slot < N::kMaxPeers; ++slot)
        if ((ready & (1u << slot)) && s.SendReliableToSlot(slot, N::ReliableKind::PropSelfEnd, &p, sizeof(p)))
            asked |= 1u << slot;
    if (!asked) return;
    q->used = true;
    q->imp.Set(imp);
    q->eid = eid;
    q->waiting = asked;
    q->say = FirstQuestionOf(eid);
    ++g_counts.asked;
    if (q->say) UE_LOGI("self_end: HOST impostor eid %u is not seen here; the guests are asked (slots 0x%x)", eid, asked);
}

// The impostor's tick on the host: its first one runs; after it the host's own screen keeps it, and so does any guest's.
sg::Verdict PreImpostorTick(const sg::Call& c) {
    void* const imp = c.object;
    if (!imp || !g_session || g_session->role() != N::Role::Host || g_red == dev::Red::NoAsk) return sg::Verdict::Run;
    if (!K::GetBool(imp, L"passTick")) return sg::Verdict::Run;
    const EL::ElementId id = coop::prop_element_tracker::GetPropElementIdForActor(imp);
    if (id == EL::kInvalidId) return sg::Verdict::Run;  // a prop no guest holds
    const uint32_t eid = static_cast<uint32_t>(id);
    if (Question* const open = FindQuestion(eid)) *open = Question{};  // unanswered since the last tick: asked anew
    const uint32_t ready = ReadyGuests(*g_session);
    if (!ready || detail::SeenHere(imp)) return sg::Verdict::Run;  // a host alone never measures its own screen
    Ask(*g_session, imp, eid, ready);
    return sg::Verdict::Cancel;
}

void OnPropEnd(const EL::death_seam::Death& death) {
    if (death.mirror) return;
    if (Question* const q = FindQuestion(static_cast<uint32_t>(death.eid))) *q = Question{};
}

// The hit the guest felt, at its place, into the game's own bound event on the host's copy. The body reads the hit's
// location and normal; no normal is carried.
bool CallHit(void* actor, const wchar_t* name, const ue_wrap::FVector& place) {
    void* const mesh = K::Comp(actor, L"StaticMesh");
    void* const fn = R::FindDispatchFunctionCached(R::ClassOf(actor), name);
    ue_wrap::ParamFrame f(fn);
    return mesh && fn && f.valid() && f.Set<void*>(L"HitComponent", mesh) &&
           ue_wrap::hit_result::Write(f, L"Hit", actor, mesh, place) && ue_wrap::Call(actor, f);
}

void OnContact(const N::PropSelfEndPayload& p, int slot) {
    if (!g_buckets[slot].Take(kContactBudget, coop::active_drive::NowMs())) return NoteRefused(Refusal::Budget, slot);
    void* const a = coop::remote_prop::ResolveLiveActorByEid(p.eid);
    const bool flare = a && K::IsKind(a, L"prop_flareGren_C");
    const bool comet = a && K::IsKind(a, L"prop_comet_C");
    const bool lithium = a && K::IsKind(a, L"prop_lithium_C");
    ue_wrap::FVector own{};
    // Gone is ordinary: the host's copy ended by its own hit first.
    if ((!flare && !comet && !lithium) || !E::TryGetActorLocation(a, own)) return NoteRefused(Refusal::Gone, slot);
    if (g_red != dev::Red::WhoOff && !coop::prop_syncer_host::AuthorsOrJustDid(p.eid, static_cast<uint8_t>(slot)) &&
        !coop::remote_prop::IsDrivenBy(a, slot))
        return NoteRefused(Refusal::NotAuthor, slot);
    ue_wrap::FVector place{p.place[0], p.place[1], p.place[2]};
    if (Dist(place, own) > kPlaceSlackCm) place = own;  // a far word blasts where the prop is
    const std::wstring cls = R::ClassNameOf(a);
    if (g_red == dev::Red::NoRun) {
        ++g_counts.notRun;
        UE_LOGI("self_end: HOST [dev] no_run: slot %d's %ls eid %u: told, not run", slot, cls.c_str(), p.eid);
        return;
    }
    ue_wrap::CachedObjRef ref;
    ref.Set(a);
    const coop::requester_feedback::Scope feedback(static_cast<uint8_t>(slot), 0);  // the body's hints and sounds are the asker's
    bool called = false;
    if (lithium) {
        E::SetActorLocation(a, place);
        called = ue_wrap::CallGraphEntry(a, g_bodies.lithiumGraph, detail::kLithiumBlastEntry);
    } else {
        called = CallHit(a, comet ? g_bodies.cometHit : g_bodies.flareHit, place);
    }
    if (!called || ref.Alive()) {
        UE_LOGE("self_end: HOST slot %d's %ls eid %u: the body did not end it (called=%d)", slot, cls.c_str(), p.eid,
                called ? 1 : 0);
        return;
    }
    ++g_counts.ran;
    UE_LOGI("self_end: HOST slot %d's %ls eid %u touched at (%.0f,%.0f,%.0f), ran (blast)", slot, cls.c_str(), p.eid,
            place.X, place.Y, place.Z);
}

void OnAnswer(const N::PropSelfEndPayload& p, int slot) {
    const uint32_t bit = 1u << slot;
    Question* const q = FindQuestion(p.eid);
    if (!q) return;  // another guest's `seen` closed it before this answer came
    if (!(q->waiting & bit)) return NoteRefused(Refusal::Unasked, slot);
    if (p.word == static_cast<uint8_t>(N::PropSelfEndWord::Seen)) {
        ++g_counts.seen;
        if (q->say) UE_LOGI("self_end: HOST slot %d sees the impostor eid %u: it stands", slot, p.eid);
        *q = Question{};
        return;
    }
    ++g_counts.unseen;
    q->waiting &= ~bit;
    if (!q->waiting) EndImpostor(*q);
}

}  // namespace

namespace detail {

void SetSession(coop::net::Session* session) { g_session = session; }
coop::net::Session* Session() { return g_session; }
Counts& Tallies() { return g_counts; }
dev::Red Red() { return g_red; }

bool SeenHere(void* actor) {
    bool rendered = false;
    if (E::TryWasRecentlyRendered(actor, kRenderedWithinS, rendered) && rendered) return true;
    ue_wrap::FVector at{};
    return E::TryGetActorLocation(actor, at) && Dist(at, E::GetCameraLocation()) <= kSeenWithinCm;
}

void InstallHost(const Bodies& bodies) {
    g_bodies = bodies;
    static bool s_watched = false, s_ends = false;
    if (!s_watched && sg::IsInstalled()) {
        s_watched = true;
        if (!sg::WatchName(kRowImpostorHost, kTagImpostor, &PreImpostorTick, nullptr))
            UE_LOGE("self_end: the host's impostor watch did not register -- it ends where the host does not see it");
    }
    if (!s_ends) s_ends = EL::death_seam::Install() && EL::death_seam::Subscribe(EL::ElementType::Prop, &OnPropEnd);
}

void ResetShared() {
    const Counts& n = g_counts;
    if (n.cancelled || n.told || n.ran || n.asked)
        UE_LOGI("self_end: session: cancelled %u, told %u (%u after waiting), evicted %u, ran %u, asked %u, removed %u",
                n.cancelled, n.told, n.toldLate, n.evicted, n.ran, n.asked, n.removed);
    for (Question& q : g_questions) q = Question{};
    for (bool& said : g_refusalSaid) said = false;
    g_askedCount = 0;
    g_counts = Counts{};
    g_red = dev::Red::None;
}

}  // namespace detail

void OnHostMessage(coop::net::Session& session, const coop::net::PropSelfEndPayload& p, int slot) {
    if (slot < 1 || slot >= N::kMaxPeers) return NoteRefused(Refusal::WrongWay, slot);
    if (!session.IsSlotWorldReady(slot)) return NoteRefused(Refusal::NotReady, slot);
    if (p.word == static_cast<uint8_t>(N::PropSelfEndWord::Contact)) OnContact(p, slot);
    else OnAnswer(p, slot);
}

void OnSlotLeft(uint8_t slot) {
    if (slot < 1 || slot >= N::kMaxPeers) return;
    const bool running = g_session && g_session->running();  // a session's end takes the questions and ends nothing
    const uint32_t bit = 1u << slot;
    for (Question& q : g_questions) {
        if (!q.used || !(q.waiting & bit)) continue;
        q.waiting &= ~bit;
        if (q.waiting) continue;
        if (running) EndImpostor(q);
        else q = Question{};
    }
}

void NoteRefused(Refusal why, int slot) {
    const int i = static_cast<int>(why);
    if (i < 0 || i >= static_cast<int>(Refusal::Count)) return;
    ++g_counts.refused[i];
    if (g_refusalSaid[i]) return;
    g_refusalSaid[i] = true;
    static const char* const kText[] = {"malformed", "wrong way", "sender not world-ready", "over budget",
                                        "no such prop", "not the sender's", "an answer nobody asked for"};
    static_assert(sizeof(kText) / sizeof(kText[0]) == static_cast<size_t>(Refusal::Count));
    UE_LOGI("self_end: a message from slot %d refused: %s (counted, said once)", slot, kText[i]);
}

Counts CountsNow() { return g_counts; }

namespace dev {
void SetRed(Red red) { g_red = red; }
}  // namespace dev

}  // namespace coop::self_end

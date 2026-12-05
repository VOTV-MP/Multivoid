// coop/building/building_laid_judge.cpp -- the host's half of coop/building/building_laid_ask.h: each sender's asks queued and
// judged, the grant reserved, and the asker's done checked against it and laid or ended here.

#include "building_laid_ask_detail.h"

#include "coop/building/building_birth.h"
#include "coop/building/building_lifecycle.h"
#include "coop/element/building.h"
#include "coop/element/intent_authority.h"
#include "coop/element/mirror_managers.h"
#include "coop/net/intent_queue.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster_ledger.h"  // PerSlotState
#include "coop/requester_feedback/requester_feedback.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/hit_result.h"
#include "ue_wrap/core/call.h"

#include <string>

namespace coop::building_laid_ask::detail {
namespace {

namespace N  = coop::net;
namespace EL = coop::element;
namespace RF = coop::requester_feedback;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace CR = ue_wrap::class_resolve;
namespace SR = ue_wrap::save_record;

// A put's place is the holder's hit, the use trace's length from its body (mainPlayer's armLength is 200; a rug's or a candle's
// hit reaches further down to the floor), and the piece laid lies within kPutSlackUU of it (a rug's spawnLoc sits ahead of the
// hit). A take is of a piece within the same reach of its bounds.
constexpr float kPutReachUU = 400.f;
constexpr float kTakeReachUU = 300.f;
constexpr float kPutSlackUU = 300.f;
constexpr N::IntentBudget kBudget{2.0f, 2.0f};
constexpr size_t kMaxPending = 4;
constexpr uint64_t kRefusalSayMs = 10000;
// A grant waits for its done; nothing announces an asker that never answers (a crash, a stall), so a reservation older than
// this gives way to the sender's next ask, which is held at the queue's head until then.
constexpr uint64_t kGrantLifeMs = 10000;

struct Reservation {
    bool live = false;
    uint32_t seq = 0;
    Act act = Act::Put;
    coop::building_laid::Kind kind = coop::building_laid::Kind::None;
    ue_wrap::FVector place{};
    uint32_t eid = 0;
    uint64_t atMs = 0;
};

ue_wrap::CachedObjRef g_lastLaid;  // [dev] the drill reads it

struct Slot {
    N::IntentQueue<Message> queue;
    Reservation res;
    ue_wrap::CachedObjRef string;  // the string of lights the host lays for this sender, until its finish
    uint64_t nextSayMs = 0;
    bool waitSaid = false;
};
coop::roster_ledger::PerSlotState<Slot> g_slots;

N::Session* Host() { return coop::building_lifecycle::ActiveSession(N::Role::Host); }

void Answer(N::Session& s, uint8_t slot, const Message& m, bool granted, Why why) {
    N::BuildPieceAnswerPayload p{};
    p.seq = m.seq;
    p.granted = granted ? 1 : 0;
    p.why = granted ? 0 : static_cast<uint8_t>(why);
    p.act = static_cast<uint8_t>(m.act);
    s.SendReliableToSlot(slot, N::ReliableKind::BuildPieceAnswer, &p, sizeof(p));
}

// A refusal: counted, said once per sender per interval, answered with its reason, the game's refusal sound where the asker
// could not foresee it, and for a take the piece's state as the host holds it (the asker's copy ran nothing).
void Refuse(N::Session& s, uint8_t slot, const Message& m, Why why) {
    ++Mutable().refused;
    Slot& sl = g_slots[slot];
    const uint64_t now = N::NowMs();
    if (now >= sl.nextSayMs) {
        sl.nextSayMs = now + kRefusalSayMs;
        UE_LOGW("building_laid_ask: HOST slot %u's %s %s (seq %u) refused -- %s (#%u this session)", static_cast<unsigned>(slot),
                m.act == Act::Put ? "put" : "take", m.op == Op::Ask ? "ask" : "done", m.seq, WhyName(why), Mutable().refused);
    }
    Answer(s, slot, m, false, why);
    if (why == Why::OutOfReach || why == Why::NoTarget || why == Why::BadRecord) RF::Deny(s, slot);
    if (m.act == Act::Take && m.op == Op::Ask) {
        const EL::Building* row = EL::BuildingMirrors().Get(m.eid);
        void* const actor = row ? row->LiveActor() : nullptr;
        if (actor) coop::building_birth::SendReplayState(s, slot, actor, *row);
    }
}

std::wstring Widen(const std::string& n) { return std::wstring(n.begin(), n.end()); }

// False keeps the ask at the queue's head: no body for the sender yet, the feedback seams not standing, or a grant still
// waiting for its done.
bool Execute(N::Session& s, uint8_t slot, const Message& m) {
    Slot& sl = g_slots[slot];
    if (sl.res.live && N::NowMs() - sl.res.atMs < kGrantLifeMs) return false;
    sl.res.live = false;
    if (coop::players::Registry::Get().LifeOf(slot) == coop::players::PuppetLife::Dead) {
        Refuse(s, slot, m, Why::Dead);
        return true;
    }
    // A spool's click and right click are a held spool's: the hand the host holds for the sender (announced ahead of the ask).
    if ((m.act == Act::Lay || m.act == Act::Finish) && !coop::hand_item::HeldClassIsA(slot, L"prop_xmaslights_C")) {
        Refuse(s, slot, m, Why::NotHeld);
        return true;
    }
    if (m.act == Act::Finish) {
        if (!sl.string.Get()) {
            Refuse(s, slot, m, Why::NotHeld);
            return true;
        }
        sl.res = Reservation{true, m.seq, m.act, m.kind, m.place, 0, N::NowMs()};
        ++Mutable().granted;
        Answer(s, slot, m, true, Why::Dead);
        return true;
    }
    const float reach = m.act == Act::Take ? kTakeReachUU : kPutReachUU;
    const EL::IntentTarget target = EL::IntentTarget::ForClientIntent(s, slot, reach);
    const EL::IntentSubject subject = m.act != Act::Take ? target.AuthorizeSegment(m.place, m.place)
                                                        : target.Resolve(static_cast<EL::ElementId>(m.eid), EL::ElementType::Building);
    if (subject.outcome == EL::IntentOutcome::NoBody || !RF::Ready()) {
        if (!sl.waitSaid) {
            sl.waitSaid = true;
            UE_LOGI("building_laid_ask: HOST slot %u's acts wait: %s", static_cast<unsigned>(slot),
                    RF::Ready() ? "the host has no body for it yet" : "the feedback seams are not standing yet");
        }
        return false;
    }
    if (m.act == Act::Take) {
        if (subject.outcome == EL::IntentOutcome::NoRow || subject.outcome == EL::IntentOutcome::StaleDead ||
            subject.outcome == EL::IntentOutcome::WrongType) {
            Refuse(s, slot, m, Why::NoPiece);
            return true;
        }
        const EL::Building* row = EL::BuildingMirrors().Get(m.eid);
        if (!row || !ClassOfKind(Widen(row->GetTypeName()), m.kind)) {
            Refuse(s, slot, m, Why::NotLaid);
            return true;
        }
    }
    if (!subject && !(ReachOff() && subject.outcome == EL::IntentOutcome::OutOfReach)) {
        Refuse(s, slot, m, subject.outcome == EL::IntentOutcome::NoTarget ? Why::NoTarget : Why::OutOfReach);
        return true;
    }
    sl.res = Reservation{true, m.seq, m.act, m.kind, m.place, m.eid, N::NowMs()};
    ++Mutable().granted;
    Answer(s, slot, m, true, Why::Dead);
    UE_LOGI("building_laid_ask: HOST slot %u's %s (seq %u) granted -- its body runs on its copy", static_cast<unsigned>(slot),
            m.act == Act::Put ? "put" : m.act == Act::Take ? "take" : "light", m.seq);
    return true;
}

// One light on the sender's string, as the spool's click adds it: the string spawned at its first light, the light added from
// a hit at the granted place.
bool AddLight(Slot& sl, const ue_wrap::FVector& at) {
    void* str = sl.string.Get();
    if (!str) {
        const CR::Resolved rc = CR::ResolveClass(L"xmaslight_C", CR::AnyFamily(), CR::Load::Immediate);
        const ue_wrap::FRotator rot{};
        str = rc.cls ? E::BeginDeferredSpawn(rc.cls, at, rot) : nullptr;
        if (!str || !E::FinishDeferredSpawn(str, at, rot)) return false;
        sl.string.Set(str);
    }
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(str), L"addLight"));
    return f.valid() && ue_wrap::hit_result::Write(f, L"hit", nullptr, nullptr, at) && ue_wrap::Call(str, f);
}

// The piece the asker's body laid, laid here from its record: the building lane's birth tells every peer.
bool Lay(const SR::SaveRecord& rec) {
    const CR::Resolved rc = CR::ResolveClass(rec.className.c_str(), CR::AnyFamily(), CR::Load::Immediate);
    if (!rc.cls) return false;
    const auto& x = rec.xform;
    const ue_wrap::FVector loc{x[4], x[5], x[6]};
    const ue_wrap::FRotator rot = E::QuatToRotator(x[0], x[1], x[2], x[3]);
    const ue_wrap::FVector scale{x[7], x[8], x[9]};
    void* const actor = E::BeginDeferredSpawn(rc.cls, loc, rot, 1, &scale);
    if (!actor || !E::FinishDeferredSpawn(actor, loc, rot, &scale)) return false;
    void* const loadFn = R::FindDispatchFunctionCached(R::ClassOf(actor), L"loadData");
    if (!loadFn || !SR::ApplyRecordVia(actor, loadFn, rec, SR::ClassLoad::Immediate, CR::AnyFamily())) {
        E::DestroyActor(actor);
        return false;
    }
    g_lastLaid.Set(actor);
    return true;
}

}  // namespace

void HostServe() {
    N::Session* const s = Host();
    if (!s) return;
    for (uint8_t slot = 1; slot < N::kMaxPeers; ++slot) {
        Slot& sl = g_slots[slot];
        sl.queue.Serve(kBudget, N::NowMs, [&](const Message& m) {
            if (!Execute(*s, slot, m)) return N::Served::Wait;
            sl.waitSaid = false;
            return N::Served::Done;
        });
    }
}

void HostPush(uint8_t slot, Message&& m) {
    N::Session* const s = Host();
    if (!s) return;
    ++Mutable().received;
    const Message copy = m;
    if (!g_slots[slot].queue.Push(std::move(m), kMaxPending)) Refuse(*s, slot, copy, Why::QueueFull);
}

void HostDone(uint8_t slot, const Message& m) {
    N::Session* const s = Host();
    if (!s) return;
    ++Mutable().dones;
    Slot& sl = g_slots[slot];
    const bool granted = sl.res.live && sl.res.seq == m.seq && sl.res.act == m.act && sl.res.kind == m.kind;
    if (!granted && !(GrantOff() && m.act == Act::Put && m.laid)) {
        Refuse(*s, slot, m, Why::NoGrant);
        return;
    }
    Reservation res = sl.res;
    if (!granted) res.place = ue_wrap::FVector{m.rec.xform[4], m.rec.xform[5], m.rec.xform[6]};  // [dev] building_laid_grant_off
    sl.res.live = false;
    RF::Scope scope(slot, m.seq);  // the act's own hints and sounds, if any, are the asker's
    if (m.act == Act::Lay || m.act == Act::Finish) {
        if (CommitOff()) return;
        if (m.act == Act::Lay) {
            if (!AddLight(sl, res.place)) {
                Refuse(*s, slot, m, Why::NotLaidHere);
                return;
            }
            ++Mutable().lights;
            return;
        }
        void* const str = sl.string.Get();
        void* const fin = str ? R::FindDispatchFunctionCached(R::ClassOf(str), L"Finish") : nullptr;
        if (!fin || !R::CallFunction(str, fin, nullptr)) {
            Refuse(*s, slot, m, Why::NotLaidHere);
            return;
        }
        sl.string.Set(nullptr);
        g_lastLaid.Set(str);
        ++Mutable().laid;
        UE_LOGI("building_laid_ask: HOST slot %u's string of lights finished here (seq %u)", static_cast<unsigned>(slot), m.seq);
        return;
    }
    if (m.act == Act::Put) {
        if (!m.laid) return;  // the asker's body laid nothing (its own refusal): the grant ends
        const float dx = m.rec.xform[4] - res.place.X, dy = m.rec.xform[5] - res.place.Y, dz = m.rec.xform[6] - res.place.Z;
        if (dx * dx + dy * dy + dz * dz > kPutSlackUU * kPutSlackUU) {
            UE_LOGI("building_laid_ask: HOST slot %u's piece lies at (%.0f, %.0f, %.0f), the granted place (%.0f, %.0f, %.0f)",
                    static_cast<unsigned>(slot), m.rec.xform[4], m.rec.xform[5], m.rec.xform[6], res.place.X, res.place.Y,
                    res.place.Z);
            Refuse(*s, slot, m, Why::BadRecord);
            return;
        }
        if (CommitOff()) return;
        if (!Lay(m.rec)) {
            Refuse(*s, slot, m, Why::NotLaidHere);
            return;
        }
        ++Mutable().laid;
        UE_LOGI("building_laid_ask: HOST slot %u's %ls laid here from its record (seq %u)", static_cast<unsigned>(slot),
                m.rec.className.c_str(), m.seq);
        return;
    }
    const EL::Building* row = EL::BuildingMirrors().Get(res.eid);
    void* const actor = row ? row->LiveActor() : nullptr;
    if (!actor || CommitOff()) return;
    E::DestroyActor(actor);  // the death seam tells every peer
    ++Mutable().taken;
    UE_LOGI("building_laid_ask: HOST slot %u took up the piece eid %u (seq %u)", static_cast<unsigned>(slot), res.eid, m.seq);
}

void* LastLaidPiece() { return g_lastLaid.Get(); }

void HostClear() {
    for (uint8_t slot = 1; slot < N::kMaxPeers; ++slot) g_slots[slot].res.live = false;
}

}  // namespace coop::building_laid_ask::detail

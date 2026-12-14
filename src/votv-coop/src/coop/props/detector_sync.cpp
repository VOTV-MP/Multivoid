// coop/props/detector_sync.cpp -- see coop/props/detector_sync.h.
//
// The check (ue_wrap/devices/metal_detector.h) runs on the host alone, whose buried items are the session's: a client running
// its own would find its own copies. The host's own detector's checkRadius, watched at its POST, sends what the game wrote. On a
// client every checkRadius is cancelled at its PRE, whatever the send does; for this player's own detector the PRE sends an ask
// with its aim. The host judges the ask (world ready, alive, budget, the trace within reach of the body, a detector of its
// here), runs the game's check on its copy of that detector (the hand's mirror or the puppet's worn one) from that aim, and
// answers the asker, which writes the result into its detector, and the others. A refused ask is answered with an empty
// check. No buried item's place crosses: a found check carries the trace's hit, its normal and the strength alone.
//
// Mid-join: a check is a transient act of one 0.25 s timer, so a joiner is replayed nothing; the next check reaches it once its
// slot is world ready (the kind is not pre-world sendable, and the host refuses an ask from a slot that is not, unanswered).
//
// The shape is MTA's bullet sync (source from the connection, validated, relayed; CBulletsyncPacket.cpp:166-186), bound here
// on the rate and the trace's reach of the sender's body, with the check itself run on the host.

#include "coop/props/detector_sync.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/intent_authority.h"
#include "coop/net/intent_bucket.h"
#include "coop/net/protocol.h"
#include "coop/net/refusal_tally.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/roster_ledger.h"  // PerSlotState
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/devices/metal_detector.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <windows.h>

#include <cmath>
#include <cstdint>

namespace coop::detector_sync {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace MD = ue_wrap::metal_detector;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowCheck, "detector_sync", L"comp_metalDetector_C", L"checkRadius", Declared);
constexpr int kTag = 0x4D444554;   // 'MDET'

constexpr uint64_t kFreshMs = 700;     // a holder's checks come each 250 ms; past this its detector is off
// HOST: an ask's reach. The check traces 500 cm along the detector's aim, from an aim point within 150 cm of its holder's body
// (a worn detector's at the eyes, a held one's at the hand), so the whole trace lies within 650 cm of the body; IntentTarget
// adds the pose's staleness.
constexpr float kTraceCm = 500.f;
constexpr float kReachCm = 650.f;
// HOST: one sender's asks. A detector checks four times a second; a stalled link delivers its reliable backlog at once,
// so the bucket holds a second's worth and a half of them and refills a little over the real rate. MTA bounds a bullet
// by the weapon's ammo (CBulletsyncPacket.cpp:178-186); a detector has none, so the rate is the nearest state to bound.
constexpr N::IntentBudget kBudget{6.f, 5.f};

// Why the host refused a client's message, each counted, and said through the tally.
enum Why : int { kNotReady = 0, kDead, kRate, kNotAsk, kNoBody, kReach, kNoDetector, kWhyCount };
constexpr const char* kWhyText[kWhyCount] = {
    "its world is not ready",          "its player is not alive",          "more checks than a detector makes",
    "a client's check is the host's",  "its body is not here yet",         "the trace is not within reach of its body",
    "no detector of its is here",
};
const char* WhyName(Why why) { return why >= 0 && why < kWhyCount ? kWhyText[why] : "?"; }

N::Session* g_session = nullptr;
bool g_watched = false, g_settled = false;

// Each slot's detector as this peer last heard it.
struct Remote {
    uint64_t lastAt = 0, beepAt = 0;
    float powr = 0.f;
    bool found = false;
    ue_wrap::CachedObjRef beeper;   // its one beep component, on its body
};
Remote g_remote[N::kMaxPeers];

coop::roster_ledger::PerSlotState<N::IntentBucket> g_budget;
N::RefusalTally g_tally{"detector_sync"};

// CLIENT: the detector this player last asked for, which the host's answer is written into.
ue_wrap::CachedObjRef g_asked;

Counts g_counts;
bool g_noBodySaid = false, g_noAimSaid = false;

bool IsHost() { return g_session && g_session->running() && g_session->role() == N::Role::Host; }
bool IsClient() { return g_session && g_session->running() && g_session->role() == N::Role::Client; }

// A detector this peer's own player runs: on the hand's prop or on the player.
bool IsLocal(void* comp) {
    void* const owner = comp ? R::OuterOf(comp) : nullptr;
    if (!owner) return false;
    return owner == coop::players::Registry::Get().Local() || owner == coop::hand_item::LocalHandActor();
}

void* Body(int slot) {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(slot));
    void* const body = rp && rp->valid() ? rp->GetActor() : nullptr;
    return body && R::IsLive(body) ? body : nullptr;
}

int8_t Axis(float v) { return static_cast<int8_t>(std::lround((v < -1.f ? -1.f : v > 1.f ? 1.f : v) * 127.f)); }

// Another player's found item's pulse at its hit, as the detector shows its own.
void ShowPulse(const N::DetectorPulsePayload& p) {
    void* const me = coop::players::Registry::Get().Local();
    const ue_wrap::FVector at{p.x, p.y, p.z};
    const ue_wrap::FVector normal{p.nx / 127.f, p.ny / 127.f, p.nz / 127.f};
    if (me && MD::ShowPulse(me, at, normal, p.powr / 255.f)) ++g_counts.shown;
}

// Another player's detector beeps at its body, which a puppet that is not up yet does not give (counted, said once).
void Beep(int slot, Remote& r) {
    void* const body = Body(slot);
    if (!body) {
        ++g_counts.noBody;
        if (!g_noBodySaid) {
            g_noBodySaid = true;
            UE_LOGI("detector_sync: slot %d's detector beeps and its body is not here yet -- no beep (said once)", slot);
        }
        return;
    }
    if (MD::PlayBeep(body, r.beeper, r.powr, r.found)) ++g_counts.beeps;
}

// The beep clock of `slot`'s detector after one of its checks: switched on, the first beep at once; a found check restarts
// the game's own beep, so the clock's next beep is an interval on.
void ClockAfter(int slot, bool found, float powr, uint64_t now) {
    Remote& r = g_remote[slot];
    if (now >= r.lastAt + kFreshMs) r.beepAt = now;
    r.lastAt = now;
    r.powr = found ? powr : 0.f;
    r.found = found;
}

void Play(int slot, const N::DetectorPulsePayload& p) {
    const uint64_t now = ::GetTickCount64();
    const bool found = (p.flags & N::kDetectorFound) != 0;
    ClockAfter(slot, found, p.powr / 255.f, now);
    if (found) {
        ShowPulse(p);
        g_remote[slot].beepAt = now;   // the game's found check restarts its beep each time, on top of its tick's
    }
    ++g_counts.applied;
}

// CLIENT PRE: every detector's check is the host's. This player's own is sent as an ask with its aim; the call is cancelled
// whatever the send does, and a check of another player's copy is cancelled with nothing sent.
sg::Verdict OnCheckPre(const sg::Call& c) {
    if (c.tag != kTag || !IsClient()) return sg::Verdict::Run;
    static const bool s_off = coop::config::ResolveFlag(coop::config_registry::rows::detector_ask_off);
    if (s_off) return sg::Verdict::Run;
    ++g_counts.cancelled;
    if (!c.object || !g_session->connected() || !IsLocal(c.object)) return sg::Verdict::Cancel;
    ue_wrap::FVector at{}, dir{};
    N::DetectorPulsePayload p{};
    const bool worn = R::OuterOf(c.object) == coop::players::Registry::Get().Local();
    if (!MD::ReadAim(c.object, at, dir) || !EncodeAsk(at, dir, worn, p)) {
        if (!g_noAimSaid) {
            g_noAimSaid = true;
            UE_LOGW("detector_sync: CLIENT its detector's aim did not read -- the check is cancelled and not asked (said once)");
        }
        return sg::Verdict::Cancel;
    }
    g_asked.Set(c.object);
    if (g_session->SendReliable(N::ReliableKind::DetectorPulse, &p, sizeof(p)) && ++g_counts.asked <= 3)
        UE_LOGI("detector_sync: CLIENT its detector's check asked of the host (%s, aim %.0f %.0f %.0f along %d %d %d)",
                worn ? "worn" : "held", at.X, at.Y, at.Z, p.nx, p.ny, p.nz);
    return sg::Verdict::Cancel;
}

// POST: the game's own check ran on this peer's own detector. The host sends what it wrote, never recomputed; a client's
// body runs only under the detector_ask_off red, and its result is not sent.
void OnCheckPost(const sg::Call& c) {
    if (c.tag != kTag || !(IsHost() || IsClient()) || !IsLocal(c.object)) return;
    ++g_counts.checks;
    if (!IsHost() || !g_session->connected()) return;
    static const bool s_off = coop::config::ResolveFlag(coop::config_registry::rows::detector_pulse_off);
    MD::Check chk;
    if (s_off || !MD::ReadCheck(c.object, chk)) return;
    N::DetectorPulsePayload p{};
    EncodeCheck(chk, p);
    // Reliable, as MTA sends a bullet (a continuous state is on its unreliable list, CNetBufferWatchDog.cpp:340-358): each
    // check is the game's own 0.25 s timer event, not a state stream, and a found one must not be lost.
    if (g_session->SendReliable(N::ReliableKind::DetectorPulse, &p, sizeof(p)) && ++g_counts.sent <= 3)
        UE_LOGI("detector_sync: HOST its detector's check sent (found %d, strength %u)", chk.found ? 1 : 0, p.powr);
}

uint32_t& RefusedCount(Why why) {
    switch (why) {
        case kNotReady: return g_counts.refusedNotReady;
        case kDead: return g_counts.refusedDead;
        case kRate: return g_counts.refusedRate;
        case kNotAsk: return g_counts.refusedNotAsk;
        case kNoBody: return g_counts.refusedNoBody;
        case kReach: return g_counts.refusedReach;
        default: return g_counts.refusedNoDetector;
    }
}

// HOST: a refusal, counted and told through the tally. `answer`: the asker hears the host's state of its check, nothing
// found, so its detector shows nothing. A check over the budget is not answered (the answer would echo the flood), nor one
// from a slot that is not world ready (the send path skips it).
void Refuse(Why why, int slot, bool answer) {
    ++RefusedCount(why);
    g_tally.Note(static_cast<uint8_t>(slot), WhyName(why), N::RefusalTally::Clock::now());
    if (!answer) return;
    N::DetectorPulsePayload out{};
    out.slot = static_cast<uint8_t>(slot);
    if (g_session->SendReliableToSlot(slot, N::ReliableKind::DetectorPulse, &out, sizeof(out))) ++g_counts.refusalsAnswered;
}

// HOST: a client's ask, run as the game's check on this host's copy of its detector from the aim it sent. The game's own
// check shows the pulse, beep and light here; the result goes to the asker, which writes it into its detector, and to the
// others.
void Answer(int senderSlot, const N::DetectorPulsePayload& p) {
    void* comp = nullptr;
    if (p.flags & N::kDetectorWorn) {
        comp = MD::PlayerComponent(Body(senderSlot));
    } else if (void* const held = coop::hand_item::MirrorActorForSlot(static_cast<uint8_t>(senderSlot))) {
        comp = MD::PlayerComponent(held);   // the held prop's own comp_metalDetector, the same field name
    }
    const ue_wrap::FVector at{p.x, p.y, p.z};
    const ue_wrap::FVector dir{p.nx / 127.f, p.ny / 127.f, p.nz / 127.f};
    MD::Check chk;
    if (!comp || !MD::RunCheckAt(comp, at, dir, chk)) return Refuse(kNoDetector, senderSlot, true);
    ++g_counts.answered;
    if (chk.found) ++g_counts.answeredFound;
    N::DetectorPulsePayload out{};
    EncodeCheck(chk, out);
    out.slot = static_cast<uint8_t>(senderSlot);
    // This host's own view: the game's check showed the pulse and restarted the beep on its copy, so the clock's next beep
    // is an interval on.
    const uint64_t now = ::GetTickCount64();
    ClockAfter(senderSlot, chk.found, chk.powr, now);
    if (chk.found) g_remote[senderSlot].beepAt = now + static_cast<uint64_t>(MD::BeepIntervalSeconds(chk.powr, true) * 1000.f);
    static const bool s_off = coop::config::ResolveFlag(coop::config_registry::rows::detector_pulse_off);
    if (s_off) return;
    g_session->SendReliableToSlot(senderSlot, N::ReliableKind::DetectorPulse, &out, sizeof(out));
    // Relayed to every other world-ready peer with no relevance filter, where MTA sends to the player's near list
    // (CGame.cpp:2617-2656): one pulse is 20 bytes and every player sees every detector by design.
    g_session->SendReliable(N::ReliableKind::DetectorPulse, &out, sizeof(out), senderSlot);
    if (g_counts.answered <= 3)
        UE_LOGI("detector_sync: HOST slot %d's detector checked here (%s): found %d, strength %u", senderSlot,
                (p.flags & N::kDetectorWorn) ? "worn" : "held", chk.found ? 1 : 0, out.powr);
}

// HOST, under the detector_bound_off red alone: a client's own check played and passed on as the lane did before the host
// ran them. Each field is copied into a zeroed payload, so a client's pad bytes are not relayed.
void PassOn(int senderSlot, const N::DetectorPulsePayload& p) {
    Play(senderSlot, p);
    N::DetectorPulsePayload out{};
    out.x = p.x;
    out.y = p.y;
    out.z = p.z;
    out.nx = p.nx;
    out.ny = p.ny;
    out.nz = p.nz;
    out.powr = p.powr;
    out.flags = p.flags;
    out.slot = static_cast<uint8_t>(senderSlot);
    g_session->SendReliable(N::ReliableKind::DetectorPulse, &out, sizeof(out), senderSlot);
}

// CLIENT: the host's answer to this player's own ask, written into the detector asked for as the game's check writes.
void WriteAnswer(const N::DetectorPulsePayload& p) {
    void* const comp = g_asked.Get();
    MD::Check chk;
    chk.found = (p.flags & N::kDetectorFound) != 0;
    chk.hit = ue_wrap::FVector{p.x, p.y, p.z};
    chk.normal = ue_wrap::FVector{p.nx / 127.f, p.ny / 127.f, p.nz / 127.f};
    chk.powr = p.powr / 255.f;
    if (!comp || !MD::ApplyCheck(comp, chk)) return;
    ++g_counts.ownApplied;
    if (chk.found) ++g_counts.ownFound;
    if (g_counts.ownApplied <= 3)
        UE_LOGI("detector_sync: CLIENT the host's check of its detector written (found %d, strength %u)", chk.found ? 1 : 0, p.powr);
}

}  // namespace

void EncodeCheck(const MD::Check& check, N::DetectorPulsePayload& out) {
    out = N::DetectorPulsePayload{};
    if (!check.found) return;
    out.x = check.hit.X;
    out.y = check.hit.Y;
    out.z = check.hit.Z;
    out.nx = Axis(check.normal.X);
    out.ny = Axis(check.normal.Y);
    out.nz = Axis(check.normal.Z);
    out.powr = static_cast<uint8_t>(std::lround(check.powr * 255.f));
    out.flags = N::kDetectorFound;
}

bool EncodeAsk(const ue_wrap::FVector& at, const ue_wrap::FVector& dir, bool worn, N::DetectorPulsePayload& out) {
    out = N::DetectorPulsePayload{};
    const float len = std::sqrt(dir.X * dir.X + dir.Y * dir.Y + dir.Z * dir.Z);
    if (!std::isfinite(at.X) || !std::isfinite(at.Y) || !std::isfinite(at.Z) || !std::isfinite(len) || !(len > 1e-3f)) return false;
    out.x = at.X;
    out.y = at.Y;
    out.z = at.Z;
    out.nx = Axis(dir.X / len);
    out.ny = Axis(dir.Y / len);
    out.nz = Axis(dir.Z / len);
    out.flags = static_cast<uint8_t>(N::kDetectorAsk | (worn ? N::kDetectorWorn : 0));
    return true;
}

void Install(N::Session* session) {
    g_session = session;
    if (g_watched) return;
    g_watched = true;
    MD::Preload();  // the first beep and pulse do not load an asset on the tick
    if (!sg::WatchName(kRowCheck, kTag, &OnCheckPre, &OnCheckPost))
        UE_LOGE("detector_sync: the watch on the metal detector's check was refused");
}

void Tick() {
    if (g_watched && !g_settled) {
        sg::ResolvePendingNames();
        if (sg::NameWatchSettled(kRowCheck, kTag)) {
            g_settled = true;
            if (sg::NameWatchLive(kRowCheck, kTag)) UE_LOGI("detector_sync: the watch on the metal detector's check is live");
            else UE_LOGE("detector_sync: the detector watch is not live -- a client's detector finds its own copies and beeps for its holder alone");
        }
    }
    if (!g_session || !g_session->connected()) return;
    g_tally.Flush(N::RefusalTally::Clock::now());
    // The game's detector beeps from its own tick, each `maxt`; nothing announces that tick, so the mirror keeps the same
    // clock for each other player's detector while that player's checks keep coming.
    const uint64_t now = ::GetTickCount64();
    const int self = coop::players::Registry::Get().LocalPeerId();
    for (int slot = 0; slot < static_cast<int>(N::kMaxPeers); ++slot) {
        Remote& r = g_remote[slot];
        if (slot == self || !r.lastAt || now >= r.lastAt + kFreshMs || now < r.beepAt) continue;
        Beep(slot, r);
        r.beepAt = now + static_cast<uint64_t>(MD::BeepIntervalSeconds(r.powr, r.found) * 1000.f);
    }
}

void OnPulse(int senderSlot, const N::DetectorPulsePayload& p) {
    if (IsClient()) {
        if (senderSlot != 0 || p.slot >= N::kMaxPeers) return;
        // The host's answer to this player's own ask, or the host's own check (slot 0) or another client's it ran.
        if (p.slot == coop::players::Registry::Get().LocalPeerId()) WriteAnswer(p);
        else Play(p.slot, p);
        return;
    }
    if (!IsHost() || senderSlot <= 0 || senderSlot >= static_cast<int>(N::kMaxPeers)) return;
    // The host's judge, in order: a world-ready sender whose player lives, its budget, an ask (a client's own check is never
    // taken), the trace within reach of its body, then a detector of its here, which Answer finds. The message is the
    // sender's by the slot it came from, whatever `slot` says.
    if (!g_session->IsSlotWorldReady(senderSlot)) return Refuse(kNotReady, senderSlot, false);
    static const bool s_boundOff = coop::config::ResolveFlag(coop::config_registry::rows::detector_bound_off);
    const bool ask = (p.flags & N::kDetectorAsk) != 0;
    if (s_boundOff) return ask ? Answer(senderSlot, p) : PassOn(senderSlot, p);
    if (coop::players::Registry::Get().LifeOf(static_cast<uint8_t>(senderSlot)) != coop::players::PuppetLife::Alive)
        return Refuse(kDead, senderSlot, true);
    if (!g_budget[senderSlot].Take(kBudget, ::GetTickCount64())) return Refuse(kRate, senderSlot, false);
    if (!ask) return Refuse(kNotAsk, senderSlot, true);
    const ue_wrap::FVector at{p.x, p.y, p.z};
    const ue_wrap::FVector end{p.x + p.nx / 127.f * kTraceCm, p.y + p.ny / 127.f * kTraceCm, p.z + p.nz / 127.f * kTraceCm};
    const EL::IntentSubject subject =
        EL::IntentTarget::ForClientIntent(*g_session, static_cast<uint8_t>(senderSlot), kReachCm).AuthorizeSegment(at, end);
    if (subject.outcome == EL::IntentOutcome::NoBody) return Refuse(kNoBody, senderSlot, true);
    if (!subject) return Refuse(kReach, senderSlot, true);
    Answer(senderSlot, p);
}

void OnPeerLeft(uint8_t slot) {
    if (slot >= N::kMaxPeers) return;
    g_remote[slot] = Remote{};
}

Counts Stats() { return g_counts; }

void OnDisconnect() {
    const Counts& c = g_counts;
    if (c.checks || c.applied || c.asked || c.answered || c.cancelled)
        UE_LOGI("detector_sync: session end -- checks %u, sent %u, applied %u, pulses shown %u, beeps %u, no body %u; cancelled %u, "
                "asked %u, answered %u (found %u), answers written %u (found %u); refused %u not ready, %u dead, %u rate, %u not an "
                "ask, %u no body, %u reach, %u no detector (%u answered)",
                c.checks, c.sent, c.applied, c.shown, c.beeps, c.noBody, c.cancelled, c.asked, c.answered, c.answeredFound,
                c.ownApplied, c.ownFound, c.refusedNotReady, c.refusedDead, c.refusedRate, c.refusedNotAsk, c.refusedNoBody,
                c.refusedReach, c.refusedNoDetector, c.refusalsAnswered);
    g_counts = Counts{};
    for (Remote& r : g_remote) r = Remote{};
    for (int slot = 0; slot < g_budget.size(); ++slot) g_budget[slot] = N::IntentBucket{};
    g_tally.Clear();
    g_noBodySaid = g_noAimSaid = false;
    g_asked.Reset();
}

}  // namespace coop::detector_sync

// coop/props/detector_sync.cpp -- see coop/props/detector_sync.h.
//
// The game's check (ue_wrap/devices/metal_detector.h) runs on the host alone, whose world alone holds the buried items. The
// host's own detector's checkRadius, watched at its POST, sends what the game wrote (found, the hit, its normal, the
// strength). A client's own check is cancelled at its PRE and sent as an ask with the detector's aim; the host runs the
// game's check on its copy of that detector (the hand's mirror, or the puppet's worn one) from that aim and answers the
// asker, which writes the result into its own detector, and the others. The other players show the pulse and beep at the
// holder's body, on the game's own interval.
//
// Mid-join: a check is a transient act, so a joiner is replayed nothing; the next one reaches it once its slot is world ready.
//
// Divergences from MTA's bullet sync, the shape this follows (source from the connection, validated, relayed to the others):
// it is bound on state (the player owns the weapon and its ammo) and on the shot's origin near the player's own position
// (CBulletsyncPacket.cpp:166-186); here the host bounds the rate and the hit's reach of the sender's body, see below.

#include "coop/props/detector_sync.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/intent_bucket.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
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
namespace MD = ue_wrap::metal_detector;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowCheck, "detector_sync", L"comp_metalDetector_C", L"checkRadius", Declared);
constexpr int kTag = 0x4D444554;   // 'MDET'

constexpr uint64_t kFreshMs = 700;     // a holder's checks come each 250 ms; past this its detector is off
constexpr float kReachCm = 1000.f;     // HOST: the hit within this of the sender's body (the trace is 500 long)
// HOST: one sender's checks. A detector checks four times a second; a stalled link delivers its reliable backlog at once,
// so the bucket holds a second's worth and a half of them and refills a little over the real rate. MTA bounds a bullet
// by the weapon's ammo (CBulletsyncPacket.cpp:178-186); a detector has none, so the rate is the nearest state to bound. No
// held-detector test: the hand item's state arrives after the pose and would refuse a real check, and the reach bound already
// confines a found pulse to 10 m around the sender's body.
constexpr N::IntentBudget kBudget{6.f, 5.f};

// What a refused check is told as: one line for each reason, then the count at the session's end.
enum Why : int { kReach = 0, kRate, kWhyCount };
constexpr const char* kWhyText[kWhyCount] = {"its hit is not within reach of its body", "more checks than a detector makes"};

N::Session* g_session = nullptr;
bool g_watched = false;

// Each slot's detector as this peer last heard it.
struct Remote {
    uint64_t lastAt = 0, beepAt = 0;
    float powr = 0.f;
    bool found = false;
    ue_wrap::CachedObjRef beeper;   // its one beep component, on its body
};
Remote g_remote[N::kMaxPeers];

N::IntentBucket g_budget[N::kMaxPeers];

Counts g_counts;
bool g_whySaid[kWhyCount] = {};
bool g_noBodySaid = false;

bool IsHost() { return g_session && g_session->running() && g_session->role() == N::Role::Host; }
bool IsClient() { return g_session && g_session->running() && g_session->role() == N::Role::Client; }

// The detector this client last asked for, which the host's answer is written into.
ue_wrap::CachedObjRef g_asked;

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

void Play(int slot, const N::DetectorPulsePayload& p) {
    Remote& r = g_remote[slot];
    const uint64_t now = ::GetTickCount64();
    if (now >= r.lastAt + kFreshMs) r.beepAt = now;   // switched on: the first beep at once
    r.lastAt = now;
    r.powr = p.powr / 255.f;
    r.found = (p.flags & N::kDetectorFound) != 0;
    if (r.found) {
        ShowPulse(p);
        r.beepAt = now;   // the game's found check restarts its beep each time, on top of its tick's
    }
    ++g_counts.applied;
}

// CLIENT PRE: this player's own detector's check is the host's: its aim is sent and the check cancelled here.
sg::Verdict OnCheckPre(const sg::Call& c) {
    static const bool s_off = coop::config::ResolveFlag(coop::config_registry::rows::detector_ask_off);
    if (c.tag != kTag || s_off || !IsClient() || !g_session->connected() || !c.object || !IsLocal(c.object)) return sg::Verdict::Run;
    ue_wrap::FVector at{}, dir{};
    if (!MD::ReadAim(c.object, at, dir)) return sg::Verdict::Cancel;
    const float len = std::sqrt(dir.X * dir.X + dir.Y * dir.Y + dir.Z * dir.Z);
    if (!(len > 1e-3f)) return sg::Verdict::Cancel;
    dir = ue_wrap::FVector{dir.X / len, dir.Y / len, dir.Z / len};
    auto q = [](float v) { return static_cast<int8_t>(std::lround((v < -1.f ? -1.f : v > 1.f ? 1.f : v) * 127.f)); };
    N::DetectorPulsePayload p{};
    p.x = at.X;
    p.y = at.Y;
    p.z = at.Z;
    p.nx = q(dir.X);
    p.ny = q(dir.Y);
    p.nz = q(dir.Z);
    p.flags = static_cast<uint8_t>(N::kDetectorAsk | (R::OuterOf(c.object) == coop::players::Registry::Get().Local() ? N::kDetectorWorn : 0));
    g_asked.Set(c.object);
    if (g_session->SendReliable(N::ReliableKind::DetectorPulse, &p, sizeof(p)) && ++g_counts.asked <= 3)
        UE_LOGI("detector_sync: CLIENT its detector's check asked of the host (%s)", (p.flags & N::kDetectorWorn) ? "worn" : "held");
    return sg::Verdict::Cancel;
}

// POST: the game's own check ran on this peer's own detector. Its results are read and sent, never recomputed.
void OnCheckPost(const sg::Call& c) {
    static const bool s_off = coop::config::ResolveFlag(coop::config_registry::rows::detector_pulse_off);
    if (c.tag != kTag || !(IsHost() || IsClient()) || !g_session->connected() || !IsLocal(c.object)) return;
    ++g_counts.checks;
    MD::Check chk;
    if (s_off || !MD::ReadCheck(c.object, chk)) return;
    N::DetectorPulsePayload p{};
    EncodeCheck(chk, p);
    // Reliable, as MTA sends a bullet (a continuous state is on its unreliable list, CNetBufferWatchDog.cpp:340-358): each
    // check is the game's own 0.25 s timer event, not a state stream, and a found one must not be lost. The empty ones say
    // "still on"; the bucket bounds the burst a stalled link delivers.
    if (g_session->SendReliable(N::ReliableKind::DetectorPulse, &p, sizeof(p)) && ++g_counts.sent <= 3)
        UE_LOGI("detector_sync: %s its detector's check sent (found %d, strength %u)", IsHost() ? "HOST" : "CLIENT", chk.found ? 1 : 0,
                p.powr);
}

// HOST: the pulse's hit within the sender's reach of the body this host sees of it (a body not up yet is out of reach).
// Measured against the puppet's actor, the tree's host bound (intent_authority.cpp:167-209); MTA measures against the
// position the server holds of the player (CBulletsyncPacket.cpp:166-176), which is the pose stream's here.
bool HitWithinReach(int slot, const N::DetectorPulsePayload& p) {
    void* const body = Body(slot);
    ue_wrap::FVector by{};
    if (!body || !E::TryGetActorLocation(body, by)) return false;
    const float dx = p.x - by.X, dy = p.y - by.Y, dz = p.z - by.Z;
    return dx * dx + dy * dy + dz * dz <= kReachCm * kReachCm;
}

void Refuse(Why why, int slot) {
    ++(why == kReach ? g_counts.refusedReach : g_counts.refusedRate);
    if (g_whySaid[why]) return;
    g_whySaid[why] = true;
    UE_LOGW("detector_sync: HOST slot %d's detector check refused (%s) -- said once for this reason", slot, kWhyText[why]);
}

}  // namespace

void EncodeCheck(const MD::Check& check, N::DetectorPulsePayload& out) {
    out = N::DetectorPulsePayload{};
    if (!check.found) return;
    auto q = [](float v) { return static_cast<int8_t>(std::lround((v < -1.f ? -1.f : v > 1.f ? 1.f : v) * 127.f)); };
    out.x = check.hit.X;
    out.y = check.hit.Y;
    out.z = check.hit.Z;
    out.nx = q(check.normal.X);
    out.ny = q(check.normal.Y);
    out.nz = q(check.normal.Z);
    out.powr = static_cast<uint8_t>(std::lround(check.powr * 255.f));
    out.flags = N::kDetectorFound;
}

void Install(N::Session* session) {
    g_session = session;
    if (g_watched) return;
    g_watched = true;
    MD::Preload();  // the first beep and pulse do not load an asset on the tick
    if (!sg::WatchName(kRowCheck, kTag, &OnCheckPre, &OnCheckPost))
        UE_LOGE("detector_sync: the watch on the metal detector's check was refused");
    else if (sg::NameWatchLive(kRowCheck, kTag))
        UE_LOGI("detector_sync: the watch on the metal detector's check is registered");
    else
        UE_LOGE("detector_sync: the detector watch is not live -- a detector beeps for its holder alone");
}

void Tick() {
    if (!g_session || !g_session->connected()) return;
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

namespace {
// HOST: a client's ask, run as the game's check on this host's copy of its detector from the aim it sent. The game's own
// check shows the pulse, beep and light here; the result goes to the asker, written into its detector, and to the others.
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
    if (!comp || !MD::RunCheckAt(comp, at, dir, chk)) {
        ++g_counts.noDetector;
        if (g_counts.noDetector <= 3)
            UE_LOGW("detector_sync: HOST slot %d's ask has no detector of its here (%s) -- not answered", senderSlot,
                    (p.flags & N::kDetectorWorn) ? "worn" : "held");
        return;
    }
    ++g_counts.answered;
    N::DetectorPulsePayload out{};
    EncodeCheck(chk, out);
    out.slot = static_cast<uint8_t>(senderSlot);
    // This host's view: the game showed the pulse and restarted the beep on its copy; the tick's beeps follow the record.
    // The beep clock as Play keeps it: switched on, the first beep at once; a found check restarted the game's own beep on the
    // copy here, so the tick's next one is an interval on.
    Remote& r = g_remote[senderSlot];
    const uint64_t now = ::GetTickCount64();
    if (now >= r.lastAt + kFreshMs) r.beepAt = now;
    r.lastAt = now;
    r.powr = chk.found ? chk.powr : 0.f;
    r.found = chk.found;
    if (chk.found) r.beepAt = now + static_cast<uint64_t>(MD::BeepIntervalSeconds(r.powr, r.found) * 1000.f);
    g_session->SendReliableToSlot(senderSlot, N::ReliableKind::DetectorPulse, &out, sizeof(out));
    g_session->SendReliable(N::ReliableKind::DetectorPulse, &out, sizeof(out), senderSlot);
    if (g_counts.answered <= 3)
        UE_LOGI("detector_sync: HOST slot %d's detector checked here (%s): found %d, strength %u", senderSlot,
                (p.flags & N::kDetectorWorn) ? "worn" : "held", chk.found ? 1 : 0, out.powr);
}
}  // namespace

void OnPulse(int senderSlot, const N::DetectorPulsePayload& p) {
    if (IsClient()) {
        if (senderSlot != 0 || p.slot >= N::kMaxPeers) return;
        // The host's answer to this player's own ask: written into the detector asked for, as the game's check writes.
        if (p.slot == coop::players::Registry::Get().LocalPeerId()) {
            void* const comp = g_asked.Get();
            MD::Check chk;
            chk.found = (p.flags & N::kDetectorFound) != 0;
            chk.hit = ue_wrap::FVector{p.x, p.y, p.z};
            chk.normal = ue_wrap::FVector{p.nx / 127.f, p.ny / 127.f, p.nz / 127.f};
            chk.powr = p.powr / 255.f;
            if (comp && MD::ApplyCheck(comp, chk) && ++g_counts.ownApplied <= 3)
                UE_LOGI("detector_sync: CLIENT the host's check of its detector written (found %d, strength %u)", chk.found ? 1 : 0,
                        p.powr);
            return;
        }
        // The host's own check (slot 0) or another client's.
        Play(p.slot, p);
        return;
    }
    if (!IsHost() || senderSlot <= 0 || senderSlot >= static_cast<int>(N::kMaxPeers)) return;
    // A client's bound, the host's alone (the host's own check is its own): the sender's budget, then its hit within reach of
    // its body. The pulse is the sender's by the slot it came from, whatever `slot` says.
    static const bool s_boundOff = coop::config::ResolveFlag(coop::config_registry::rows::detector_bound_off);
    if (!s_boundOff && !g_budget[senderSlot].Take(kBudget, ::GetTickCount64())) {
        Refuse(kRate, senderSlot);
        return;
    }
    if (!s_boundOff && (p.flags & (N::kDetectorFound | N::kDetectorAsk)) && !HitWithinReach(senderSlot, p)) {
        Refuse(kReach, senderSlot);
        return;
    }
    if (p.flags & N::kDetectorAsk) {
        Answer(senderSlot, p);
        return;
    }
    Play(senderSlot, p);
    // Relayed to every other world-ready peer with no relevance filter, where MTA sends to the player's near list
    // (CGame.cpp:2617-2656): one pulse is 20 bytes and every player sees every detector by design.
    // Each field is copied into a zeroed payload: a client's pad bytes are not relayed.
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

void OnPeerLeft(uint8_t slot) {
    if (slot >= N::kMaxPeers) return;
    g_budget[slot].Reset();
    g_remote[slot] = Remote{};
}

Counts Stats() { return g_counts; }

void OnDisconnect() {
    if (g_counts.checks || g_counts.applied || g_counts.refusedReach || g_counts.refusedRate)
        UE_LOGI("detector_sync: session end -- checks %u, sent %u, applied %u, pulses shown %u, beeps %u, no body %u, refused "
                "%u (reach) %u (rate); asked %u, answered %u, no detector %u, answers written %u",
                g_counts.checks, g_counts.sent, g_counts.applied, g_counts.shown, g_counts.beeps, g_counts.noBody,
                g_counts.refusedReach, g_counts.refusedRate, g_counts.asked, g_counts.answered, g_counts.noDetector,
                g_counts.ownApplied);
    g_counts = Counts{};
    for (Remote& r : g_remote) r = Remote{};
    for (N::IntentBucket& b : g_budget) b.Reset();
    for (bool& s : g_whySaid) s = false;
    g_noBodySaid = false;
    g_asked.Reset();
}

}  // namespace coop::detector_sync

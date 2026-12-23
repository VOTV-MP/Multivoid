// coop/interactables/atv_spawn_ask.cpp -- see coop/interactables/atv_spawn_ask.h.

#include "coop/interactables/atv_spawn_ask.h"

#include "coop/cheats/cheat_rights.h"   // SenderMayUseMenu
#include "coop/cheats/menu_click.h"     // the row the menu takes, and whether it is a vehicle
#include "coop/cheats/world_cheats.h"   // the refusal's log says when the switch is why
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/intent_bucket.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/notice/hint_feed.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/requester_feedback/requester_feedback.h"  // a refusal's hint goes to the asker
#include "coop/session/local_grants.h"
#include "coop/session/net_pump.h"  // HasAnnouncedWorldReady
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/world/votv_lib.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace coop::atv_spawn_ask {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace sg = ue_wrap::script_gate;

constexpr float kReachCm = 2000.f;
// One ATV an ask, one ask per 3 s: the project's per-sender bucket (cheat_request's shape, a burst of one). An ask the host
// refuses pays its token too, so a refused ask is no way round the pace. The clock is the host's alone: the client reads
// none, the host's answer carries the refusal.
constexpr N::IntentBudget kAskBudget{1.0f, 1.0f / 3.0f};
constexpr uint8_t kAtv = 0, kWitch = 1;   // AtvSpawnAskPayload::kind

N::Session* g_session = nullptr;
N::IntentBucket g_bucket[N::kMaxPeers];    // HOST: each slot's asks
N::IntentBucket g_hintBucket[N::kMaxPeers];  // HOST: each slot's refusal hints, one a refill window (the budget above)
bool g_saidRefused[N::kMaxPeers] = {};     // HOST: a slot's first refusal is said, the rest are counted
bool g_saidNoFeedback = false;             // HOST: a hint that could not go is said once
uint32_t g_asked = 0, g_granted = 0, g_refused = 0, g_sendFailed = 0, g_refusedHere = 0;
uint32_t g_refusedHereCheat = 0, g_refusedCheat = 0, g_hintsHeld = 0;

bool Finite(const N::AtvSpawnAskPayload& p) {
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z) && std::isfinite(p.yaw);
}

// The drill's red arm: the ask is made and the client's own spawn runs anyway.
bool CancelOff() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::atv_spawn_cancel_off);
    return off;
}

// The drill's witch arm, its red (HOST): the ask's kind is ignored, so a broom is made as an ATV_C. Never set.
bool KindOff() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::atv_spawn_kind_off);
    return off;
}

// The drill's nocheat arm, its red: the client skips its cheat mirror (CLIENT) and the host skips its cheat check (HOST),
// so an ask goes out and is made although the host has not let its player cheat. Never set.
bool CheatMirrorOff() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::atv_spawn_cheat_mirror_off);
    return off;
}
bool HostCheatCheckOff() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::atv_spawn_host_cheat_check_off);
    return off;
}

// CLIENT: the host's own bounds that this machine can read, so that an ask it would refuse is not sent and the player is
// told. The host still judges every ask that is sent (and answers a refusal with a hint of its own); this only keeps the
// plain ones local. Null: nothing here refuses it. A body this machine cannot read leaves the judging to the host.
const char* WhyRefusedHere(const N::AtvSpawnAskPayload& p, char* detail, size_t detailCap) {
    if (!coop::net_pump::HasAnnouncedWorldReady()) {
        std::snprintf(detail, detailCap, "this client has not announced its world ready");
        return l10n::T("Not ready to place this yet.");
    }
    // The ATV is what the Sandbox menu makes, so the menu's right judges it here and on the host; outside a Sandbox
    // world that right is the cheats right (coop/permissions/grants_core).
    if (!CheatMirrorOff() && !coop::session::local_grants::Has(coop::permissions::grants::Projected::SandboxMenu)) {
        ++g_refusedHereCheat;
        std::snprintf(detail, detailCap, "the host has not given this player the Sandbox menu");
        return l10n::T("The host has not given you the Sandbox menu.");
    }
    ue_wrap::FVector at{};
    void* const body = coop::players::Registry::Get().Local();
    if (body && E::TryGetActorLocation(body, at)) {
        const double away = std::hypot(p.x - at.X, p.y - at.Y, p.z - at.Z);
        if (away > kReachCm) {
            std::snprintf(detail, detailCap, "the place is %.0f cm from this player at (%.0f, %.0f, %.0f), the reach is %.0f cm",
                          away, at.X, at.Y, at.Z, static_cast<double>(kReachCm));
            return l10n::T("Too far away to place this.");
        }
    }
    return nullptr;
}

// The game's own hint, raised directly and only inside a requester's Scope: the scope sends the call to that requester and it is not
// shown here, which a row paced by the hint feed (made after the scope has closed) could not do. The local player's refusals say their
// line through the hint feed.
void SayHintInScope(const char* line) {
    constexpr uint8_t kHintRefusal = 1;
    void* const local = coop::players::Registry::Get().Local();
    std::wstring text;
    if (!local || !coop::text::FromUtf8Strict(line, std::strlen(line), &text)) return;
    ue_wrap::votv_lib::AddHint(text, kHintRefusal, local);
}

// HOST: a refusal told to the one who asked, through the requester-feedback path: the hint is raised inside the asker's
// Scope, which sends it there. No hint (null) for a refusal whose asker has no world to read one in, or whose ask was forged.
void TellAsker(int slot, const char* hint) {
    if (!hint) return;
    // One hint a refill window for a slot: the first refusal since its bucket last refilled is told, the rest are counted, so
    // a flood of asks is answered by one reliable a window.
    if (!g_hintBucket[slot].Take(kAskBudget, N::NowMs())) {
        ++g_hintsHeld;
        return;
    }
    if (!coop::requester_feedback::Ready()) {
        if (!g_saidNoFeedback) {
            g_saidNoFeedback = true;
            UE_LOGW("atv_spawn_ask: the feedback seams are not standing -- a refused ask's hint is not sent (said once)");
        }
        return;
    }
    const coop::requester_feedback::Scope scope(static_cast<uint8_t>(slot), 0);
    SayHintInScope(hint);
}

}  // namespace

void Install(N::Session* session) { g_session = session; }

sg::Verdict OnMenuSpawn(const sg::Call& c) {
    // A client's running session only: the role outlives a session, and a solo game after one (running() is false) keeps
    // its menu ATV. A client not yet connected is judged below, once the row is known to be an ATV.
    if (!g_session || !g_session->running() || g_session->role() != N::Role::Client || !c.object || !c.locals || !c.function)
        return sg::Verdict::Run;
    // The verb's frame: the row it spawns (menu_click) and the transform it spawns at. The offset is resolved again when a
    // world reload has made the function a new object.
    static void* sFn = nullptr;
    static int32_t sXformOff = -1;
    static bool sSaidNoFrame = false;
    if (c.function != sFn) {
        sFn = c.function;
        sXformOff = R::FindParamOffset(c.function, L"InputPin");
    }
    R::FName prop{};
    if (!coop::cheats::menu_click::Row(c, prop)) return sg::Verdict::Run;
    if (sXformOff < 0) {
        if (!sSaidNoFrame) {
            sSaidNoFrame = true;
            UE_LOGW("atv_spawn_ask: the spawn verb's transform parameter is not found -- a spawn-menu ATV on this client "
                    "stays its own (said once)");
        }
        return sg::Verdict::Run;
    }
    const auto vehicle = coop::cheats::menu_click::VehicleOf(c, prop);
    if (vehicle == coop::cheats::menu_click::Vehicle::None) return sg::Verdict::Run;
    // The witch broom is an ATV's subclass: the ask names which, so the host makes the same one.
    const uint8_t kind = vehicle == coop::cheats::menu_click::Vehicle::WitchBroom ? kWitch : kAtv;

    if (!g_session->connected()) {
        // No host to ask, and this client's own spawn would be the duplicate the ask exists to prevent.
        ++g_refusedHere;
        coop::hint_feed::Say(l10n::T("Not connected to the host."), coop::hint_feed::Kind::Refusal);
        UE_LOGI("atv_spawn_ask: this player's spawn menu took an ATV while not connected to the host -- not asked; this "
                "client's own spawn %s", CancelOff() ? "left to run (the red arm)" : "cancelled");
        return CancelOff() ? sg::Verdict::Run : sg::Verdict::Cancel;
    }
    const auto& x = *reinterpret_cast<const ue_wrap::FTransform*>(c.locals + sXformOff);
    const ue_wrap::FRotator rot = E::QuatToRotator(x.RotX, x.RotY, x.RotZ, x.RotW);
    const N::AtvSpawnAskPayload p{x.TX, x.TY, x.TZ, rot.Yaw, kind, {}};
    const bool cancel = !CancelOff();
    // The ATV is the host's to make either way: a refusal found here still cancels this client's own spawn, and asks nothing.
    char detail[160] = {};
    if (const char* why = WhyRefusedHere(p, detail, sizeof(detail))) {
        ++g_refusedHere;
        coop::hint_feed::Say(why, coop::hint_feed::Kind::Refusal);
        UE_LOGI("atv_spawn_ask: this player's spawn menu took an ATV for (%.0f, %.0f, %.0f) -- not asked, refused here: %s (%s); "
                "this client's own spawn %s", p.x, p.y, p.z, why, detail, cancel ? "cancelled" : "left to run (the red arm)");
        return cancel ? sg::Verdict::Cancel : sg::Verdict::Run;
    }
    const bool sent = g_session->SendReliable(N::ReliableKind::AtvSpawnAsk, &p, sizeof(p));
    ++g_asked;
    if (!sent) ++g_sendFailed;
    UE_LOGI("atv_spawn_ask: this player's spawn menu took %s for (%.0f, %.0f, %.0f) -- asked of the host (sent=%d), "
            "this client's own spawn %s", kind == kWitch ? "a witch broom" : "an ATV", p.x, p.y, p.z, sent ? 1 : 0,
            cancel ? "cancelled" : "left to run (the red arm)");
    // A cancelled verb leaves the menu's own actor local null, which its spawn() still hands to the gamemode's addUndo. That
    // call ends in removeUndoDuplicates, which blanks an undo entry holding no valid object and then removes it, so the
    // null is never kept and undo() never reads it (mainGamemode cfg dump, removeUndoDuplicates blocks 551/900/915/765).
    return cancel ? sg::Verdict::Cancel : sg::Verdict::Run;
}

void OnAsk(N::Session& session, const N::AtvSpawnAskPayload& p, int slot) {
    const char* why = nullptr;
    const char* hint = nullptr;  // what the asker is told; null where it has no world to read it in, or the ask was forged
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(slot));
    void* const body = rp && rp->valid() ? rp->actor() : nullptr;
    ue_wrap::FVector at{};
    if (!session.IsSlotWorldReady(slot)) {
        why = "its world is not ready";
    } else if (!g_bucket[slot].Take(kAskBudget, N::NowMs())) {
        why = "it asked under 3 s ago";
        hint = l10n::T("Wait a moment before placing another.");
    } else if (!HostCheatCheckOff() && !coop::cheats::rights::SenderMayUseMenu(session, static_cast<uint8_t>(slot))) {
        ++g_refusedCheat;
        // With net.cheats off the right itself is false outside a Sandbox game (coop/permissions/grants_core).
        why = coop::cheats::world_cheats::On() ? "the host has not given it the Sandbox menu"
                                               : "cheats are off and the host has not given it the Sandbox menu";
        hint = l10n::T("The host has not given you the Sandbox menu.");
    } else if (!Finite(p)) {
        why = "the place is not finite";
    } else if (!body || !E::TryGetActorLocation(body, at)) {
        why = "no body for it here";
        hint = l10n::T("Not ready to place this yet.");
    } else if (std::hypot(p.x - at.X, p.y - at.Y, p.z - at.Z) > kReachCm) {
        why = "the place is out of its reach";
        hint = l10n::T("Too far away to place this.");
    } else if (p.kind != kAtv && p.kind != kWitch) {
        why = "no such kind";
    } else if ((p._pad[0] | p._pad[1] | p._pad[2]) != 0) {
        why = "its padding is not zero";   // a payload no build of ours sends: refused like a forged kind
    }
    void* atv = nullptr;
    if (!why) {
        const wchar_t* const name = p.kind == kWitch && !KindOff() ? L"car1_witch_C" : L"ATV_C";
        void* cls = ue_wrap::object_index::ClassByName(name);
        if (!cls) {
            // The broom's class is loaded only once something has spawned one, and the ask must be answered now, so it is
            // loaded Immediate: one synchronous load on the game thread, which this runs on. It is reached only by an ask
            // that passed every refusal above, and each of those paid the ask bucket (one ask per 3 s a slot), which bounds
            // how often it can happen.
            namespace CR = ue_wrap::class_resolve;
            cls = CR::ResolveClass(name, CR::AnyFamily(), CR::Load::Immediate).cls;
        }
        const ue_wrap::FVector loc{p.x, p.y, p.z};
        const ue_wrap::FRotator rot{0.f, p.yaw, 0.f};
        // The game's own verb spawns with the adjusting collision handling (mainGamemode.cpp:13739): a place the menu's
        // trace ended in geometry is moved clear and not refused.
        constexpr uint8_t kAdjustIfPossible = 2;
        atv = cls ? E::BeginDeferredSpawn(cls, loc, rot, kAdjustIfPossible) : nullptr;
        if (atv && !E::FinishDeferredSpawn(atv, loc, rot)) atv = nullptr;
        if (!atv) {
            why = "the spawn failed";
            hint = l10n::T("The host could not place this.");
        }
    }
    if (why) {
        ++g_refused;
        if (!g_saidRefused[slot]) {
            g_saidRefused[slot] = true;
            UE_LOGW("atv_spawn_ask: slot %d's spawn-menu ATV refused: %s (its first; the rest are counted)", slot, why);
        }
        TellAsker(slot, hint);
        return;
    }
    ++g_granted;
    UE_LOGI("atv_spawn_ask: slot %d's spawn-menu %s made here at (%.0f, %.0f, %.0f) -- the ATV lane announces it",
            slot, p.kind == kWitch ? "witch broom" : "ATV", p.x, p.y, p.z);
}

uint32_t Asked() { return g_asked; }
uint32_t Granted() { return g_granted; }
uint32_t Refused() { return g_refused; }
uint32_t RefusedHere() { return g_refusedHere; }
uint32_t RefusedHereCheat() { return g_refusedHereCheat; }
uint32_t RefusedCheat() { return g_refusedCheat; }

void OnPeerGone(uint8_t slot) {
    if (slot >= N::kMaxPeers) return;
    g_bucket[slot].Reset();
    g_hintBucket[slot].Reset();
    g_saidRefused[slot] = false;
}

void OnDisconnect() {
    for (N::IntentBucket& b : g_bucket) b.Reset();
    for (N::IntentBucket& b : g_hintBucket) b.Reset();
    g_saidNoFeedback = false;
    for (bool& b : g_saidRefused) b = false;
    if (g_asked || g_granted || g_refused || g_refusedHere)
        UE_LOGI("atv_spawn_ask: session over -- %u asked here (%u not sent, %u refused here), %u made, %u refused (%u of them "
                "for cheats, %u hints held back)", g_asked, g_sendFailed, g_refusedHere, g_granted, g_refused, g_refusedCheat,
                g_hintsHeld);
    g_asked = g_granted = g_refused = g_sendFailed = g_refusedHere = 0;
    g_refusedHereCheat = g_refusedCheat = g_hintsHeld = 0;
}

}  // namespace coop::atv_spawn_ask

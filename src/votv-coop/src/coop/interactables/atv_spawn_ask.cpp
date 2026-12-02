// coop/interactables/atv_spawn_ask.cpp -- see coop/interactables/atv_spawn_ask.h.

#include "coop/interactables/atv_spawn_ask.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/session/net_pump.h"  // HasAnnouncedWorldReady
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/world/votv_lib.h"

#include <windows.h>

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
constexpr uint64_t kAskGapMs = 3000;

N::Session* g_session = nullptr;
uint64_t g_lastAsk[N::kMaxPeers] = {};     // HOST: each slot's last granted ask
bool g_saidRefused[N::kMaxPeers] = {};     // HOST: a slot's first refusal is said, the rest are counted
uint64_t g_lastSent = 0;                   // CLIENT: when its last ask went out
uint32_t g_asked = 0, g_granted = 0, g_refused = 0, g_sendFailed = 0, g_refusedHere = 0;

uint64_t Now() { return ::GetTickCount64(); }

bool Finite(const N::AtvSpawnAskPayload& p) {
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z) && std::isfinite(p.yaw);
}

// The drill's red arm: the ask is made and the client's own spawn runs anyway.
bool CancelOff() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::atv_spawn_cancel_off);
    return off;
}

// CLIENT: the host's own bounds, read here so that an ask it would refuse is not sent and the player is told. The host
// still judges every ask that is sent; this only keeps a refusal from being silent. Null: nothing here refuses it. A body
// or a clock this machine cannot read leaves the judging to the host.
const char* WhyRefusedHere(const N::AtvSpawnAskPayload& p, uint64_t now, char* detail, size_t detailCap) {
    if (!coop::net_pump::HasAnnouncedWorldReady()) {
        std::snprintf(detail, detailCap, "this client has not announced its world ready");
        return l10n::T("Not ready to place this yet.");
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
    if (g_lastSent && now - g_lastSent < kAskGapMs) {
        std::snprintf(detail, detailCap, "the last ask went %llu ms ago, the gap is %llu ms",
                      static_cast<unsigned long long>(now - g_lastSent), static_cast<unsigned long long>(kAskGapMs));
        return l10n::T("Wait a moment before placing another.");
    }
    return nullptr;
}

// The game's own hint, the refusal's colour (the type the other lanes' refusals use).
void SayHint(const char* line) {
    constexpr uint8_t kHintRefusal = 1;
    void* const local = coop::players::Registry::Get().Local();
    std::wstring text;
    if (!local || !coop::text::FromUtf8Strict(line, std::strlen(line), &text)) return;
    ue_wrap::votv_lib::AddHint(text, kHintRefusal, local);
}

}  // namespace

void Install(N::Session* session) { g_session = session; }

sg::Verdict OnMenuSpawn(const sg::Call& c) {
    if (!g_session || g_session->role() != N::Role::Client || !c.object || !c.locals || !c.function) return sg::Verdict::Run;
    // The verb's frame: the row it spawns and the transform it spawns at. Resolved again when a world reload has made
    // the function a new object.
    static void* sFn = nullptr;
    static int32_t sPropOff = -1, sXformOff = -1;
    static bool sSaidNoFrame = false;
    if (c.function != sFn) {
        sFn = c.function;
        sPropOff = R::FindParamOffset(c.function, L"prop");
        sXformOff = R::FindParamOffset(c.function, L"InputPin");
    }
    if (sPropOff < 0 || sXformOff < 0) {
        if (!sSaidNoFrame) {
            sSaidNoFrame = true;
            UE_LOGW("atv_spawn_ask: the spawn verb's prop or transform parameter is not found -- a spawn-menu ATV on this "
                    "client stays its own (said once)");
        }
        return sg::Verdict::Run;
    }
    const R::FName prop = *reinterpret_cast<const R::FName*>(c.locals + sPropOff);
    ue_wrap::votv_lib::PropObject obj;
    if (!ue_wrap::votv_lib::PropToObject(prop, c.object, obj) || !obj.objectClass) return sg::Verdict::Run;
    void* atvCls = ue_wrap::object_index::ClassByName(L"ATV_C");
    if (!atvCls || !R::IsDescendantOfAny(obj.objectClass, &atvCls, 1)) return sg::Verdict::Run;

    const auto& x = *reinterpret_cast<const ue_wrap::FTransform*>(c.locals + sXformOff);
    const ue_wrap::FRotator rot = E::QuatToRotator(x.RotX, x.RotY, x.RotZ, x.RotW);
    const N::AtvSpawnAskPayload p{x.TX, x.TY, x.TZ, rot.Yaw};
    const bool cancel = !CancelOff();
    // The ATV is the host's to make either way: a refusal found here still cancels this client's own spawn, and asks nothing.
    const uint64_t now = Now();
    char detail[160] = {};
    if (const char* why = WhyRefusedHere(p, now, detail, sizeof(detail))) {
        ++g_refusedHere;
        SayHint(why);
        UE_LOGI("atv_spawn_ask: this player's spawn menu took an ATV for (%.0f, %.0f, %.0f) -- not asked, refused here: %s (%s); "
                "this client's own spawn %s", p.x, p.y, p.z, why, detail, cancel ? "cancelled" : "left to run (the red arm)");
        return cancel ? sg::Verdict::Cancel : sg::Verdict::Run;
    }
    const bool sent = g_session->SendReliable(N::ReliableKind::AtvSpawnAsk, &p, sizeof(p));
    g_lastSent = now;
    ++g_asked;
    if (!sent) ++g_sendFailed;
    UE_LOGI("atv_spawn_ask: this player's spawn menu took an ATV for (%.0f, %.0f, %.0f) -- asked of the host (sent=%d), "
            "this client's own spawn %s", p.x, p.y, p.z, sent ? 1 : 0, cancel ? "cancelled" : "left to run (the red arm)");
    // A cancelled verb leaves the menu's own actor local null, which its spawn() still hands to the gamemode's addUndo. That
    // call ends in removeUndoDuplicates, which blanks an undo entry holding no valid object and then removes it, so the
    // null is never kept and undo() never reads it (mainGamemode cfg dump, removeUndoDuplicates blocks 551/900/915/765).
    return cancel ? sg::Verdict::Cancel : sg::Verdict::Run;
}

void OnAsk(N::Session& session, const N::AtvSpawnAskPayload& p, int slot) {
    const char* why = nullptr;
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(slot));
    void* const body = rp && rp->valid() ? rp->actor() : nullptr;
    ue_wrap::FVector at{};
    const uint64_t now = Now();
    if (!session.IsSlotWorldReady(slot)) why = "its world is not ready";
    else if (!Finite(p)) why = "the place is not finite";
    else if (!body || !E::TryGetActorLocation(body, at)) why = "no body for it here";
    else if (std::hypot(p.x - at.X, p.y - at.Y, p.z - at.Z) > kReachCm) why = "the place is out of its reach";
    else if (g_lastAsk[slot] && now - g_lastAsk[slot] < kAskGapMs) why = "it asked under 3 s ago";
    void* atv = nullptr;
    if (!why) {
        void* const cls = ue_wrap::object_index::ClassByName(L"ATV_C");
        const ue_wrap::FVector loc{p.x, p.y, p.z};
        const ue_wrap::FRotator rot{0.f, p.yaw, 0.f};
        atv = cls ? E::BeginDeferredSpawn(cls, loc, rot) : nullptr;
        if (atv && !E::FinishDeferredSpawn(atv, loc, rot)) atv = nullptr;
        if (!atv) why = "the spawn failed";
    }
    if (why) {
        ++g_refused;
        if (!g_saidRefused[slot]) {
            g_saidRefused[slot] = true;
            UE_LOGW("atv_spawn_ask: slot %d's spawn-menu ATV refused: %s (its first; the rest are counted)", slot, why);
        }
        return;
    }
    g_lastAsk[slot] = now;
    ++g_granted;
    UE_LOGI("atv_spawn_ask: slot %d's spawn-menu ATV made here at (%.0f, %.0f, %.0f) -- the ATV lane announces it",
            slot, p.x, p.y, p.z);
}

uint32_t Asked() { return g_asked; }
uint32_t Granted() { return g_granted; }
uint32_t Refused() { return g_refused; }
uint32_t RefusedHere() { return g_refusedHere; }

void OnDisconnect() {
    for (uint64_t& t : g_lastAsk) t = 0;
    g_lastSent = 0;
    for (bool& b : g_saidRefused) b = false;
    if (g_asked || g_granted || g_refused || g_refusedHere)
        UE_LOGI("atv_spawn_ask: session over -- %u asked here (%u not sent, %u refused here), %u made, %u refused", g_asked,
                g_sendFailed, g_refusedHere,
                g_granted, g_refused);
    g_asked = g_granted = g_refused = g_sendFailed = g_refusedHere = 0;
}

}  // namespace coop::atv_spawn_ask

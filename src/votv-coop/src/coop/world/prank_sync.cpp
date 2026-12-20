// coop/world/prank_sync.cpp -- see coop/world/prank_sync.h.
//
// 0.9.0n alienJump_C: begin play sets a 0.1 s looping `throw` timer and owns the camera of player 0; its box's overlap
// (and begin play when `debug`) shows the actor, sets `canJump` and activates its `audio`. `throw`, once it may jump and
// its trace to that camera is clear, spawns the props at it, hides, and 3 s later ends.

#include "coop/world/prank_sync.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"  // prank_alien_off, prank_join_off: the prank drill's reds
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <cmath>
#include <cstring>
#include <unordered_map>
#include <vector>

namespace coop::prank_sync {
namespace {

namespace E  = ue_wrap::engine;
namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace SG = ue_wrap::script_gate;

constexpr const wchar_t* kAlien = L"alienJump_C";
constexpr float kFindCm = 300.f;   // a cue's place to its copy: the alien does not move

UE_FACT_FN(kRowAlienBox, "prank_sync", L"alienJump_C",
           L"BndEvt__hillRollerSpawner_Box_K2Node_ComponentBoundEvent_1_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowAlienBegin, "prank_sync", L"alienJump_C", L"ReceiveBeginPlay", Declared);
UE_FACT_FN(kRowAlienThrow, "prank_sync", L"alienJump_C", L"throw", Declared);
constexpr int kTag = 0x50524B32;   // 'PRK2'

std::atomic<N::Session*> g_session{nullptr};
bool g_tried = false;
std::unordered_map<void*, bool> g_told;   // HOST: each alien's hidden flag as last sent (hidden, its birth's, until then)
// CLIENT: a cue whose copy is not made yet (the copy is a world-actor mirror, which can come after the cue); the
// mirror's birth takes it (OnMirrorMaterialized).
struct Held { bool show; ue_wrap::FVector at; };
std::vector<Held> g_held;
constexpr size_t kHeldMax = 8;

N::Session* Running() {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->running() ? s : nullptr;
}

bool Hidden(void* a) {
    int32_t off = -1;
    uint8_t mask = 0;
    return R::FindBoolProperty(R::ClassOf(a), L"bHidden", off, mask) && off >= 0 &&
           (static_cast<const uint8_t*>(a)[off] & mask) != 0;
}

bool SendCue(N::Session& s, bool hidden, const ue_wrap::FVector& at, int toSlot) {
    N::EventCuePayload p{};
    p.cueId = hidden ? kCueAlienHide : kCueAlienShow;
    p.x = at.X;
    p.y = at.Y;
    p.z = at.Z;
    return toSlot < 0 ? s.SendReliable(N::ReliableKind::EventCue, &p, sizeof(p))
                      : s.SendReliableToSlot(toSlot, N::ReliableKind::EventCue, &p, sizeof(p));
}

void ApplyTo(void* alien, bool show);

// CLIENT: a copy just made takes the cue held for its place.
void TakeHeld(void* a) {
    ue_wrap::FVector at{};
    if (g_held.empty() || !E::TryGetActorLocation(a, at)) return;
    for (auto it = g_held.begin(); it != g_held.end(); ++it) {
        const float dx = at.X - it->at.X, dy = at.Y - it->at.Y, dz = at.Z - it->at.Z;
        if (dx * dx + dy * dy + dz * dz > kFindCm * kFindCm) continue;
        const bool show = it->show;
        g_held.erase(it);
        ApplyTo(a, show);
        return;
    }
}

// HOST: an alien's box, begin play or throw ran: its flag to every client when it is not what was last told.
void OnAlienPost(const SG::Call& c) {
    N::Session* const s = Running();
    void* const a = c.object;
    if (!s || s->role() != N::Role::Host || !a || !R::IsLive(a)) return;
    const bool hidden = Hidden(a);
    auto it = g_told.find(a);
    if (hidden == (it != g_told.end() ? it->second : true)) return;
    ue_wrap::FVector at{};
    if (!E::TryGetActorLocation(a, at)) return;
    if (g_told.size() > 32)
        for (auto e = g_told.begin(); e != g_told.end();) e = R::IsLive(e->first) ? std::next(e) : g_told.erase(e);
    g_told[a] = hidden;
    if (!s->connected() || !SendCue(*s, hidden, at, -1)) return;   // a joiner takes it from SendJoin
    UE_LOGI("prank_sync: the host's jumping alien %s at (%.0f, %.0f, %.0f) -- sent to every client",
            hidden ? "hides" : "shows", at.X, at.Y, at.Z);
}

}  // namespace

void Install(N::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_tried) return;
    g_tried = true;
    // [dev] prank_alien_off, the prank drill's red: no watch, so a client's copy stays hidden as it was born.
    if (coop::config::ResolveFlag(coop::config_registry::rows::prank_alien_off)) {
        UE_LOGI("prank_sync: off (prank_alien_off) -- a client's jumping alien stays hidden");
        return;
    }
    bool ok = SG::WatchName(kRowAlienBox, kTag, nullptr, &OnAlienPost);
    ok = SG::WatchName(kRowAlienBegin, kTag, nullptr, &OnAlienPost) && ok;
    ok = SG::WatchName(kRowAlienThrow, kTag, nullptr, &OnAlienPost) && ok;
    if (!ok) UE_LOGE("prank_sync: a watch on alienJump_C was refused -- its show stays the host's alone");
}

bool OnCue(const N::EventCuePayload& p) {
    if (p.cueId != kCueAlienShow && p.cueId != kCueAlienHide) return false;
    N::Session* const s = Running();
    if (!s || s->role() != N::Role::Client || !std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z) ||
        std::fabs(p.x) > N::kMaxCoord || std::fabs(p.y) > N::kMaxCoord || std::fabs(p.z) > N::kMaxCoord)
        return true;
    void* best = nullptr;
    float bestD = kFindCm * kFindCm;
    for (void* a : R::FindObjectsByClass(kAlien)) {
        ue_wrap::FVector at{};
        if (!a || !R::IsLive(a) || R::NameStartsWith(R::NameOf(a), L"Default__") || !E::TryGetActorLocation(a, at)) continue;
        const float dx = at.X - p.x, dy = at.Y - p.y, dz = at.Z - p.z, d = dx * dx + dy * dy + dz * dz;
        if (d < bestD) {
            bestD = d;
            best = a;
        }
    }
    const bool show = p.cueId == kCueAlienShow;
    if (!best) {
        if (g_held.size() >= kHeldMax) g_held.erase(g_held.begin());
        g_held.push_back(Held{show, ue_wrap::FVector{p.x, p.y, p.z}});
        UE_LOGI("prank_sync: the host's jumping alien at (%.0f, %.0f, %.0f) has no copy here yet -- held for its birth",
                p.x, p.y, p.z);
        return true;
    }
    ApplyTo(best, show);
    return true;
}

namespace {
void ApplyTo(void* best, bool show) {
    E::SetActorHiddenInGame(best, !show);
    bool hum = false;
    if (show) {
        const int32_t off = R::FindPropertyOffset(R::ClassOf(best), L"audio");
        void* audio = nullptr;
        if (off >= 0) std::memcpy(&audio, static_cast<const uint8_t*>(best) + off, sizeof(audio));
        ue_wrap::ParamFrame pf(audio && R::IsLive(audio) ? R::FindDispatchFunctionCached(R::ClassOf(audio), L"Activate") : nullptr);
        hum = pf.valid() && pf.Set<bool>(L"bReset", false) && ue_wrap::Call(audio, pf);
    }
    UE_LOGI("prank_sync: the jumping alien %s here, as the host's (hum=%d)", show ? "shows" : "hides", hum ? 1 : 0);
}
}  // namespace

void OnMirrorMaterialized(void* actor) {
    if (!g_held.empty() && actor && R::IsLive(actor) && R::ClassNameOf(actor) == kAlien) TakeHeld(actor);
}

void SendJoin(int slot) {
    N::Session* const s = Running();
    if (!s || s->role() != N::Role::Host || slot < 1 || slot >= static_cast<int>(N::kMaxPeers)) return;
    // [dev] prank_join_off, the drill's join red: the joiner is sent no shown alien.
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::prank_join_off);
    if (off) return;
    int sent = 0;
    for (void* a : R::FindObjectsByClass(kAlien)) {
        ue_wrap::FVector at{};
        if (!a || !R::IsLive(a) || R::NameStartsWith(R::NameOf(a), L"Default__") || Hidden(a) || !E::TryGetActorLocation(a, at))
            continue;
        if (SendCue(*s, false, at, slot)) ++sent;
    }
    if (sent) UE_LOGI("prank_sync: slot %d's world is ready -- %d jumping alien(s) shown to it", slot, sent);
}

void OnDisconnect() {
    g_told.clear();
    g_held.clear();
}

}  // namespace coop::prank_sync

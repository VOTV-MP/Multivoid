// coop/creatures/hound_sync.cpp -- see coop/creatures/hound_sync.h.
//
// 0.9.0n fossilhound_C. ReceiveBeginPlay: SetActorHiddenInGame(true). OnLanded: out when `digout`; else a susDirtHole_C
// spawned at the hit, SetActorHiddenInGame(false), digout = true. addDamage: out when `deth`; else the damage goes to
// `accdmg` and a Delay(0), which a second hit of the frame does not re-arm, takes it from `health` (at or below 0 the
// hound dies) and plays impact_rock_Cue at the hound, volume 1, pitch 1.5, att_default.

#include "coop/creatures/hound_sync.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/mirror_managers.h"  // NpcMirrors
#include "coop/element/npc.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"

#include "ue_wrap/actors/fossilhound.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/world_instances.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace coop::hound_sync {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowAddDamage, "hound_sync", L"fossilhound_C", L"addDamage", Declared);
UE_FACT_FN(kRowLanded, "hound_sync", L"fossilhound_C", L"OnLanded", Declared);
constexpr int kTagAddDamage = 0x48444D47;   // 'HDMG'
constexpr int kTagLanded    = 0x48444C44;   // 'HDLD'
constexpr size_t kOutCap    = 64;           // the dig-outs a client keeps, the oldest dropped
constexpr int kHoundsMax    = 32;           // the hounds a joiner's replay reads

std::atomic<N::Session*> g_session{nullptr};
bool g_watchTried = false;
std::vector<ue_wrap::CachedObjRef> g_digging;   // HOST: hounds whose first landing ran, their word not sent yet
struct Hit {
    void* hound;
    ue_wrap::FVector at;
};
std::vector<Hit> g_hits;                        // HOST: the hounds hit since the last tick
std::vector<EL::ElementId> g_out;               // CLIENT: the hounds the host said dug out
uint32_t g_outsSent = 0, g_hitsSent = 0, g_hidden = 0, g_shown = 0, g_hitsPlayed = 0;

N::Session* Running(N::Role role) {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->running() && s->role() == role ? s : nullptr;
}

// [dev] The drill's red arm: nothing of this lane happens, as before it.
bool Off() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::hound_sync_off);
    return off;
}

// A bool the class declares: 1, 0, or -1 when it does not resolve.
int Flag(void* hound, const wchar_t* name) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!R::FindBoolProperty(R::ClassOf(hound), name, off, mask) || off < 0) return -1;
    return (static_cast<const uint8_t*>(hound)[off] & mask) ? 1 : 0;
}

bool Send(N::Session& s, int slot, uint32_t cue, const ue_wrap::FVector& at) {
    N::EventCuePayload p{};
    p.cueId = cue;
    p.x = at.X;
    p.y = at.Y;
    p.z = at.Z;
    return slot < 0 ? s.SendReliable(N::ReliableKind::EventCue, &p, sizeof(p))
                    : s.SendReliableToSlot(slot, N::ReliableKind::EventCue, &p, sizeof(p));
}

// An element id rides the cue's x: every id is far under the 2^24 a float holds exactly.
ue_wrap::FVector AsPlace(EL::ElementId eid) { return ue_wrap::FVector{static_cast<float>(eid), 0.f, 0.f}; }

// HOST: a landing that will dig the hound out. Its word goes at the tick that finds it shown and with its id.
sg::Verdict OnLandedPre(const sg::Call& c) {
    N::Session* const s = Running(N::Role::Host);
    if (s && s->connected() && c.object && Flag(c.object, L"digout") == 0) g_digging.emplace_back().Set(c.object);
    return sg::Verdict::Run;
}

// HOST: a hit on a live hound, once for each hound a tick, as its Delay(0) plays the sound once a frame.
sg::Verdict OnAddDamagePre(const sg::Call& c) {
    N::Session* const s = Running(N::Role::Host);
    if (!s || !s->connected() || !c.object || Flag(c.object, L"deth") != 0) return sg::Verdict::Run;
    for (const Hit& h : g_hits)
        if (h.hound == c.object) return sg::Verdict::Run;
    ue_wrap::FVector at{};
    if (E::TryGetActorLocation(c.object, at)) g_hits.push_back(Hit{c.object, at});
    return sg::Verdict::Run;
}

void* MirrorOf(EL::ElementId eid) {
    EL::Npc* const el = EL::NpcMirrors().Get(eid);
    void* const actor = el ? el->GetActor() : nullptr;
    return actor && R::IsLive(actor) ? actor : nullptr;
}

void ClientHit(const N::EventCuePayload& p) {
    void* const me = coop::players::Registry::Get().Local();
    const bool played = me && ue_wrap::fossilhound::PlayHitSound(me, ue_wrap::FVector{p.x, p.y, p.z});
    if (played) ++g_hitsPlayed;
    static bool s_said = false;
    if (!played && me && !s_said) {
        s_said = true;
        UE_LOGW("hound_sync: a hound's hit sound did not play here (the sound or its attenuation is not loaded)");
    }
}

void ClientOut(const N::EventCuePayload& p) {
    if (p.x < 0.f || p.x >= 16777216.f || p.x != std::floor(p.x)) return;
    const EL::ElementId eid = static_cast<EL::ElementId>(p.x);
    if (std::find(g_out.begin(), g_out.end(), eid) == g_out.end()) {
        if (g_out.size() >= kOutCap) g_out.erase(g_out.begin());
        g_out.push_back(eid);
    }
    void* const hound = MirrorOf(eid);
    if (!hound || !ue_wrap::fossilhound::IsHound(hound)) {
        UE_LOGI("hound_sync: the host's hound eid=%u dug out before its copy came -- kept for it", static_cast<unsigned>(eid));
        return;
    }
    const bool ok = E::SetActorHiddenInGame(hound, false);
    ++g_shown;
    UE_LOGI("hound_sync: the host's hound eid=%u dug out -- its copy shows (ok=%d)", static_cast<unsigned>(eid), ok ? 1 : 0);
}

}  // namespace

void Install(N::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_watchTried || Off()) return;
    g_watchTried = true;   // a refusal is final for this game build: one attempt, the outcome said once
    const bool landed = sg::WatchName(kRowLanded, kTagLanded, &OnLandedPre, nullptr);
    const bool hit = sg::WatchName(kRowAddDamage, kTagAddDamage, &OnAddDamagePre, nullptr);
    if (landed && hit) UE_LOGI("hound_sync: a fossilhound's landing and its hits are watched");
    else UE_LOGE("hound_sync: a watch on fossilhound_C was refused (OnLanded %d, addDamage %d)", landed ? 1 : 0, hit ? 1 : 0);
}

void Tick() {
    if (g_digging.empty() && g_hits.empty()) return;
    N::Session* const s = Running(N::Role::Host);
    if (!s) {
        g_digging.clear();
        g_hits.clear();
        return;
    }
    for (const Hit& h : g_hits)
        if (Send(*s, -1, kCueHoundHit, h.at)) ++g_hitsSent;
    g_hits.clear();
    for (size_t i = 0; i < g_digging.size();) {
        void* const hound = g_digging[i].Get();
        // Enrolled at the pose tick after its spawn, so its id may come a tick after its landing.
        const EL::ElementId eid = hound ? EL::Registry::Get().EidForActor(hound) : EL::kInvalidId;
        if (hound && (eid == EL::kInvalidId || Flag(hound, L"digout") != 1)) {
            ++i;
            continue;
        }
        if (hound) {
            const bool ok = Send(*s, -1, kCueHoundOut, AsPlace(eid));
            ++g_outsSent;
            UE_LOGI("hound_sync: the host's hound eid=%u dug out -- sent (ok=%d)", static_cast<unsigned>(eid), ok ? 1 : 0);
        }
        g_digging.erase(g_digging.begin() + static_cast<std::ptrdiff_t>(i));
    }
}

void OnMirror(EL::ElementId eid) {
    if (Off() || !Running(N::Role::Client)) return;
    void* const hound = MirrorOf(eid);
    if (!hound) return;
    const bool out = std::find(g_out.begin(), g_out.end(), eid) != g_out.end();
    const bool ok = E::SetActorHiddenInGame(hound, !out);
    ++(out ? g_shown : g_hidden);
    UE_LOGI("hound_sync: the copy of hound eid=%u %s (ok=%d)", static_cast<unsigned>(eid),
            out ? "shows, already out of the ground" : "hides until it digs out", ok ? 1 : 0);
}

bool OnCue(const N::EventCuePayload& p) {
    if (p.cueId != kCueHoundHit && p.cueId != kCueHoundOut) return false;
    if (Off() || !Running(N::Role::Client) || !std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) return true;
    if (p.cueId == kCueHoundHit) ClientHit(p);
    else ClientOut(p);
    return true;
}

void SendJoin(int slot) {
    N::Session* const s = Running(N::Role::Host);
    // [dev] hound_join_off, the join arm's red: the joiner is told of no hound.
    static const bool s_red = coop::config::ResolveFlag(coop::config_registry::rows::hound_join_off);
    if (!s || Off() || s_red) return;
    void* found[kHoundsMax];
    const int n = ue_wrap::world_instances::Find(L"fossilhound_C", found, kHoundsMax);
    int sent = 0;
    for (int i = 0; i < n; ++i) {
        if (!found[i] || !R::IsLive(found[i]) || Flag(found[i], L"digout") != 1) continue;
        const EL::ElementId eid = EL::Registry::Get().EidForActor(found[i]);
        if (eid != EL::kInvalidId && Send(*s, slot, kCueHoundOut, AsPlace(eid))) ++sent;
    }
    if (sent) UE_LOGI("hound_sync: slot %d's world is ready -- %d hound(s) out of the ground sent to it", slot, sent);
}

void OnDisconnect() {
    if (g_outsSent || g_hitsSent || g_hidden || g_shown || g_hitsPlayed)
        UE_LOGI("hound_sync: session end -- dig-outs sent %u, hits sent %u; copies hidden %u, shown %u, hit sounds %u",
                g_outsSent, g_hitsSent, g_hidden, g_shown, g_hitsPlayed);
    g_outsSent = g_hitsSent = g_hidden = g_shown = g_hitsPlayed = 0;
    g_digging.clear();
    g_hits.clear();
    g_out.clear();
    g_session.store(nullptr, std::memory_order_release);
}

uint32_t DevHitsPlayed() { return g_hitsPlayed; }

}  // namespace coop::hound_sync

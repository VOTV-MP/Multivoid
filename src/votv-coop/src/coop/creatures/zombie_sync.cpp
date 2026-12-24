// coop/creatures/zombie_sync.cpp -- see coop/creatures/zombie_sync.h.

#include "coop/creatures/zombie_sync.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/creatures/npc_mirror_brain.h"  // IsMarkedMirror
#include "coop/element/mirror_defer.h"        // a join's hide of a fresh copy, and its reveal
#include "coop/element/mirror_managers.h"     // NpcMirrors
#include "coop/element/npc.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"

#include "ue_wrap/actors/zombie.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace coop::zombie_sync {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace Z  = ue_wrap::zombie;
namespace sg = ue_wrap::script_gate;

// The timeline's own two bodies: its step, every frame of a rise, and its end, which gives the zombie its collision and
// its feet back. No class below overrides either.
UE_FACT_FN(kRowStep, "zombie_sync", L"npc_zombie_C", L"riseTL__UpdateFunc", Declared);
UE_FACT_FN(kRowEnd, "zombie_sync", L"npc_zombie_C", L"riseTL__FinishedFunc", Declared);
constexpr int kTagStep   = 0x5A525354;  // 'ZRST'
constexpr int kTagEnd    = 0x5A52454E;  // 'ZREN'
constexpr size_t kWords  = 1024;        // the words a client keeps
constexpr float kSkinMax = 255.f;

std::atomic<N::Session*> g_session{nullptr};
bool g_watchTried = false;
std::vector<ue_wrap::CachedObjRef> g_rising;   // HOST: the zombies whose timeline runs
struct Word {
    int16_t skin;
    Stage   stage;
    bool    rose;      // this copy's timeline was started for the word
};
std::unordered_map<uint32_t, Word> g_words;    // CLIENT, by element id
uint32_t g_sent = 0, g_dressed = 0, g_buried = 0, g_rose = 0;

N::Session* Running(N::Role role) {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->running() && s->role() == role ? s : nullptr;
}

// [dev] The drill's red arm: nothing of this lane happens, as before it.
bool Off() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::zombie_sync_off);
    return off;
}

// ---- HOST ----

bool IsRising(void* zombie) {
    for (const ue_wrap::CachedObjRef& r : g_rising)
        if (r.Is(zombie)) return true;
    return false;
}

// Buried until the timeline runs, through the random wait after the landing too, when `risen` is already set.
Stage StageOf(void* zombie) {
    if (IsRising(zombie)) return Stage::Rising;
    return Z::IsRisen(zombie) && !Z::IsHidden(zombie) ? Stage::Out : Stage::Buried;
}

void Send(N::Session& s, EL::ElementId eid, void* zombie, int slot) {
    const Stage stage = StageOf(zombie);
    N::EventCuePayload p{};
    p.cueId = kCueZombie;
    p.x = static_cast<float>(eid);   // every id is far under the 2^24 a float holds exactly
    p.y = static_cast<float>(Z::SkinIndex(zombie));
    p.z = static_cast<float>(stage);
    const bool ok = slot < 0 ? s.SendReliable(N::ReliableKind::EventCue, &p, sizeof(p))
                             : s.SendReliableToSlot(slot, N::ReliableKind::EventCue, &p, sizeof(p));
    ++g_sent;
    UE_LOGI("zombie_sync: the host's zombie eid=%u wears skin %d, stage %u -- sent to %s (ok=%d)", static_cast<unsigned>(eid),
            static_cast<int>(p.y), static_cast<unsigned>(stage), slot < 0 ? "every player" : "a joiner", ok ? 1 : 0);
}

// HOST: the first step of a rise says the zombie comes up now.
void OnStepPost(const sg::Call& c) {
    N::Session* const s = Running(N::Role::Host);
    if (!s || !c.object || IsRising(c.object)) return;
    g_rising.erase(std::remove_if(g_rising.begin(), g_rising.end(), [](ue_wrap::CachedObjRef& r) { return !r.Get(); }),
                   g_rising.end());
    g_rising.emplace_back().Set(c.object);
    // With no id yet its spawn is not sent either: the word behind the spawn reads the stage then.
    const EL::ElementId eid = EL::Registry::Get().EidForActor(c.object);
    if (s->connected() && eid != EL::kInvalidId) Send(*s, eid, c.object, -1);
}

// The end of a rise. HOST: the zombie is out. CLIENT: a copy's own end is refused with the rest of its graph, as it would
// make the parked copy fall; the collision that end gives back is given here.
void OnEndPost(const sg::Call& c) {
    if (!c.object) return;
    if (Running(N::Role::Host)) {
        g_rising.erase(std::remove_if(g_rising.begin(), g_rising.end(),
                                      [&c](const ue_wrap::CachedObjRef& r) { return r.Is(c.object); }),
                       g_rising.end());
    } else if (Running(N::Role::Client) && coop::npc_mirror_brain::IsMarkedMirror(c.object)) {
        E::SetActorEnableCollision(c.object, true);
    }
}

// ---- CLIENT ----

void* MirrorOf(EL::ElementId eid) {
    EL::Npc* const el = EL::NpcMirrors().Get(eid);
    void* const actor = el ? el->GetActor() : nullptr;
    return actor && R::IsLive(actor) && Z::IsZombie(actor) ? actor : nullptr;
}

// The host's word on this machine's copy. A copy a join keeps hidden takes its skin now and the rest at its reveal.
void Apply(EL::ElementId eid, Word& w) {
    void* const copy = MirrorOf(eid);
    if (!copy) return;
    if (w.skin >= 0 && Z::SkinIndex(copy) != w.skin) {
        const bool ok = Z::WearSkin(copy, w.skin);
        if (ok) ++g_dressed;
        UE_LOGI("zombie_sync: the copy of zombie eid=%u wears the host's skin %d (ok=%d)", static_cast<unsigned>(eid), w.skin,
                ok ? 1 : 0);
    }
    coop::mirror_defer::HideInfo joining{};
    if (coop::mirror_defer::HideInfoOf(static_cast<uint32_t>(eid), joining)) return;
    if (w.stage == Stage::Buried) {
        E::SetActorHiddenInGame(copy, true);
        E::SetActorEnableCollision(copy, false);
        ++g_buried;
        UE_LOGI("zombie_sync: the copy of zombie eid=%u hides until it rises", static_cast<unsigned>(eid));
        return;
    }
    if (w.stage == Stage::Rising && !w.rose) {
        w.rose = true;
        E::SetActorEnableCollision(copy, false);
        const bool ok = Z::StartRise(copy);
        if (!ok) E::SetActorEnableCollision(copy, true);   // no timeline runs, so no end gives it back
        ++g_rose;
        UE_LOGI("zombie_sync: the copy of zombie eid=%u rises from the ground (ok=%d)", static_cast<unsigned>(eid), ok ? 1 : 0);
    } else if (w.stage == Stage::Out) {
        E::SetActorEnableCollision(copy, true);
    }
    E::SetActorHiddenInGame(copy, false);
}

void OnRevealed(uint32_t eid) {
    const auto it = g_words.find(eid);
    if (it != g_words.end()) Apply(static_cast<EL::ElementId>(eid), it->second);
}

bool Whole(float v, float lo, float hi) { return v >= lo && v <= hi && v == std::floor(v); }   // false for a NaN

}  // namespace

void Install(N::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_watchTried || Off()) return;
    g_watchTried = true;   // a refusal is final for this game build: one attempt, the outcome said once
    const bool step = sg::WatchName(kRowStep, kTagStep, nullptr, &OnStepPost);
    const bool end = sg::WatchName(kRowEnd, kTagEnd, nullptr, &OnEndPost);
    const bool reveal = coop::mirror_defer::OnReveal(&OnRevealed);
    if (step && end && reveal) UE_LOGI("zombie_sync: a zombie's rise is watched");
    else UE_LOGE("zombie_sync: a watch was refused (riseTL's step %d, its end %d, a join's reveal %d)", step ? 1 : 0, end ? 1 : 0,
                 reveal ? 1 : 0);
}

void OnNpcSpawnSent(EL::ElementId eid, void* actor, int slot) {
    N::Session* const s = Running(N::Role::Host);
    if (s && !Off() && actor && Z::IsZombie(actor)) Send(*s, eid, actor, slot);
}

void OnMirrorBound(EL::ElementId eid) {
    const auto it = g_words.find(static_cast<uint32_t>(eid));
    if (it == g_words.end()) return;
    it->second.rose = false;   // a new copy
    Apply(eid, it->second);
}

void OnMirrorEnded(EL::ElementId eid) {
    if (!g_words.empty()) g_words.erase(static_cast<uint32_t>(eid));
}

bool OnCue(const N::EventCuePayload& p) {
    if (p.cueId != kCueZombie) return false;
    if (Off() || !Running(N::Role::Client)) return true;
    if (!Whole(p.x, 1.f, 16777215.f) || !Whole(p.y, -1.f, kSkinMax) || !Whole(p.z, 0.f, 2.f)) return true;
    const uint32_t id = static_cast<uint32_t>(p.x);
    if (g_words.size() >= kWords && !g_words.count(id)) return true;   // a host's words end with its zombies
    Word& w = g_words[id];   // `rose` stays: a word said twice raises a copy once
    w.skin = static_cast<int16_t>(p.y);
    w.stage = static_cast<Stage>(static_cast<uint8_t>(p.z));
    Apply(static_cast<EL::ElementId>(id), w);
    return true;
}

void OnDisconnect() {
    if (g_sent || g_dressed || g_buried || g_rose)
        UE_LOGI("zombie_sync: session end -- words sent %u; copies dressed %u, buried %u, risen %u", g_sent, g_dressed, g_buried,
                g_rose);
    g_sent = g_dressed = g_buried = g_rose = 0;
    g_rising.clear();
    g_words.clear();
    g_session.store(nullptr, std::memory_order_release);
}

}  // namespace coop::zombie_sync

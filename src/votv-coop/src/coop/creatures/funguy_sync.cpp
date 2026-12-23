// coop/creatures/funguy_sync.cpp -- see coop/creatures/funguy_sync.h.
//
// 0.9.0n. npc_funguy_C::OnLanded, once (`landed`), digs a dirthole_C, shows the actor and mints mushroom spawners; `awake`
// sets `awoken`, clears its animation's `inground` and plays the "jump" montage; setVoice plays the sound of `voicemode` on
// `funguyVoice`, and the voice's finish runs it again after up to 5 s.

#include "coop/creatures/funguy_sync.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/element.h"
#include "coop/element/mirror_defer.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"

#include "ue_wrap/actors/funguy.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/facts/function_row.h"

#include <cstddef>
#include <vector>

namespace coop::funguy_sync {
namespace {

namespace N  = coop::net;
namespace EL = coop::element;
namespace FG = ue_wrap::funguy;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowLanded, "funguy_sync", L"npc_funguy_C", L"OnLanded", Declared);
UE_FACT_FN(kRowAwake, "funguy_sync", L"npc_funguy_C", L"awake", Declared);
UE_FACT_FN(kRowVoice, "funguy_sync", L"npc_funguy_C", L"setVoice", Declared);
constexpr int kTagLanded = 0x46554C41;  // 'FULA'
constexpr int kTagAwake  = 0x46554157;  // 'FUAW'
constexpr int kTagVoice  = 0x4655564F;  // 'FUVO'

constexpr uint32_t kLanded = 1, kAwake = 2;
constexpr size_t kMaxHeld = 32;  // the gamemode mints one at a time

N::Session* g_session = nullptr;
bool g_installed = false;
uint32_t g_voicesShown = 0;

// CLIENT: the states whose copy is not bound yet.
struct Held {
    EL::ElementId eid;
    uint32_t state;
};
std::vector<Held> g_held;

bool Is(N::Role role) { return Active() && g_session && g_session->running() && g_session->role() == role; }

EL::ElementId NpcEid(void* funguy) {
    const EL::ElementId eid = EL::Registry::Get().EidForActor(funguy);
    return eid != EL::kInvalidId && EL::LiveActorOfType(eid, EL::ElementType::Npc) == funguy ? eid : EL::kInvalidId;
}

uint32_t StateOf(void* funguy) { return (FG::Landed(funguy) ? kLanded : 0u) | (FG::Awoken(funguy) ? kAwake : 0u); }

// An element id is below kMaxElements, so a float carries it whole.
N::EventCuePayload Cue(uint32_t cue, EL::ElementId eid, uint32_t value) {
    N::EventCuePayload p{};
    p.cueId = cue;
    p.x = static_cast<float>(eid);
    p.y = static_cast<float>(value);
    return p;
}

void Broadcast(void* funguy, uint32_t cue, uint32_t value) {
    if (!g_session->connected()) return;
    const EL::ElementId eid = NpcEid(funguy);
    if (eid == EL::kInvalidId) {
        static bool said = false;
        if (!said) UE_LOGW("funguy_sync: a Duende with no element acted -- the clients are not told (said once)");
        said = true;
        return;
    }
    const N::EventCuePayload p = Cue(cue, eid, value);
    g_session->SendReliable(N::ReliableKind::EventCue, &p, sizeof(p));
    if (cue == kCueState) UE_LOGI("funguy_sync: the host's Duende eid=%u is in state %u -- sent", eid, value);
}

// HOST: before each body, so the state sent is the one the body is about to write.
sg::Verdict OnPre(const sg::Call& c) {
    if (!c.object || !Is(N::Role::Host)) return sg::Verdict::Run;
    if (c.tag == kTagLanded) {
        if (!FG::Landed(c.object)) Broadcast(c.object, kCueState, StateOf(c.object) | kLanded);
    } else if (c.tag == kTagAwake) {
        Broadcast(c.object, kCueState, StateOf(c.object) | kAwake);
    } else if (c.tag == kTagVoice) {
        const int mode = FG::VoiceMode(c.object);
        if (mode >= 0 && mode < FG::kVoiceModes) Broadcast(c.object, kCueVoice, static_cast<uint32_t>(mode));
    }
    return sg::Verdict::Run;
}

void Show(void* funguy, EL::ElementId eid, uint32_t state) {
    // A copy hidden for the join's cover is shown by that lane's own reveal.
    coop::mirror_defer::HideInfo hide{};
    if ((state & kLanded) && !coop::mirror_defer::HideInfoOf(eid, hide)) ue_wrap::engine::SetActorHiddenInGame(funguy, false);
    const bool up = !(state & kAwake) || FG::LeaveGround(funguy);
    UE_LOGI("funguy_sync: the Duende eid=%u here takes the host's state %u%s", eid, state, up ? "" : " -- its animation did not");
}

// A whole number from 0 to `max` off the wire; false for anything else, a NaN too.
bool Whole(float v, uint32_t max, uint32_t& out) {
    if (!(v >= 0.f && v <= static_cast<float>(max))) return false;
    out = static_cast<uint32_t>(v);
    return static_cast<float>(out) == v;
}

void OnWorldChange() noexcept { g_held.clear(); }

}  // namespace

bool Active() {
    static const bool off = coop::config::ResolveFlag(::coop::config_registry::rows::funguy_sync_off);
    return !off;
}

void Install(N::Session* session) {
    g_session = session;
    if (g_installed || !Active()) return;
    g_installed = true;
    ue_wrap::world_identity::AddWorldChangeListener(&OnWorldChange);
    const bool landed = sg::WatchName(kRowLanded, kTagLanded, &OnPre, nullptr);
    const bool awake = sg::WatchName(kRowAwake, kTagAwake, &OnPre, nullptr);
    const bool voice = sg::WatchName(kRowVoice, kTagVoice, &OnPre, nullptr);
    if (!landed || !awake || !voice)
        UE_LOGE("funguy_sync: a watch did not register (landed=%d awake=%d voice=%d) -- the clients miss that act",
                landed ? 1 : 0, awake ? 1 : 0, voice ? 1 : 0);
}

bool OnCue(const N::EventCuePayload& p) {
    if (p.cueId != kCueState && p.cueId != kCueVoice) return false;
    if (!Is(N::Role::Client)) return true;
    const bool isState = p.cueId == kCueState;
    uint32_t eid = 0, value = 0;
    if (!Whole(p.x, EL::kHostRangeSize - 1, eid) || !Whole(p.y, isState ? kLanded | kAwake : FG::kVoiceModes - 1, value)) {
        UE_LOGW("funguy_sync: a malformed cue %u dropped", p.cueId);
        return true;
    }
    void* const copy = EL::LiveActorOfType(eid, EL::ElementType::Npc);
    if (copy && !FG::Is(copy)) return true;
    if (!isState) {
        if (copy && FG::PlayVoice(copy, static_cast<int>(value))) ++g_voicesShown;   // a voice missed is not owed
        return true;
    }
    if (copy) {
        Show(copy, eid, value);
        return true;
    }
    for (Held& h : g_held)
        if (h.eid == eid) {
            h.state = value;
            return true;
        }
    if (g_held.size() < kMaxHeld) g_held.push_back({eid, value});
    return true;
}

void OnMirrorReady(void* funguy) {
    const EL::ElementId eid = NpcEid(funguy);
    for (size_t i = 0; i < g_held.size(); ++i) {
        if (g_held[i].eid != eid) continue;
        const uint32_t state = g_held[i].state;
        g_held.erase(g_held.begin() + static_cast<std::ptrdiff_t>(i));
        Show(funguy, eid, state);
        return;
    }
}

void SendJoin(int slot) {
    if (!Is(N::Role::Host)) return;
    std::vector<EL::Registry::ActorIdPair> npcs;
    EL::Registry::Get().SnapshotActorsByType(EL::ElementType::Npc, npcs);
    for (const auto& n : npcs) {
        if (EL::LiveActorOfType(n.id, EL::ElementType::Npc) != n.actor || !FG::Is(n.actor)) continue;
        const uint32_t state = StateOf(n.actor);
        if (!state) continue;   // still falling: its landing is told as it comes
        const N::EventCuePayload p = Cue(kCueState, n.id, state);
        g_session->SendReliableToSlot(slot, N::ReliableKind::EventCue, &p, sizeof(p));
        UE_LOGI("funguy_sync: slot %d's world is ready -- the Duende eid=%u's state %u sent to it", slot, n.id, state);
    }
}

void OnDisconnect() { g_held.clear(); }

uint32_t DevVoicesShown() { return g_voicesShown; }

}  // namespace coop::funguy_sync

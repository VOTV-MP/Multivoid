// coop/props/hacksaw_cut.cpp -- see coop/props/hacksaw_cut.h.

#include "coop/props/hacksaw_cut.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/notice/hint_feed.h"
#include "coop/props/container_break.h"
#include "coop/props/prop_drive_stream.h"
#include "coop/world/spawn_authority.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_physics.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <cstdint>
#include <string>

namespace coop::props::hacksaw_cut {
namespace {

namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;

// The saw's own tick and the end of its cut, both script bodies of prop_hacksaw_C.
UE_FACT_FN(kRowTick, "hacksaw_cut", L"prop_hacksaw_C", L"ReceiveTick", Declared);
UE_FACT_FN(kRowComplete, "hacksaw_cut", L"prop_hacksaw_C", L"completeSaw", Declared);
UE_FACT_FN(kRowUse, "hacksaw_cut", L"prop_hacksaw_C", L"playerHandUse_LMB", Declared);
constexpr int kTagTick     = 0x4853544B;   // 'HSTK'
constexpr int kTagComplete = 0x48534344;   // 'HSCD'
constexpr int kTagUse      = 0x48535553;   // 'HSUS'
constexpr const char* kHintText = "Cannot saw this prop!";   // the Blueprint's own text for a prop it will not take

// The one cut this client's saw has asked about: its prop's Key, and the saw (a slot and serial, never a bare pointer).
struct Cut {
    bool active = false;
    std::wstring propKey;
    ue_wrap::CachedObjRef saw;
};
Cut g_cut;
std::atomic<coop::net::Session*> g_session{nullptr};
ue_wrap::CachedObjRef g_goneSaw;   // the saw whose dead target was already said
uint32_t g_goneCancels = 0;
R::InstanceOffset g_sawingPropOff{L"sawingProp"};
uint32_t g_world = 0;
uint32_t g_asked = 0, g_done = 0, g_refused = 0, g_strayAnswers = 0;
uint32_t g_tickCalls = 0, g_tickCancels = 0;

std::wstring KeyOf(void* a) {
    std::wstring key = ue_wrap::prop::GetInteractableKeyString(a);
    if (key.empty() || key == L"None" || key.size() >= sizeof(coop::net::WireKey::data)) return {};
    return key;
}

bool OnActiveClient() { return coop::spawn_authority::IsActiveClientSession(); }

// A world another player is in: on a client the host's, on a host one with a guest. A host alone is the single-player game.
bool SharedSession() {
    coop::net::Session* s = g_session.load(std::memory_order_acquire);
    return s && s->connected();
}

// The game's own answer for a cut it will not make: its hint, then the saw's own end of the cut, which clears its tick,
// its target, its timer, its bar and its widget, so the saw rests and nothing asks again.
void AnswerRefusal(void* saw) {
    coop::hint_feed::Say(kHintText, coop::hint_feed::Kind::Refusal);
    ue_wrap::component_calls::CallParamlessNamed(saw, L"completeSaw");
}

float ReadFloat(const uint8_t* at) { return *reinterpret_cast<const float*>(at); }

// The three watches stand together: a Declared row is judged when its class loads and can turn dead after Install, and a
// cancel with no POST left to end its latch would hold the saw for good, so the cancels read this at each tick they would make.
bool AllWatchesLive();

// The saw's tick, on a client, before its body. The sum is the Blueprint's own (offsets 4102-4185: DeltaSeconds divided by
// `time`, added to `complete`, compared with 1, each step in float32), so a tick this reads as completing is one the body
// would complete; the drill's host-born spill and its client-born count say when it is not.
sg::Verdict TickVerdict(const sg::Call& c) {
    if (!c.object || !c.locals) return sg::Verdict::Run;
    static R::InstanceOffset s_complete{L"complete"}, s_time{L"time"};
    static R::ParamOffset s_dt{L"DeltaSeconds"};
    const int32_t oProp = g_sawingPropOff.Of(c.object), oComplete = s_complete.Of(c.object), oTime = s_time.Of(c.object),
                  oDt = s_dt.Of(c.function);
    if (oProp < 0 || oComplete < 0 || oTime < 0 || oDt < 0) return sg::Verdict::Run;
    const uint8_t* self = static_cast<const uint8_t*>(c.object);
    void* prop = *reinterpret_cast<void* const*>(self + oProp);
    // The target is gone: another player's cut or sale ended it. The body checks nothing, and its completing tick would
    // spawn the scraps of a thing that is not there, so the tick stays cancelled on every peer of a shared world, asked or
    // not, until the saw ends the cut (its own timer, the host's answer or the trigger's release).
    if (!prop || !R::IsLive(prop)) {
        // The drill's red: only the cut this client has asked about is held.
        static const bool s_goneOff = coop::config::ResolveFlag(coop::config_registry::rows::hacksaw_gone_off);
        if (s_goneOff)
            return g_cut.active && g_cut.saw.Is(c.object) && AllWatchesLive() ? sg::Verdict::Cancel : sg::Verdict::Run;
        if (!SharedSession()) return sg::Verdict::Run;
        if (!g_goneSaw.Is(c.object)) {
            g_goneSaw.Set(c.object);
            ++g_goneCancels;
            UE_LOGI("hacksaw_cut: the saw's target is gone before its cut completed -- the tick is cancelled (#%u)", g_goneCancels);
        }
        return sg::Verdict::Cancel;
    }
    if (!OnActiveClient()) return sg::Verdict::Run;
    // The drill's red: the cut runs on this copy and asks the host nothing.
    static const bool s_off = coop::config::ResolveFlag(coop::config_registry::rows::hacksaw_request_off);
    if (s_off) return sg::Verdict::Run;
    const bool latched = g_cut.active && g_cut.saw.Is(c.object);
    const float time = ReadFloat(self + oTime);
    if (!(time > 0.f)) return sg::Verdict::Run;
    const float add = ReadFloat(c.locals + oDt) / time;
    const float sum = ReadFloat(self + oComplete) + add;
    if (!(sum >= 1.f) || !AllWatchesLive()) return sg::Verdict::Run;
    // An unkeyed prop is not shared state (no peer holds a copy to agree with): its cut stays this copy's.
    const std::wstring propKey = KeyOf(prop);
    if (propKey.empty()) return sg::Verdict::Run;
    // Every completing tick of an asked cut is cancelled: the host makes it.
    if (latched && g_cut.propKey == propKey) return sg::Verdict::Cancel;
    g_cut = Cut{};   // the latch of an earlier cut whose saw is gone
    const coop::element::ElementId eid = coop::element::Registry::Get().EidForActor(prop);
    if (!coop::props::container_break::RequestSaw(propKey, eid == coop::element::kInvalidId ? 0u : static_cast<uint32_t>(eid))) {
        UE_LOGW("hacksaw_cut: this client's queue of requests is full -- the cut of '%ls' is answered here as a refusal",
                propKey.c_str());
        AnswerRefusal(c.object);
        return sg::Verdict::Cancel;
    }
    g_cut.active = true;
    g_cut.propKey = propKey;
    g_cut.saw.Set(c.object);
    ++g_asked;
    UE_LOGI("hacksaw_cut: this player's saw would complete its cut of '%ls' -- the tick is cancelled and the host asked to "
            "make it (#%u)", propKey.c_str(), g_asked);
    return sg::Verdict::Cancel;
}

// The saw's tick, counted: how many times the gate called the PRE on a client and how many of them it cancelled, which
// the drill reads to tell a tick that never runs from one this PRE holds back.
sg::Verdict OnTickPre(const sg::Call& c) {
    if (c.object && OnActiveClient()) ++g_tickCalls;
    const sg::Verdict v = TickVerdict(c);
    if (v == sg::Verdict::Cancel && OnActiveClient()) ++g_tickCancels;
    return v;
}

// The saw's start of a cut. playerHandUse_LMB is one ubergraph call (ubergraph entry 4853) that runs the
// start gates and the start itself without a latent step: the player's hit actor and its safeAsProp, the
// StaticMesh's IsSimulatingPhysics, propData.heavy, processMat, isNotSawable, then
// SetActorTickEnabled(true) and the start at the label after them (the timer, the volume, `time`, the widget).
//
// A prop that moves on the host is positioned on a client by the host's stream, its physics off meanwhile, so the game's own
// gate would call it static for as long as it moves: a second after a fall, or for good for one that never comes to rest. The
// host's saw starts on the same moving prop. So for this one call the PRE sets the body of a copy that stream has parked
// simulating, and the POST sets it back whatever the gates answered; a POST the gate skipped is caught by Tick, which sees the
// use body is no longer running. No physics step runs in between. A copy at rest simulates and needs none of this; one with
// its physics off for a reason of its own (static, frozen, asleep) is refused as the game refuses it.
struct Flip {
    bool active = false;
    void* fn = nullptr;   // the use function, whose body running is what the flip lasts for
    std::wstring key;
    ue_wrap::CachedObjRef saw, comp, actor;
};
Flip g_flip;
uint32_t g_flipped = 0, g_restored = 0;

void RestoreFlip(const char* why) {
    if (!g_flip.active) return;
    void* comp = g_flip.comp.Get();
    // A copy that is attached now (the game glued it while the body ran) is the game's to leave: the flip is only undone on a
    // body that stands free, as it was found.
    void* parent = nullptr;
    void* actor = g_flip.actor.Get();
    const bool attached = actor && ue_wrap::engine::GetAttachParentActor(actor, parent) && parent;
    const bool ok = comp && !attached && ue_wrap::engine::SetComponentSimulatePhysics(comp, false);
    ++g_restored;
    UE_LOGI("hacksaw_cut: the copy of '%ls' the saw's start set simulating is set back to not simulating (%s; restored=%d%s, "
            "#%u)", g_flip.key.c_str(), why, ok ? 1 : 0, attached ? ", left: it is attached now" : "", g_restored);
    g_flip = Flip{};
}

sg::Verdict OnUsePre(const sg::Call& c) {
    if (!c.object || !c.locals || !OnActiveClient()) return sg::Verdict::Run;
    if (g_flip.active) RestoreFlip("an earlier use left no POST");
    static R::ParamOffset s_player{L"player"};
    const int32_t oPlayer = s_player.Of(c.function);
    if (oPlayer < 0) return sg::Verdict::Run;
    void* player = *reinterpret_cast<void* const*>(c.locals + oPlayer);
    void* hit = player ? ue_wrap::engine::ReadMainPlayerHitActor(player) : nullptr;
    if (!hit || !R::IsLive(hit)) return sg::Verdict::Run;
    const coop::element::ElementId eid = coop::element::Registry::Get().EidForActor(hit);
    const coop::element::Element* el = coop::element::Registry::Get().Get(eid);
    if (!el || !el->IsMirror() || el->GetType() != coop::element::ElementType::Prop) return sg::Verdict::Run;
    if (!coop::prop_drive_stream::IsParked(hit)) return sg::Verdict::Run;
    static const bool s_movingOff = coop::config::ResolveFlag(coop::config_registry::rows::hacksaw_moving_off);
    if (s_movingOff) return sg::Verdict::Run;   // the drill's red
    void* mesh = ue_wrap::prop::GetStaticMesh(hit);
    if (!mesh || ue_wrap::engine::IsComponentSimulatingPhysics(mesh)) return sg::Verdict::Run;
    // A mirror attached to another actor (glued in a bin, held) would be detached by a simulating body: the gate refuses it as
    // it would the game's own, with nothing flipped.
    void* parent = nullptr;
    if (ue_wrap::engine::GetAttachParentActor(hit, parent) && parent) return sg::Verdict::Run;
    if (!ue_wrap::engine::SetComponentSimulatePhysics(mesh, true)) return sg::Verdict::Run;
    g_flip.active = true;
    g_flip.fn = c.function;
    g_flip.key = KeyOf(hit);
    g_flip.saw.Set(c.object);
    g_flip.comp.Set(mesh);
    g_flip.actor.Set(hit);
    ++g_flipped;
    UE_LOGI("hacksaw_cut: the saw's start meets the copy of '%ls' (%ls, eid %u) while the host's stream moves it -- set "
            "simulating for this call so the game's own gate judges it as on its own prop (#%u)", g_flip.key.c_str(),
            R::ClassNameOf(hit).c_str(), static_cast<unsigned>(eid), g_flipped);
    return sg::Verdict::Run;
}

void OnUsePost(const sg::Call& c) {
    if (!g_flip.active || !g_flip.saw.Is(c.object)) return;
    RestoreFlip("the saw's use ended");
}

// The end of the saw's cut, by its timer or the trigger's release before the host's answer, or ours on that answer.
void OnCompletePost(const sg::Call& c) {
    if (g_goneSaw.Is(c.object)) g_goneSaw = ue_wrap::CachedObjRef{};
    if (!g_cut.active || !g_cut.saw.Is(c.object)) return;
    UE_LOGI("hacksaw_cut: the saw ended its cut of '%ls' before the host's answer", g_cut.propKey.c_str());
    g_cut = Cut{};
}

struct Watch {
    const ue_wrap::facts::Function* row;
    int tag;
    sg::PreFn pre;
    sg::PostFn post;
    bool registered;
};
Watch g_watches[] = {
    {&kRowTick, kTagTick, &OnTickPre, nullptr, false},
    {&kRowComplete, kTagComplete, nullptr, &OnCompletePost, false},
    {&kRowUse, kTagUse, &OnUsePre, &OnUsePost, false},
};
bool g_settled = false;   // the watches were asked: once

bool AllWatchesLive() {
    for (const Watch& w : g_watches)
        if (!sg::NameWatchLive(*w.row, w.tag)) return false;
    return true;
}

}  // namespace

// The saw's three watches stand together or not at all: a PRE that cancels the tick with no POST to end its latch, or a latch
// with no flip to let the saw start, would hold the saw back for good. So a give-up retires every watch that did register,
// and the saw runs wholly native, as the warning says.
namespace {
void DisarmAll() {
    for (Watch& w : g_watches) {
        if (w.registered) sg::UnwatchName(*w.row, w.tag, w.pre, w.post);
        w.registered = false;
    }
}
}  // namespace

// The watches are armed on a client session and on a host's with a guest: solo play never runs them, and a host alone runs
// the saw's own body.
void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_settled || !(OnActiveClient() || SharedSession())) return;
    g_settled = true;
    // A refusal is final for this game build: one attempt per watch. The three stand together or not at all.
    bool all = true;
    for (Watch& w : g_watches) {
        w.registered = sg::WatchName(*w.row, w.tag, w.pre, w.post);
        all = all && w.registered;
    }
    if (!all) {
        DisarmAll();
        UE_LOGW("hacksaw_cut: the gate took no watch on the saw -- its cut runs on this peer unasked");
        return;
    }
    UE_LOGI("hacksaw_cut: the saw's ReceiveTick, completeSaw and playerHandUse_LMB are registered");
}

void OnDone(const std::wstring& propKey) {
    if (!g_cut.active || g_cut.propKey != propKey) {
        ++g_strayAnswers;
        UE_LOGI("hacksaw_cut: the host made the cut of '%ls', which the saw here had already ended", propKey.c_str());
        return;
    }
    ++g_done;
    void* saw = g_cut.saw.Get();
    g_cut = Cut{};   // first: the saw's own end of the cut runs the POST that reads the latch
    UE_LOGI("hacksaw_cut: the host made the cut of '%ls' -- the saw ends it (#%u)", propKey.c_str(), g_done);
    if (saw) ue_wrap::component_calls::CallParamlessNamed(saw, L"completeSaw");
}

void OnRefused(const std::wstring& propKey) {
    if (!g_cut.active || g_cut.propKey != propKey) {
        ++g_strayAnswers;
        UE_LOGW("hacksaw_cut: the host refused the cut of '%ls', which no saw here waits for", propKey.c_str());
        return;
    }
    ++g_refused;
    void* saw = g_cut.saw.Get();
    g_cut = Cut{};
    if (saw) AnswerRefusal(saw);
}

uint32_t GoneTargetCancels() { return g_goneCancels; }
uint32_t TickCalls() { return g_tickCalls; }
uint32_t TickCancels() { return g_tickCancels; }

void Tick() {
    // The saw's use ended and its POST did not come (a fault the gate absorbed, a cancel by another watch): the body is not
    // running, so the copy the PRE set simulating goes back now.
    if (g_flip.active && !sg::IsBodyActive(g_flip.fn)) RestoreFlip("the saw's use ended without its POST");
    const uint32_t world = ue_wrap::world_identity::Generation();
    if (world == g_world) return;
    g_world = world;
    RestoreFlip("the world changed");
    g_cut = Cut{};
}

void OnDisconnect() {
    RestoreFlip("the session ended");
    if (g_asked || g_done || g_refused || g_strayAnswers)
        UE_LOGI("hacksaw_cut: session end -- asked=%u done=%u refused=%u, stray answers=%u", g_asked, g_done, g_refused,
                g_strayAnswers);
    g_asked = g_done = g_refused = g_strayAnswers = 0;
    g_tickCalls = g_tickCancels = g_flipped = g_restored = 0;
    g_goneCancels = 0;
    g_goneSaw = ue_wrap::CachedObjRef{};
    g_cut = Cut{};
    g_world = 0;
}

}  // namespace coop::props::hacksaw_cut

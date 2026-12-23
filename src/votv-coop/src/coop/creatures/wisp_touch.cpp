// coop/creatures/wisp_touch.cpp -- see coop/creatures/wisp_touch.h.

#include "coop/creatures/wisp_touch.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/creatures/npc_mirror_brain.h"
#include "coop/creatures/wisp_attack_sync.h"  // HoldsSlot: a guest a killer wisp holds
#include "coop/element/death_seam.h"
#include "coop/element/registry.h"
#include "coop/interactables/atv_passenger.h"  // Leave: a wisp that moves its victim stands a rider up first
#include "coop/interactables/atv_sync.h"       // ActorSeatedBy: a driving guest
#include "coop/net/net_clock.h"
#include "coop/net/session.h"
#include "coop/player/level_visit.h"  // the QuitGame hook's listener
#include "coop/player/players_registry.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"

#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/actors/wisp.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine_pawn.h"  // DestroyActor
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/daynightcycle.h"
#include "ue_wrap/world/profile.h"

#include <array>
#include <atomic>
#include <string>

namespace coop::wisp_touch {
namespace {

namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;
namespace GT = ue_wrap::game_thread;
namespace OI = ue_wrap::object_index;
namespace PL = coop::players;
namespace EL = coop::element;
namespace NB = coop::npc_mirror_brain;

// The contact sphere's overlap stub of each wisp. The white, black and green wisps kept the red wisp's component
// name, the orange and purple ones the purple's.
UE_FACT_FN(kRowTouchW, "creatures.wisp_touch", L"wisp_w_C",
           L"BndEvt__wisp_red_Sphere_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowTouchBl, "creatures.wisp_touch", L"wisp_bl_C",
           L"BndEvt__wisp_red_Sphere_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowTouchO, "creatures.wisp_touch", L"wisp_o_C",
           L"BndEvt__wisp_p_Sphere1_K2Node_ComponentBoundEvent_3_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowTouchP, "creatures.wisp_touch", L"wisp_p_C",
           L"BndEvt__wisp_p_Sphere1_K2Node_ComponentBoundEvent_3_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowTouchG, "creatures.wisp_touch", L"wisp_g_C",
           L"BndEvt__wisp_red_Sphere_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowRewind, "creatures.wisp_touch", L"daynightCycle_C", L"rewind", Declared);
UE_FACT_FN(kRowSave, "creatures.wisp_touch", L"mainGamemode_C", L"save", Declared);

// How the guest's machine sees that a white or black wisp's scene has begun: the white wisp sets its own `consume`,
// the black one calls the gamemode's save.
enum class Begins : uint8_t { None, Consume, Save };

struct TouchRow {
    const wchar_t* cls;
    const ue_wrap::facts::Function* stub;
    int32_t touchEntry;     // the stub's entry into the class's event graph
    int32_t sceneEndEntry;  // the refused entry at which the game would quit, after its save; 0: spent by the touch
    Begins  begins;         // None: the wisp is spent by a served touch
    bool    movesVictim;    // the victim leaves a seat first
    bool    mirrorsScreen;  // the touch writes mirrorMode into the victim's settings
    bool    rewinds;        // the touch turns the world clock back, which is the host's
    bool    onFootOnly;     // the touch asks for the victim's own pawn, which a driver is not
};
constexpr size_t kRows = 5;
const TouchRow kTouch[kRows] = {
    {L"wisp_w_C", &kRowTouchW, 5259, 7309, Begins::Consume, false, false, false, false},
    {L"wisp_bl_C", &kRowTouchBl, 2890, 938, Begins::Save, false, false, false, true},
    {L"wisp_o_C", &kRowTouchO, 3433, 0, Begins::None, true, true, false, false},
    {L"wisp_p_C", &kRowTouchP, 3433, 0, Begins::None, false, false, true, false},
    {L"wisp_g_C", &kRowTouchG, 3021, 0, Begins::None, true, false, false, false},
};
constexpr int kTagStub = 0x57540100;   // 'WT' and the row
constexpr int kTagRewind = 0x57540200;
constexpr int kTagSave = 0x57540300;

// HOST: a sent white or black touch per guest slot, and the wisps a touch has spent but not yet destroyed (a second
// overlap of the same frame still finds them alive). A record ends with its wisp, with the guest's word that no scene
// began, or with the guest's leave, which takes the wisp only when the scene had begun.
struct Pending {
    ue_wrap::CachedObjRef wisp;
    uint32_t eid = 0;
    bool     begun = false;  // the guest said its scene began
};
Pending g_pending[PL::kMaxPeers];
constexpr size_t kSpent = 8;
std::array<ue_wrap::CachedObjRef, kSpent> g_spent;
size_t g_spentNext = 0;

// GUEST: the copy whose touch is running, and the scene of a white or black wisp once it is seen to have begun.
void* g_replaying = nullptr;
bool  g_replaySaved = false;
struct Scene {
    bool                  on = false;
    bool                  leaving = false;  // the leave is posted
    ue_wrap::CachedObjRef copy;
    int32_t               index = -1;  // the copy's slot and serial, what its end is told by
    int32_t               serial = 0;
    int32_t               endEntry = 0;
    uint32_t              eid = 0;  // the wisp's, for the word that takes "began" back
};
Scene g_scene;

std::atomic<coop::net::Session*> g_session{nullptr};
Counters g_counts;  // [dev] what Read() answers; no session's end clears it
bool g_said[static_cast<size_t>(Why::Count)] = {};

const char* WhyText(Why why) {
    switch (why) {
    case Why::NotReady:    return "the guest's world is not ready";
    case Why::NotAlive:    return "the guest is not alive";
    case Why::SceneOn:     return "a white or black wisp already has the guest";
    case Why::Taken:       return "the wisp is spent or already has a guest";
    case Why::KillerWisp:  return "a killer wisp holds the guest";
    case Why::Driving:     return "the guest is driving";
    case Why::NoElement:   return "the wisp has no element id";
    case Why::SendFailed:  return "the send failed";
    case Why::NoCopy:      return "no live copy of a touching wisp has that id";
    case Why::OwnNotAlive: return "this player is not alive";
    case Why::OwnSceneOn:  return "a white or black wisp already has this player";
    case Why::NoStub:      return "the copy's touch could not be called";
    case Why::Count:       break;
    }
    return "?";
}

void Refuse(Why why) {
    const size_t i = static_cast<size_t>(why);
    ++g_counts.refused[i];
    if (g_said[i]) return;
    g_said[i] = true;
    UE_LOGI("wisp_touch: a touch was not passed on: %s (said once per reason)", WhyText(why));
}

// ---- the host ----

bool SceneStands(const Pending& p) {
    return p.wisp.Get() != nullptr;
}

bool Taken(void* wisp) {
    for (const Pending& p : g_pending)
        if (SceneStands(p) && p.wisp.Get() == wisp) return true;
    for (const ue_wrap::CachedObjRef& spent : g_spent)
        if (spent.Get() == wisp) return true;
    return false;
}

// The wisp goes, after the word that told its guest: the lane keeps the guest's copy alive until it has run the
// touch. The destroy is heard by the NPC lane, which takes every mirror with it. The purple wisp's clock first.
void PostDespawn(coop::net::Session& s, void* wisp, bool rewind) {
    ue_wrap::CachedObjRef ref;
    ref.Set(wisp);
    coop::net::Session* const session = &s;
    const uint64_t stops = s.StopCount();
    GT::Post([session, stops, ref, rewind] {
        if (!session->running() || session->StopCount() != stops) return;
        if (rewind && !ue_wrap::daynightcycle::Rewind())
            UE_LOGW("wisp_touch: the day cycle's rewind did not run -- the purple wisp turned no clock back");
        if (void* const actor = ref.Get()) ue_wrap::engine::DestroyActor(actor);
    });
}

void Serve(coop::net::Session& s, const TouchRow& row, void* wisp, void* puppet) {
    PL::Registry& reg = PL::Registry::Get();
    const uint8_t slot = reg.PeerIdOfBody(puppet);
    if (slot == 0 || slot >= PL::kMaxPeers || !s.IsSlotWorldReady(slot)) return Refuse(Why::NotReady);
    if (reg.LifeOf(slot) != PL::PuppetLife::Alive) return Refuse(Why::NotAlive);
    Pending& pending = g_pending[slot];
    if (SceneStands(pending)) return Refuse(Why::SceneOn);
    if (Taken(wisp)) return Refuse(Why::Taken);
    if (coop::wisp_attack_sync::HoldsSlot(slot)) return Refuse(Why::KillerWisp);
    if (row.onFootOnly && coop::atv_sync::ActorSeatedBy(slot)) return Refuse(Why::Driving);
    const EL::ElementId eid = EL::Registry::Get().EidForActor(wisp);
    if (eid == EL::kInvalidId) return Refuse(Why::NoElement);
    coop::net::WispTouchPayload payload{};
    payload.wispEid = static_cast<uint32_t>(eid);
    static const bool s_noOrder = coop::config::ResolveEnum(coop::config_registry::rows::wisp_red) == "no_order";
    if (!s_noOrder && !s.SendReliableToSlot(slot, coop::net::ReliableKind::WispTouch, &payload, sizeof(payload)))
        return Refuse(Why::SendFailed);
    ++g_counts.served;
    UE_LOGI("wisp_touch: slot %u is touched by a %ls (eid %u)", static_cast<unsigned>(slot), row.cls, payload.wispEid);
    if (row.begins == Begins::None) {
        g_spent[g_spentNext].Set(wisp);
        g_spentNext = (g_spentNext + 1) % kSpent;
        PostDespawn(s, wisp, row.rewinds);
    } else {
        pending = Pending{};
        pending.wisp.Set(wisp);
        pending.eid = payload.wispEid;
    }
}

// The stub before its body, on any role. A puppet's touch never runs here: the body acts on the player and the game
// of this machine, and the white and black wisps' ends in QuitGame. The host then serves the guest.
sg::Verdict OnStubPre(const sg::Call& call) {
    const size_t i = static_cast<size_t>(call.tag - kTagStub);
    if (i >= kRows) return sg::Verdict::Run;
    static R::ParamOffset sOther[kRows] = {R::ParamOffset{L"OtherActor"}, R::ParamOffset{L"OtherActor"},
                                           R::ParamOffset{L"OtherActor"}, R::ParamOffset{L"OtherActor"},
                                           R::ParamOffset{L"OtherActor"}};
    coop::net::Session* const s = g_session.load(std::memory_order_acquire);
    const int32_t off = sOther[i].Of(call.function);
    if (off < 0 || !call.locals) {
        static bool s_said = false;
        if (!s_said) {
            s_said = true;
            UE_LOGE("wisp_touch: %ls's touch names no OtherActor -- refused while a guest is connected",
                    kTouch[i].cls);
        }
        return s && s->connected() ? sg::Verdict::Cancel : sg::Verdict::Run;
    }
    void* const other = *reinterpret_cast<void* const*>(call.locals + off);
    if (!other || !PL::Registry::Get().IsPuppetBody(other)) return sg::Verdict::Run;
    if (s && s->running() && s->role() == coop::net::Role::Host) Serve(*s, kTouch[i], call.object, other);
    return sg::Verdict::Cancel;
}

// A guest that left in the scene takes the wisp with it: joining again, it does not meet it at the same spot. One that
// left before it said the scene began leaves the wisp where it is.
void OnSlotDeparted(int slot, const std::string&) {
    if (slot < 0 || slot >= PL::kMaxPeers) return;
    Pending& pending = g_pending[slot];
    void* const wisp = pending.begun ? pending.wisp.Get() : nullptr;
    pending = Pending{};
    static const bool s_noSpend = coop::config::ResolveEnum(coop::config_registry::rows::wisp_red) == "no_spend";
    if (s_noSpend) return;  // the red arm: the wisp stays
    coop::net::Session* const s = g_session.load(std::memory_order_acquire);
    if (wisp && s) PostDespawn(*s, wisp, /*rewind=*/false);
}

// The quit hook offers each QuitGame's caller. A white or black wisp that would end the host's game ends the session
// first, so the guests read why.
void OnQuit(void* caller) {
    coop::net::Session* const s = g_session.load(std::memory_order_acquire);
    if (!caller || !s || !s->running() || s->role() != coop::net::Role::Host) return;
    void* const cls = R::ClassOf(caller);
    for (const TouchRow& row : kTouch) {
        if (row.begins == Begins::None || OI::ClassByName(row.cls) != cls) continue;
        UE_LOGW("wisp_touch: a %ls ends this game -- the session ends first", row.cls);
        s->Stop(coop::net::EndReason::HostWispQuit);
        return;
    }
}

// ---- the guest ----

// The guest's word on a white or black wisp's touch: whether a scene began, or that a begun one is off.
void Answer(coop::net::Session& s, uint32_t wispEid, bool begun) {
    coop::net::WispTouchAnswerPayload payload{};
    payload.wispEid = wispEid;
    payload.begun = begun ? 1 : 0;
    if (!s.SendReliable(coop::net::ReliableKind::WispTouchAnswer, &payload, sizeof(payload)))
        UE_LOGW("wisp_touch: the answer to a touch could not be sent (eid %u, begun %d)", wispEid, begun ? 1 : 0);
}

// A scene that will not end in the leave: its world is gone, and its copy with it. The host has its wisp back.
void DropScene() {
    if (!g_scene.on) return;
    const uint32_t eid = g_scene.eid;
    g_scene = Scene{};
    coop::net::Session* const s = g_session.load(std::memory_order_acquire);
    if (s && s->running()) Answer(*s, eid, false);
}

void OnWorldChange() noexcept { DropScene(); }

// The scene's end, from the two places that can see it: only posted, since both stand inside engine calls. The
// session and the world are asked again when the task runs, and a session's end has cleared the scene by then.
void PostLeave() {
    coop::net::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s || !g_scene.on || g_scene.leaving) return;
    g_scene.leaving = true;
    const uint64_t stops = s->StopCount();
    GT::Post([s, stops] {
        if (!g_scene.on || !g_scene.leaving) return;
        if (!s->running() || s->StopCount() != stops || !coop::net_pump::IsWorldSettled()) return DropScene();
        g_scene = Scene{};
        ++g_counts.scenesEnded;
        UE_LOGI("wisp_touch: the wisp's scene ended -- leaving for the menu");
        coop::join_progress::NoteDisconnect(coop::net::EndReason::WispThrewYouOut, std::string(), /*afterJoin=*/true);
        coop::net_pump::LeaveToMainMenu(*s, "a wisp threw this player out");
    });
}

// The mirror brain's word of an entry it refused: the scene's copy at the entry that would quit.
void OnRefused(void* copy, int32_t entry) {
    if (g_scene.on && entry == g_scene.endEntry && copy == g_scene.copy.Get()) PostLeave();
}

// The scene's copy ended before its own end was reached.
void OnNpcEnd(const EL::death_seam::Death& death) {
    if (g_scene.on && death.actorIndex == g_scene.index && death.actorSerial == g_scene.serial) PostLeave();
}

sg::Verdict OnRewindPre(const sg::Call&) {
    coop::net::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->running() && s->role() == coop::net::Role::Client ? sg::Verdict::Cancel : sg::Verdict::Run;
}

// A copy's save: the black wisp's, reached by the touch run here. Neither the world nor this player's file is
// written by a copy.
sg::Verdict OnSavePre(const sg::Call& call) {
    if (!call.callerObject || !NB::IsMarkedMirror(call.callerObject)) return sg::Verdict::Run;
    if (call.callerObject == g_replaying) g_replaySaved = true;
    return sg::Verdict::Cancel;
}

const TouchRow* RowOfCopy(void* copy) {
    void* const cls = copy ? R::ClassOf(copy) : nullptr;
    for (const TouchRow& row : kTouch)
        if (cls && OI::ClassByName(row.cls) == cls) return &row;
    return nullptr;
}

// One reflected call of the copy's own touch stub, with this machine's player as the one touched.
bool RunTouch(const TouchRow& row, void* copy, void* me) {
    const ue_wrap::facts::Resolved stub = ue_wrap::facts::Resolve(*row.stub);
    if (!stub.Fn()) return false;
    ue_wrap::ParamFrame frame(stub.Fn());
    if (!frame.valid() || !frame.Set<void*>(L"OtherActor", me)) return false;
    bool wasMirrored = false;
    const bool mirrorRead = row.mirrorsScreen && ue_wrap::profile::ReadSettingsMirrorMode(wasMirrored);
    g_replaying = copy;
    g_replaySaved = false;
    bool called = false;
    {
        NB::ScopedEntryPass pass(copy, {row.touchEntry});
        called = ue_wrap::Call(copy, frame);
    }
    g_replaying = nullptr;
    // The screen stays mirrored until settings are applied again, as the game's does until the next save; the value
    // the player chose is what the settings keep.
    if (mirrorRead) ue_wrap::profile::SetSettingsMirrorMode(wasMirrored);
    return called;
}

void BeginScene(const TouchRow& row, void* copy, uint32_t eid) {
    g_scene = Scene{};
    g_scene.on = true;
    g_scene.copy.Set(copy);
    g_scene.index = R::InternalIndexOf(copy);
    g_scene.serial = R::AllocateSlotSerial(g_scene.index);
    g_scene.endEntry = row.sceneEndEntry;
    g_scene.eid = eid;
    ++g_counts.scenesBegun;
    UE_LOGI("wisp_touch: a %ls has this player", row.cls);
}

// The touch run on this player. True when a white or black wisp's scene began with it.
bool Take(uint32_t wispEid, const TouchRow* row, void* copy) {
    if (!row || !NB::IsMarkedMirror(copy)) return Refuse(Why::NoCopy), false;
    if (g_scene.on) return Refuse(Why::OwnSceneOn), false;
    void* const me = PL::Registry::Get().Local();
    float dead = 0.f;
    if (!me || !R::IsLive(me) || !ue_wrap::vitals::Read(ue_wrap::vitals::Field::Dead, &dead) || dead != 0.f)
        return Refuse(Why::OwnNotAlive), false;
    if (row->movesVictim) coop::atv_passenger::Leave("a wisp touched this player");
    if (!RunTouch(*row, copy, me)) return Refuse(Why::NoStub), false;
    ++g_counts.ran;
    UE_LOGI("wisp_touch: a %ls's touch ran on this player (eid %u)", row->cls, wispEid);
    bool begun = false;
    if (row->begins == Begins::Consume) {
        bool consume = false;
        begun = ue_wrap::wisp::ReadConsume(copy, consume) && consume;
    } else if (row->begins == Begins::Save) {
        begun = g_replaySaved;
    }
    if (begun) BeginScene(*row, copy, wispEid);
    return begun;
}

}  // namespace

void OnTouch(uint32_t wispEid) {
    coop::net::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running() || s->role() != coop::net::Role::Client) return;
    void* const copy = EL::LiveActorOfType(static_cast<EL::ElementId>(wispEid), EL::ElementType::Npc);
    const TouchRow* const row = RowOfCopy(copy);
    const bool begun = Take(wispEid, row, copy);
    // A touch that spends the wisp is over with it. Without the copy its class is unknown here: the host drops an
    // answer it does not wait for.
    if (!row || row->begins != Begins::None) Answer(*s, wispEid, begun);
}

void OnAnswer(int senderSlot, uint32_t wispEid, bool begun) {
    if (senderSlot < 1 || senderSlot >= PL::kMaxPeers) return;
    Pending& pending = g_pending[senderSlot];
    if (!pending.wisp.Get() || pending.eid != wispEid || (begun && pending.begun)) return;
    if (begun) pending.begun = true;
    else pending = Pending{};
    UE_LOGI("wisp_touch: slot %d says the scene of wisp eid %u %s", senderSlot, wispEid,
            begun ? "began" : "is not on -- the wisp is free again");
}

bool InReplay() { return g_replaying != nullptr; }

Counters Read() { return g_counts; }

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    static bool s_registered = false;
    if (!s_registered) {
        s_registered = true;
        // A refusal is final for this game build: one attempt, said once.
        for (size_t i = 0; i < kRows; ++i)
            if (!sg::WatchName(*kTouch[i].stub, kTagStub + static_cast<int>(i), &OnStubPre, nullptr))
                UE_LOGE("wisp_touch: the watch on %ls's touch was refused -- a guest's touch acts on this machine",
                        kTouch[i].cls);
        if (!sg::WatchName(kRowRewind, kTagRewind, &OnRewindPre, nullptr))
            UE_LOGE("wisp_touch: the rewind watch was refused -- a guest's purple wisp turns its own clock");
        if (!sg::WatchName(kRowSave, kTagSave, &OnSavePre, nullptr))
            UE_LOGE("wisp_touch: the save watch was refused -- a guest's black wisp saves its world");
        NB::SetRefusedListener(&OnRefused);
        coop::level_visit::SetQuitListener(&OnQuit);
        coop::net_pump::SubscribeSlotDeparted(&OnSlotDeparted);
        ue_wrap::world_identity::AddWorldChangeListener(&OnWorldChange);
    }
    static bool s_deaths = false;
    static uint64_t s_retryAtMs = 0;
    if (!s_deaths && coop::net::NowMs() >= s_retryAtMs) {
        if (EL::death_seam::Install()) {
            EL::death_seam::Subscribe(EL::ElementType::Npc, &OnNpcEnd);
            s_deaths = true;
        } else {
            s_retryAtMs = coop::net::NowMs() + 1000;
        }
    }
}

void OnDisconnect() {
    for (Pending& p : g_pending) p = Pending{};
    for (ue_wrap::CachedObjRef& spent : g_spent) spent.Reset();
    g_spentNext = 0;
    g_scene = Scene{};
    for (bool& said : g_said) said = false;
}

}  // namespace coop::wisp_touch

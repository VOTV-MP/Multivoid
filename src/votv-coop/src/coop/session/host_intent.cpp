// coop/session/host_intent.cpp -- see coop/session/host_intent.h.

#include "coop/session/host_intent.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"
#include "coop/session/host_start.h"
#include "coop/session/host_state.h"
#include "coop/session/join_progress.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/save_slots_screen.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>

namespace coop::host_intent {
namespace {

namespace R   = ue_wrap::reflection;
namespace sg  = ue_wrap::script_gate;
namespace SSS = ue_wrap::save_slots_screen;
namespace WI  = ue_wrap::world_identity;

// lib_C::loadLevel on any class (the slot screen's Play passes itself as the world context), and the version panel's Back: the
// slot screen's own handler of its button_back, whose body clears the panel, the slot name and the loaded save.
UE_FACT_FN(kRowLoadLevel, "host_intent", nullptr, L"loadLevel", AnyClass);
UE_FACT_FN(kRowVersionBack, "host_intent", L"ui_saveSlots_C",
           L"BndEvt__button_back_K2Node_ComponentBoundEvent_3_OnButtonClickedEvent__DelegateSignature", Declared);
constexpr int kTagLoadLevel = 0x48495031;    // 'HIP1'
constexpr int kTagVersionBack = 0x48495032;  // 'HIP2'

// The one intent. Game thread only.
struct Intent {
    State                state = State::None;
    Values               values;
    std::wstring         slot;            // the selected slot's full name, the one gi.slotName must read
    ue_wrap::CachedObjRef screen;         // the slot screen the Play runs on and its loadLevel names
    void*                saveBefore = nullptr;   // gi.save_gameInst before the Play call
    void*                saveSeen = nullptr;     // the save the witness saw; the bind demands this object
    uint32_t             boundGeneration = 0;    // the world generation when it bound
};
Intent g_intent;
std::optional<sg::Hold> g_hold;
std::atomic<coop::net::Session*> g_session{nullptr};
Tally g_tally;
const char* g_lastDropWhy = "";
bool g_installed = false;
// A drop the player did not call off, not yet told: they are to read it in the world that stands.
bool g_tellAlone = false;

bool BindRed() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::hs_bind_red);
    return s;
}

// The dev drop (hs_force_early_return): the Play returns without calling the game's Play stub, so the witness finds nothing loaded.
bool ForceEarlyReturn() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::hs_force_early_return);
    return s;
}

// The dev red of the play-alone notice (hs_alone_red): a drop that should be told is not marked, so nothing is said of it.
bool AloneRed() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::hs_alone_red);
    return s;
}

// The end of an intent, whatever its state: the one place the hold is released and the fields are cleared.
void Clear() {
    g_intent.state = State::None;
    g_intent.values = Values{};
    g_intent.slot.clear();
    g_intent.screen.Reset();
    g_intent.saveBefore = nullptr;
    g_intent.saveSeen = nullptr;
    g_intent.boundGeneration = 0;
    g_hold.reset();
}

void Drop(const char* why) {
    UE_LOGI("hs: intent dropped (%s)", why);
    g_lastDropWhy = why;
    ++g_tally.dropped;
    Clear();
}

// The end of a hosted Play that the player neither called off nor was told of: the window is gone by then, and the world they land
// in is the one they meant to host.
void DropAndTell(const char* why) {
    Drop(why);
    g_tellAlone = !AloneRed();
}

bool SessionRunning() {
    coop::net::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->running();
}

// Said once, in a world that is ready, and only when the player really is alone in it.
void TellAlone() {
    if (!g_tellAlone) return;
    g_tellAlone = false;
    if (SessionRunning() || coop::join_progress::Active()) return;
    coop::host_notice::SayPlayingAlone();
}

// H4: the POST of lib_C::loadLevel, which a Cancel from another consumer would skip, so the body ran. A pending intent binds when
// the game itself says it is this Play: the slot screen asked, the game instance holds the armed slot, and the save is the
// object the witness saw (a later plain Play makes a new one, so a stale PENDING-VERSION cannot bind someone else's Play).
void OnLoadLevelPost(const sg::Call& call) {
    if (!call.locals || !call.function) return;
    // The state first: with no intent, which is every ordinary world load, no name is rendered.
    if (g_intent.state == State::None) {
        UE_LOGI("hs: loadLevel with no intent");
        return;
    }
    void* const owner = R::OuterOf(call.function);
    if (!owner || !R::NameEquals(R::NameOf(owner), L"lib_C")) return;
    switch (g_intent.state) {
        case State::None:
            return;
        case State::Bound:
            DropAndTell("a further loadLevel");
            return;
        case State::PendingLoad:
        case State::PendingVersion:
            break;
    }
    void* const ctx = SSS::LoadLevelWorldContext(call);
    const SSS::PlayState ps = SSS::ReadPlayState();
    const bool binds = !BindRed() && g_intent.screen.Is(ctx) && ps.read && ps.slotName == g_intent.slot &&
                       g_intent.saveSeen != nullptr && ps.save == g_intent.saveSeen;
    if (!binds) {
        DropAndTell("loadLevel did not bind");
        return;
    }
    g_intent.state = State::Bound;
    g_intent.boundGeneration = WI::Generation();
    ++g_tally.bound;
    UE_LOGI("hs: intent bound slot=%s", ue_wrap::log::Text(g_intent.slot).c_str());
}

// The version panel's Back ends a PENDING-VERSION intent: the game cleared the slot and the loaded save, so no loadLevel comes.
void OnVersionBackPost(const sg::Call& call) {
    if (g_intent.state != State::PendingVersion || !g_intent.screen.Is(call.object)) return;
    Drop("version back");
}

// A world change while the intent is pending: a bind comes before the travel it starts (the loadLevel POST precedes the world's
// change), so a new world that arrives with the intent unbound is not this Play's, and nothing can finish it.
void OnWorldChange() noexcept {
    if (g_intent.state == State::PendingLoad || g_intent.state == State::PendingVersion)
        DropAndTell("a new world arrived that did not bind");
}

// A world settled as not Gameplay (the menu) after the bind: the bound load never reached a gameplay world, and nothing else will
// end the intent. The bind's own world settled earlier, so only a later one (a later generation) counts. Nothing is told here:
// whoever stands in the menu is not playing alone in a world.
void OnNonGameplay() noexcept {
    if (g_intent.state == State::Bound && g_intent.boundGeneration < WI::Generation()) DropAndTell("no gameplay world");
    g_tellAlone = false;
}

// H5: the world became Gameplay. A BOUND intent whose bind generation is lower than this world's is consumed, provided no session
// runs and no join is in progress; with no intent, the world is the game's own, and nothing starts.
void EndAtGameplay() noexcept {
    const uint32_t generation = WI::Generation();
    switch (g_intent.state) {
        case State::None:
            ++g_tally.worldReadyNoIntent;
            UE_LOGI("hs: world ready, no intent");
            return;
        case State::PendingLoad:
        case State::PendingVersion:
            DropAndTell("a world became Gameplay before the Play's load bound");
            return;
        case State::Bound:
            break;
    }
    if (g_intent.boundGeneration >= generation) {
        DropAndTell("the world that is ready is not a later world than the bind's");
        return;
    }
    if (SessionRunning()) {
        Drop("a session is running");
        return;
    }
    if (coop::join_progress::Active()) {
        Drop("a join is in progress");
        return;
    }
    const std::wstring slot = g_intent.slot;
    const Values values = std::move(g_intent.values);
    ++g_tally.consumed;
    Clear();   // the hold goes with the intent: the session's own begins at its start
    UE_LOGI("hs: world ready, intent consumed -> hosting");
    coop::host_start::StartHostingWorld(slot, values.name, values.listed, values.password, values.direct);
}

// The world is ready: the intent ends first, so a drop made here is told in the same edge.
void OnGameplay() noexcept {
    EndAtGameplay();
    TellAlone();
}

}  // namespace

void SetSession(coop::net::Session* session) { g_session.store(session, std::memory_order_release); }

void Install() {
    if (g_installed || !sg::IsInstalled()) return;
    g_installed = true;
    // A refused watch is final (no retry mends it) and means no intent can ever bind: said, and every Arm then fails closed
    // (it asks the watch is live).
    if (!sg::WatchName(kRowLoadLevel, kTagLoadLevel, nullptr, &OnLoadLevelPost))
        UE_LOGE("host_intent: the script gate refused the watch on lib_C::loadLevel -- no hosted Play can bind");
    if (!sg::WatchName(kRowVersionBack, kTagVersionBack, nullptr, &OnVersionBackPost))
        UE_LOGE("host_intent: the script gate refused the watch on the version panel's Back -- a left panel drops at the next load");
    WI::AddWorldChangeListener(&OnWorldChange);
    WI::AddGameplayListener(&OnGameplay);
    WI::AddOtherListener(&OnNonGameplay);
    UE_LOGI("hs: host intent installed");
}

bool Arm(void* screen, const Values& values, std::string& why) {
    if (!g_installed) {
        why = "the host intent is not installed";
        return false;
    }
    // Without the loadLevel watch no Play can bind, and the game would load as single player behind a window that said it hosts.
    if (!sg::NameWatchLive(kRowLoadLevel, kTagLoadLevel)) {
        why = "the host start could not watch the game's load";
        return false;
    }
    if (!screen || screen != SSS::MainMenuScreen()) {
        why = "this is not the main menu's slot screen";
        return false;
    }
    const std::wstring slot = SSS::SelectedSlot(screen);
    if (slot.empty()) {
        why = "no save is selected";
        return false;
    }
    if (g_intent.state != State::None) Drop("superseded by a new arm");
    g_tellAlone = false;   // an earlier Play's end says nothing of this one
    g_hold.emplace("host_intent");
    g_intent.values = values;
    g_intent.slot = slot;
    g_intent.screen.Set(screen);
    g_intent.saveBefore = SSS::ReadPlayState().save;
    g_intent.saveSeen = nullptr;
    g_intent.state = State::PendingLoad;
    ++g_tally.armed;
    UE_LOGI("hs: intent armed slot=%s", ue_wrap::log::Text(slot).c_str());
    return true;
}

bool Play(std::string& why) {
    if (g_intent.state != State::PendingLoad || g_intent.saveSeen) {
        why = "no intent is waiting for its Play";
        return false;
    }
    void* const screen = g_intent.screen.Get();
    if (!screen) {
        Drop("slot screen destroyed");
        why = "the slot screen is gone";
        return false;
    }
    if (!ForceEarlyReturn() && !SSS::PressPlay(screen, why)) {
        Drop("the Play call failed");
        return false;
    }
    // The witness, in the frame of the call: the game's chain up to its first latent step has run. The Play loaded the armed slot
    // when the game instance names it and holds a save that is not the one before the call; `loadObjects` is not read, it stays
    // true after any earlier world.
    const SSS::PlayState after = SSS::ReadPlayState();
    bool panelRead = false;
    const bool panelOpen = SSS::VersionPanelOpen(screen, panelRead);
    if (!after.read || after.slotName != g_intent.slot || !after.save || after.save == g_intent.saveBefore || !panelRead) {
        Drop("witness");
        why = "the game's Play returned without loading the slot";
        return false;
    }
    g_intent.saveSeen = after.save;
    g_intent.state = panelOpen ? State::PendingVersion : State::PendingLoad;
    UE_LOGI("hs: intent pending (%s) slot=%s", panelOpen ? "version panel open" : "load under way", ue_wrap::log::Text(g_intent.slot).c_str());
    return true;
}

State CurrentState() { return g_intent.state; }
bool HoldsGate() { return g_hold.has_value(); }
Tally Tallies() { return g_tally; }
const char* LastDropWhy() { return g_lastDropWhy; }

}  // namespace coop::host_intent

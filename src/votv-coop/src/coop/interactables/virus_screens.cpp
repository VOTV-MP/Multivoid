// coop/interactables/virus_screens.cpp -- see coop/interactables/virus_screens.h.
//
// The widget's two functions are called by the desk's graph, so they are watched at the script gate, after their
// bodies, and for the desk's own widget alone. The desk runs stopVirus 15 s after beginVirus, on the game's own timer.
// beginVirus shows one screen each half second and stopVirus does not stop that chain, so a client whose end comes
// before the last screen is up owes it: it is run once the chain is through.

#include "coop/interactables/virus_screens.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/desk/console_desk.h"  // AtlasWidget, VirusScreensLeft
#include "ue_wrap/engine/engine_audio.h"
#include "ue_wrap/engine/world_identity.h"

#include <atomic>
#include <string>

namespace coop::virus_screens {
namespace {

namespace CD = ue_wrap::console_desk;
namespace E  = ue_wrap::engine;
namespace GT = ue_wrap::game_thread;
namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowBeginVirus, "virus_screens", L"ui_consolesAtlas_C", L"beginVirus", Declared);
UE_FACT_FN(kRowStopVirus, "virus_screens", L"ui_consolesAtlas_C", L"stopVirus", Declared);
// The widget's chain calls it after each screen it shows, the last time with its buffer empty.
UE_FACT_FN(kRowPanelColors, "virus_screens", L"analogDScreenTest_C", L"setPanelLightColors", Declared);
constexpr int kTagBegin = 0x56524231;  // 'VRB1'
constexpr int kTagStop = 0x56525332;   // 'VRS2'
constexpr int kTagPanelColors = 0x56525033;  // 'VRP3'

// The sound the blackout's trigger plays for its own machine (trigger_solarBoom), at the volume and pitch it gives it.
constexpr const wchar_t* kPowerDown = L"SoundWave /Game/audio/effects/powerDown.powerDown";
constexpr float kPowerDownVolume = 2.f;
constexpr float kPowerDownPitch = 1.f;

std::atomic<N::Session*> g_session{nullptr};
bool g_running = false;    // HOST: the screens stand
bool g_holdBegin = false;  // HOST: [dev] the next begin goes to no client
bool g_shown = false;      // CLIENT: this desk ran the begin and has not run its end
bool g_owed = false;       // CLIENT: an end waits for the widget's chain
uint32_t g_owing = 0;      // which wait a posted end belongs to
Seen g_seen;

// The drill's red arm (virus_red): the one part it names is left out, and the drill's step for it must fail. It acts
// only in a process the test rig started, which carries the run's epoch: a player's ini line alone removes nothing.
bool Red(const char* part) {
    static const std::string red = [] {
        std::string v = coop::config::ResolveEnum(coop::config_registry::rows::virus_red);
        if (v != "none" && coop::config::ReadEnv("VOTVCOOP_CAN_EPOCH").empty()) {
            UE_LOGW("virus_screens: virus_red=%s is ignored outside a process the test rig started", v.c_str());
            v = "none";
        }
        return v;
    }();
    return red == part;
}

void OnPanelColorsPost(const sg::Call& call);

// Forgets an owed end and takes its watch off.
void DropOwed() {
    if (!g_owed) return;
    g_owed = false;
    ++g_owing;
    sg::UnwatchName(kRowPanelColors, kTagPanelColors, nullptr, &OnPanelColorsPost);
}

void OnWorldChanged() noexcept {
    DropOwed();
    g_running = false;
    g_holdBegin = false;
    g_shown = false;
}

void Count(bool begins) {
    if (!begins) {
        ++g_seen.ends;
        return;
    }
    ++g_seen.begins;
    g_seen.beganMs = N::NowMs();
}

bool Send(N::Session& s, bool begins, int slot) {
    N::EventCuePayload p{};
    p.cueId = kCueVirusScreens;
    p.x = begins ? 1.f : 0.f;
    return slot < 0 ? s.SendReliable(N::ReliableKind::EventCue, &p, sizeof(p))
                    : s.SendReliableToSlot(slot, N::ReliableKind::EventCue, &p, sizeof(p));
}

// HOST: the desk's widget has run one of the two. A host with nobody connected keeps whether the screens stand, for a
// joiner.
void OnHostWidget(const sg::Call& call, bool begins) {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s || s->role() != N::Role::Host || !call.object || call.object != CD::AtlasWidget()) return;
    const bool held = begins && g_holdBegin;
    if (held) g_holdBegin = false;
    g_running = begins;
    const bool sent = !held && s->connected() && Send(*s, begins, -1);
    Count(begins);
    UE_LOGI("virus_screens: the event %s on the host (cue sent=%d%s)", begins ? "began" : "ended", sent ? 1 : 0,
            held ? ", held back" : "");
}

void OnBeginPost(const sg::Call& call) { OnHostWidget(call, true); }
void OnStopPost(const sg::Call& call) { OnHostWidget(call, false); }

// One of the widget's own parameterless functions, on this machine's desk.
bool CallWidget(void* widget, const wchar_t* name) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(widget), name));
    return f.valid() && ue_wrap::Call(widget, f);
}

// Once until the end: a joiner can get the begin sent to all and the one sent to it, and the widget's own chain would run
// twice over.
void Begin() {
    if (g_shown || Red("begin")) return;
    void* const widget = CD::AtlasWidget();
    if (!widget) {
        UE_LOGW("virus_screens: the host's event began, and this world has no desk widget -- not shown");
        return;
    }
    const bool ran = CallWidget(widget, L"beginVirus");
    if (ran) g_shown = true;
    UE_LOGI("virus_screens: the host's event began, shown here too (beginVirus ran=%d)", ran ? 1 : 0);
}

// The widget's stop and the powerDown sound: the end of what was shown here.
void FinishEnd() {
    DropOwed();
    g_shown = false;
    void* const widget = CD::AtlasWidget();
    const bool stopped = widget && CallWidget(widget, L"stopVirus");
    void* const sound = E::FindSound(kPowerDown);
    void* const me = coop::players::Registry::Get().Local();
    const bool played = sound && me;
    if (played) {
        E::PlaySound2D(me, sound, kPowerDownVolume, kPowerDownPitch, 0.f, true);
        ++g_seen.sounds;
    }
    UE_LOGI("virus_screens: the host's event ended, taken down here (stopVirus ran=%d, powerDown played=%d)",
            stopped ? 1 : 0, played ? 1 : 0);
}

// An end with no begin shown here does nothing: neither the widget's stop nor the sound. While the widget's chain still
// has screens to show, the end is owed: stopVirus hides the screens and leaves that chain running, which would show the
// rest and turn the lights red again with nothing to take them down.
void End() {
    if (!g_shown || g_owed || Red("end")) return;
    const int left = CD::VirusScreensLeft();
    if (left < 0) UE_LOGW("virus_screens: the widget's buffer does not read -- the end is done at once");
    if (left > 0) ++g_seen.early;
    if (left > 0 && !Red("owed")) {
        if (sg::WatchName(kRowPanelColors, kTagPanelColors, nullptr, &OnPanelColorsPost)) {
            g_owed = true;
            UE_LOGI("virus_screens: the host's event ended with %d screen(s) still to show -- the end waits", left);
            return;
        }
        UE_LOGE("virus_screens: the watch on the desk's setPanelLightColors was refused -- the end is done at once");
    }
    FinishEnd();
}

// CLIENT: the desk has painted its lights. With the buffer empty the chain is through, and the owed end runs a task
// later, once the chain's own frame is off the stack.
void OnPanelColorsPost(const sg::Call& call) {
    if (!g_owed || call.object != CD::Instance() || CD::VirusScreensLeft() != 0) return;
    GT::Post([owing = g_owing] {
        if (g_owed && owing == g_owing) FinishEnd();
    });
}

// The begin to one slot, while the screens stand.
void SendBeginTo(int slot) {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s || s->role() != N::Role::Host || !g_running) return;
    const bool sent = Send(*s, true, slot);
    UE_LOGI("virus_screens: the running event to joiner slot %d (cue sent=%d)", slot, sent ? 1 : 0);
}

}  // namespace

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    CD::EnsureResolved();  // AtlasWidget answers only once the desk's classes are resolved
    static const bool s_listening = ue_wrap::world_identity::AddWorldChangeListener(&OnWorldChanged);
    (void)s_listening;
    static bool s_tried = false;
    if (s_tried) return;
    s_tried = true;
    const bool begins = sg::WatchName(kRowBeginVirus, kTagBegin, nullptr, &OnBeginPost);
    const bool stops = sg::WatchName(kRowStopVirus, kTagStop, nullptr, &OnStopPost);
    if (begins && stops)
        UE_LOGI("virus_screens: the watches on the desk widget's beginVirus and stopVirus are registered");
    else
        UE_LOGE("virus_screens: a watch was refused (begin=%d, stop=%d) -- a virus signal's screens are the host's "
                "alone", begins ? 1 : 0, stops ? 1 : 0);
}

void SendJoin(int slot) {
    if (!Red("join")) SendBeginTo(slot);
}

// The reliable drain hands the cue over inside the net pump's tick, in the mod's frame, with nothing of the game on the
// stack: the widget's function is called here, as coop/world/zero_gravity_show calls its trigger's.
bool OnCue(const N::EventCuePayload& p) {
    if (p.cueId != kCueVirusScreens) return false;
    N::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s || s->role() != N::Role::Client) return true;
    const bool begins = p.x > 0.5f;
    if (begins)
        Begin();
    else
        End();
    Count(begins);
    return true;
}

void OnDisconnect(coop::subsystems::DisconnectEdge edge) {
    if (edge == coop::subsystems::DisconnectEdge::LastPeerLeft) return;  // the host's event runs on
    DropOwed();
    if (g_shown) {
        void* const widget = CD::AtlasWidget();
        const bool stopped = widget && CallWidget(widget, L"stopVirus");
        UE_LOGI("virus_screens: the session ended with the screens shown here (stopVirus ran=%d)", stopped ? 1 : 0);
    }
    g_shown = false;
    g_running = false;
    g_holdBegin = false;
    g_session.store(nullptr, std::memory_order_release);
}

Seen SeenCounts() {
    Seen seen = g_seen;
    seen.owed = g_owed;
    return seen;
}

void DevHoldNextBegin() { g_holdBegin = true; }

void DevSendBegin(int slot) { SendBeginTo(slot); }

}  // namespace coop::virus_screens

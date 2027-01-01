// coop/interactables/virus_screens.cpp -- see coop/interactables/virus_screens.h.
//
// The widget's two functions are called by the desk's graph, so they are watched at the script gate, after their
// bodies, and for the desk's own widget alone. The desk runs stopVirus 15 s after beginVirus, on the game's own timer.

#include "coop/interactables/virus_screens.h"

#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/desk/console_desk.h"  // AtlasWidget
#include "ue_wrap/engine/engine_audio.h"
#include "ue_wrap/engine/world_identity.h"

#include <atomic>

namespace coop::virus_screens {
namespace {

namespace CD = ue_wrap::console_desk;
namespace E  = ue_wrap::engine;
namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowBeginVirus, "virus_screens", L"ui_consolesAtlas_C", L"beginVirus", Declared);
UE_FACT_FN(kRowStopVirus, "virus_screens", L"ui_consolesAtlas_C", L"stopVirus", Declared);
constexpr int kTagBegin = 0x56524231;  // 'VRB1'
constexpr int kTagStop = 0x56525332;   // 'VRS2'

// The sound the blackout's trigger plays for its own machine (trigger_solarBoom), at the volume and pitch it gives it.
constexpr const wchar_t* kPowerDown = L"SoundWave /Game/audio/effects/powerDown.powerDown";
constexpr float kPowerDownVolume = 2.f;
constexpr float kPowerDownPitch = 1.f;

std::atomic<N::Session*> g_session{nullptr};
bool g_running = false;  // HOST: the screens stand
bool g_shown = false;    // CLIENT: this desk ran the begin
Seen g_seen;

void OnWorldChanged() noexcept {
    g_running = false;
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
    g_running = begins;
    const bool sent = s->connected() && Send(*s, begins, -1);
    Count(begins);
    UE_LOGI("virus_screens: the event %s on the host (cue sent=%d)", begins ? "began" : "ended", sent ? 1 : 0);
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
    if (g_shown) return;
    void* const widget = CD::AtlasWidget();
    if (!widget) {
        UE_LOGW("virus_screens: the host's event began, and this world has no desk widget -- not shown");
        return;
    }
    const bool ran = CallWidget(widget, L"beginVirus");
    if (ran) g_shown = true;
    UE_LOGI("virus_screens: the host's event began, shown here too (beginVirus ran=%d)", ran ? 1 : 0);
}

// An end with no begin shown here does nothing: neither the widget's stop nor the sound.
void End() {
    if (!g_shown) return;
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
    N::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s || s->role() != N::Role::Host || !g_running) return;
    const bool sent = Send(*s, true, slot);
    UE_LOGI("virus_screens: the running event to joiner slot %d (cue sent=%d)", slot, sent ? 1 : 0);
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
    if (g_shown) {
        void* const widget = CD::AtlasWidget();
        const bool stopped = widget && CallWidget(widget, L"stopVirus");
        UE_LOGI("virus_screens: the session ended with the screens shown here (stopVirus ran=%d)", stopped ? 1 : 0);
    }
    g_shown = false;
    g_running = false;
    g_session.store(nullptr, std::memory_order_release);
}

Seen SeenCounts() { return g_seen; }

}  // namespace coop::virus_screens

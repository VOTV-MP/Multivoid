// coop/dev/voice_lines_drill.cpp -- see coop/dev/voice_lines_drill.h.

#include "coop/dev/voice_lines_drill.h"

#include "away_drill_detail.h"   // LookAtPlate (src-local)
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/dev/game_window.h"
#include "coop/net/session.h"
#include "coop/player/nameplate.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster.h"
#include "coop/session/rig_verdict.h"
#include "coop/text/utf8_codec.h"
#include "coop/voice/voice_chat.h"
#include "harness/screenshot.h"
#include "l10n/l10n.h"
#include "mod_settings_drill_detail.h"   // pause::SendEscape
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/ui_menu.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_pixels.h"   // ViewportScale
#include "ui/mod_settings/mod_settings_calls.h"
#include "ui/nameplate_widget.h"
#include "ui/pause_menu_state.h"
#include "ui/voice_icons.h"
#include "ui/voice_lines.h"

#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace coop::dev::voice_lines_drill {
namespace {

namespace RV = coop::rig_verdict;
namespace VC = coop::voice_chat;
namespace VL = ui::voice_lines;
namespace VI = ui::voice_icons;
namespace NW = ui::nameplate_widget;
namespace PM = ui::pause_menu_state;
namespace CR = ::coop::config_registry;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace U  = ue_wrap::umg;
namespace PS = coop::dev::mod_settings_drill::detail::pause;
using Key = coop::voice::Burst;

constexpr const char* kTag = "voice_lines";
// The chat lines that pass the turn.
constexpr const char* kClientWatching = "voice-lines-drill client watching";
constexpr const char* kHostDone = "voice-lines-drill host steps done";
constexpr const char* kBothNow = "voice-lines-drill both on the radio now";
constexpr const char* kClientDone = "voice-lines-drill client steps held";
constexpr int kAloneTicks = 30;
constexpr int kStandTicks = 30;    // a line's rect is painted a frame or two after it is written
constexpr int kGoneTicks = 5;
constexpr int kBurstFrames = 100;  // 2 s of 20 ms frames
constexpr int kBothFrames = 400;   // the client's burst with both on the radio
constexpr int kLongerFrames = 550; // and the host's, so that the client's own line goes first
// Time bounds, each INVALID: a step of this peer, the other player's join and world, the other player's chat line.
constexpr uint64_t kStepBoundMs = 30000;
constexpr uint64_t kPeerBoundMs = 300000;
constexpr uint64_t kDoneBoundMs = 120000;
constexpr float kLeftUnits = 10.f;      // a line from the window's left edge, Slate units
constexpr float kBottomUnits = 150.f;   // the last line's bottom over the window's bottom
constexpr float kPlaceSlackPx = 2.f;
constexpr float kEdgeSlackPx = 1.f;

struct Line {
    std::wstring text;
    VI::Icon icon;
};

struct Rc {
    float l = 0.f, t = 0.f, r = 0.f, b = 0.f;
};

// The host's three bursts, in order.
struct Spoken {
    Key key;
    const char* english;
    VI::Icon icon;
};
constexpr Spoken kSpoken[] = {{Key::Talk, "You", VI::Icon::Talking},
                                {Key::Whisper, "You (whisper)", VI::Icon::Talking},
                                {Key::Radio, "You (radio)", VI::Icon::Radio}};
constexpr int kSpokenCount = static_cast<int>(sizeof(kSpoken) / sizeof(kSpoken[0]));

enum class Step {
    Start,
    // host
    Alone, JoinLine, Unmuted, WaitClient, Burst, BurstGone, MutedLine, WaitMenu, UnderMenu, WaitClosed, MenuBack, UnmutedGone,
    // client
    WaitVoice, Watch, WaitHostDone, NoMicOpen, NoMicLine, NoMicGone, MicBack,
    // both, then the host's verdict
    WaitBoth, Both, OwnGone, WaitClientDone, Done
};
enum Role { kNone, kHost, kClient };

std::atomic<int> g_role{kNone};
Step     g_step = Step::Start;
uint64_t g_stepMs = 0;
int      g_ticks = 0;          // this peer's ticks in the step
int      g_burst = 0;          // the host's burst, an index into kSpoken
bool     g_stood = false;      // its line has stood
bool     g_noMic = false;      // the drill took the microphone away
uint32_t g_reopens = 0;
uint64_t g_radioBase = 0;      // the other player's frames heard when the watch began, by radio and not
uint64_t g_otherBase = 0;

bool Armed() {
    static const bool s = coop::config::ResolveEnum(CR::rows::voice_lines_drill) != "off";
    return s;
}

const char* RoleName() { return g_role.load(std::memory_order_acquire) == kHost ? "host" : "client"; }

void Go(Step s) {
    g_step = s;
    g_stepMs = ::GetTickCount64();
    g_ticks = 0;
}

bool Past(uint64_t boundMs) { return ::GetTickCount64() - g_stepMs > boundMs; }

void Finish(RV::Outcome o, const char* fmt, ...) {
    if (g_noMic) VC::DrillNoMicrophone(false);
    g_noMic = false;
    VC::DrillBurst(0, Key::Talk);
    VC::SetMuted(false);
    char what[256];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(what, sizeof(what), fmt, args);
    va_end(args);
    RV::Say(kTag, o, "%s: %s", RoleName(), what);
    Go(Step::Done);
}

// FAIL, with what stands on the screen instead in the log.
void FailSeen(const char* what, const char* missing, const std::wstring& seen) {
    UE_LOGW("[VOICE-LINES-DRILL] %s: standing instead: %s", RoleName(), ue_wrap::log::Text(seen).c_str());
    Finish(RV::Outcome::Fail, "%s: %s", what, missing);
}

// A wait that only a time bound ends.
void Within(uint64_t boundMs, const char* what) {
    if (Past(boundMs)) Finish(RV::Outcome::Invalid, "%s within the bound", what);
}

std::wstring Words(const char* english) { return coop::text::FromUtf8Lossy(l10n::T(english)); }

// The radio line of the player in `slot`, as the surface composes it.
std::wstring RadioWords(int slot) {
    coop::roster::Snapshot rs;
    coop::roster::GetSnapshot(rs);
    const char* nick = nullptr;
    for (int i = 0; i < rs.count; ++i)
        if (rs.rows[i].slot == slot) nick = rs.rows[i].nick;
    // The msgids are variables here: the template takes each from the surface that says it, not from a drill.
    const char* const player = "Player";
    const char* const format = "%s (radio)";
    char fallback[32];
    if (!nick || !nick[0]) {
        std::snprintf(fallback, sizeof(fallback), "%s %d", l10n::T(player), slot + 1);
        nick = fallback;
    }
    char line[256];
    l10n::Fmt(line, sizeof(line), l10n::T(format), nick);
    return coop::text::FromUtf8Lossy(line);
}

// The game window's client area in the space WidgetScreenRect reports in: desktop pixels.
bool WindowRect(Rc& out) {
    const HWND win = coop::dev::game_window::GameWindow();
    POINT origin{0, 0};
    RECT client{};
    if (!win || !::ClientToScreen(win, &origin) || !::GetClientRect(win, &client)) return false;
    out = Rc{static_cast<float>(origin.x), static_cast<float>(origin.y), static_cast<float>(origin.x + client.right),
             static_cast<float>(origin.y + client.bottom)};
    return true;
}

bool RectOf(void* widget, Rc& out) {
    ue_wrap::FVector2D corner{}, size{};
    if (!U::WidgetScreenRect(widget, corner, size) || size.X <= 0.f || size.Y <= 0.f) return false;
    out = Rc{corner.X, corner.Y, corner.X + size.X, corner.Y + size.Y};
    return true;
}

bool Inside(const Rc& a, const Rc& box) {
    return a.l >= box.l - kEdgeSlackPx && a.t >= box.t - kEdgeSlackPx && a.r <= box.r + kEdgeSlackPx &&
           a.b <= box.b + kEdgeSlackPx;
}

bool Overlap(const Rc& a, const Rc& b) {
    const float w = (a.r < b.r ? a.r : b.r) - (a.l > b.l ? a.l : b.l);
    const float h = (a.b < b.b ? a.b : b.b) - (a.t > b.t ? a.t : b.t);
    return w > kEdgeSlackPx && h > kEdgeSlackPx;
}

// Null when exactly `want` stands, top to bottom, each line in its place; else what is missing. `seen` gets the texts on
// the screen. A line written a frame or two ago has no rect yet.
const char* Missing(const std::vector<Line>& want, std::wstring& seen) {
    const VL::View v = VL::Look();
    std::vector<std::wstring> texts(static_cast<size_t>(v.rows));
    seen.clear();
    for (int i = 0; i < v.rows; ++i) {
        ui::mod_settings::calls::GetText(v.text[i], L"TextBlock", L"GetText", texts[i]);
        if (i) seen += L" | ";
        seen += texts[i];
    }
    if (!v.shown) return "not shown";
    if (static_cast<size_t>(v.rows) != want.size()) return "another number of lines";
    for (int i = 0; i < v.rows; ++i) {
        if (texts[i] != want[i].text) return "a line saying something else";
        void* const picture = VI::Texture(want[i].icon);
        if (!picture || U::ImageBrushTexture(v.icon[i]) != picture) return "a line with another picture";
    }
    Rc window;
    if (!WindowRect(window)) return "the window's rect could not be read";
    float scale = 0.f;
    if (!U::ViewportScale(E::GetWorldContext(), scale) || scale <= 0.f) return "the viewport's scale could not be read";
    std::vector<Rc> rows;
    for (int i = 0; i < v.rows; ++i) {
        Rc text, icon;
        if (!RectOf(v.text[i], text) || !RectOf(v.icon[i], icon)) return "a line with no rect";
        const Rc row{icon.l < text.l ? icon.l : text.l, icon.t < text.t ? icon.t : text.t, icon.r > text.r ? icon.r : text.r,
                     icon.b > text.b ? icon.b : text.b};
        if (!Inside(row, window)) return "a line outside the window";
        if (std::fabs(row.l - (window.l + kLeftUnits * scale)) > kPlaceSlackPx) return "a line not 10 units from the left edge";
        for (const Rc& above : rows)
            if (Overlap(above, row)) return "two lines overlapping";
        rows.push_back(row);
    }
    if (std::fabs(rows.back().b - (window.b - kBottomUnits * scale)) > kPlaceSlackPx)
        return "the last line's bottom not 150 units over the window's bottom";
    return nullptr;
}

constexpr const char* kPlateUnseen = "the other player's plate on the screen";
const char* g_plate = nullptr;   // the last thing the plate lacked while both lines stood

// Null when the plate of `slot`, on the radio now, is on the screen and shows the walkie-talkie.
const char* PlateMissing(int slot) {
    if (VC::IconForSlot(slot) != VC::VoiceIcon::Radio) return "the plate's word for the radio";
    static coop::nameplate::Snapshot snap;   // too large for the stack every tick
    coop::nameplate::GetSnapshot(snap);
    bool onScreen = false;
    for (int i = 0; i < snap.count; ++i)
        if (snap.plates[i].slot == slot) onScreen = snap.plates[i].onScreen;
    NW::Parts parts;
    const bool drawn = onScreen && NW::PartsOf(slot, parts) && parts.voice;
    if (onScreen && !drawn) return "the plate, on the screen and not built yet";
    if (drawn && U::ImageBrushTexture(parts.voice) != VI::Texture(VI::Icon::Radio)) return "the walkie-talkie on the plate";
    if (!drawn) return kPlateUnseen;
    UE_LOGI("[VOICE-LINES-DRILL] %s: the plate on the screen shows the walkie-talkie", RoleName());
    return nullptr;
}

void SayStands(const std::wstring& seen) {
    UE_LOGI("[VOICE-LINES-DRILL] %s: stands: %s", RoleName(), ue_wrap::log::Text(seen).c_str());
}

// A line owed once a state rose: true when it stands, FAIL after kStandTicks ticks without it.
bool Stood(const std::vector<Line>& want, const char* what) {
    std::wstring seen;
    const char* const missing = Missing(want, seen);
    if (!missing) {
        SayStands(seen);
        return true;
    }
    if (g_ticks >= kStandTicks) FailSeen(what, missing, seen);
    return false;
}

bool Gone() {
    const VL::View v = VL::Look();
    return !v.shown && v.rows == 0;
}

// A line owed gone once its state fell: judged kGoneTicks ticks in.
bool WentGone(const char* what) {
    if (g_ticks < kGoneTicks) return false;
    if (Gone()) {
        UE_LOGI("[VOICE-LINES-DRILL] %s: gone", RoleName());
        return true;
    }
    std::wstring seen;
    Missing({}, seen);
    FailSeen(what, "a line is still there", seen);
    return false;
}

void StartBurst(int index) {
    g_burst = index;
    g_stood = false;
    VC::DrillBurst(kBurstFrames, kSpoken[index].key);
    Go(Step::Burst);
}

// The pause menu's own function by name. False when the menu or the function is not there, or the call was refused.
bool CallPauseMenu(const wchar_t* fnName) {
    void* const menu = ue_wrap::ui_menu::PauseMenu();
    void* const fn = menu ? R::FindFunction(R::ClassOf(menu), fnName) : nullptr;
    if (!fn) return false;
    const int32_t size = R::FunctionFrameSize(fn);
    std::vector<uint8_t> frame(size > 0 ? static_cast<size_t>(size) : 0, 0u);
    return R::CallFunction(menu, fn, frame.empty() ? nullptr : frame.data());
}

void Shoot() {
    const bool host = g_role.load(std::memory_order_acquire) == kHost;
    const bool shot = harness::screenshot::CaptureNamed(host ? L"voicelines-host.png" : L"voicelines-client.png");
    UE_LOGW("rig: SHOT-READY voicelines-%s -> coop-screenshots/voicelines-%s.png saved=%d", RoleName(), RoleName(), shot ? 1 : 0);
}

// The run's preconditions, and the voice as each peer's steps want it.
void Start(bool host) {
    const bool enabled = coop::config::ResolveFlag(CR::rows::voice_enabled);
    const bool tone = coop::config::ResolveFlag(CR::rows::voice_test_tone);
    const std::string mode = coop::config::ResolveEnum(CR::rows::voice_mode);
    if (!enabled || !tone || mode != "ptt") {
        Finish(RV::Outcome::Invalid, "the run needs voice.enabled=1, voice.test_tone=1 and voice.mode=ptt (here %d, %d, %s)",
               enabled ? 1 : 0, tone ? 1 : 0, mode.c_str());
        return;
    }
    VC::SetMuted(host);
    // The chat is recorded from the first read on, so no line of the other peer is missed.
    coop::dev::drill_chat::SeenHas(host ? kClientWatching : kHostDone);
    Go(host ? Step::Alone : Step::WaitVoice);
}

void TickHost(const coop::net::Session& session) {
    const std::vector<Line> muted{{Words("Your microphone is muted"), VI::Icon::Muted}};
    switch (g_step) {
    case Step::Alone:
        if (session.connectedPeerCount() > 0) {
            Finish(RV::Outcome::Invalid, "a client was already there at the host's alone step");
        } else if (!Gone()) {
            Finish(RV::Outcome::Fail, "a line stood with nobody connected");
        } else if (!VC::Enabled()) {
            g_ticks = 0;
            Within(kStepBoundMs, "the voice did not start");
        } else if (g_ticks >= kAloneTicks) {
            UE_LOGI("[VOICE-LINES-DRILL] host: alone and muted, nothing shows");
            Go(Step::JoinLine);
        }
        return;
    case Step::JoinLine:
        if (!session.connected()) {
            g_ticks = 0;
            Within(kPeerBoundMs, "no client joined");
        } else if (Stood(muted, "the muted line did not stand when the client joined")) {
            VC::SetMuted(false);
            Go(Step::Unmuted);
        }
        return;
    case Step::Unmuted:
        if (WentGone("the muted line stayed after the unmute")) Go(Step::WaitClient);
        return;
    case Step::WaitClient:
        if (session.IsSlotWorldReady(1) && coop::dev::drill_chat::SeenHas(kClientWatching)) StartBurst(0);
        else Within(kPeerBoundMs, "the client was not watching");
        return;
    case Step::Burst: {
        std::wstring seen;
        const char* missing = nullptr;
        if (!g_stood) {
            missing = Missing({{Words(kSpoken[g_burst].english), kSpoken[g_burst].icon}}, seen);
            g_stood = !missing;
            if (g_stood) SayStands(seen);
        }
        if (VC::DrillBurstIdle()) {
            if (g_stood) Go(Step::BurstGone);
            else FailSeen("the line did not stand while the voice played", missing, seen);
        } else {
            Within(kStepBoundMs, "the burst did not end");
        }
        return;
    }
    case Step::BurstGone:
        if (!WentGone("the line stayed after the voice stopped")) return;
        if (g_burst + 1 < kSpokenCount) {
            StartBurst(g_burst + 1);
        } else {
            VC::SetMuted(true);
            Go(Step::MutedLine);
        }
        return;
    case Step::MutedLine:
        if (!Stood(muted, "the muted line did not stand")) return;
        if (!PS::SendEscape()) {
            Finish(RV::Outcome::Invalid, "the local player has no Escape event");
            return;
        }
        Go(Step::WaitMenu);
        return;
    case Step::WaitMenu:
        if (PM::IsPauseMenuOpen()) Go(Step::UnderMenu);
        else Within(kStepBoundMs, "the pause menu did not open");
        return;
    case Step::UnderMenu:
        if (!WentGone("the line stayed under the pause menu")) return;
        if (!CallPauseMenu(L"resume")) {
            Finish(RV::Outcome::Invalid, "the pause menu's resume could not be called");
            return;
        }
        Go(Step::WaitClosed);
        return;
    case Step::WaitClosed:
        if (!PM::IsPauseMenuOpen()) Go(Step::MenuBack);
        else Within(kStepBoundMs, "the pause menu did not close");
        return;
    case Step::MenuBack:
        if (!Stood(muted, "the muted line did not come back after the pause menu")) return;
        VC::SetMuted(false);
        Go(Step::UnmutedGone);
        return;
    case Step::UnmutedGone:
        if (!WentGone("the muted line stayed after the unmute")) return;
        coop::dev::drill_chat::Say(kHostDone);
        Go(Step::WaitBoth);
        return;
    case Step::WaitClientDone:
        if (coop::dev::drill_chat::SeenHas(kClientDone))
            Finish(RV::Outcome::Pass, "nothing alone, the muted line at the join, a line for each voice and gone after it, under "
                                      "the pause menu gone and back, two lines with both on the radio and one after the own voice, and the client's steps");
        else
            Within(kDoneBoundMs, "the client's done line did not come");
        return;
    default:
        return;
    }
}

void TickClient(const coop::net::Session& session) {
    switch (g_step) {
    case Step::WaitVoice:
        if (VC::Enabled() && session.connected()) {
            const coop::voice::ChannelCounts c = VC::DrillCountsOf(0);
            g_radioBase = c.radioFrames;
            g_otherBase = c.otherFrames;
            coop::dev::drill_chat::Say(kClientWatching);
            Go(Step::Watch);
        } else {
            Within(kPeerBoundMs, "the voice did not start");
        }
        return;
    case Step::Watch: {
        const coop::voice::ChannelCounts c = VC::DrillCountsOf(0);
        const bool radio = c.radioFrames != g_radioBase;
        std::wstring seen;
        const char* const missing = Missing({{RadioWords(0), VI::Icon::Radio}}, seen);
        if (!radio && !Gone()) {
            FailSeen("a line stood with no radio frame from the host", "a line for a voice that is not the radio's", seen);
        } else if (!missing) {
            if (c.otherFrames == g_otherBase) {
                Finish(RV::Outcome::Invalid, "the host's talk and whisper bursts were never heard");
                return;
            }
            SayStands(seen);
            Go(Step::WaitHostDone);
        } else if (coop::dev::drill_chat::SeenHas(kHostDone)) {
            if (radio) FailSeen("no line for the host's radio burst", missing, seen);
            else Finish(RV::Outcome::Invalid, "no radio frame arrived from the host");
        } else {
            Within(kDoneBoundMs, "the host's radio line did not stand");
        }
        return;
    }
    case Step::WaitHostDone:
        if (coop::dev::drill_chat::SeenHas(kHostDone)) {
            g_reopens = VC::Reopens();
            VC::DrillNoMicrophone(true);
            g_noMic = true;
            Go(Step::NoMicOpen);
        } else {
            Within(kDoneBoundMs, "the host's done line did not come");
        }
        return;
    case Step::NoMicOpen:
        if (VC::Reopens() != g_reopens) {
            VC::DrillBurst(kBurstFrames, Key::Talk);   // no capture drains it: a talk key held
            Go(Step::NoMicLine);
        } else {
            Within(kStepBoundMs, "the devices did not reopen without a microphone");
        }
        return;
    case Step::NoMicLine:
        if (!Stood({{Words("No microphone"), VI::Icon::Muted}}, "the no microphone line did not stand")) return;
        VC::DrillBurst(0, Key::Talk);
        Go(Step::NoMicGone);
        return;
    case Step::NoMicGone:
        if (!WentGone("the no microphone line stayed after the key was let go")) return;
        g_reopens = VC::Reopens();
        VC::DrillNoMicrophone(false);
        g_noMic = false;
        Go(Step::MicBack);
        return;
    case Step::MicBack:
        if (VC::Reopens() != g_reopens) {
            coop::dev::drill_chat::Say(kBothNow);
            Go(Step::WaitBoth);
        } else {
            Within(kStepBoundMs, "the devices did not reopen with the microphone");
        }
        return;
    default:
        return;
    }
}

// Both peers on the radio at once: each shows the other player's line over its own.
void TickBoth(bool host) {
    const int other = host ? 1 : 0;
    if (g_step == Step::WaitBoth) {
        if (coop::dev::drill_chat::SeenHas(kBothNow)) {
            g_radioBase = VC::DrillCountsOf(other).radioFrames;
            VC::DrillBurst(host ? kLongerFrames : kBothFrames, Key::Radio);
            Go(Step::Both);
        } else {
            Within(kDoneBoundMs, "the line that starts both on the radio did not come");
        }
        return;
    }
    std::wstring seen;
    if (g_step == Step::OwnGone) {   // the client's: its voice stopped, the host's goes on
        if (!VC::DrillBurstIdle()) {
            g_ticks = 0;
            Within(kStepBoundMs, "the burst did not end");
        } else if (Stood({{RadioWords(other), VI::Icon::Radio}}, "the other player's line alone did not stand after the own one")) {
            coop::dev::drill_chat::Say(kClientDone);
            UE_LOGI("[VOICE-LINES-DRILL] client: steps done, all held");
            Go(Step::Done);
        }
        return;
    }
    coop::dev::away_drill::detail::LookAtPlate(other);
    const char* missing = Missing({{RadioWords(other), VI::Icon::Radio}, {Words("You (radio)"), VI::Icon::Radio}}, seen);
    if (!missing) g_plate = missing = PlateMissing(other);   // what the plate lacked is kept: at the burst's end the own line is gone
    if (!missing) {
        SayStands(seen);
        Shoot();
        Go(host ? Step::WaitClientDone : Step::OwnGone);
    } else if (VC::DrillBurstIdle()) {
        if (g_plate == kPlateUnseen)
            Finish(RV::Outcome::Invalid, "the lines stood, and the other player's plate never came on the screen");
        else if (g_plate)
            FailSeen("the lines stood, the other player's plate did not", g_plate, seen);
        else if (VC::DrillCountsOf(other).radioFrames != g_radioBase)
            FailSeen("two lines did not stand with both on the radio", missing, seen);
        else
            Finish(RV::Outcome::Invalid, "the other player's radio burst never arrived");
    } else {
        Within(kStepBoundMs, "the burst did not end");
    }
}

}  // namespace

void OnMilestone(const char* milestone) {
    if (!milestone) return;
    if (std::strcmp(milestone, "hosting") == 0) g_role.store(kHost, std::memory_order_release);
    else if (std::strcmp(milestone, "joined") == 0) g_role.store(kClient, std::memory_order_release);
}

void Tick(const coop::net::Session* session) {
    if (!Armed() || g_step == Step::Done) return;
    const int role = g_role.load(std::memory_order_acquire);
    if (role == kNone || !session || !coop::players::Registry::Get().Local()) return;
    const bool host = role == kHost;
    ++g_ticks;
    if (g_step == Step::Start) Start(host);
    else if (g_step == Step::WaitBoth || g_step == Step::Both || g_step == Step::OwnGone) TickBoth(host);
    else if (host) TickHost(*session);
    else TickClient(*session);
}

}  // namespace coop::dev::voice_lines_drill

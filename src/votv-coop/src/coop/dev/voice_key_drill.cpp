// coop/dev/voice_key_drill.cpp -- see coop/dev/voice_key_drill.h. Keys are posted to the game window, so they reach the
// voice keys and the focused field through the window's messages as a player's do.

#include "coop/dev/voice_key_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/game_window.h"
#include "coop/dev/sat_console_drill_holds.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/rig_verdict.h"
#include "coop/voice/voice_chat.h"
#include "coop/voice/voice_keys.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/ftext_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/desk/console_desk.h"
#include "ue_wrap/desk/device_screen.h"
#include "ue_wrap/desk/sat_console.h"
#include "ue_wrap/devices/laptop_widget.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_focus.h"
#include "ue_wrap/engine/widget_state.h"

#include <windows.h>

#include <atomic>
#include <chrono>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace coop::dev::voice_key_drill {
namespace {

namespace RV = coop::rig_verdict;
namespace CF = coop::config;
namespace CR = coop::config_registry;
namespace GW = coop::dev::game_window;
namespace SAT = coop::dev::sat_console_drill;
namespace VC = coop::voice_chat;
namespace VK = coop::voice_keys;
namespace DS = ue_wrap::device_screen;
namespace U  = ue_wrap::umg;
namespace R  = ue_wrap::reflection;

constexpr const char* kTag = "voice_keys";
constexpr unsigned kTalkVk = 'G';
constexpr unsigned kMuteVk = 'M';
constexpr int kSettleTicks = 10;   // frames for an entered screen, a focus or a typed character to take effect
constexpr int kQuietTicks = 30;    // frames in which a refused press must send nothing
// Time bounds, each INVALID: a step of this peer; the other player's join.
constexpr uint64_t kStepBoundMs = 30000;
constexpr uint64_t kPeerBoundMs = 300000;

enum class Step {
    Start, WaitClient,
    // the talk key taken, sent and let go: where g_where says, then g_afterTalk
    TalkPress, TalkJudge, TalkSpeaking, TalkStopped,
    // out of an entered screen, then g_afterLeave
    Leave,
    ConsoleEnter, ConsoleFocus, ConsoleTalkKey, ConsoleTalkQuiet, ConsoleMute, ConsoleMuteQuiet,
    DeskEnter, DeskUp,
    LaptopEnter, LaptopUp, LaptopPage, LaptopFocus, LaptopPress, LaptopJudge,
    MuteOn, MuteOnJudge, MuteOff, MuteOffJudge,
    Done
};

std::atomic<bool> g_hosting{false};
Step        g_step = Step::Start;
Step        g_afterTalk = Step::Done;
Step        g_afterLeave = Step::Done;
const char* g_where = "";
uint64_t    g_stepMs = 0;
int         g_ticks = 0;         // this step's ticks
bool        g_inScreen = false;  // the drill entered an interface and has not left it
int         g_way = 0;           // the laptop's focusing way: 0 the user focus, 1 the widget interaction
bool        g_afterLaptop = false;   // the desk's second leg: the laptop left another user's focus on its field
bool        g_laptopTyped = false;   // the laptop's field took a letter in one of the ways, so its refusal was judged
bool        g_mutedBefore = false;

// The press being judged.
struct Press {
    VK::Key     key = VK::Key::Talk;
    unsigned    vk = 0;          // 0: no key is down
    VK::Seen    before;
    void*       box = nullptr;   // the field whose text is watched
    std::string textBefore;
    bool        judged = false, taken = false;
    int         judgedAt = 0;    // the step's tick at the judgement
    U::TextFocus focus;          // what the text fields said then
    long long   us = 0;          // and what asking them cost
};
Press g_press;

bool Armed() {
    static const bool s = CF::ResolveFlag(CR::rows::voice_key_drill);
    return s;
}

// The two key rows the run writes, as the config held them.
struct Row {
    const CR::StringRow* row;
    const char*          want;
    std::string          token;
    bool                 saved = false;
};
Row g_rows[] = {{&CR::rows::voice_ptt_key, "G", {}}, {&CR::rows::voice_mute_key, "M", {}}};

bool WriteKeys() {
    for (Row& r : g_rows) {
        r.token = CF::ResolveString(*r.row);
        r.saved = true;
        if (CF::SetValue(*r.row, r.want) == CF::SetResult::Refused) return false;
    }
    return true;
}

void RestoreKeys() {
    for (Row& r : g_rows) {
        if (!r.saved) continue;
        r.saved = false;
        if (r.token == (r.row->row->defS ? r.row->row->defS : "")) CF::ResetValue(*r.row);
        else CF::SetValue(*r.row, r.token.c_str());
    }
}

void Go(Step s) {
    g_step = s;
    g_stepMs = ::GetTickCount64();
    g_ticks = 0;
}

void Release() {
    if (g_press.vk) GW::PostKeyUp(g_press.vk);
    g_press.vk = 0;
}

void* Me() { return coop::players::Registry::Get().Local(); }

// The verdict, said once; a held key, the entered screen, the drill's keys and the rows are put back first.
void Finish(RV::Outcome o, const char* fmt, ...) {
    Release();
    if (g_inScreen) DS::ForceExitInterface(Me());
    g_inScreen = false;
    VK::SetDrillKeys(false);
    RestoreKeys();
    char what[256];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(what, sizeof(what), fmt, args);
    va_end(args);
    RV::Say(kTag, o, "%s", what);
    Go(Step::Done);
}

void Within(const char* what, uint64_t boundMs = kStepBoundMs) {
    if (::GetTickCount64() - g_stepMs > boundMs) Finish(RV::Outcome::Invalid, "%s within the bound", what);
}

bool Transmitting() {
    const VC::VoiceIcon icon = VC::LocalHudIcon();
    return icon == VC::VoiceIcon::Talking || icon == VC::VoiceIcon::Whispering || icon == VC::VoiceIcon::Radio;
}

// The object `obj`'s member `name` points at, or null.
void* Member(void* obj, const wchar_t* name) {
    if (!obj) return nullptr;
    const int32_t off = R::FindPropertyOffset(R::ClassOf(obj), name);
    if (off < 0) return nullptr;
    void* const value = *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(obj) + off);
    return value && R::IsLive(value) ? value : nullptr;
}

std::wstring TextOf(void* box) {
    void* const fn = box ? R::FindFunction(R::ClassOf(box), L"GetText") : nullptr;
    if (!fn) return {};
    ue_wrap::ParamFrame f(fn);
    uint8_t text[ue_wrap::ftext_utils::kFTextSize] = {};
    if (!f.valid() || !ue_wrap::Call(box, f) || !f.GetRaw(L"ReturnValue", text, static_cast<int32_t>(sizeof(text)))) return {};
    return ue_wrap::ftext_utils::FTextToString(text);
}

std::string Narrow(const std::wstring& w) {
    std::string out;
    out.reserve(w.size());
    for (wchar_t c : w) out.push_back(c < 0x80 ? static_cast<char>(c) : '?');
    return out;
}

// A field as the log names it: the class of the widget that holds it, and its own name.
std::string FieldName(void* field) {
    if (!field || !R::IsLive(field)) return "none";
    void* const tree = R::OuterOf(field);
    void* const owner = tree ? R::OuterOf(tree) : nullptr;
    const std::wstring holder = owner ? R::ClassNameOf(owner) + L"." : L"";
    return Narrow(holder + R::ToString(R::NameOf(field)));
}

// Posts `vk`'s press. False, with the verdict said, when there is no window to post to.
bool Down(VK::Key key, unsigned vk, void* box) {
    g_press = Press{};
    g_press.key = key;
    g_press.before = VK::SeenOf(key);
    g_press.box = box;
    g_press.textBefore = Narrow(TextOf(box));
    if (!GW::PostKeyDown(vk)) {
        Finish(RV::Outcome::Invalid, "the game window was not found to post the key to");
        return false;
    }
    g_press.vk = vk;
    return true;
}

// True once the press was taken or refused. The text fields are asked at that moment, for the log.
bool Judged() {
    if (g_press.judged) return true;
    const VK::Seen now = VK::SeenOf(g_press.key);
    if (now.taken == g_press.before.taken && now.refused == g_press.before.refused) return false;
    g_press.judged = true;
    g_press.taken = now.taken != g_press.before.taken;
    g_press.judgedAt = g_ticks;
    void* const player = Me();
    const auto t0 = std::chrono::steady_clock::now();
    U::TextFieldFocused(DS::ReadActiveInterface(player), &g_press.focus);
    g_press.us = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count();
    return true;
}

bool SettledSinceJudged() { return g_press.judged && g_ticks - g_press.judgedAt >= kSettleTicks; }

bool TextGrew() { return TextOf(g_press.box).size() > g_press.textBefore.size(); }

void LogPress() {
    UE_LOGI("voice_key_drill: %s: %c %s, field '%s' user0=%d anyUser=%d ifaceAny=%d, asked %d fields, %lld us, "
            "text '%s' -> '%s'",
            g_where, static_cast<char>(g_press.vk), !g_press.judged ? "not judged" : g_press.taken ? "taken" : "refused",
            FieldName(g_press.focus.widget).c_str(), g_press.focus.user0 ? 1 : 0, g_press.focus.anyUser ? 1 : 0,
            g_press.focus.ifaceAny ? 1 : 0, g_press.focus.asked, g_press.us,
            ue_wrap::log::Text(g_press.textBefore).c_str(), ue_wrap::log::Text(Narrow(TextOf(g_press.box))).c_str());
}

// The talk key taken, sent and let go, said as `where`; then `after`.
void Talk(const char* where, Step after) {
    g_where = where;
    g_afterTalk = after;
    Go(Step::TalkPress);
}

void LeaveScreen(Step after) {
    g_afterLeave = after;
    DS::ForceExitInterface(Me());
    Go(Step::Leave);
}

bool Enter(void* widget) {
    if (!widget || !DS::EnterInterface(Me(), widget)) return false;
    g_inScreen = true;
    return true;
}

// Opens the page `field` stands on, in every switcher above it: a field of a page that is not up takes no focus. False when
// it stands in none.
bool ShowPageOf(void* field) {
    bool inPage = false;
    void* child = field;
    for (void* panel = U::WidgetParent(child); panel; panel = U::WidgetParent(child)) {
        if (R::ClassNameOf(panel) == L"WidgetSwitcher") {
            const int32_t page = U::IndexOfChild(panel, child);
            if (!U::SwitcherSetIndex(panel, page)) return false;
            UE_LOGI("voice_key_drill: page %d of the laptop's '%s' is shown", page, Narrow(R::ToString(R::NameOf(panel))).c_str());
            inPage = true;
        }
        child = panel;
    }
    return inPage;
}

// Gives the laptop's search field the focus in the run's way. False, with the verdict said, when it cannot be done.
bool FocusSearch(void* box) {
    if (g_way == 0) {
        if (U::SetUserFocus(box)) return true;
        Finish(RV::Outcome::Invalid, "the laptop's search field took no user focus call");
        return false;
    }
    void* const interaction = Member(Me(), L"WidgetInteraction");
    void* const fn = interaction ? R::FindDispatchFunctionCached(R::ClassOf(interaction), L"SetFocus") : nullptr;
    if (fn) {
        ue_wrap::ParamFrame f(fn);
        if (f.Set<void*>(L"FocusWidget", box) && ue_wrap::Call(interaction, f)) return true;
    }
    Finish(RV::Outcome::Invalid, "the player's widget interaction could not focus the field");
    return false;
}

void StepTalk() {
    switch (g_step) {
    case Step::TalkPress:
        if (g_ticks >= kSettleTicks && Down(VK::Key::Talk, kTalkVk, nullptr)) Go(Step::TalkJudge);
        return;
    case Step::TalkJudge:
        if (!Judged()) return Within("the talk key's press was not judged");
        LogPress();
        if (!g_press.taken) return Finish(RV::Outcome::Fail, "G %s was refused", g_where);
        Go(Step::TalkSpeaking);
        return;
    case Step::TalkSpeaking:
        if (!Transmitting()) return Within("the microphone did not transmit");
        Release();
        Go(Step::TalkStopped);
        return;
    case Step::TalkStopped:
        if (Transmitting()) return Within("the microphone did not stop");
        UE_LOGI("voice_key_drill: %s: the microphone transmitted while G was held and stopped at its release", g_where);
        if (g_inScreen) LeaveScreen(g_afterTalk);
        else Go(g_afterTalk);
        return;
    default:
        return;
    }
}

void StepConsole() {
    void* const term = ue_wrap::sat_console::LocalTerminal();
    switch (g_step) {
    case Step::ConsoleEnter: {
        void* panel = nullptr;
        void* other = nullptr;
        if (!SAT::DrillPanels(panel, other) || !SAT::EnterConsole(panel)) return Within("the server console was not entered");
        g_inScreen = true;
        g_where = "at the server console";
        Go(Step::ConsoleFocus);
        return;
    }
    case Step::ConsoleFocus: {
        void* const box = Member(term, L"EditableTextBox");
        bool focused = false;
        // The terminal's own Enter comes some ticks after the entry and focuses the box.
        if (!box || !U::HoldsUserFocus(box, focused) || !focused || g_ticks < kSettleTicks)
            return Within("the console's text box was not focused");
        if (Down(VK::Key::Talk, kTalkVk, box)) Go(Step::ConsoleTalkKey);
        return;
    }
    case Step::ConsoleTalkKey: {
        const bool judged = Judged();
        const bool grew = TextGrew();
        if (!judged || !grew) {
            if (::GetTickCount64() - g_stepMs <= kStepBoundMs) return;
            LogPress();
            return Finish(RV::Outcome::Invalid, "%s", grew ? "G was not judged at the console" : "the field took no letter");
        }
        LogPress();
        if (g_press.taken) return Finish(RV::Outcome::Fail, "G typed at the server console was taken");
        Go(Step::ConsoleTalkQuiet);
        return;
    }
    case Step::ConsoleTalkQuiet:
        if (Transmitting()) return Finish(RV::Outcome::Fail, "the microphone transmitted on a G typed at the server console");
        if (g_ticks < kQuietTicks) return;
        Release();
        g_mutedBefore = VC::Muted();
        Go(Step::ConsoleMute);
        return;
    case Step::ConsoleMute:
        if (g_ticks >= kSettleTicks && Down(VK::Key::Mute, kMuteVk, Member(term, L"EditableTextBox")))
            Go(Step::ConsoleMuteQuiet);
        return;
    case Step::ConsoleMuteQuiet:
        if (!Judged()) return Within("the mute key's press was not judged at the console");
        if (!SettledSinceJudged()) return;
        LogPress();
        if (g_press.taken) return Finish(RV::Outcome::Fail, "M typed at the server console was taken");
        if (VC::Muted() != g_mutedBefore) return Finish(RV::Outcome::Fail, "M typed at the server console changed the mute");
        Release();
        LeaveScreen(Step::DeskEnter);   // the desk comes right after the console: a focus left behind is still there
        return;
    default:
        return;
    }
}

void StepDesk() {
    switch (g_step) {
    case Step::DeskEnter:
        if (!ue_wrap::console_desk::EnsureResolved() || !Enter(ue_wrap::console_desk::AtlasWidget()))
            return Within("the signal desk's atlas was not entered");
        Go(Step::DeskUp);
        return;
    case Step::DeskUp:
        if (DS::ReadActiveInterface(Me()) != ue_wrap::console_desk::AtlasWidget())
            return Within("the signal desk's atlas did not become the interface");
        Talk(g_afterLaptop ? "at the signal desk's atlas after the laptop" : "at the signal desk's atlas",
             g_afterLaptop ? Step::MuteOn : Step::LaptopEnter);
        return;
    default:
        return;
    }
}

void StepLaptop() {
    void* const laptop = ue_wrap::laptop_widget::Widget();
    void* const box = Member(laptop, L"EditableTextBox_search");
    switch (g_step) {
    case Step::LaptopEnter:
        if (!box || !Enter(laptop)) return Within("the laptop was not entered");
        g_where = g_way == 0 ? "the laptop's search field, user focus" : "the laptop's search field, widget interaction";
        Go(Step::LaptopUp);
        return;
    case Step::LaptopUp:
        if (DS::ReadActiveInterface(Me()) != laptop || g_ticks < kSettleTicks) return Within("the laptop did not become the interface");
        if (!ShowPageOf(box)) return Finish(RV::Outcome::Invalid, "the page of the laptop's search field was not found");
        Go(Step::LaptopPage);
        return;
    case Step::LaptopPage:
        if (g_ticks >= kSettleTicks) Go(Step::LaptopFocus);   // the page is laid out before a field of it takes the focus
        return;
    case Step::LaptopFocus:
        if (!box) return Within("the laptop's search field was gone");
        if (FocusSearch(box)) Go(Step::LaptopPress);
        return;
    case Step::LaptopPress:
        if (g_ticks >= kSettleTicks && Down(VK::Key::Talk, kTalkVk, box)) Go(Step::LaptopJudge);
        return;
    case Step::LaptopJudge:
        if (!Judged()) return Within("the talk key's press was not judged at the laptop");
        if (!SettledSinceJudged()) return;
        LogPress();
        if (!TextGrew()) {
            UE_LOGI("voice_key_drill: %s: a measurement, the field took no letter and the press was %s", g_where,
                    g_press.taken ? "taken" : "refused");
        } else if (g_press.taken) {
            return Finish(RV::Outcome::Fail, "G typed into %s was taken", g_where);
        } else {
            g_laptopTyped = true;
        }
        Release();
        if (g_way == 0) {
            g_way = 1;
            LeaveScreen(Step::LaptopEnter);   // entered again, so the first way's focus is off the field
        } else {
            g_afterLaptop = true;
            LeaveScreen(Step::DeskEnter);
        }
        return;
    default:
        return;
    }
}

// Back in the world: the talk key first (g_where), then the mute key on and off.
void StepMute() {
    switch (g_step) {
    case Step::MuteOn:
    case Step::MuteOff:
        if (g_ticks >= kSettleTicks && Down(VK::Key::Mute, kMuteVk, nullptr))
            Go(g_step == Step::MuteOn ? Step::MuteOnJudge : Step::MuteOffJudge);
        return;
    case Step::MuteOnJudge:
    case Step::MuteOffJudge: {
        const bool on = g_step == Step::MuteOnJudge;
        if (!Judged()) return Within("the mute key's press was not judged in the world");
        LogPress();
        if (!g_press.taken) return Finish(RV::Outcome::Fail, "M in the world was refused");
        if (VC::Muted() != (on ? !g_mutedBefore : g_mutedBefore))
            return Finish(RV::Outcome::Fail, "M was taken and the mute did not %s", on ? "go on" : "come off");
        Release();
        if (on) {
            Go(Step::MuteOff);
        } else if (!g_laptopTyped) {
            Finish(RV::Outcome::Invalid, "the laptop's search field took no letter in either way, so nothing was judged there");
        } else {
            Finish(RV::Outcome::Pass, "G typed at the server console and the laptop was refused, and M at the console; G was "
                                      "taken at the signal desk and in the world, M mutes and unmutes");
        }
        return;
    }
    default:
        return;
    }
}

void StepHost(coop::net::Session& session) {
    switch (g_step) {
    case Step::Start:
        if (!CF::ResolveFlag(CR::rows::voice_enabled) || !CF::ResolveFlag(CR::rows::voice_test_tone) ||
            CF::ResolveEnum(CR::rows::voice_mode) != "ptt")
            return Finish(RV::Outcome::Invalid, "the run needs voice.enabled=1, voice.test_tone=1 and voice.mode=ptt");
        if (!WriteKeys()) return Finish(RV::Outcome::Invalid, "the key rows would not take G and M");
        Go(Step::WaitClient);
        return;
    case Step::WaitClient:
        if (!session.IsSlotWorldReady(1) || !VC::MicrophoneOpen())
            return Within("the client's world or the test tone's capture was not ready", kPeerBoundMs);
        if (VC::Muted()) return Finish(RV::Outcome::Invalid, "the microphone is muted before the run");
        VK::SetDrillKeys(true);
        Talk("in the world", Step::ConsoleEnter);
        return;
    case Step::TalkPress: case Step::TalkJudge: case Step::TalkSpeaking: case Step::TalkStopped:
        return StepTalk();
    case Step::Leave:
        if (DS::ReadActiveInterface(Me()) != nullptr) return Within("the screen was not left");
        g_inScreen = false;
        // The world after the desk's second leg: the talk key, then the mute key.
        if (g_afterLeave == Step::MuteOn) {
            g_mutedBefore = VC::Muted();
            Talk("back in the world", Step::MuteOn);
        } else {
            Go(g_afterLeave);
        }
        return;
    case Step::ConsoleEnter: case Step::ConsoleFocus: case Step::ConsoleTalkKey: case Step::ConsoleTalkQuiet:
    case Step::ConsoleMute: case Step::ConsoleMuteQuiet:
        return StepConsole();
    case Step::DeskEnter: case Step::DeskUp:
        return StepDesk();
    case Step::LaptopEnter: case Step::LaptopUp: case Step::LaptopPage: case Step::LaptopFocus: case Step::LaptopPress: case Step::LaptopJudge:
        return StepLaptop();
    case Step::MuteOn: case Step::MuteOnJudge: case Step::MuteOff: case Step::MuteOffJudge:
        return StepMute();
    case Step::Done:
        return;
    }
}

}  // namespace

void Tick(coop::net::Session* session) {
    if (!Armed() || g_step == Step::Done || !g_hosting.load(std::memory_order_acquire)) return;
    if (!session || !session->running()) {
        if (g_step != Step::Start) Finish(RV::Outcome::Invalid, "the session ended during the run");
        return;
    }
    if (!Me()) return;
    ++g_ticks;
    SAT::TickEnterTail();   // the console's own Enter, a few ticks after the entry
    StepHost(*session);
}

void OnMilestone(const char* milestone) {
    if (Armed() && std::strcmp(milestone, "hosting") == 0) g_hosting.store(true, std::memory_order_release);
}

}  // namespace coop::dev::voice_key_drill

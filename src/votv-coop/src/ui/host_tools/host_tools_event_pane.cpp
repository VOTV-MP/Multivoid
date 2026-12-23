// ui/host_tools/host_tools_event_pane.cpp -- see ui/host_tools/host_tools_event_pane.h.

#include "ui/host_tools/host_tools_event_pane.h"

#include "coop/cheats/cheat_request.h"
#include "coop/dev/dev_gate.h"
#include "coop/dev/event_force.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ui/host_tools/event_binds.h"
#include "ui/host_tools/event_words.h"
#include "ui/host_tools/host_tools_rows.h"
#include "ui/native_keys.h"
#include "ui/native_screen.h"
#include "ui/native_window_frame.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"

#include <windows.h>

#include <cstdint>
#include <string>

namespace ui::host_tools::event_pane {
namespace {

namespace CH = coop::cheats;
namespace E  = ue_wrap::engine;
namespace EF = coop::dev::event_force;
namespace ET = coop::dev::event_trigger;
namespace NS = ui::native_screen;
namespace P  = ue_wrap::profile;
namespace RK = ui::host_tools::row_kit;
namespace U  = ue_wrap::umg;
namespace WC = ue_wrap::widget_click;
namespace WF = ui::native_window_frame;

constexpr float kPanePadPx = 14.f, kKeyBoxW = 280.f, kKeyBoxH = 30.f, kGapPx = 6.f;
constexpr int32_t kNamePx = 28;

enum class Ask : uint8_t { None, Run, Force };

const char* const kRiskHelp = L10N_MARK(
    "Safe: only looks, sounds or a small gift. Careful: it can bring creatures or change things in the world. Dangerous: "
    "it can wreck a save.");
const char* const kKeyHelp = L10N_MARK(
    "Click Bind, then press the key (or Ctrl, Shift or Alt with a key). A key the game already uses, such as E, or one of "
    "Multivoid's own keys, such as T for chat, is refused, so a bound key never takes one of your controls away; Ctrl, "
    "Shift or Alt with a key is allowed only when the game does not use that combination, and an event that can wreck a "
    "save takes only a Ctrl combination.");

struct Widgets {
    void* pick = nullptr;       // the sentence shown with nothing picked
    void* body = nullptr;       // everything of a picked event
    void* title = nullptr;
    void* sentence = nullptr;
    void* refusal = nullptr;
    RK::Row time, risk, state, key;
    void* timeText = nullptr;
    void* riskText = nullptr;
    void* stateText = nullptr;
    void* keyText = nullptr;    // the key box's text
    void* keyNote = nullptr;    // under the Key row: the saved binds are being checked, or are off
    void* bind = nullptr;
    void* clear = nullptr;
    void* runLine = nullptr;
    void* run = nullptr;
    void* force = nullptr;
    void* forceBox = nullptr;   // Complete now alone, collapsed without a volume
    void* askLine = nullptr;
    void* runIt = nullptr;
    void* back = nullptr;
};

Widgets g_w;
const ET::EventInfo* g_picked = nullptr;
Ask g_ask = Ask::None;
uint32_t g_askedMs = 0;         // GetTickCount() as the question took the place of the run buttons
unsigned g_earlyClicks = 0;     // clicks on the question ignored as a part of the click that raised it
int32_t g_runItAgeMs = 0;       // [dev] when the click of the last press on Run it began, from the question; below 0 before it
bool g_answerEarly = false;     // [dev] the drill's red: an early click is answered
std::string g_state;            // what the state text holds
int g_enabled = -1;             // the run buttons' enabled state, -1 never written
bool g_hasBind = false;
bool g_built = false;

std::wstring Wide(const std::string& s) { return coop::text::FromUtf8Lossy(s.data(), s.size()); }

void ShowAsk() {
    RK::SetShown(g_w.runLine, g_ask == Ask::None);
    RK::SetShown(g_w.askLine, g_ask != Ask::None);
}

void DropAsk() {
    g_ask = Ask::None;
    ShowAsk();
}

bool Dangerous() { return g_picked && g_picked->risk == ET::Risk::Dangerous; }

void Fire(Ask act) {
    if (!g_picked) return;
    if (act == Ask::Force) {
        if (coop::dev_gate::Allowed()) EF::ForceNow(g_picked->name);
    } else if (CH::CanAsk()) {
        CH::FireEvent(g_picked->name);
    }
}

void Press(Ask act) {
    if (!g_picked) return;
    if (!Dangerous()) {
        Fire(act);
        return;
    }
    g_ask = act;
    ShowAsk();
    g_askedMs = static_cast<uint32_t>(::GetTickCount());
}

void OnRun(void*, void*) { Press(Ask::Run); }
void OnForce(void*, void*) { Press(Ask::Force); }

// The question stands where the run buttons stood, so the second press of a double click on one of them lands on it.
bool ClickOnQuestionTooSoon() {
    if (g_ask == Ask::None || g_answerEarly ||
        !ui::native_keys::LeftClickTooSoon(g_askedMs, static_cast<int32_t>(::GetDoubleClickTime())))
        return false;
    ++g_earlyClicks;
    return true;
}

void OnBack(void*, void*) {
    if (!ClickOnQuestionTooSoon()) DropAsk();
}

void OnRunIt(void*, void*) {
    g_runItAgeMs = static_cast<int32_t>(ui::native_keys::LeftBurstStartMs() - g_askedMs);
    if (ClickOnQuestionTooSoon()) return;
    const Ask act = g_ask;
    DropAsk();
    if (act != Ask::None) Fire(act);
}

void OnBind(void*, void*) {
    if (!g_picked) return;
    if (event_binds::ReadBindView().capturing == g_picked->name) event_binds::CancelEventBindCapture();
    else event_binds::BeginEventBindCapture(g_picked->name);
}

void OnClear(void*, void*) {
    if (g_picked) event_binds::ClearEventBind(g_picked->name);
}

// ---- the build -----------------------------------------------------------------------------------------------------------

// A wrapped line of the pane, `left` in from its edge.
void* Line(void* column, const std::string& utf8, int32_t size, const ue_wrap::FLinearColor& colour, float top, float bottom) {
    void* const text = NS::AddText(column, Wide(utf8).c_str(), size, colour, NS::kJustLeft, 0.f);
    if (!text) return nullptr;
    WF::Face(text);
    U::SetAutoWrapText(text, true);
    NS::SetSlotPadding(NS::SlotOf(text), P::off::UVerticalBoxSlot_Padding, kPanePadPx, top, kPanePadPx, bottom);
    return text;
}

// A boxed value in `hbox`: black with the frame's grey rim, the game's own key field.
void* ValueBox(void* hbox) {
    void* const box = NS::Spawn(L"SizeBox", hbox);
    void* const frame = box ? NS::Spawn(L"Overlay", box) : nullptr;
    if (!frame) return nullptr;
    U::SetSizeBoxWidth(box, kKeyBoxW);
    U::SetSizeBoxHeight(box, kKeyBoxH);
    U::SetContent(box, frame);
    NS::AddHFill(hbox, box, 0.f, NS::kRight, NS::kCenter);
    if (!WF::FillImage(frame, nullptr, NS::Border())) return nullptr;
    void* const black = WF::FillImage(frame, nullptr, NS::Black());
    void* const text = black ? NS::AddText(frame, L"", WF::kBodyPx, NS::Accent(), NS::kJustLeft, 0.f) : nullptr;
    if (!text) return nullptr;
    NS::SetSlotPadding(NS::SlotOf(black), P::off::UOverlaySlot_Padding, 2.f, 2.f, 2.f, 2.f);
    WF::Face(text);
    U::SetSlotAlign(NS::SlotOf(text), P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kLeft, NS::kCenter);
    NS::SetSlotPadding(NS::SlotOf(text), P::off::UOverlaySlot_Padding, 10.f, 0.f, 4.f, 0.f);
    WF::Passive(frame);
    return text;
}

// A line of buttons with its own slot, so it can collapse whole.
void* ButtonLine(void* column) {
    void* const line = NS::Spawn(L"HorizontalBox", column);
    if (!line) return nullptr;
    NS::AddVFill(column, line, 0.f, NS::kFill, NS::kTop);
    NS::SetSlotPadding(NS::SlotOf(line), P::off::UVerticalBoxSlot_Padding, kPanePadPx, 12.f, 0.f, 8.f);
    return line;
}

bool BuildRows(void* column, void* buttonDonor) {
    if (!RK::Add(column, l10n::T("The game runs it"), std::string(), g_w.time) ||
        !RK::Add(column, l10n::T("Risk"), l10n::T(kRiskHelp), g_w.risk) ||
        !RK::Add(column, l10n::T("State"), std::string(), g_w.state) ||
        !RK::Add(column, l10n::T("Key"), l10n::T(kKeyHelp), g_w.key))
        return false;
    g_w.timeText = RK::Text(g_w.time.controls, std::string(), false);
    g_w.riskText = RK::Text(g_w.risk.controls, std::string(), false);
    g_w.stateText = RK::Text(g_w.state.controls, std::string(), false);
    g_w.keyText = ValueBox(g_w.key.controls);
    g_w.bind = RK::AddButton(g_w.key.controls, buttonDonor, l10n::T("Bind"), kGapPx);
    g_w.clear = RK::AddButton(g_w.key.controls, buttonDonor, l10n::T("Clear"), kGapPx);
    g_w.keyNote = Line(g_w.key.box, std::string(), WF::kBodyPx, NS::Dim(), 4.f, 4.f);
    return g_w.timeText && g_w.riskText && g_w.stateText && g_w.keyText && g_w.bind && g_w.clear && g_w.keyNote;
}

bool BuildButtons(void* column, void* buttonDonor) {
    g_w.runLine = ButtonLine(column);
    g_w.run = g_w.runLine ? RK::AddButton(g_w.runLine, buttonDonor, l10n::T("Run event")) : nullptr;
    g_w.forceBox = g_w.run ? NS::Spawn(L"HorizontalBox", g_w.runLine) : nullptr;   // collapses without a volume
    if (!g_w.forceBox) return false;
    NS::AddHFill(g_w.runLine, g_w.forceBox, 0.f, NS::kLeft, NS::kCenter);
    g_w.force = RK::AddButton(g_w.forceBox, buttonDonor, l10n::T("Complete now"), kGapPx);
    g_w.askLine = g_w.force ? ButtonLine(column) : nullptr;
    void* const question = g_w.askLine ? RK::Text(g_w.askLine, l10n::T("This can wreck a save."), false) : nullptr;
    if (!question) return false;
    E::SetTextBlockColor(question, NS::Bad());
    g_w.runIt = RK::AddButton(g_w.askLine, buttonDonor, l10n::T("Run it"), 2.f * kGapPx);
    g_w.back = RK::AddButton(g_w.askLine, buttonDonor, l10n::T("Back"), kGapPx);
    return g_w.runIt && g_w.back;
}

// ---- what it shows -------------------------------------------------------------------------------------------------------

void ShowEvent() {
    RK::SetShown(g_w.pick, !g_picked);
    RK::SetShown(g_w.body, g_picked != nullptr);
    if (!g_picked) return;
    RK::SetText(g_w.title, g_picked->name);
    RK::SetText(g_w.sentence, l10n::T(g_picked->what));
    char when[96] = {};
    if (g_picked->dayZ >= 0)
        l10n::Fmt(when, sizeof(when), l10n::T("day %1$d, %2$s"), g_picked->dayZ + 1,
                  event_words::EventTimeText(g_picked->time));
    RK::SetText(g_w.timeText, g_picked->dayZ >= 0 ? std::string(when) : std::string(event_words::EventTimeText(g_picked->time)));
    const char* const word = g_picked->risk == ET::Risk::Dangerous ? l10n::T("Dangerous")
                             : g_picked->risk == ET::Risk::Caution ? l10n::T("Careful") : l10n::T("Safe");
    RK::SetText(g_w.riskText, word);
    E::SetTextBlockColorDispatch(g_w.riskText, g_picked->risk == ET::Risk::Dangerous ? NS::Bad()
                                               : g_picked->risk == ET::Risk::Caution ? NS::Amber() : NS::Text());
}

// The volume of one of the fourteen events that arm one. Native code writes it with no signal, so it is read while the
// pane is up (event_force limits the walk to once a second).
void ReadState(bool authority) {
    const EF::BoxStatus box = authority && g_picked ? EF::StatusFor(g_picked->name) : EF::BoxStatus{};
    if (box.hasBox) EF::RequestRefresh();
    RK::SetShown(g_w.state.box, box.hasBox);
    RK::SetShown(g_w.forceBox, box.hasBox);
    if (!box.hasBox) return;
    const char* const text = !box.resolved ? l10n::T("Volume unknown")
                             : box.shots == 0 ? l10n::T("Fired")
                             : box.armed ? l10n::T("Armed: walk in, or press Complete now")
                                         : l10n::T("Waits for a volume");
    if (g_state == text) return;
    g_state = text;
    RK::SetText(g_w.stateText, g_state);
}

}  // namespace

bool Build(void* column, void* buttonDonor) {
    g_w = Widgets{};
    g_w.pick = Line(column, l10n::T("Pick an event from the list."), WF::kBodyPx, NS::Dim(), 10.f, 4.f);
    g_w.body = g_w.pick ? NS::Spawn(L"VerticalBox", column) : nullptr;
    if (!g_w.body) return false;
    NS::AddVFill(column, g_w.body, 0.f, NS::kFill, NS::kTop);
    g_w.title = Line(g_w.body, std::string(), kNamePx, NS::Text(), 10.f, 4.f);
    g_w.sentence = g_w.title ? Line(g_w.body, std::string(), WF::kBodyPx, NS::Text(), 0.f, 8.f) : nullptr;
    if (!g_w.sentence) return false;
    RK::Rule(g_w.body);
    if (!BuildRows(g_w.body, buttonDonor) || !BuildButtons(g_w.body, buttonDonor)) return false;
    g_w.refusal = Line(column, std::string(), WF::kBodyPx, NS::Bad(), 8.f, 4.f);
    if (!g_w.refusal) return false;
    g_built = WC::BindClicked(g_w.bind, &OnBind) && WC::BindClicked(g_w.clear, &OnClear) &&
              WC::BindClicked(g_w.run, &OnRun) && WC::BindClicked(g_w.force, &OnForce) &&
              WC::BindClicked(g_w.runIt, &OnRunIt) && WC::BindClicked(g_w.back, &OnBack);
    return g_built;
}

void Pick(const ET::EventInfo* event) {
    if (!g_built) return;
    if (event != g_picked) {
        event_binds::CancelEventBindCapture();
        g_picked = event;
        g_state.clear();
    }
    DropAsk();
    ShowEvent();
    ShowBinds();
}

void ShowBinds() {
    if (!g_built) return;
    const event_binds::BindView binds = event_binds::ReadBindView();
    const std::string name = g_picked ? std::string(g_picked->name) : std::string();
    const auto bound = binds.keyText.find(name);
    g_hasBind = bound != binds.keyText.end();
    RK::SetText(g_w.keyText, !name.empty() && binds.capturing == name ? std::string(l10n::T("Press a key, Esc cancels"))
                             : g_hasBind ? bound->second : std::string(l10n::T("not set")));
    U::SetWidgetEnabled(g_w.clear, g_hasBind);
    const char* const note = binds.checking ? l10n::T("Checking your saved keybinds against the game's keys...")
                             : binds.unavailable
                                 ? l10n::T("Your saved keybinds are off: the game's own key list could not be read.")
                                 : nullptr;
    if (note) RK::SetText(g_w.keyNote, note);
    RK::SetShown(g_w.keyNote, note != nullptr);
    const std::string refusal = binds.refusal.Active() ? event_words::EventRefusalText(binds.refusal) : std::string();
    RK::SetText(g_w.refusal, refusal);
    RK::SetShown(g_w.refusal, !refusal.empty());
}

bool Read(bool authority) {
    if (!g_built) return true;
    const bool canAsk = CH::CanAsk();
    const int enabled = canAsk ? 1 : 0;
    if (enabled != g_enabled) {
        g_enabled = enabled;
        U::SetWidgetEnabled(g_w.run, canAsk);
        U::SetWidgetEnabled(g_w.runIt, canAsk);
        U::SetWidgetEnabled(g_w.force, canAsk);
    }
    ReadState(authority);
    return canAsk;
}

void Leave() {
    if (!g_built) return;
    event_binds::CancelEventBindCapture();
    DropAsk();
}

void Forget() {
    for (void* button : {g_w.bind, g_w.clear, g_w.run, g_w.force, g_w.runIt, g_w.back})
        if (button) WC::Unbind(button);
    g_w = Widgets{};
    g_picked = nullptr;
    g_ask = Ask::None;
    g_state.clear();
    g_enabled = -1;
    g_hasBind = false;
    g_built = false;
}

const char* DevPicked() { return g_picked ? g_picked->name : ""; }
void* DevRunButton() { return g_w.run; }
void* DevForceButton() { return g_w.force; }
void* DevRunItButton() { return g_w.runIt; }
void* DevBackButton() { return g_w.back; }
void* DevBindButton() { return g_w.bind; }
void* DevClearButton() { return g_w.clear; }
bool DevAsking() { return g_ask != Ask::None; }
unsigned DevEarlyClicks() { return g_earlyClicks; }
int DevRunItAgeMs() { return g_runItAgeMs; }
void DevAnswerEarly(bool answer) { g_answerEarly = answer; }
bool DevQuestionTakesClicks() {
    const uint32_t wait = ::GetDoubleClickTime();
    return g_ask != Ask::None && static_cast<uint32_t>(::GetTickCount()) - g_askedMs >= wait &&
           ui::native_keys::MsSinceLeftPress() >= wait;
}

}  // namespace ui::host_tools::event_pane

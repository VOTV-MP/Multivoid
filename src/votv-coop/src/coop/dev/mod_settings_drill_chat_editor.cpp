// coop/dev/mod_settings_drill_chat_editor.cpp -- the mod-settings drill's chateditor arm: the channel editor behind
// [Set up...] (ui/chat/chat_editor), driven with posted clicks and keys. It opens the editor on Role play, adds a channel,
// types its name, gives it a sign, reads the sentences, takes its picture, makes a fault (two alike names) and finds Done
// off with the fault said, mends it and presses Done. Then it picks another preset over the edited table and presses the
// page's Apply (the file holds that preset and the table), picks Your own and applies again, and judges the file and the
// running table. It runs on the chat arms' stage (mod_settings_drill_chat_stage.cpp). The red arm
// (mod_settings_drill_red=chat_editor_check_off) lets Done work on a table with a fault.

#include "mod_settings_drill_detail.h"

#include "coop/comms/chat_channels.h"
#include "coop/comms/chat_channels_file.h"
#include "coop/server_profile/chat_choice.h"
#include "coop/comms/chat_table.h"
#include "coop/comms/chat_words.h"
#include "coop/config/config.h"
#include "coop/dev/host_tools_drill_input.h"
#include "coop/session/rig_verdict.h"
#include "coop/text/utf8_codec.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/widget_state.h"
#include "ui/chat/chat_editor.h"
#include "ui/mod_settings/mod_settings.h"
#include "ui/mod_settings/mod_settings_calls.h"   // GetText

#include <windows.h>

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace coop::dev::mod_settings_drill::detail::chat_editor {
namespace {

namespace CC = coop::chat_channels;
namespace CF = coop::chat_channels_file;
namespace CH = coop::chat_choice;
namespace CW = coop::chat_words;
namespace ED = ui::chat_editor;
namespace PI = coop::dev::host_tools_drill::input;   // posted input; IN is a Windows macro
namespace MS = ui::mod_settings;
namespace RV = coop::rig_verdict;
namespace U  = ue_wrap::umg;

constexpr const char* kVerdictTag = "mod-settings-chateditor";
constexpr const char* kSetUp = "chat_setup";
constexpr const char* kName = "Trade";
constexpr const char* kTaken = "Everyone";   // the word of Role play's second channel
constexpr size_t kAdded = 3;                 // Role play has three channels, so the added one is the fourth
constexpr CC::Preset kOther = CC::Preset::NearbyAndEveryone;   // picked over the edited table before the first Apply

// Every wait is bounded from the step's own start and ends INVALID naming the step.
constexpr uint64_t kBoundMs = 60000;
// Ticks an effect may take to reach the screen once its cause has happened: after them it never will.
constexpr int kFollowTicks = 30;
constexpr uint64_t kShotHoldMs = 2500;       // the screen stands still while the rig captures it

enum class Step {
    Begin, ToRow, SetUp, Opened, Add, Caret, Typed, Sign, Shot, FaultBox, FaultCaret, Faulted, Mended, PressDone,
    Applied, AppliedOwn, Done
};

const char* StepName(Step s) {
    switch (s) {
    case Step::Begin:      return "the screen";
    case Step::ToRow:      return "the Chat channels row in view";
    case Step::SetUp:      return "the press on Set up...";
    case Step::Opened:     return "the editor";
    case Step::Add:        return "the press on Add a channel";
    case Step::Caret:      return "the caret in the new name";
    case Step::Typed:      return "the typed name";
    case Step::Sign:       return "the press on the new channel's sign";
    case Step::Shot:       return "the picture";
    case Step::FaultBox:   return "the press on the name";
    case Step::FaultCaret: return "the caret in the name";
    case Step::Faulted:    return "the alike name";
    case Step::Mended:     return "the mended name";
    case Step::PressDone:  return "the press on Done";
    case Step::Applied:    return "Apply's handler after another preset";
    case Step::AppliedOwn: return "Apply's handler after Your own";
    case Step::Done:       return "nothing";
    }
    return "?";
}

// Game thread only: the drill's frame tail.
Step       g_step = Step::Begin;
uint64_t   g_stepMs = 0;
int        g_ticks = 0;          // ticks an effect has been waited for in this step
bool       g_requested = false;  // the scroll was asked for
MS::Counts g_before;

void Go(Step s) {
    g_step = s;
    g_stepMs = ::GetTickCount64();
    g_ticks = 0;
    PI::Forget();
}

void Finish(RV::Outcome o, const char* what) {
    ED::DevCheckOff(false);
    ED::Close("the drill ended");
    chat::PutBack();
    if (MS::Built()) MS::DevDropStage();
    PI::Release();
    const char* word = o == RV::Outcome::Pass ? "PASS" : o == RV::Outcome::Fail ? "FAIL" : "INVALID";
    UE_LOGI("%s: VERDICT %s %s%s%s", kTag, kVerdictTag, word, what[0] ? " " : "", what);
    RV::Say(kVerdictTag, o, "%s", what);
    Go(Step::Done);
}

void FinishF(RV::Outcome o, const char* fmt, ...) {
    char buf[512];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    Finish(o, buf);
}

// True once the click on `widget` has been handled to its end; a click that cannot be made ends the run INVALID.
bool Click(void* widget, const char* what) {
    const char* invalid = nullptr;
    if (PI::Press(widget, what, invalid)) {
        PI::Forget();
        return true;
    }
    if (invalid) FinishF(RV::Outcome::Invalid, "%s: %s", what, invalid);
    return false;
}

// Role play with the channel the drill adds: its name, the first sign no other channel has, its own tab, over the head.
CC::Table Want() {
    CC::Table t = CC::RowsOf(CC::Preset::RolePlay);
    CC::Channel added;
    added.name = kName;
    added.tab = true;
    added.overhead = true;
    for (const char sign : CC::kSigns) {
        bool taken = false;
        for (const CC::Channel& c : t.rows) taken = taken || c.sign == sign;
        if (taken) continue;
        added.sign = sign;
        break;
    }
    t.rows.push_back(added);
    return t;
}

std::string Lines(const ED::DevParts& p) {
    std::string out;
    for (int i = 0; i < p.lines; ++i) {
        std::wstring text;
        ui::mod_settings::calls::GetText(p.words[static_cast<size_t>(i)], L"TextBlock", L"GetText", text);
        out += (i ? "\n" : "") + coop::text::ToUtf8(text);
    }
    return out;
}

std::string Joined(const std::vector<std::string>& lines) {
    std::string out;
    for (const std::string& line : lines) out += (out.empty() ? "" : "\n") + line;
    return out;
}

// The editor shows `want`, and Done is as enabled as `on` says.
bool Shows(const ED::DevParts& p, const std::string& want, bool on, const char* otherwise) {
    const std::string have = Lines(p);
    if (have != want) {
        FinishF(RV::Outcome::Fail, "the editor says '%s' where '%s' was due", have.c_str(), want.c_str());
        return false;
    }
    const auto enabled = U::WidgetIsEnabled(p.done);
    if (!enabled) {
        Finish(RV::Outcome::Invalid, "Done's state did not read");
        return false;
    }
    if (*enabled != on) {
        Finish(RV::Outcome::Fail, otherwise);
        return false;
    }
    return true;
}

// The editor shows the sentences of the table the drill has built, and Done answers.
bool Reads(const ED::DevParts& p) {
    return Shows(p, Joined(CW::Sentences(Want())), true, "Done is off for a table with no fault");
}

// The effect of a step that is over is on the screen, or the step is waited for, up to kFollowTicks ticks.
bool Came(bool there, const char* otherwise) {
    if (there) return true;
    if (++g_ticks > kFollowTicks) Finish(RV::Outcome::Fail, otherwise);
    return false;
}

// Picks `preset` on the Chat row and presses the page's Apply. False with the run ended.
bool PickAndApply(CC::Preset preset) {
    const std::string word = CF::WordOfPreset(preset);
    std::string staged;
    if (!MS::DevPickNamed("chat_preset", word)) {
        Finish(RV::Outcome::Invalid, "the Chat row could not be picked");
        return false;
    }
    if (!MS::NamedStagedToken("chat_preset", staged) || staged != word) {
        FinishF(RV::Outcome::Fail, "the pick of '%s' left '%s' staged", word.c_str(), staged.c_str());
        return false;
    }
    g_before = MS::Seen();
    if (!MS::DevPressApply()) {
        Finish(RV::Outcome::Invalid, "the screen's Apply handler could not be called");
        return false;
    }
    return true;
}

// Done handed the table to the page and wrote nothing; then another preset is picked and applied.
void AfterDone() {
    ED::DevParts p;
    if (ED::DevRead(p)) {
        Finish(RV::Outcome::Fail, "Done was pressed and the editor is still open");
        return;
    }
    std::string staged;
    if (!MS::NamedStagedToken("chat_preset", staged) || staged != "own") {
        FinishF(RV::Outcome::Fail, "after Done '%s' is staged, not 'own'", staged.c_str());
        return;
    }
    const CF::Stored stored = CF::Read(CH::Folder()).stored;
    if (stored.preset != CC::Preset::RolePlay || stored.own) {
        Finish(RV::Outcome::Fail, "Done wrote chat.json before Apply");
        return;
    }
    if (PickAndApply(kOther)) Go(Step::Applied);
}

bool Hosting() { return coop::config::SessionLayerSide() == coop::config::SessionSide::Host; }

// The preset picked over the edited table is the one that runs, and the table is written with it.
void JudgeKept() {
    const CF::Stored stored = CF::Read(CH::Folder()).stored;
    if (stored.preset != kOther || !stored.own || !CC::SameRows(*stored.own, Want())) {
        FinishF(RV::Outcome::Fail, "after Apply of another preset the file says '%s' and does not hold the edited own table",
                CF::WordOfPreset(stored.preset));
        return;
    }
    if (Hosting() && !CC::SameRows(*coop::chat_table::Current(), CC::RowsOf(kOther))) {
        Finish(RV::Outcome::Fail, "after Apply of another preset the running table is not that preset's");
        return;
    }
    if (PickAndApply(CC::Preset::Own)) Go(Step::AppliedOwn);
}

void Judge() {
    const CF::Stored stored = CF::Read(CH::Folder()).stored;
    if (stored.preset != CC::Preset::Own || !stored.own || !CC::SameRows(*stored.own, Want())) {
        FinishF(RV::Outcome::Fail, "after Apply the file says '%s' and does not hold the table as built",
                CF::WordOfPreset(stored.preset));
        return;
    }
    if (Hosting() && !CC::SameRows(*coop::chat_table::Current(), Want())) {
        Finish(RV::Outcome::Fail, "after Apply the running table is not the table as built");
        return;
    }
    Finish(RV::Outcome::Pass, "the editor adds and names a channel and says what the table does; a fault puts Done off; "
                              "Done stages, and Apply keeps the table under another preset and runs it under Your own");
}

void Tick() {
    if (g_step == Step::Done) return;
    if (g_stepMs == 0) g_stepMs = ::GetTickCount64();
    if (::GetTickCount64() - g_stepMs > kBoundMs) {
        FinishF(RV::Outcome::Invalid, "timed out waiting for %s", StepName(g_step));
        return;
    }
    if (!MS::Built()) {
        Finish(RV::Outcome::Invalid, "the settings screen was destroyed while the drill ran");
        return;
    }
    ED::DevParts p;
    const bool open = ED::DevRead(p);
    if (g_step > Step::Opened && g_step < Step::PressDone && !open) {
        Finish(RV::Outcome::Fail, "the editor closed by itself");
        return;
    }
    switch (g_step) {
    case Step::Begin: {
        CF::Stored start = chat::Take();
        start.preset = CC::Preset::RolePlay;
        start.own.reset();   // no own table is stored, so Done has nothing to ask about
        if (!CH::Write(start)) {
            Finish(RV::Outcome::Invalid, "the server's chat.json could not be written");
            return;
        }
        MS::DevDropStage();
        if (RedNow() == RedArm::ChatEditorCheckOff) ED::DevCheckOff(true);
        Go(Step::ToRow);
        return;
    }
    case Step::ToRow: {
        const char* why = "";
        const Pace pace = scroll::ToTop(MS::Scroll(), MS::NamedRow(kSetUp), g_requested, "the Chat channels row", why);
        if (pace == Pace::Invalid) Finish(RV::Outcome::Invalid, why);
        else if (pace == Pace::Done) Go(Step::SetUp);
        return;
    }
    case Step::SetUp:
        if (Click(MS::NamedControl(kSetUp), "the Set up... button")) Go(Step::Opened);
        return;
    case Step::Opened:
        if (!Came(open, "the press on Set up... opened no editor") || !p.takesClicks) return;
        if (p.rows != static_cast<int>(kAdded)) {
            FinishF(RV::Outcome::Fail, "the editor opened on Role play shows %d channels, not %zu", p.rows, kAdded);
            return;
        }
        Go(Step::Add);
        return;
    case Step::Add:
        if (!Click(p.add, "Add a channel")) return;
        if (!ED::DevRead(p) || p.rows != static_cast<int>(kAdded) + 1) {
            FinishF(RV::Outcome::Fail, "after Add a channel the editor shows %d channels", p.rows);
            return;
        }
        Go(Step::Caret);
        return;
    case Step::Caret:
        if (!Came(p.row[kAdded].nameFocused, "the new channel's name did not take the caret")) return;
        if (!PI::Type(kName)) Finish(RV::Outcome::Invalid, "the name could not be typed");
        else Go(Step::Typed);
        return;
    case Step::Typed:
        if (PI::Pending() || !Came(p.row[kAdded].name == kName, "the new channel's name does not read what was typed"))
            return;
        Go(Step::Sign);
        return;
    case Step::Sign:
        if (!Click(p.row[kAdded].sign, "the new channel's sign")) return;
        if (!ED::DevRead(p) || !Reads(p)) return;
        PI::Release();
        UE_LOGI("rig: SHOT chat-editor");
        Go(Step::Shot);
        return;
    case Step::Shot:
        if (::GetTickCount64() - g_stepMs >= kShotHoldMs) Go(Step::FaultBox);
        return;
    case Step::FaultBox:
        if (Click(p.row[kAdded].nameEdit, "the new channel's name")) Go(Step::FaultCaret);
        return;
    case Step::FaultCaret:
        if (!Came(p.row[kAdded].nameFocused, "a press on the name did not give it the caret")) return;
        if (!PI::Key(VK_END) || !PI::Erase(static_cast<int>(std::string(kName).size())) || !PI::Type(kTaken))
            Finish(RV::Outcome::Invalid, "the name could not be typed over");
        else Go(Step::Faulted);
        return;
    case Step::Faulted: {
        if (PI::Pending() || !Came(p.row[kAdded].name == kTaken, "the name does not read what was typed over it")) return;
        const std::string said = CW::RefusalText({static_cast<int>(kAdded) + 1, CC::Why::NameTwice});
        if (!Shows(p, said, false, "the editor let a table with two alike names through")) return;
        if (!PI::Key(VK_END) || !PI::Erase(static_cast<int>(std::string(kTaken).size())) || !PI::Type(kName))
            Finish(RV::Outcome::Invalid, "the name could not be mended");
        else Go(Step::Mended);
        return;
    }
    case Step::Mended:
        if (PI::Pending() || !Came(p.row[kAdded].name == kName, "the mended name does not read what was typed")) return;
        if (Reads(p)) Go(Step::PressDone);
        return;
    case Step::PressDone:
        // The click removes the button, so it is followed to its end after the editor is gone.
        if (Click(p.done, "Done")) AfterDone();
        return;
    case Step::Applied:
        if (MS::Seen().apply != g_before.apply) JudgeKept();
        return;
    case Step::AppliedOwn:
        if (MS::Seen().apply != g_before.apply) Judge();
        return;
    case Step::Done:
        return;
    }
}

void NeverStood(const char* why) { Finish(RV::Outcome::Invalid, why); }

}  // namespace

void OnFrameTail() { chat::Drive(&Tick, &NeverStood); }

}  // namespace coop::dev::mod_settings_drill::detail::chat_editor

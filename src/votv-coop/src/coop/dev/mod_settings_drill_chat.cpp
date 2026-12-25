// coop/dev/mod_settings_drill_chat.cpp -- the mod-settings drill's chat arm: the Chat and Chat channels rows of
// Co-op rules on our page of Settings, whose value is the chat.json of the server this install hosts (coop/server_profile/chat_choice). It runs
// at the main menu's Settings, or, at a peer of role host, in the pause menu's Settings of the hosted world. Legs: both rows
// stand; a pick writes nothing before Apply; Apply writes it (and in a session sets the running table); Back drops a pick;
// Reset all leaves the choice; an own table is written by Apply, also when the choice already is Your own. It leaves the
// server's chat.json and the install's rows as it found them (mod_settings_drill_chat_stage.cpp). The red arm
// (mod_settings_drill_red=chat_apply_off) writes nothing at Apply.

#include "mod_settings_drill_detail.h"

#include "coop/comms/chat_channels.h"
#include "coop/comms/chat_channels_file.h"
#include "coop/server_profile/chat_choice.h"
#include "coop/comms/chat_table.h"
#include "coop/config/config.h"
#include "coop/session/rig_verdict.h"
#include "ui/mod_settings/mod_settings.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_state.h"

#include <windows.h>

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>

namespace coop::dev::mod_settings_drill::detail::chat {
namespace {

namespace CC = coop::chat_channels;
namespace CF = coop::chat_channels_file;
namespace CH = coop::chat_choice;
namespace RV = coop::rig_verdict;
namespace MS = ui::mod_settings;
namespace U  = ue_wrap::umg;

constexpr const char* kVerdictTag = "mod-settings-chat";
constexpr const char* kRow = "chat_preset";
constexpr const char* kSetUp = "chat_setup";

// Every wait is bounded from the step's own start and ends INVALID naming the step.
constexpr uint64_t kBoundMs = 60000;

enum class Step { Begin, Pick, Applied, BackDone, Reopened, ResetDone, OwnStaged, OwnApplied, AgainApplied, Done };

const char* StepName(Step s) {
    switch (s) {
    case Step::Begin:        return "the screen";
    case Step::Pick:         return "the pick of Role play";
    case Step::Applied:      return "Apply's handler";
    case Step::BackDone:     return "Back's handler";
    case Step::Reopened:     return "the screen opened again";
    case Step::ResetDone:    return "Reset's handler";
    case Step::OwnStaged:    return "the own table's stage";
    case Step::OwnApplied:   return "Apply of the own table";
    case Step::AgainApplied: return "Apply of the edited own table";
    case Step::Done:         return "nothing";
    }
    return "?";
}

// Game thread only: the drill's frame tail.
Step        g_step = Step::Begin;
uint64_t    g_stepMs = 0;
MS::Counts  g_before;

void Go(Step s) {
    g_step = s;
    g_stepMs = ::GetTickCount64();
}

void Finish(RV::Outcome o, const char* what) {
    PutBack();
    if (MS::Built()) MS::DevDropStage();
    const char* word = o == RV::Outcome::Pass ? "PASS" : o == RV::Outcome::Fail ? "FAIL" : "INVALID";
    UE_LOGI("%s: VERDICT %s %s%s%s", kTag, kVerdictTag, word, what[0] ? " " : "", what);
    RV::Say(kVerdictTag, o, "%s", what);
    Go(Step::Done);
}

void FinishF(RV::Outcome o, const char* fmt, ...) {
    char buf[384];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    Finish(o, buf);
}

// The word the hosted server's chat.json says now.
std::string FileWord() { return CF::WordOfPreset(CF::Read(CH::Folder()).stored.preset); }

std::string Staged() {
    std::string token;
    return MS::NamedStagedToken(kRow, token) ? token : std::string("nothing");
}

std::string Shown() {
    std::string token;
    return MS::NamedWidgetValue(kRow, token) ? token : std::string("nothing");
}

bool Stands(const char* ident) {
    const std::optional<uint8_t> v = U::WidgetVisibility(MS::NamedRow(ident));
    return v && *v != 1 && *v != 2;   // ESlateVisibility Collapsed, Hidden
}

// The host's own tables of the last two legs: neither is a preset's.
CC::Table TwoRows() {
    CC::Table t = CC::RowsOf(CC::Preset::NearbyAndEveryone);
    t.rows.front().metres = 20;
    return t;
}
CC::Table ThreeRows() {
    CC::Table t = CC::RowsOf(CC::Preset::RolePlay);
    t.rows.front().metres = 25;
    return t;
}

// A running session's table has as many channels as `want`; a solo run has no session to judge.
bool TableHas(size_t want, const char* at) {
    if (coop::config::SessionLayerSide() != coop::config::SessionSide::Host) return true;
    const size_t have = coop::chat_table::Current()->rows.size();
    if (have == want) return true;
    FinishF(RV::Outcome::Fail, "the running table has %zu channels %s, not %zu", have, at, want);
    return false;
}

bool Apply(Step next) {
    g_before = MS::Seen();
    if (!MS::DevPressApply()) {
        Finish(RV::Outcome::Invalid, "the screen's Apply handler could not be called");
        return false;
    }
    Go(next);
    return true;
}

// Apply wrote the own table `want`.
bool OwnWritten(const CC::Table& want, const char* at) {
    const CF::Stored stored = CF::Read(CH::Folder()).stored;
    if (stored.preset != CC::Preset::Own || !stored.own || !CC::SameRows(*stored.own, want)) {
        FinishF(RV::Outcome::Fail, "the file does not hold the own table %s: it says '%s'", at, CF::WordOfPreset(stored.preset));
        return false;
    }
    return TableHas(want.rows.size(), at);
}

// The file as found is held, then the choice is one channel for everyone, so every leg starts from the same place.
void Begin() {
    CF::Stored start = Take();
    start.preset = CC::Preset::OneForEveryone;
    if (!CH::Write(start)) {
        Finish(RV::Outcome::Invalid, "the server's chat.json could not be written");
        return;
    }
    MS::DevDropStage();
    if (!Stands(kRow) || !Stands(kSetUp)) {
        FinishF(RV::Outcome::Fail, "the rows do not both stand (Chat %d, Chat channels %d)", Stands(kRow) ? 1 : 0,
                Stands(kSetUp) ? 1 : 0);
        return;
    }
    if (Shown() != "everyone") {
        FinishF(RV::Outcome::Fail, "the Chat row shows '%s' for a file that says 'everyone'", Shown().c_str());
        return;
    }
    UE_LOGI("%s: chat: both rows stand and the row shows the file's choice", kTag);
    if (RedNow() == RedArm::ChatApplyOff) MS::DevChatWriteOff(true);
    Go(Step::Pick);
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
    switch (g_step) {
    case Step::Begin:
        Begin();
        return;

    case Step::Pick:
        if (!MS::DevPickNamed(kRow, "roleplay")) {
            Finish(RV::Outcome::Invalid, "the Chat row is not in the table");
            return;
        }
        if (Staged() != "roleplay" || FileWord() != "everyone") {
            FinishF(RV::Outcome::Fail, "after the pick of Role play '%s' is staged and the file says '%s' before Apply",
                    Staged().c_str(), FileWord().c_str());
            return;
        }
        UE_LOGI("%s: chat: the pick is staged and the file is as it was", kTag);
        Apply(Step::Applied);
        return;

    case Step::Applied:
        if (MS::Seen().apply == g_before.apply) return;
        if (FileWord() != "roleplay") {
            FinishF(RV::Outcome::Fail, "the file still says '%s' after Apply, not 'roleplay'", FileWord().c_str());
            return;
        }
        if (!TableHas(3, "after Apply of Role play")) return;
        UE_LOGI("%s: chat: Apply wrote Role play", kTag);
        if (!MS::DevPickNamed(kRow, "nearby")) {
            Finish(RV::Outcome::Invalid, "the Chat row is not in the table");
            return;
        }
        // Back has something to drop, or its leg would pass on nothing.
        if (Staged() != "nearby") {
            FinishF(RV::Outcome::Fail, "the pick of Nearby left '%s' staged before Back", Staged().c_str());
            return;
        }
        g_before = MS::Seen();
        if (!MS::DevPressBack()) {
            Finish(RV::Outcome::Invalid, "the screen's Back handler could not be called");
            return;
        }
        Go(Step::BackDone);
        return;

    case Step::BackDone: {
        if (MS::Seen().back == g_before.back) return;
        if (FileWord() != "roleplay" || Staged() != "nothing") {
            FinishF(RV::Outcome::Fail, "after Back the file says '%s' and '%s' is staged", FileWord().c_str(), Staged().c_str());
            return;
        }
        g_before = MS::Seen();
        void* const menu = Menu();
        if (!menu || !MS::PressSettings(menu)) {
            Finish(RV::Outcome::Invalid, "the menu's Settings button event was refused");
            return;
        }
        Go(Step::Reopened);
        return;
    }

    case Step::Reopened:
        if (MS::Seen().fill == g_before.fill) return;
        if (Shown() != "roleplay") {
            FinishF(RV::Outcome::Fail, "the screen opened again shows '%s', not 'roleplay'", Shown().c_str());
            return;
        }
        UE_LOGI("%s: chat: Back dropped the pick", kTag);
        g_before = MS::Seen();
        if (!MS::DevPressReset()) {
            Finish(RV::Outcome::Invalid, "the screen's Reset handler could not be called");
            return;
        }
        Go(Step::ResetDone);
        return;

    case Step::ResetDone:
        if (MS::Seen().reset == g_before.reset) return;
        if (FileWord() != "roleplay" || Shown() != "roleplay") {
            FinishF(RV::Outcome::Fail, "after Reset all the file says '%s' and the row shows '%s', not 'roleplay'",
                    FileWord().c_str(), Shown().c_str());
            return;
        }
        UE_LOGI("%s: chat: Reset all left the choice", kTag);
        MS::StageOwnChannels(TwoRows());
        Go(Step::OwnStaged);
        return;

    case Step::OwnStaged:
        if (Staged() != "own") {
            FinishF(RV::Outcome::Fail, "an own table left '%s' staged, not 'own'", Staged().c_str());
            return;
        }
        Apply(Step::OwnApplied);
        return;

    case Step::OwnApplied:
        if (MS::Seen().apply == g_before.apply) return;
        if (!OwnWritten(TwoRows(), "after Apply")) return;
        UE_LOGI("%s: chat: Apply wrote the own table", kTag);
        MS::StageOwnChannels(ThreeRows());
        if (Staged() != "own") {
            Finish(RV::Outcome::Fail, "an edited own table was not staged while the choice already was 'own'");
            return;
        }
        Apply(Step::AgainApplied);
        return;

    case Step::AgainApplied:
        if (MS::Seen().apply == g_before.apply) return;
        if (!OwnWritten(ThreeRows(), "after the edit's Apply")) return;
        Finish(RV::Outcome::Pass, "both rows stand; a choice is written at Apply only, dropped by Back and left by Reset all; "
                                  "an own table is written, also over an own table");
        return;

    case Step::Done:
        return;
    }
}

void NeverStood(const char* why) { Finish(RV::Outcome::Invalid, why); }

}  // namespace

void OnFrameTail() { Drive(&Tick, &NeverStood); }

}  // namespace coop::dev::mod_settings_drill::detail::chat

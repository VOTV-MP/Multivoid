// coop/dev/data_drill.cpp -- see coop/dev/data_drill.h.

#include "coop/dev/data_drill.h"

#include "coop/cheats/cheat_rights.h"
#include "coop/commands/command_sync.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/content_policy/server_memory.h"
#include "coop/dev/menu_proceed.h"
#include "coop/dev/posted_click.h"
#include "coop/moderation/ban_list.h"
#include "coop/moderation/moderation.h"
#include "coop/moderation/mute_list.h"
#include "coop/permissions/permission_host.h"
#include "coop/player_data/player_data_dir.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/rig_verdict.h"
#include "coop/session/session_manager.h"
#include "coop/session/shutdown.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ui/data_folder_dialog.h"
#include "ui/native_dialog.h"
#include "ui/native_pointer.h"
#include "ui/rights_seal_dialog.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <functional>
#include <string>

namespace coop::dev::data_drill {
namespace {

namespace GT = ue_wrap::game_thread;
namespace ND = ui::native_dialog;
namespace PC = coop::dev::posted_click;
namespace PH = coop::permissions::host;
namespace RV = coop::rig_verdict;
namespace SM = coop::content_policy::server_memory;

constexpr const char* kTag = "data_drill";
// Every wait ends INVALID at this bound, naming what it waited for; a verdict is never decided by it.
constexpr uint64_t kBoundMs = 300000;

// The made-up players the state line answers for, and the made-up host key of the remembered download answer. The
// drill's scenario plants the same in its files.
constexpr const char* kBanned = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
constexpr const char* kMuted = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";
constexpr const char* kGranted = "cccccccccccccccccccccccccccccccc";
constexpr const char* kDenied = "dddddddddddddddddddddddddddddddd";
constexpr const char* kUnsaid = "eeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee";
constexpr const char* kEdited = "99999999999999999999999999999999";
constexpr const char* kHostKey = "gen:ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff";
constexpr const char* kNode = "multivoid.tp";

enum class Answer { Later, Take, Use };

// Written once, before the thread starts.
Answer g_answer = Answer::Later;
bool g_atMenu = false;

// A red arm's variable, from the environment alone.
bool Armed(const coop::config_registry::FlagRow& row) { return coop::config::ReadEnv(row.row->envVar) == "1"; }

// Runs `f` on the game thread and returns what it answered.
bool Q(const std::function<bool()>& f) {
    return GT::RunAndWait([&](std::atomic<int>& out) { out.store(f() ? 1 : 2); }) == 1;
}

void Invalid(const std::string& why) { RV::Say(kTag, RV::Outcome::Invalid, "%s", why.c_str()); }

bool WaitFor(const char* what, const std::function<bool()>& cond) {
    const uint64_t start = ::GetTickCount64();
    while (!Q(cond)) {
        if (coop::shutdown::IsShuttingDown() || ::GetTickCount64() - start > kBoundMs) {
            Invalid(std::string("gave up waiting for ") + what);
            return false;
        }
        ::Sleep(50);
    }
    return true;
}

// Game thread: the body lines of the dialog up now, in one line.
void PrintDialog() {
    std::string text;
    for (const std::string& line : ND::BodyTexts()) {
        if (!text.empty()) text += " / ";
        text += line;
    }
    std::replace(text.begin(), text.end(), '\n', ' ');
    UE_LOGI("data_drill: dialog tag=%s text=%s", ND::ShownTag().c_str(), ue_wrap::log::Text(text).c_str());
}

const char* Download() {
    const SM::Answer a = SM::Remembered(kHostKey, coop::content_policy::Kind::Pictures);
    return a == SM::Answer::Yes ? "yes" : a == SM::Answer::No ? "no" : "unasked";
}

// Game thread: what is in force now, in a hosted world.
void PrintState(const char* when) {
    char reason[64] = {};
    coop::mute_list::Entry muted;
    UE_LOGI("data_drill: state %s nick=%s server=%s ban=%d mute=%d right=%d denial=%d cheats=%d download=%s", when,
            ue_wrap::log::Text(coop::session_manager::Nickname()).c_str(),
            ue_wrap::log::Text(PH::HostedStore().serverId).c_str(),
            coop::ban_list::IsBanned(kBanned, "", reason, static_cast<int>(sizeof reason)) ? 1 : 0,
            coop::mute_list::Find(kMuted, PH::NowSeconds(), &muted) ? 1 : 0,
            PH::HoldsExplicitly(kGranted, kNode) ? 1 : 0, PH::Allows(kDenied, kNode, true, false) ? 0 : 1,
            coop::cheats::rights::RightsOfId(kUnsaid, false).cheats ? 1 : 0, Download());
}

// A posted click on the button at `button` of the dialog `tag`, as a hand presses it; the dialog is printed first.
// True once that dialog is gone.
bool Press(const std::string& tag, size_t button) {
    if (!WaitFor("the dialog to take clicks", [] { return ND::TakesClicks(); })) return false;
    Q([] {
        PrintDialog();
        ui::native_pointer::Hold();
        return true;
    });
    enum class Step { Aim, Down, Land, Handled };
    PC::Aim aim;
    Step step = Step::Aim;
    bool gone = false;
    const char* why = nullptr;
    const uint64_t start = ::GetTickCount64();
    while (!gone && !why) {
        if (::GetTickCount64() - start > kBoundMs) {
            why = "timed out waiting for the click on the dialog's button";
            break;
        }
        Q([&] {
            if (ND::ShownTag() != tag) {
                if (step == Step::Handled) gone = true;
                else why = "the dialog went before the press";
                return true;
            }
            void* const btn = ND::ButtonWidgetAt(button);
            if (!btn) {
                why = "the dialog has no such button";
                return true;
            }
            switch (step) {
            case Step::Aim:
                switch (PC::AimAtWidget(aim, btn)) {
                case PC::Aimed::Wait:     break;
                case PC::Aimed::NoWindow: why = "the game window was not found to post to"; break;
                case PC::Aimed::Covered:  why = PC::kCoveredText; break;
                case PC::Aimed::On:       step = Step::Down; break;
                }
                break;
            case Step::Down:
                switch (PC::PostDown(aim, btn)) {
                case PC::Pressed::Sent:     step = Step::Land; break;
                case PC::Pressed::Moved:    step = Step::Aim; break;
                case PC::Pressed::NoWindow: why = "the game window was not found to post to"; break;
                }
                break;
            case Step::Land:
                switch (PC::AwaitPress(aim, btn, "the dialog's button")) {
                case PC::Landing::Wait:   break;
                case PC::Landing::Landed:
                    if (PC::PostUp(aim)) step = Step::Handled;
                    else why = "the game window was not found to post to";
                    break;
                case PC::Landing::Lost:   step = Step::Aim; break;
                case PC::Landing::GaveUp: why = PC::kNeverPressedText; break;
                }
                break;
            case Step::Handled:
                if (PC::ClickHandled(aim)) {
                    const char* const lost = PC::LostClick();
                    why = lost ? lost : "the click was handled and the dialog stayed open";
                }
                break;
            }
            return true;
        });
        ::Sleep(30);
    }
    Q([] {
        ui::native_pointer::Release();
        return true;
    });
    if (gone) return true;
    Invalid(why);
    return false;
}

// The button the drill presses on a dialog of this module, -1 for one it leaves. On the rights question it is
// "Not now"; the hosted flow presses "Use them" itself.
int ButtonFor(const std::string& tag) {
    if (tag == "data_trouble" || tag == "data_others" || tag == "data_unsaved" || tag == "rights_seal_unsaved") return 0;
    if (tag == "rights_seal") return 0;
    if (tag == "data_gone" && g_answer == Answer::Take) return 0;
    return -1;
}

// The main menu, past the game's opening warning: the run's own helper travels there. False after a verdict.
bool MenuUp() {
    namespace MP = coop::dev::menu_proceed;
    if (!MP::Armed()) {
        Invalid("nothing takes this game past its opening warning (VOTVCOOP_MENU_PROCEED is not set)");
        return false;
    }
    while (!MP::Ready()) {
        if (MP::Failed() || coop::shutdown::IsShuttingDown()) {
            Invalid("the main menu did not come up");
            return false;
        }
        ::Sleep(50);
    }
    return true;
}

// The main menu: every dialog of the module answered until a tick has looked at all that was due and none is up.
void RunMenu() {
    if (!MenuUp()) return;
    const uint64_t start = ::GetTickCount64();
    std::string tag;
    for (;;) {
        bool done = false;
        Q([&] {
            tag = ND::ShownTag();
            done = ui::data_folder_dialog::Looked() && !ND::IsOpen();
            return true;
        });
        if (done) break;
        if (tag == "data_gone" && g_answer != Answer::Take) {
            Q([] {
                PrintDialog();
                return true;
            });
            UE_LOGI("data_drill: left tag=%s", tag.c_str());
            break;
        }
        if (const int button = ButtonFor(tag); button >= 0) {
            if (!Press(tag, static_cast<size_t>(button))) return;
            continue;
        }
        if (!tag.empty()) {   // nobody answers it here, so it would stand to the bound
            Invalid("a dialog this drill does not answer is up: " + tag);
            return;
        }
        if (coop::shutdown::IsShuttingDown() || ::GetTickCount64() - start > kBoundMs) {
            Invalid("the main menu's dialogs did not end (up: " + (tag.empty() ? std::string("none") : tag) + ")");
            return;
        }
        ::Sleep(50);
    }
    Q([] {
        UE_LOGI("data_drill: menu nick=%s download=%s",
                ue_wrap::log::Text(coop::session_manager::Nickname()).c_str(), Download());
        return true;
    });
    UE_LOGI("data_drill: done");
}

void Reply(std::string_view line) {
    UE_LOGI("data_drill: reply: %s", ue_wrap::log::Text(std::string(line)).c_str());
}

// Opens the rights question the way the Players page does, and presses `button` of it. `owed` false: nothing is to
// be asked, which is said. False ends the drill.
bool AskAndPress(size_t button, bool& owed) {
    bool asked = false;   // stays false when the game thread's call faulted, which is no answer
    owed = Q([&asked] {
        ui::rights_seal_dialog::AskIfHostedSealed();
        const bool open = ND::IsOpen("rights_seal");
        asked = true;
        return open;
    });
    if (!asked) {
        Invalid("the rights question could not be asked: the game thread's call faulted");
        return false;
    }
    if (!owed) {
        UE_LOGI("data_drill: no rights question is owed");
        return true;
    }
    return WaitFor("the rights question", [] { return ND::ShownTag() == "rights_seal"; }) && Press("rights_seal", button);
}

// "Not now", an edit and a reload, then "Use them", with what is in force printed after each answer.
bool UseSealed() {
    bool owed = false;
    if (!AskAndPress(0, owed)) return false;
    if (!owed) return true;
    coop::command_sync::Submit(std::string("mv user ") + kEdited + " permission set " + kNode + " true", &Reply);
    coop::command_sync::Submit("mv reload", &Reply);
    // Submit posts each line to the game thread, so both have run once a later call there returns.
    Q([] { return true; });
    Q([] {
        PrintState("after-later");
        return true;
    });
    if (!AskAndPress(1, owed)) return false;
    Q([] {
        PrintState("after-use");
        return true;
    });
    return true;
}

void RunHost() {
    if (!WaitFor("the hosted world to settle",
                 [] { return coop::moderation::HostedSessionRunning() && coop::host_world_settle::Settled(); }))
        return;
    Q([] {
        PrintState("at-start");
        return true;
    });
    if (g_answer == Answer::Use && !UseSealed()) return;
    UE_LOGI("data_drill: done");
}

DWORD WINAPI Thread(LPVOID) {
    if (g_atMenu) RunMenu();
    else RunHost();
    return 0;
}

}  // namespace

bool SkipsTakingOver() { return Armed(coop::config_registry::rows::data_red_no_adopt); }

bool SkipsSealJudging() { return Armed(coop::config_registry::rows::data_red_no_seal); }

void Spawn(bool atMenu) {
    const std::string value = coop::config::ReadEnv(coop::config_registry::rows::data_drill.row->envVar);
    if (value == "later") g_answer = Answer::Later;
    else if (value == "take") g_answer = Answer::Take;
    else if (value == "use") g_answer = Answer::Use;
    else if (value.empty() || value == "off") return;
    else return Invalid("data_drill takes later, take or use, not '" + value + "'");
    // Without the data folder the mod keeps everything in its own folder, and the drill would leave its made-up rights
    // there for the next start to take over.
    std::wstring folder;
    if (coop::player_data::Root(folder) != coop::player_data::State::Ready)
        return Invalid("the drill has no player data folder of its own");
    g_atMenu = atMenu;
    UE_LOGI("data_drill: armed %s (%s)", value.c_str(), atMenu ? "menu" : "host");
    if (HANDLE h = ::CreateThread(nullptr, 0, &Thread, nullptr, 0, nullptr)) ::CloseHandle(h);
}

}  // namespace coop::dev::data_drill

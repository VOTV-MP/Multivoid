// ui/data_place_dialogs.cpp -- see ui/data_place_dialogs.h.

#include "ui/data_place_dialogs.h"

#include "coop/mod_data/data_place.h"
#include "coop/mod_data/place_mark.h"
#include "coop/mod_data/place_move.h"
#include "coop/session/host_state.h"
#include "coop/session/join_progress.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ue_wrap/core/log.h"
#include "ui/data_place_window.h"
#include "ui/multiplayer_menu.h"
#include "ui/native_dialog.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <atomic>
#include <utility>
#include <vector>

namespace ui::data_place_dialogs {
namespace {

namespace DP = coop::data_place;
namespace ND = ui::native_dialog;
namespace mv = coop::place_move;

std::atomic<bool> g_lostOwed{false};   // set at Init and by a refused start, from any thread
bool g_failedOwed = false;             // game thread

void OpenLost();

// One whole sentence for the folder of the record and one for the player's own, by what stopped the start.
std::string Cause(const DP::State& state) {
    switch (state.trouble) {
    case DP::Trouble::BadRecord: return l10n::T("The file that remembers the folder cannot be read.");
    case DP::Trouble::BadRow:    return l10n::T("The file that remembers the folder names a folder that cannot be used.");
    case DP::Trouble::Busy:      return l10n::T("Another copy of the game is moving these files. Restart this one in a minute.");
    case DP::Trouble::OutOfReach:
        return mv::DriveThere(state.folder) ? l10n::T("Put the folder back and restart the game.")
                                            : l10n::T("Connect the drive and restart the game.");
    case DP::Trouble::FilesMoved: {
        coop::place_mark::Mark mark;
        if (coop::place_mark::Peek(state.folder, mark) && mark.says == coop::place_mark::Says::Moved)
            return l10n::With(l10n::T("The files were moved to %s."), coop::text::ToUtf8Exact(mark.folder));
        return l10n::T("The files were moved out of this folder.");
    }
    case DP::Trouble::None:
    case DP::Trouble::ChangeFailed: break;
    }
    return {};
}

// The folder "Choose the folder..." opens with: where the files went, else the one that is away. The record's own file
// is not a folder.
std::wstring Suggest(const DP::State& state) {
    if (state.trouble == DP::Trouble::BadRecord || state.trouble == DP::Trouble::BadRow) return {};
    coop::place_mark::Mark mark;
    if (state.trouble == DP::Trouble::FilesMoved && coop::place_mark::Peek(state.folder, mark) &&
        mark.says == coop::place_mark::Says::Moved)
        return mark.folder;
    return state.folder;
}

void Say(const char* title, const std::string& words, const char* tag, std::function<void()> after) {
    ND::Spec spec;
    spec.tag = tag;
    spec.title = title;
    spec.body.push_back({words, ND::Tone::Body});
    ND::Button ok;
    ok.label = l10n::Tc("hud", "OK");
    ok.onClick = std::move(after);
    spec.buttons.push_back(std::move(ok));
    ND::Open(std::move(spec));
}

void UseModFolder() {
    const DP::Answer answer = DP::ChangePersonal(DP::ModFolder(), coop::place_record::How::Start);
    const bool taken = answer.taken && answer.refusal == coop::place_rules::Refusal::None;
    UE_LOGI("data_place_dialogs: the mod folder for the next start: %s", taken ? "ordered" : "not taken");
    if (taken)
        Say(l10n::T("The folder with your files is not available"),
            l10n::T("The mod folder is used from the next start of the game."), kLostTag, {});
    else
        Say(l10n::T("The folder with your files is not available"),
            l10n::T("Not saved: another copy of the game is changing the folders, or the file cannot be written."), kLostTag,
            [] { OpenLost(); });
}

void OpenLost() {
    const DP::State& state = DP::Now();
    ND::Spec spec;
    spec.tag = kLostTag;
    spec.title = l10n::T("The folder with your files is not available");
    spec.enterAnswers = false;
    spec.width = 1060;   // three buttons stand in one row
    if (!state.folder.empty()) spec.body.push_back({coop::text::ToUtf8Exact(state.folder), ND::Tone::Body});
    if (std::string cause = Cause(state); !cause.empty()) spec.body.push_back({std::move(cause), ND::Tone::Body});
    spec.body.push_back({l10n::T("Until then you cannot host or join: without these files you have another player key, "
                                 "and as a host you would have no ban list. Single player works as usual."),
                         ND::Tone::Body});
    if (const auto ordered = DP::Pending().personal) 
        spec.body.push_back({l10n::With(l10n::T("At the next start: %s"), coop::text::ToUtf8Exact(*ordered)),
                                                                          ND::Tone::Detail});
    spec.body.push_back({l10n::T("In the mod folder everything starts empty: key, settings, bans, guests' inventories."),
                         ND::Tone::Warning});
    ND::Button close;
    close.label = l10n::Tc("button", "Close");
    close.role = ND::Role::Back;
    ND::Button choose;
    choose.label = l10n::T("Choose the folder...");
    choose.role = ND::Role::Aside;
    choose.onClick = [suggest = Suggest(state)] {
        ui::data_place_window::Open(DP::Group::Personal, suggest);
    };
    ND::Button mod;
    mod.label = l10n::T("Use the mod folder");
    mod.role = ND::Role::Confirm;
    mod.onClick = &UseModFolder;
    spec.buttons.push_back(std::move(close));
    spec.buttons.push_back(std::move(choose));
    spec.buttons.push_back(std::move(mod));
    // A dialog a level travel takes is owed again at the main menu.
    spec.onDropped = [](ND::Dropped why) {
        if (why == ND::Dropped::Taken) g_lostOwed.store(true, std::memory_order_release);
    };
    ND::Open(std::move(spec));
}

// One whole sentence for each step a change can fail at (coop/mod_data/place_state.h).
std::string Failure(const DP::State& state) {
    const char* format = nullptr;
    switch (state.failedStep) {
    case 1: format = l10n::T("Your files were not moved: the folder %1$s cannot be used. They are in the old folder: %2$s."); break;
    case 2: format = l10n::T("Your files were not moved: %1$s could not be written. They are in the old folder: %2$s."); break;
    case 3: format = l10n::T("Your files were not moved: %1$s could not be copied. They are in the old folder: %2$s."); break;
    default: format = l10n::T("Your files were not moved: the file that remembers the folder could not be written (%1$s). They are in the old folder: %2$s."); break;
    }
    const std::string at = coop::text::ToUtf8Exact(state.failedPath), old = coop::text::ToUtf8Exact(state.personal);
    char line[1536];
    return l10n::Fmt(line, sizeof(line), format, at.c_str(), old.c_str()) >= 0 ? line : std::string();
}

void OpenFailed() {
    ND::Spec spec;
    spec.tag = kFailedTag;
    spec.title = l10n::T("Your files were not moved");
    spec.body.push_back({Failure(DP::Now()), ND::Tone::Body});
    ND::Button ok;
    ok.label = l10n::Tc("hud", "OK");
    spec.buttons.push_back(std::move(ok));
    spec.onDropped = [](ND::Dropped why) {
        if (why == ND::Dropped::Taken) g_failedOwed = true;
    };
    ND::Open(std::move(spec));
}

// The main menu's tick (game thread): what is owed is opened once the menu stands with no join over it.
void OnMainMenuFrame(void* /*menu*/) {
    if ((!g_failedOwed && !g_lostOwed.load(std::memory_order_acquire)) || coop::join_progress::Active()) return;
    // A refusal while the dialog is up or waiting is answered by that one.
    if (g_lostOwed.exchange(false, std::memory_order_acq_rel) && !ND::IsOpen(kLostTag)) {
        UE_LOGI("data_place_dialogs: the folder of the player's files is away -- the dialog opens");
        OpenLost();
    }
    if (g_failedOwed && !ND::IsOpen(kFailedTag)) {
        g_failedOwed = false;
        UE_LOGI("data_place_dialogs: the ordered change failed -- the dialog opens");
        OpenFailed();
    }
}

void OnRefused() { g_lostOwed.store(true, std::memory_order_release); }

}  // namespace

void Init() {
    const DP::State& state = DP::Now();
    const bool lost = state.personal.empty() && state.trouble != DP::Trouble::None;
    g_lostOwed.store(lost, std::memory_order_release);
    g_failedOwed = state.changeFailed && !state.personal.empty();
    if (lost) coop::host_state::filesAwayRefused.Add(&OnRefused);
    coop::multiplayer_menu::mainFrame.Add(&OnMainMenuFrame);
}

}  // namespace ui::data_place_dialogs

// ui/data_folder_dialog.cpp -- see ui/data_folder_dialog.h.

#include "ui/data_folder_dialog.h"

#include "coop/player_data/data_home.h"
#include "coop/server_profile/server_profile.h"
#include "coop/session/join_progress.h"
#include "coop/session/session_manager.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ue_wrap/core/log.h"
#include "ui/multiplayer_menu.h"
#include "ui/native_dialog.h"
#include "ui/rights_seal_dialog.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <functional>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

namespace ui::data_folder_dialog {
namespace {

namespace DH = coop::data_home;
namespace ND = ui::native_dialog;

// The dialogs, in the order they are opened.
enum class Item : uint8_t { Trouble, Gone, Others, Rights, Count };

// Game thread: what the next main-menu tick has to look at.
bool g_due[static_cast<size_t>(Item::Count)] = {true, true, true, true};

void Due(Item item) { g_due[static_cast<size_t>(item)] = true; }

// The main menu that ticks, and the one an answer could not be saved on; compared, never dereferenced.
void* g_menu = nullptr;
void* g_unsavedOn = nullptr;

std::string Folder(const std::wstring& path) { return coop::text::ToUtf8(path); }

// `text` with its %s, or %1$s and %2$s, filled.
std::string Fill(const char* text, const std::string& first, const std::string& second = {}) {
    std::vector<char> out(std::strlen(text) + first.size() + second.size() + 64);
    if (l10n::Fmt(out.data(), out.size(), text, first.c_str(), second.c_str()) < 0) return text;
    return out.data();
}

// The server id of a server folder's unit, "" for any other unit.
std::string ServerOf(const std::wstring& unit) {
    const std::wstring all = DH::ServerUnit({});
    if (unit.size() <= all.size() || unit.compare(0, all.size(), all) != 0) return {};
    return coop::text::ToUtf8(unit.substr(all.size()));
}

// A unit as the player knows it.
std::string Name(const std::wstring& unit) {
    if (const std::string server = ServerOf(unit); !server.empty())
        return Fill(l10n::Tc("data_folder", "bans and rights of server %s"), server);
    if (unit == DH::kIniUnit) return l10n::Tc("data_folder", "settings");
    if (unit == DH::kContentServersUnit) return l10n::Tc("data_folder", "remembered servers");
    if (unit == DH::kSeenPlayersUnit) return l10n::Tc("data_folder", "players seen before");
    if (unit == DH::kServersUnit) return l10n::Tc("data_folder", "bans and rights of your servers");
    return coop::text::ToUtf8(unit);
}

std::string Names(const std::vector<std::wstring>& units) {
    std::string out;
    for (const std::wstring& unit : units) {
        if (!out.empty()) out += ", ";
        out += Name(unit);
    }
    return out;
}

// A dialog with one button that reads it, for a notice. `seen` runs when it is closed.
ND::Spec Notice(const char* tag, Item item, std::function<void()> seen) {
    ND::Spec spec;
    spec.tag = tag;
    spec.title = l10n::T("Multivoid files");
    ND::Button ok;
    ok.label = l10n::Tc("hud", "OK");
    ok.role = ND::Role::Back;
    ok.onClick = std::move(seen);
    spec.buttons.push_back(std::move(ok));
    spec.onDropped = [item](ND::Dropped why) {
        if (why == ND::Dropped::Taken) Due(item);
    };
    return spec;
}

// The data folder cannot be made or read, or cannot be written.
void Trouble() {
    const DH::Pending pending = DH::ToTell();
    if (!pending.unusable && !pending.readOnly) return;
    ND::Spec spec = Notice("data_trouble", Item::Trouble, {});
    const std::wstring mod = DH::ModFolder();
    if (pending.unusable && mod.empty()) {
        spec.body.push_back({l10n::T("Multivoid cannot make or read its folder beside your saves, and it has no folder "
                                     "of its own: nothing is saved."), ND::Tone::Body});
    } else if (pending.unusable) {
        spec.body.push_back({Fill(l10n::T("Multivoid cannot make or read its folder beside your saves, so it uses the "
                                          "mod's folder instead: %s."), Folder(mod)), ND::Tone::Body});
        if (!pending.oldCopies.empty())
            spec.body.push_back({Fill(l10n::T("Moved before, and there only as an old copy: %s. Its bans are in force; "
                                              "its rights are not."), Names(pending.oldCopies)), ND::Tone::Body});
    } else {
        spec.body.push_back({Fill(l10n::T("Multivoid can read its folder beside your saves but cannot write to it: %s. "
                                          "What is there is used, and changes to it are not saved."),
                                  Folder(DH::DataFolder())), ND::Tone::Body});
        // What it could not take stands in the mod's folder, and is written there.
        if (!pending.fromMod.empty())
            spec.body.push_back({Fill(l10n::T("Used from the mod's folder: %1$s. That folder: %2$s."),
                                      Names(pending.fromMod), Folder(mod)), ND::Tone::Body});
    }
    UE_LOGI("data_folder: the folder's trouble is said (%s)", pending.unusable ? "unusable" : "read only");
    ND::Open(std::move(spec));
}

// The answer about what is gone could not be written. The question comes again at the next main menu and not at
// once: a mark that stays unwritable would hold the player between the two dialogs.
void Unsaved() {
    g_unsavedOn = g_menu;
    ND::Spec spec = Notice("data_unsaved", Item::Gone, {});
    spec.body.push_back({Fill(l10n::T("Your answer could not be saved in %s, so nothing was changed. Multivoid asks "
                                      "again later."), Folder(DH::ModFolder())), ND::Tone::Body});
    UE_LOGW("data_folder: the answer about what is gone could not be saved");
    ND::Open(std::move(spec));
}

void Answer(bool take) {
    if (!DH::AnswerGone(take)) Unsaved();
}

// What was taken over is not in the data folder: the player says whether it is taken again.
void Gone() {
    if (DH::ToTell().gone.empty()) return;
    ND::Spec spec;
    spec.tag = "data_gone";
    spec.title = l10n::T("Multivoid files");
    spec.body.push_back({l10n::T("Your settings, bans and rights beside the saves are gone. This install still has the "
                                 "ones from before the move."), ND::Tone::Body});
    spec.body.push_back({Fill(l10n::T("If you take them, whatever has been made in %s since is kept there, renamed with "
                                      ".replaced and the date."), Folder(DH::DataFolder())), ND::Tone::Detail});
    // Neither answers a key: one takes old files, the other is for good.
    ND::Button take;
    take.label = l10n::T("Take them at the next start");
    take.role = ND::Role::Aside;
    take.onClick = [] { Answer(true); };
    spec.buttons.push_back(std::move(take));
    ND::Button fresh;
    fresh.label = l10n::T("Start fresh");
    fresh.role = ND::Role::Aside;
    fresh.onClick = [] { Answer(false); };
    spec.buttons.push_back(std::move(fresh));
    spec.enterAnswers = false;
    spec.onDropped = [](ND::Dropped why) {
        if (why == ND::Dropped::Taken) Due(Item::Gone);
    };
    UE_LOGI("data_folder: the question about what is gone opens");
    ND::Open(std::move(spec));
}

// This install had other settings, bans or rights than the ones in use.
void Others() {
    const DH::Pending pending = DH::ToTell();
    const std::string hosted = coop::server_profile::IdForHosting(coop::session_manager::Nickname()).id;
    std::vector<std::wstring> elsewhere;  // copied, and not the server this PC hosts
    for (const std::wstring& unit : pending.copiedServers) {
        if (ServerOf(unit) == hosted) DH::MarkTold(unit);  // it is in use: nothing to say
        else elsewhere.push_back(unit);
    }
    if (pending.differ.empty() && elsewhere.empty()) return;
    std::vector<std::wstring> told = pending.differ;
    told.insert(told.end(), elsewhere.begin(), elsewhere.end());
    ND::Spec spec = Notice("data_others", Item::Others, [told] {
        for (const std::wstring& unit : told) DH::MarkTold(unit);
    });
    const std::string kept = l10n::T("Multivoid keeps its settings, bans and rights beside your saves, one set for every "
                                     "install on this PC.");
    spec.body.push_back({kept, ND::Tone::Body});
    if (!pending.differ.empty())
        spec.body.push_back({Fill(l10n::T("This install had others, and they are not in use: %s."),
                                  Names(pending.differ)), ND::Tone::Body});
    if (!elsewhere.empty())
        spec.body.push_back({Fill(l10n::T("Copied: %2$s. They do not apply to %1$s, the server this PC hosts."), hosted,
                                  Names(elsewhere)),
                             ND::Tone::Body});
    spec.body.push_back({Fill(l10n::T("In use: %s."), Folder(DH::DataFolder())), ND::Tone::Detail});
    if (!pending.differ.empty()) {
        spec.body.push_back({Fill(l10n::T("Not in use: %s."), Folder(DH::ModFolder())), ND::Tone::Detail});
        spec.body.push_back({l10n::T("To use the others, close the game and copy them over."), ND::Tone::Detail});
    }
    UE_LOGI("data_folder: the notice opens (%zu differing, %zu copied and not hosted)", pending.differ.size(),
            elsewhere.size());
    ND::Open(std::move(spec));
}

void OnMainMenuFrame(void* menu) {
    g_menu = menu;
    if (g_unsavedOn && menu != g_unsavedOn) {
        g_unsavedOn = nullptr;
        Due(Item::Gone);
    }
    bool due = false;
    for (const bool d : g_due) due = due || d;
    if (!due || coop::join_progress::Active()) return;
    const auto take = [](Item item) {
        const bool was = g_due[static_cast<size_t>(item)];
        g_due[static_cast<size_t>(item)] = false;
        return was;
    };
    if (take(Item::Trouble)) Trouble();
    if (take(Item::Gone)) Gone();
    if (take(Item::Others)) Others();
    if (take(Item::Rights)) ui::rights_seal_dialog::AskIfSealed([] { Due(Item::Rights); });
}

}  // namespace

void Init() { coop::multiplayer_menu::mainFrame.Add(&OnMainMenuFrame); }

bool Looked() {
    return std::none_of(std::begin(g_due), std::end(g_due), [](bool due) { return due; });
}

}  // namespace ui::data_folder_dialog

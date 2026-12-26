// coop/dev/skins_screen_drill.cpp -- see coop/dev/skins_screen_drill.h. A check is made once the event it waits on has
// passed (the click handled, the order answered, the library read, the menu ticked); a bound only says INVALID.

#include "coop/dev/skins_screen_drill.h"

#include "drill_turns.h"  // the verdict and the game-thread waits (src-local)
#include "skins_screen_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/game_window.h"
#include "coop/dev/skins_screen_red.h"
#include "coop/player/file_skin_source.h"
#include "coop/player/local_body.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster.h"
#include "coop/player/skin_registry.h"
#include "coop/skin_convert/formula_model.h"
#include "coop/skin_file/skin_library.h"
#include "coop/skin_import/skin_import.h"
#include "l10n/l10n.h"
#include "ui/join_cover.h"
#include "ui/multiplayer_menu.h"
#include "ui/native_dialog.h"
#include "ui/native_surface.h"
#include "ui/skin_thumbs.h"
#include "ui/skins_screen/skins_screen.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/paths.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/ui_menu.h"
#include "ue_wrap/engine/world_identity.h"

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace coop::dev::skins_screen_drill {
namespace {

using namespace detail;

namespace CF  = coop::config;
namespace CR  = coop::config_registry;
namespace fs  = std::filesystem;
namespace LB  = coop::local_body;
namespace LIB = coop::skin_file::library;
namespace SI  = coop::skin_import;
namespace SS  = ui::skins_screen;
namespace SD  = ui::skins_screen::dev;
namespace ND  = ui::native_dialog;
namespace Red = coop::dev::skins_screen_red;
namespace TU  = coop::dev::drill_turns;
namespace WI  = ue_wrap::world_identity;
namespace P   = ue_wrap::profile;
namespace R   = ue_wrap::reflection;
namespace V   = ui::skins_view;

constexpr const char* kTag = "skins-screen";
constexpr const char* kBackup = "kerfur_maid";   // a shipped skin that is not the pick the drill starts with
constexpr const wchar_t* kPrefix = L"mvdrill_";  // the drill's file names in the skins folder
constexpr DWORD kShotHoldMs = 2500;              // the rig's capture of a `rig: SHOT` line

std::string g_pick, g_backup, g_language;   // the settings at the start, set back at the end

std::string Arm() { return CF::ResolveEnum(CR::rows::skins_screen_drill); }

// ---- files ----------------------------------------------------------------------------------------------------------

fs::path SkinsDir() {
    const std::wstring data = ue_wrap::paths::ModDataDir();
    return data.empty() ? fs::path() : fs::path(data) / L"skins";
}

std::string Bytes(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

bool Write(const fs::path& p, const void* data, size_t size) {
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    out.write(static_cast<const char*>(data), static_cast<std::streamsize>(size));
    out.flush();
    return out.good();
}

// Whether `name` is a skin of the drill's: a file of it lies in the folder under the drill's prefix. Game thread.
bool DrillsOwn(const std::string& name) {
    for (const fs::path& p : LIB::FilesOf(name))
        if (p.filename().wstring().rfind(kPrefix, 0) == 0) return true;
    return false;
}

void TakeOut() {
    std::vector<fs::path> mine;
    std::error_code ec;
    const fs::path dir = SkinsDir();
    if (dir.empty()) return;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
        if (it->path().filename().wstring().rfind(kPrefix, 0) == 0) mine.push_back(it->path());
    for (const fs::path& p : mine) fs::remove(p, ec);
    if (!mine.empty()) UE_LOGI("skins_screen_drill: %zu file(s) of the drill's taken out of the skins folder", mine.size());
}

// ---- the steps the arms share ---------------------------------------------------------------------------------------

bool Check(const std::function<std::string()>& fault) {
    std::string why;
    if (!OnGame([&] { why = fault(); })) return false;
    if (why.empty()) return !TU::Over();
    TU::Fail("%hs", why.c_str());
    return false;
}

struct Made {
    std::string skin, file;
};

// The model imported under `title`, in a skin file of the drill's.
bool Import(const fs::path& model, const char* title, Made& made) {
    struct Told {
        bool told = false;
        SI::Outcome out;
    };
    auto answer = std::make_shared<Told>();  // game thread only; an answer that comes late keeps it
    OnGame([&] {
        SI::Import({model, title, false}, [answer](const SI::Outcome& out) {
            answer->out = out;
            answer->told = true;
        });
    });
    if (!WaitFor("an import's answer", 240, [&] { return answer->told; })) return false;
    bool good = false;
    OnGame([&] {
        good = answer->out.end == SI::End::Made;
        made = {answer->out.skin, answer->out.file};
    });
    if (!good) TU::Invalid("the model could not be imported as %hs", title);
    return good;
}

// The line pressed, the screen up on its own page.
bool Open(void* (*menuOf)()) {
    TU::StepIs("entry");
    if (!Check([menuOf] { return EntryFault(menuOf()); })) return false;
    TU::StepPassed();
    TU::StepIs("open");
    if (!Press(SD::Part::Entry, "Skins line")) return false;
    if (!Check([] {
            return SS::IsOpen() && SD::SwitcherNow() == std::optional<int32_t>(SD::PageIndex())
                       ? std::string()
                       : std::string("the line was pressed and the screen did not show");
        }))
        return false;
    TU::StepPassed();
    return true;
}

bool Tiles() {
    TU::StepIs("tiles");
    if (!WaitFor("the skin folder to be read", 180, &AllRead)) return false;
    Drain();
    if (!Check(&TilesFault)) return false;
    TU::StepPassed();
    return true;
}

// A pick pressed and taken: the mark moves to it and the pane says Worn, the later line only at the main menu.
bool Wear(const Made& skin, bool mainMenu) {
    TU::StepIs("wear");
    if (!PressTile(skin.skin) || !Press(SD::Part::Wear, "Wear")) return false;
    if (!WaitFor("the pick to move", 60, [&] { return LB::LocalSkinName() == skin.skin; })) return false;
    Drain();
    if (!Check([&] {
            if (!MarkedOnly(skin.skin)) return std::string("the pick moved and the worn mark is not on it alone");
            if (!PartShown(SD::Part::WornBox) || PartShown(SD::Part::WearRow))
                return std::string("the pane of the worn skin still offers Wear");
            if (SD::LineNow(SD::Line::Later).empty() == mainMenu)
                return std::string("the line 'you will wear it in the game' is not as the menu calls for");
            return std::string();
        }))
        return false;
    TU::StepPassed();
    return true;
}

void PostActivation(WPARAM state) {
    if (HWND w = coop::dev::game_window::GameWindow()) ::PostMessageW(w, WM_ACTIVATE, state, 0);
}

// ---- the arm `on` ---------------------------------------------------------------------------------------------------

void* MainMenu() { return ue_wrap::ui_menu::GamemodeMenu(); }

bool OnSteps(const fs::path& model) {
    const std::string native = coop::skins::kNativeSkinName;
    Made one, other, copy;
    TU::StepIs("setup");
    if (!Walk() || !Import(model, "mvdrill_one", one) || !Import(model, "mvdrill_other", other) ||
        !Import(model, "mvdrill_copy", copy))
        return false;
    const fs::path copyPath = SkinsDir() / Wide(copy.file);
    const std::string copyBytes = Bytes(copyPath);
    const std::string brokenLeaf = "mvdrill_broken.mvskin", junk = "not a skin file";
    const fs::path broken = SkinsDir() / Wide(brokenLeaf);
    std::error_code ec;
    if (copyBytes.empty() || !fs::remove(copyPath, ec) || !Write(broken, junk.data(), junk.size())) {
        TU::Invalid("the drill's files could not be set up");
        return false;
    }
    if (!Walk()) return false;

    if (!Open(&MainMenu) || !Tiles()) return false;

    TU::StepIs("choose");
    if (!PressTile(one.skin)) return false;
    if (!Check([&] {
            if (SD::Chosen() != one.skin) return std::string("the pressed tile is not the chosen one");
            if (SD::LineNow(SD::Line::Name) != L"mvdrill_one") return std::string("the pane does not say the skin's name");
            if (SD::LineNow(SD::Line::File).find(Wide(one.file)) == std::wstring::npos)
                return std::string("the pane does not say the skin's file");
            return std::string();
        }))
        return false;
    TU::StepPassed();

    TU::StepIs("wear-refused");
    Red::RefuseNextWear();
    if (!Press(SD::Part::Wear, "Wear")) return false;
    Drain();
    std::string pick;
    OnGame([&] { pick = LB::LocalSkinName(); });
    if (pick != native) {
        TU::Invalid("the pick moved although the drill asked for a skin no install holds");
        return false;
    }
    if (!Check([&] {
            return MarkedOnly(native) ? std::string() : std::string("the body refused the pick and the worn mark moved");
        }))
        return false;
    TU::StepPassed();

    if (!Wear(one, true)) return false;

    TU::StepIs("rename-worn");
    if (!Press(SD::Part::Rename, "Rename")) return false;
    if (!Check([] {
            return SD::RenameShown() && SD::RenameTyped() == "mvdrill_one"
                       ? std::string()
                       : std::string("Rename did not turn the name into a field holding it");
        }))
        return false;
    OnGame([] { SD::TypeRename("mvdrill_two"); });
    if (!Press(SD::Part::Save, "Save") || !WaitFor("the rename's answer", 240, [] { return !SD::Busy(); })) return false;
    Drain();
    std::string renamed;
    if (!Check([&] {
            renamed = KeyOfLabel("mvdrill_two");
            if (renamed.empty() || Listed(one.skin)) return std::string("after Save the list does not hold the new name alone");
            if (!MarkedOnly(renamed)) return std::string("the renamed worn skin is not the worn one");
            if (SD::Chosen() != renamed || SD::LineNow(SD::Line::Name) != L"mvdrill_two")
                return std::string("after Save the pane is not on the renamed skin");
            return std::string();
        }))
        return false;
    TU::StepPassed();

    TU::StepIs("renamed-elsewhere");
    struct Told {
        bool told = false;
        SI::Outcome out;
    };
    auto answer = std::make_shared<Told>();
    OnGame([&] {
        SI::Rename(other.skin, "mvdrill_otherb", [answer](const SI::Outcome& out) {
            answer->out = out;
            answer->told = true;
        });
    });
    if (!WaitFor("the other rename's answer", 240, [&] { return answer->told; })) return false;
    SI::Outcome elsewhere;
    OnGame([&] { elsewhere = answer->out; });
    if (elsewhere.end != SI::End::Made) {
        TU::Invalid("the rename made outside the screen did not happen");
        return false;
    }
    Drain();
    if (!Check([&] {
            return Drawn(elsewhere.skin) && !Listed(other.skin)
                       ? std::string()
                       : std::string("a rename made elsewhere: the screen still lists the old name");
        }))
        return false;
    TU::StepPassed();

    TU::StepIs("copied-in");
    bool early = false;
    OnGame([&] { early = Listed(copy.skin); });
    if (early || !Write(copyPath, copyBytes.data(), copyBytes.size())) {
        TU::Invalid("the file to copy in could not be set up");
        return false;
    }
    PostActivation(WA_INACTIVE);
    PostActivation(WA_ACTIVE);
    if (!MenuTicked()) return false;
    OnGame([] {
        if (::GetForegroundWindow() != coop::dev::game_window::GameWindow()) PostActivation(WA_INACTIVE);   // the truth
    });
    bool walking = false, listed = false;
    OnGame([&] { walking = LIB::Walking(); });
    OnGame([&] {
        for (const LIB::Entry& e : LIB::Entries())
            if (e.file == copy.file) listed = true;
    });
    if (!walking && !listed) {
        TU::Fail("the window came to the front and the folder was not read");
        return false;
    }
    if (!WaitFor("the skin folder to be read", 180, &AllRead)) return false;
    Drain();
    if (!Check([&] {
            return Drawn(copy.skin) ? std::string() : std::string("the file copied into the folder is not listed");
        }))
        return false;
    TU::StepPassed();

    TU::StepIs("delete-worn");
    if (!PressTile(renamed) || !Press(SD::Part::Delete, "Delete")) return false;
    if (!WaitFor("the delete window", 60, [] { return ND::IsShown(); })) return false;
    if (!Check([] {
            return ND::BodyTexts().size() == 2 ? std::string()
                                               : std::string("the window of the worn skin does not say two lines");
        }))
        return false;
    if (!Answer(ND::Role::Confirm, "Delete in the window") ||
        !WaitFor("the removal's answer", 240, [] { return !SD::Busy(); }))
        return false;
    Drain();
    if (!Check([&] {
            int files = 0;
            for (const LIB::Entry& e : LIB::Entries())
                if (e.name == renamed) ++files;
            if (files != 0 || Listed(renamed)) return std::string("the deleted skin is still there");
            if (LB::LocalSkinName() != kBackup) return std::string("the worn skin was deleted and the backup is not picked");
            if (!MarkedOnly(kBackup)) return std::string("the worn mark is not on the backup");
            return std::string();
        }))
        return false;
    TU::StepPassed();

    TU::StepIs("delete-refused");
    std::string brokenKey;
    OnGame([&] { brokenKey = KeyOfFile(brokenLeaf); });
    if (brokenKey.empty()) {
        TU::Fail("the refused file has no tile");
        return false;
    }
    if (!PressTile(brokenKey)) return false;
    std::wstring reason;
    OnGame([&] { reason = SD::LineNow(SD::Line::State); });
    if (reason.empty()) {
        TU::Fail("the pane of a refused file does not say why");
        return false;
    }
    if (!Press(SD::Part::Delete, "Delete")) return false;
    if (!WaitFor("the delete window", 60, [] { return ND::IsShown(); })) return false;
    if (!Check([&] {
            const std::vector<std::string> body = ND::BodyTexts();
            return body.size() == 2 && Wide(body[0]) == reason
                       ? std::string()
                       : std::string("the window of a refused file does not say why first");
        }))
        return false;
    if (!Answer(ND::Role::Back, "Cancel in the window")) return false;
    if (!fs::exists(broken, ec)) {
        TU::Fail("Cancel removed the refused file");
        return false;
    }
    TU::StepPassed();

    TU::StepIs("escape");
    OnGame([] { coop::dev::game_window::PostKeyPress(VK_ESCAPE); });
    if (!MenuTicked()) return false;
    if (!Check([] {
            return !SS::IsOpen() && !ue_wrap::ui_menu::MainPageBlocker(MainMenu())
                       ? std::string()
                       : std::string("Escape did not return to the menu's own page");
        }))
        return false;
    TU::StepPassed();
    return true;
}

// ---- the arm `pause` ------------------------------------------------------------------------------------------------

bool CallNoArgs(void* object, const wchar_t* name) {
    void* const fn = object ? R::FindFunction(R::ClassOf(object), name) : nullptr;
    if (!fn) return false;
    std::vector<uint8_t> frame(static_cast<size_t>(R::FunctionFrameSize(fn)), 0u);
    R::CallFunction(object, fn, frame.empty() ? nullptr : frame.data());
    return true;
}

bool PauseSteps(const fs::path& model) {
    Made one;
    TU::StepIs("setup");
    if (!Walk() || !Import(model, "mvdrill_one", one)) return false;

    TU::StepIs("open-pause");
    bool sent = false;
    OnGame([&] { sent = CallNoArgs(coop::players::Registry::Get().Local(), P::name::MainPlayerEscapeFn); });
    if (!sent) {
        TU::Invalid("the player's Escape event could not be called");
        return false;
    }
    if (!WaitFor("the pause menu", 60, [] { return ue_wrap::ui_menu::PauseMenuUp(); })) return false;
    Drain();
    TU::StepPassed();

    if (!Open(&ue_wrap::ui_menu::PauseMenu) || !Tiles() || !Wear(one, false)) return false;

    TU::StepIs("back");
    std::optional<int32_t> page;
    OnGame([&] { page = SD::SwitcherNow(); });
    if (!Press(SD::Part::Back, "Back")) return false;
    if (!Check([&] {
            return !SS::IsOpen() && SD::SwitcherNow() && SD::SwitcherNow() != page
                       ? std::string()
                       : std::string("Back did not leave the screen");
        }))
        return false;
    TU::StepPassed();

    TU::StepIs("resume");
    if (!Press(SD::Part::Entry, "Skins line")) return false;
    if (!Check([] { return SS::IsOpen() ? std::string() : std::string("the screen did not show a second time"); }))
        return false;
    OnGame([&] { sent = CallNoArgs(ue_wrap::ui_menu::PauseMenu(), L"resume"); });
    if (!sent) {
        TU::Invalid("the pause menu's resume could not be called");
        return false;
    }
    Drain();
    if (!Check([] { return SS::IsOpen() ? std::string("the game resumed and the screen is still open") : std::string(); }))
        return false;
    TU::StepPassed();
    return true;
}

// ---- the arm `pictures` ---------------------------------------------------------------------------------------------

void Shot(const std::string& name) {
    UE_LOGI("rig: SHOT %hs", name.c_str());
    ::Sleep(kShotHoldMs);  // the rig captures the window; nothing is judged on the wait
}

bool Baked() {
    Drain();
    return WaitFor("the pictures", 300, [] { return ui::skin_thumbs::Pending() == 0; });
}

bool PictureSteps(const fs::path& model) {
    static const char* const kTitles[] = {"mvdrill_one", "mvdrill_two", "mvdrill_three", "mvdrill_four", "mvdrill_five",
                                          "mvdrill_six"};
    TU::StepIs("setup");
    if (!Walk()) return false;
    Made own, made;
    for (const char* title : kTitles) {
        if (!Import(model, title, made)) return false;
        if (own.skin.empty()) own = made;
    }
    for (const char* lang : {"en", "ru", "zh_CN"}) {
        const std::string tag = std::string("skins-") + lang + "-";
        const bool english = std::strcmp(lang, "en") == 0;
        TU::StepIs(tag + "pictures");
        OnGame([&] { CF::SetValue(CR::rows::ui_language, lang); });
        if (!WaitFor("the language", 60, [&] { return std::strcmp(l10n::ActiveLocale(), english ? "" : lang) == 0; }) ||
            !MenuTicked())
            return false;
        Shot(tag + "menu");
        if (!Open(&MainMenu) || !Baked()) return false;
        Shot(tag + "list");
        if (!PressTile(own.skin) || !Baked()) return false;
        Shot(tag + "own");
        if (!PressTile(kBackup) || !Baked()) return false;
        Shot(tag + "game");
        if (!PressTile(own.skin) || !Press(SD::Part::Rename, "Rename")) return false;
        if (!Check([] { return SD::RenameShown() ? std::string() : std::string("Rename did not show a field"); }))
            return false;
        Shot(tag + "rename");
        if (!Press(SD::Part::Cancel, "Cancel") || !Press(SD::Part::Delete, "Delete")) return false;
        if (!WaitFor("the delete window", 60, [] { return ND::IsShown() && ND::TakesClicks(); })) return false;
        Shot(tag + "delete");
        if (!Answer(ND::Role::Back, "Cancel in the window")) return false;
        OnGame([] { coop::dev::game_window::PostKeyPress(VK_ESCAPE); });
        if (!MenuTicked()) return false;
        if (!Check([] { return SS::IsOpen() ? std::string("Escape did not close the screen") : std::string(); }))
            return false;
        TU::StepPassed();
    }
    return true;
}

// ---- the run --------------------------------------------------------------------------------------------------------

bool MainMenuUp() {
    void* const menu = MainMenu();
    return WI::CurrentWorldKind() == WI::WorldKind::Other && ui::native_surface::ViewportReady() && menu &&
           !ue_wrap::ui_menu::IsPauseInstance(menu) && !ue_wrap::ui_menu::MainPageBlocker(menu) &&
           coop::multiplayer_menu::IsInjectedInto(menu);
}

bool HostedWorldUp() {
    coop::roster::Refresh();
    coop::roster::Snapshot snap;
    coop::roster::GetSnapshot(snap);
    return snap.inSession && snap.localIsHost && WI::CurrentWorldKind() == WI::WorldKind::Gameplay &&
           !ui::join_cover::Up() && coop::players::Registry::Get().Local();
}

// The formula model in two files, as a model with its pictures beside it, in a folder of this run's own.
bool WriteModel(fs::path& dir, fs::path& model) {
    std::error_code ec;
    dir = fs::temp_directory_path(ec) / (L"mv_skins_screen_drill_" + std::to_wstring(::GetCurrentProcessId()));
    if (ec) return false;
    fs::create_directories(dir, ec);
    const coop::skin_convert::FormulaModel formula = coop::skin_convert::MakeFormulaModel(true);
    model = dir / L"mvdrill.mdl";
    return !ec && Write(model, formula.model.data(), formula.model.size()) &&
           Write(dir / L"mvdrillT.mdl", formula.textures.data(), formula.textures.size());
}

// A shipped pick and backup for the run, the player's own kept, and the files a cut run left taken out. A saved pick
// that is one of those is kept as the stock body. A backup is a shipped skin, never one of the drill's. False when the
// settings could not be read, with nothing changed; true from there on, so that they are set back.
bool Stage() {
    if (!Walk()) return false;   // the library says which files hold the saved pick
    if (!OnGame([] {
            g_pick = LB::LocalSkinName();
            if (DrillsOwn(g_pick)) g_pick = coop::skins::kNativeSkinName;
            g_backup = LB::LocalBackupSkinCopy();
            g_language = CF::ResolveString(CR::rows::ui_language);
            LB::RequestSkin(coop::skins::kNativeSkinName);
        }))
        return false;
    Drain();
    OnGame([] { LB::RequestBackupSkin(kBackup); });
    TakeOut();
    return true;
}

void Restore(bool pictures) {
    OnGame([] {
        ND::Close();
        LB::RequestSkin(g_pick);
    });
    Drain();
    OnGame([&] {
        if (!g_backup.empty()) LB::RequestBackupSkin(g_backup);
        if (pictures) CF::SetValue(CR::rows::ui_language, g_language.c_str());
    });
    TakeOut();
}

}  // namespace

DWORD WINAPI Thread(LPVOID) {
    const std::string arm = Arm();
    if (arm == "off" || CF::ReadEnv("VOTVCOOP_CAN_EPOCH").empty()) return 0;
    TU::Open(kTag, "skins_screen");
    const bool pause = arm == "pause";
    TU::StepIs("ready");
    fs::path dir, model;
    bool passed = false;
    if (!TU::Poll(pause ? "the hosted world" : "the main menu", 300, pause ? &HostedWorldUp : &MainMenuUp)) {
        TU::Invalid("the %hs never stood", pause ? "hosted world" : "main menu");
    } else if (!WriteModel(dir, model)) {
        TU::Invalid("the model could not be written to a temporary folder");
    } else if (Stage()) {
        passed = !TU::Over() && (pause               ? PauseSteps(model)
                                 : arm == "pictures" ? PictureSteps(model)
                                                     : OnSteps(model));
        Restore(arm == "pictures");  // however the run ended
    }
    if (passed) TU::PassAll();
    if (!dir.empty()) {
        std::error_code ec;
        for (const wchar_t* const name : {L"mvdrill.mdl", L"mvdrillT.mdl"}) fs::remove(dir / name, ec);
        fs::remove(dir, ec);
    }
    return 0;
}

}  // namespace coop::dev::skins_screen_drill

// coop/dev/data_place_drill.cpp -- see coop/dev/data_place_drill.h. A check is made once the event it waits on has
// passed (the click handled, the window up or gone, the menu ticked); a bound only says INVALID.

#include "coop/dev/data_place_drill.h"

#include "drill_turns.h"  // the verdict and the game-thread waits (src-local)
#include "data_place_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/game_window.h"
#include "coop/mod_data/data_place.h"
#include "coop/player/players_registry.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ui/data_place_found.h"
#include "ui/data_place_window.h"
#include "ui/join_cover.h"
#include "ui/mod_settings/mod_settings.h"
#include "ui/native_dialog.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/world_identity.h"

#include <cstring>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

namespace coop::dev::data_place_drill {
namespace {

using namespace detail;

namespace CF = coop::config;
namespace CR = coop::config_registry;
namespace DP = coop::data_place;
namespace DW = ui::data_place_window;
namespace MS = ui::mod_settings;
namespace ND = ui::native_dialog;
namespace fs = std::filesystem;
namespace TU = coop::dev::drill_turns;
namespace PR = coop::place_rules;
namespace WI = ue_wrap::world_identity;

constexpr const char* kTag = "data-place";
constexpr DWORD kShotHoldMs = 2500;   // the rig's capture of a `rig: SHOT` line

std::string Arm() { return CF::ResolveEnum(CR::rows::data_place_drill); }

// ---- the scratch folder ---------------------------------------------------------------------------------------------

// A folder that holds a player's settings file, for the Found dialog.
bool PlantFound(const fs::path& chosen) {
    std::error_code ec;
    fs::create_directories(chosen / L"multivoid", ec);
    std::ofstream out(chosen / L"multivoid" / L"multivoid.ini", std::ios::binary | std::ios::trunc);
    out << "; a folder of the data place drill's\n";
    out.flush();
    return !ec && out.good();
}

// Whether the record on disk names `leaf`. The record escapes its backslashes, so a single name is looked for.
bool RecordNames(const std::wstring& leaf) {
    std::ifstream in(fs::path(coop::text::FromUtf8Lossy(CF::ReadEnv("VOTVCOOP_PLACES_FILE").c_str())), std::ios::binary);
    const std::string bytes(std::istreambuf_iterator<char>(in), (std::istreambuf_iterator<char>()));
    return bytes.find(coop::text::ToUtf8Exact(leaf)) != std::string::npos;
}

// A sentence of the catalogue, as the window and the rows say it.
std::wstring Translated(const char* msgid) { return coop::text::FromUtf8Lossy(l10n::T(msgid)); }

// The text before the folder in the row's "at the next start: %s".
std::wstring PendingPrefix() {
    const std::wstring format = Translated("at the next start: %s");
    return format.substr(0, format.find(L"%s"));
}

bool Contains(const std::wstring& text, const std::wstring& part) { return text.find(part) != std::wstring::npos; }
bool Ends(const std::wstring& text, const std::wstring& tail) {
    return text.size() >= tail.size() && text.compare(text.size() - tail.size(), tail.size(), tail) == 0;
}

// ---- the arm `choose` -----------------------------------------------------------------------------------------------

// A typed path the window refuses, with the sentence it says and a dead button.
bool Refused(const std::wstring& typed, const char* sentence) {
    if (!Type(typed)) return false;
    return Check([&] {
        const std::wstring said = LineText(DW::DevParts() ? DW::DevParts()->line : nullptr);
        if (said != Translated(sentence) || DW::DevOrderLive())
            return "a typed path was not refused as '" + std::string(sentence) + "'";
        return std::string();
    });
}

// A letter no drive has, or 0.
wchar_t NoDriveLetter() {
    for (wchar_t letter = L'Z'; letter > L'C'; --letter) {
        const wchar_t root[] = {letter, L':', L'\\', 0};
        if (::GetDriveTypeW(root) == DRIVE_NO_ROOT_DIR) return letter;
    }
    return 0;
}

bool Choose(const fs::path& root) {
    const std::wstring mod = DP::ModFolder();
    TU::StepIs("rows");
    if (!OpenSettings()) return false;
    if (!Check([&] {
            if (RowValue(kFiles) != Translated("mod folder") || RowValue(kDownloaded) != Translated("mod folder"))
                return std::string("a folder row of the mod folder does not say so");
            const std::wstring about = Description(kFiles);
            if (!Contains(about, Said("Now: %s", mod)) ||
                !Contains(about, Translated("An update through a mod manager may delete these files. To keep them, choose "
                                            "another folder.")))
                return std::string("the files' row does not name the folder and warn of an update");
            return std::string();
        }))
        return false;
    TU::StepPassed();

    TU::StepIs("choices");
    if (!OpenWindow(kFiles)) return false;
    if (!Check([] {
            return !DW::DevOrderLive() && !DW::DevParts()->cancelChange
                       ? std::string()
                       : std::string("the window opens with an order to give or to cancel");
        }))
        return false;
    // Beside the game's saves is marked and never ordered: that folder is the person's own.
    if (!PressPart(&DW::Parts::savesBox, "Beside the game's saves") || !Check([] {
            return DW::DevOrderLive() ? std::string() : std::string("a marked choice that differs has a dead button");
        }))
        return false;
    if (!PressPart(&DW::Parts::modBox, "Mod folder") || !Check([] {
            return DW::DevOrderLive() ? std::string("the present folder can be ordered") : std::string();
        }))
        return false;
    if (!PressPart(&DW::Parts::otherBox, "Another folder") || !Check([] {
            return DW::DevOrderLive() ? std::string("an empty field can be ordered") : std::string();
        }))
        return false;
    TU::StepPassed();

    TU::StepIs("refusals");
    const wchar_t letter = NoDriveLetter();
    PR::Surroundings here;
    if (!SK::OnGame([&] { here = PR::Here(); })) return false;
    if (!letter || here.game.empty()) {
        TU::Invalid("this machine gives no free drive letter or no game folder to type");
        return false;
    }
    if (!Refused(L"abc", "This is not a folder path. An example: E:\\VotV") ||
        !Refused(L"\\\\server\\share", "A network path cannot be used. A mapped drive letter can.") ||
        !Refused(std::wstring(1, letter) + L":\\VotV", "This PC has no drive with that letter.") ||
        !Refused(here.game + L"\\mine",
                 "This folder is inside the game's folder, which an update or a reinstall rewrites. Choose another.") ||
        !Refused((root / std::wstring(120, L'a')).wstring(), "This path is too long. Choose a shorter one."))
        return false;
    TU::StepPassed();

    TU::StepIs("browse");
    std::error_code ec;
    fs::create_directories(root / L"browsed", ec);
    if (ec) {
        TU::Invalid("the folder to browse to could not be made");
        return false;
    }
    if (!Browse(root / L"browsed") || !Check([&] {
            const auto* parts = DW::DevParts();
            const std::wstring lies = Said("The files will lie in %s", (root / L"browsed" / L"multivoid").wstring());
            return parts && LineText(parts->line) == lies && DW::DevOrderLive()
                       ? std::string()
                       : std::string("the folder taken in Windows' window is not the one the window offers");
        }))
        return false;
    TU::StepPassed();

    TU::StepIs("order");
    const std::wstring leaf = root.filename().wstring();
    const std::wstring typed = (root / L"pick").wstring(), folder = typed + L"\\multivoid";
    if (!Order(typed, folder) || !WindowGone() || !SK::MenuTicked()) return false;
    if (!Check([&] {
            const auto ordered = DP::Pending().personal;
            if (!ordered || *ordered != folder || !RecordNames(leaf))
                return std::string("the record does not hold the ordered folder");
            const std::wstring value = RowValue(kFiles);
            if (value.rfind(PendingPrefix(), 0) != 0 || !Ends(value, L"multivoid"))
                return std::string("the row does not say the folder for the next start");
            if (!Contains(Description(kFiles), Said("At the next start: %s", folder)))
                return std::string("the row's description does not name the ordered folder");
            return std::string();
        }))
        return false;
    TU::StepPassed();

    TU::StepIs("cancel");
    if (!OpenWindow(kFiles) || !Check([] {
            return DW::DevParts()->cancelChange ? std::string() : std::string("an ordered change offers no cancel");
        }))
        return false;
    if (!PressPart(&DW::Parts::cancelChange, "Cancel the change") || !WindowGone() || !SK::MenuTicked()) return false;
    if (!Check([&] {
            if (DP::Pending().personal || RecordNames(leaf)) return std::string("the cancelled change is still recorded");
            return RowValue(kFiles) == Translated("mod folder") ? std::string()
                                                                : std::string("the row still says the cancelled folder");
        }))
        return false;
    TU::StepPassed();

    TU::StepIs("downloads");
    const std::wstring dl = (root / L"dl").wstring();
    if (!OpenWindow(kDownloaded) || !Order(dl, dl + L"\\multivoid") || !WindowGone() || !SK::MenuTicked()) return false;
    if (!Check([&] {
            const auto ordered = DP::Pending().downloaded;
            return ordered && *ordered == dl + L"\\multivoid" && !DP::Pending().personal
                       ? std::string()
                       : std::string("the order for the downloaded files did not take that sort alone");
        }))
        return false;
    if (!OpenWindow(kDownloaded) || !PressPart(&DW::Parts::cancelChange, "Cancel the change") || !WindowGone() ||
        !Check([] { return DP::Pending().downloaded ? std::string("the cancel did not take") : std::string(); }))
        return false;
    TU::StepPassed();

    TU::StepIs("escape");
    if (!OpenWindow(kFiles)) return false;
    SK::OnGame([] { coop::dev::game_window::PostKeyPress(VK_ESCAPE); });
    if (!WindowGone()) return false;
    TU::StepPassed();
    return true;
}

// ---- the arm `found` ------------------------------------------------------------------------------------------------

bool FoundUp() {
    return SK::WaitFor("the found dialog", 60,
                       [] { return ND::IsShown() && ND::IsOpen(ui::data_place_found::kTag) && ND::TakesClicks(); });
}

bool Found(const fs::path& root) {
    const std::wstring typed = (root / L"found").wstring(), folder = typed + L"\\multivoid";
    TU::StepIs("found-dialog");
    if (!PlantFound(root / L"found")) {
        TU::Invalid("the folder to find could not be made");
        return false;
    }
    if (!OpenSettings() || !OpenWindow(kFiles) || !Order(typed, folder) || !FoundUp()) return false;
    if (!Check([&] {
            std::wstring body;
            for (const std::string& line : ND::BodyTexts()) body += coop::text::FromUtf8Lossy(line.c_str()) + L"\n";
            if (!Contains(body, folder)) return std::string("the dialog does not name the folder");
            if (!Contains(body, Translated("There is no player key here: hosts will see you as a new player.")))
                return std::string("a folder with no key and no warning of it");
            if (!Contains(body, Said("Use them? Your present files are not deleted: they stay in %s, in a folder "
                                     "named moved- and the date.",
                                     DP::PersonalDir())))
                return std::string("the dialog does not say what becomes of the present files");
            return std::string();
        }))
        return false;
    if (!SK::Answer(ND::Role::Back, "Cancel in the dialog")) return false;
    if (!Check([] {
            return DW::DevParts() && !DP::Pending().personal ? std::string()
                                                             : std::string("Cancel ordered a change or closed the window");
        }))
        return false;
    TU::StepPassed();

    TU::StepIs("found-use");
    if (!PressPart(&DW::Parts::order, "the order button") || !FoundUp() ||
        !SK::Answer(ND::Role::Confirm, "Use these") || !WindowGone() || !SK::MenuTicked())
        return false;
    if (!Check([&] {
            const auto ordered = DP::Pending().personal;
            return ordered && *ordered == folder ? std::string() : std::string("'Use these' ordered nothing");
        }))
        return false;
    if (!OpenWindow(kFiles) || !PressPart(&DW::Parts::cancelChange, "Cancel the change") || !WindowGone() ||
        !Check([] { return DP::Pending().personal ? std::string("the cancel did not take") : std::string(); }))
        return false;
    TU::StepPassed();
    return true;
}

// ---- the arm `pictures` ---------------------------------------------------------------------------------------------

bool Pictures(const fs::path& root) {
    TU::StepIs("setup");
    if (!PlantFound(root / L"found")) {
        TU::Invalid("the folder to find could not be made");
        return false;
    }
    for (const char* lang : {"en", "ru", "zh_CN"}) {
        const std::string tag = std::string("dp-") + lang + "-";
        const bool english = std::strcmp(lang, "en") == 0;
        TU::StepIs(tag + "pictures");
        SK::OnGame([&] { CF::SetValue(CR::rows::ui_language, lang); });
        if (!SK::WaitFor("the language", 60,
                         [&] { return std::strcmp(l10n::ActiveLocale(), english ? "" : lang) == 0; }) ||
            !SK::MenuTicked() || !OpenSettings())
            return false;
        bool scrolled = false;
        SK::OnGame([&] { scrolled = ue_wrap::umg::ScrollWidgetIntoView(MS::Scroll(), MS::NamedRow(kDownloaded)); });
        if (!scrolled || !SK::MenuTicked()) return false;
        SK::Shot(tag + "rows", kShotHoldMs);
        if (!OpenWindow(kFiles)) return false;
        SK::Shot(tag + "window", kShotHoldMs);
        if (!PressPart(&DW::Parts::otherBox, "Another folder") || !Type((root / L"pick").wstring())) return false;
        SK::Shot(tag + "typed", kShotHoldMs);
        if (!Type(L"\\\\server\\share")) return false;
        SK::Shot(tag + "refused", kShotHoldMs);
        if (!Type((root / L"found").wstring()) || !PressPart(&DW::Parts::order, "the order button") || !FoundUp())
            return false;
        SK::Shot(tag + "found", kShotHoldMs);
        if (!SK::Answer(ND::Role::Back, "Cancel in the dialog") || !Type((root / L"pick").wstring()) ||
            !PressPart(&DW::Parts::order, "the order button") || !WindowGone() || !SK::MenuTicked())
            return false;
        SK::Shot(tag + "rows-ordered", kShotHoldMs);
        if (!OpenWindow(kFiles)) return false;
        SK::Shot(tag + "ordered", kShotHoldMs);
        if (!PressPart(&DW::Parts::cancelChange, "Cancel the change") || !WindowGone()) return false;
        SK::OnGame([] { MS::DevPressBack(); });
        if (!SK::MenuTicked()) return false;
        TU::StepPassed();
    }
    return true;
}

// ---- the run --------------------------------------------------------------------------------------------------------

// A world this game stands in as itself, as after a host boot that was refused.
bool WorldUp() {
    return WI::CurrentWorldKind() == WI::WorldKind::Gameplay && !ui::join_cover::Up() &&
           coop::players::Registry::Get().Local();
}

}  // namespace

DWORD WINAPI Thread(LPVOID) {
    std::string arm = Arm();
    if (arm == "off" || CF::ReadEnv("VOTVCOOP_CAN_EPOCH").empty()) return 0;
    TU::Open(kTag, "data_place");
    TU::StepIs("ready");
    if (CF::ReadEnv("VOTVCOOP_PLACES_FILE").empty()) {
        TU::Invalid("no record file of the run's own is named, and the person's record is never written");
        return 0;
    }
    if (arm == "stale_value") arm = "choose";
    if (arm == "no_refusal") arm = "lost";

    // The launches of one run share the driver's scratch folder; a run of one launch makes its own and takes it away.
    const std::wstring given = coop::text::FromUtf8Lossy(CF::ReadEnv("VOTVCOOP_PLACE_SCRATCH").c_str());
    const bool launch = arm == "move" || arm == "moved" || arm == "lost" || arm == "lost_world" || arm == "back";
    std::error_code ec;
    fs::path root = given;
    if (root.empty() && !launch) {
        root = fs::temp_directory_path(ec) / (L"mv_data_place_" + std::to_wstring(::GetCurrentProcessId()));
        if (!ec) fs::create_directories(root, ec);
    }
    if (root.empty() || ec || !fs::is_directory(root, ec)) {
        TU::Invalid("the run's scratch folder is not there");
        return 0;
    }

    bool passed = false;
    const bool world = arm == "lost_world";
    if (!TU::Poll(world ? "the world" : "the main menu", 300, world ? &WorldUp : &SK::MainMenuUp)) {
        TU::Invalid("the %hs never stood", world ? "world" : "main menu");
    } else if (arm == "choose") {
        passed = Choose(root);
    } else if (arm == "found") {
        passed = Found(root);
    } else if (arm == "pictures") {
        std::string language;
        SK::OnGame([&] { language = CF::ResolveString(CR::rows::ui_language); });
        passed = Pictures(root);
        SK::OnGame([&] { CF::SetValue(CR::rows::ui_language, language.c_str()); });
    } else if (arm == "move") {
        passed = Move(root);
    } else if (arm == "moved") {
        passed = Moved(root);
    } else if (arm == "lost") {
        passed = Lost(root);
    } else if (world) {
        passed = LostWorld(root);
    } else if (arm == "back") {
        passed = Back(root);
    }
    if (passed && !TU::Over()) TU::PassAll();
    if (given.empty()) fs::remove_all(root, ec);   // the folder this run made, and nothing else
    return 0;
}

}  // namespace coop::dev::data_place_drill

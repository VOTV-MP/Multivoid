// coop/dev/catalog_drill.cpp -- see coop/dev/catalog_drill.h: the run, what its arms share, and the arm `page`. A check is
// made once the event it waits on has passed (the click handled, the job ended, the server's request logged); a bound
// only says INVALID.

#include "coop/dev/catalog_drill.h"

#include "catalog_drill_detail.h"
#include "drill_turns.h"  // the verdict and the game-thread waits (src-local)
#include "skins_screen_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/mod_data/data_place.h"
#include "coop/model_catalog/model_catalog.h"
#include "coop/player/local_body.h"
#include "coop/skin_convert/formula_model.h"
#include "coop/skin_file/skin_library.h"
#include "l10n/l10n.h"
#include "ui/skins_screen/skins_screen.h"
#include "ue_wrap/core/log.h"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace coop::dev::catalog_drill {
namespace {

namespace CF  = coop::config;
namespace CR  = coop::config_registry;
namespace fs  = std::filesystem;
namespace LB  = coop::local_body;
namespace LIB = coop::skin_file::library;
namespace MC  = coop::model_catalog;
namespace SI  = coop::skin_import;
namespace SS  = ui::skins_screen;
namespace SD  = ui::skins_screen::dev;
namespace sd  = coop::dev::skins_screen_drill::detail;
namespace TU  = coop::dev::drill_turns;

int g_logBase = 0;   // the lines the server's log held at the start of the run

fs::path ServeDir() {
    std::error_code ec;
    const fs::path temp = fs::temp_directory_path(ec);
    return ec ? fs::path() : temp / L"mv_catalog_serve";
}

std::vector<std::string> LogLines() {
    std::vector<std::string> lines;
    std::ifstream in(ServeDir() / L"requests.log");
    for (std::string line; std::getline(in, line);) lines.push_back(line);
    return lines;
}

// The catalog's own folder of downloaded files emptied, so every list, picture and model of the run is asked anew.
bool EmptyFolder() {
    std::wstring downloaded;
    if (!sd::OnGame([&] { downloaded = coop::data_place::DownloadedDir(); })) return false;
    if (downloaded.empty()) {
        TU::Invalid("there is no folder of downloaded files");
        return false;
    }
    std::error_code ec;
    fs::remove_all(fs::path(downloaded) / L"catalog", ec);
    return true;
}

// The model files the server gives out, and the folder emptied. The arm `site` has no server.
bool Prepare(bool site) {
    if (MC::OnThisPc() == site) {
        TU::Invalid("%hs", site ? "catalog_base is set, and the arm site is for the real one"
                               : "catalog_base is no address of this PC, and only the arm site asks the real one");
        return false;
    }
    if (site) return EmptyFolder();
    const fs::path dir = ServeDir();
    std::error_code ec;
    if (dir.empty() || !fs::exists(dir / L"requests.log", ec)) {
        TU::Invalid("serve.py is not running: there is no log of it in the temporary folder");
        return false;
    }
    g_logBase = static_cast<int>(LogLines().size());
    const coop::skin_convert::FormulaModel whole = coop::skin_convert::MakeFormulaModel(false);
    const coop::skin_convert::FormulaModel split = coop::skin_convert::MakeFormulaModel(true);
    if (!sd::Write(dir / L"model.mdl", whole.model.data(), whole.model.size()) ||
        !sd::Write(dir / L"split.mdl", split.model.data(), split.model.size()) ||
        !sd::Write(dir / L"t.mdl", split.textures.data(), split.textures.size()) || !detail::SetMode("ok")) {
        TU::Invalid("the model files could not be written for the server");
        return false;
    }
    return EmptyFolder();
}

// The job of `name` over, whatever its end.
bool Ended(const std::string& name, MC::Job& job) {
    if (!sd::WaitFor("the download to end", 240, [&] {
            const MC::Stage stage = MC::JobOf(name).stage;
            return stage == MC::Stage::Done || stage == MC::Stage::Cancelled || stage == MC::Stage::Failed;
        }))
        return false;
    sd::Drain();
    return sd::OnGame([&] { job = MC::JobOf(name); });
}

// The skin of the folder named `skin`, once the library has read it.
bool Listed(const std::string& skin, bool& adult) {
    return sd::WaitFor("the skin to be in the folder", 120, [&] {
        for (const LIB::Entry& e : LIB::Entries())
            if (e.name == skin && e.state == LIB::State::Ready) {
                adult = e.adult;
                return true;
            }
        return false;
    });
}

// The press of a download button, to a job that made a skin of the folder.
bool Download(SD::Part button, const char* what, const std::string& name, std::string& skin) {
    if (!sd::Press(button, what)) return false;
    MC::Job job;
    if (!Ended(name, job)) return false;
    if (job.stage != MC::Stage::Done || job.outcome.end != SI::End::Made) {
        TU::Fail("the model %hs made no skin: stage %d, outcome %d", name.c_str(), static_cast<int>(job.stage),
                 static_cast<int>(job.outcome.end));
        return false;
    }
    skin = job.outcome.skin;
    return true;
}

// A slow download of `name` begun: the server has its request, and the job is still on its way.
bool BeginSlow(const std::string& name) {
    if (!detail::SetMode("slow") || !detail::Pick(name) || !sd::Press(SD::Part::DownloadOnly, "Download only"))
        return false;
    if (!sd::WaitFor("the server to be asked for the model", 60,
                     [&] { return detail::Requests("slow", name + ".mdl") > 0; }))
        return false;
    return detail::Check([&] {
        if (MC::JobOf(name).stage != MC::Stage::Downloading) return "the job of " + name + " is not downloading";
        return SD::CatalogState() == sd::Wide(l10n::T("Downloading..."))
                   ? std::string()
                   : std::string("the pane does not say the model is downloading");
    });
}

bool PageSteps() {
    using detail::Check;
    TU::StepIs("list");
    if (!detail::OpenTab() || !detail::ListUp()) return false;
    size_t all = 0, shownCount = 0;
    if (!Check([&] {
            const auto list = MC::Current();
            const std::vector<std::string> shown = SD::CatalogShown();
            all = list->size();
            shownCount = shown.size();
            const size_t adults = static_cast<size_t>(
                std::count_if(list->begin(), list->end(), [](const MC::Entry& e) { return e.adult; }));
            const auto has = [&shown](const char* n) { return std::find(shown.begin(), shown.end(), n) != shown.end(); };
            if (adults == 0 || shown.size() != all - adults || has(detail::kAdult))
                return std::string("the adult models are not hidden");
            if (!has("mvdrill_ver_v2") || has("mvdrill_ver")) return std::string("a second version of a model is listed");
            char line[64] = "";
            l10n::Fmt(line, sizeof(line), l10n::T("Found: %d"), static_cast<int>(shown.size()));
            if (SD::CatalogStatus() != sd::Wide(line)) return std::string("the line does not say how many were found");
            return std::string();
        }))
        return false;
    TU::StepPassed();

    TU::StepIs("pictures");
    if (!detail::PicturesSettled() || !Check([] {
            std::wstring text;
            bool pictured = false;
            if (!SD::CatalogDrawn(detail::kOdd, text, pictured) || text != sd::Wide(detail::kOdd))
                return std::string("the first tile does not say its model");
            return pictured ? std::string() : std::string("the first tile has no picture");
        }))
        return false;
    TU::StepPassed();

    TU::StepIs("search");
    if (!detail::Search("two words", 1) || !detail::Search("WORDS TWO", 1) || !detail::Search("no such model", 0) ||
        !detail::Search("", shownCount))
        return false;
    TU::StepPassed();

    TU::StepIs("adult-switch");
    if (!sd::Press(SD::Part::ShowAdult, "Show 18+") ||
        !sd::WaitFor("the adult models to be listed", 60, [&] { return SD::CatalogShown().size() == all; }) ||
        !sd::Press(SD::Part::ShowAdult, "Show 18+") ||
        !sd::WaitFor("the adult models to be hidden", 60, [&] { return SD::CatalogShown().size() == shownCount; }) ||
        !sd::Press(SD::Part::ShowAdult, "Show 18+") ||
        !sd::WaitFor("the adult models to be listed", 60, [&] { return SD::CatalogShown().size() == all; }))
        return false;
    TU::StepPassed();

    TU::StepIs("download-and-wear");
    std::string skin;
    bool adult = false;
    if (!detail::Pick(detail::kModel) || !sd::WaitFor("the large picture", 60, [] { return SD::CatalogLargeShown(); }) ||
        !Download(SD::Part::DownloadWear, "Download and wear", detail::kModel, skin) || !Listed(skin, adult) ||
        !sd::WaitFor("the pick to move", 60, [&] { return LB::LocalSkinName() == skin; }))
        return false;
    sd::Drain();
    if (!Check([] {
            return sd::PartShown(SD::Part::CatalogWorn) && !sd::PartShown(SD::Part::CatalogWearRow)
                       ? std::string()
                       : std::string("the pane of the worn model still offers Wear");
        }))
        return false;
    TU::StepPassed();

    TU::StepIs("adult-only");
    std::string adultSkin;
    if (!detail::Pick(detail::kAdult) ||
        !Download(SD::Part::DownloadOnly, "Download only", detail::kAdult, adultSkin) || !Listed(adultSkin, adult))
        return false;
    sd::Drain();
    if (!Check([&] {
            if (!adult) return std::string("the skin of an adult model carries no adult mark");
            if (LB::LocalSkinName() != skin) return std::string("Download only changed the worn skin");
            return sd::PartShown(SD::Part::CatalogWearRow) ? std::string()
                                                           : std::string("the made skin is not offered to wear");
        }) ||
        !sd::Press(SD::Part::CatalogWear, "Wear") ||
        !sd::WaitFor("the pick to move", 60, [&] { return LB::LocalSkinName() == adultSkin; }))
        return false;
    TU::StepPassed();

    TU::StepIs("pictures-in-a-second-file");
    std::string splitSkin;
    if (!detail::Pick(detail::kSplit) || !Download(SD::Part::DownloadOnly, "Download only", detail::kSplit, splitSkin))
        return false;
    if (detail::Requests("", std::string(detail::kSplit) + "t.mdl") == 0) {
        TU::Fail("the second file of the model was never asked");
        return false;
    }
    TU::StepPassed();

    TU::StepIs("cancel");
    MC::Job job;
    if (!BeginSlow(detail::kCancel) || !sd::Press(SD::Part::CancelDownload, "Cancel") || !Ended(detail::kCancel, job))
        return false;
    if (job.stage != MC::Stage::Cancelled) {
        TU::Fail("the cancelled download ended as stage %d", static_cast<int>(job.stage));
        return false;
    }
    if (!Check([] {
            return sd::PartShown(SD::Part::DownloadOnly) ? std::string()
                                                         : std::string("a cancelled model is not offered again");
        }))
        return false;
    TU::StepPassed();

    TU::StepIs("tab-left");
    if (!BeginSlow(detail::kAway) || !sd::Press(SD::Part::MineTab, "My skins") || !Ended(detail::kAway, job)) return false;
    if (job.stage != MC::Stage::Done || job.outcome.end != SI::End::Made) {
        TU::Fail("the download did not go on after the tab was left: stage %d", static_cast<int>(job.stage));
        return false;
    }
    if (!Listed(job.outcome.skin, adult) ||
        !sd::WaitFor("the skin to have its tile", 60, [&] { return sd::Listed(job.outcome.skin); }))
        return false;
    TU::StepPassed();
    return detail::SetMode("ok");
}

}  // namespace

// ---- what the arms share --------------------------------------------------------------------------------------------

namespace detail {

bool SetMode(const char* mode) { return sd::Write(ServeDir() / L"mode.txt", mode, std::strlen(mode)); }

int Requests(const std::string& mode, const std::string& part) {
    const std::vector<std::string> lines = LogLines();
    int n = 0;
    for (size_t i = static_cast<size_t>(g_logBase); i < lines.size(); ++i)
        if ((mode.empty() || lines[i].rfind(mode + " ", 0) == 0) && lines[i].find(part) != std::string::npos) ++n;
    return n;
}

bool Check(const std::function<std::string()>& fault) {
    std::string why;
    if (!sd::OnGame([&] { why = fault(); })) return false;
    if (why.empty()) return !TU::Over();
    TU::Fail("%hs", why.c_str());
    return false;
}

bool OpenTab() {
    if (!sd::Press(SD::Part::Entry, "Skins line")) return false;
    if (!Check([] { return SS::IsOpen() ? std::string() : std::string("the line was pressed and no screen showed"); }))
        return false;
    if (!sd::Press(SD::Part::CatalogTab, "Model catalog")) return false;
    return Check([] { return SD::CatalogUp() ? std::string() : std::string("the tab Model catalog did not show"); });
}

bool ListUp() {
    if (!sd::WaitFor("the list to be loaded", 180, [] {
            const MC::ListState state = MC::Now().state;
            return state == MC::ListState::Ready || state == MC::ListState::Kept || state == MC::ListState::Failed;
        }))
        return false;
    if (MC::OnThisPc() && Requests("", "models.json") == 0) {
        TU::Invalid("serve.py saw no request for the list: is catalog_base set to its port?");
        return false;
    }
    if (!Check([] {
            return MC::Now().state == MC::ListState::Ready ? std::string() : std::string("the list was not loaded");
        }))
        return false;
    return sd::WaitFor("the list on the page", 60, [] { return !SD::CatalogShown().empty(); });
}

bool PicturesSettled() {
    sd::Drain();
    return sd::WaitFor("the pictures of the rows", 180, [] { return SD::CatalogPending() == 0; });
}

bool Search(const std::string& words, size_t expected) {
    if (!sd::OnGame([&] { SD::TypeSearch(words); })) return false;
    return sd::WaitFor("the search's answer", 60, [&] { return SD::CatalogShown().size() == expected; });
}

bool Pick(const std::string& name) {
    if (!sd::PressWidget("tile of the model", [name] { return SD::CatalogTile(name); })) return false;
    return Check([&] {
        return SD::CatalogChosen() == name ? std::string() : "the pane does not show the pressed model " + name;
    });
}

}  // namespace detail

DWORD WINAPI Thread(LPVOID) {
    const std::string arm = CF::ResolveEnum(CR::rows::catalog_drill);
    if (arm == "off" || CF::ReadEnv("VOTVCOOP_CAN_EPOCH").empty()) return 0;
    TU::Open("catalog", "catalog");
    TU::StepIs("ready");
    bool passed = false;
    if (!TU::Poll("the main menu", 300, &sd::MainMenuUp)) {
        TU::Invalid("the main menu never stood");
    } else if (Prepare(arm == "site") && sd::Stage()) {
        passed = !TU::Over() && (arm == "hostile" || arm == "split_set" ? detail::HostileSteps()
                                 : arm == "pictures"                   ? detail::PictureSteps()
                                 : arm == "site"                       ? detail::SiteSteps()
                                                                       : PageSteps());
        if (arm != "site") detail::SetMode("ok");
        sd::Restore(arm == "pictures");  // however the run ended
    }
    if (passed) TU::PassAll();
    return 0;
}

}  // namespace coop::dev::catalog_drill

// coop/dev/catalog_drill_arms.cpp -- the arms `hostile` and `pictures` of catalog_drill. See coop/dev/catalog_drill.h.

#include "catalog_drill_detail.h"
#include "drill_turns.h"  // the verdict and the game-thread waits (src-local)
#include "skins_screen_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/catalog_red.h"
#include "coop/dev/game_window.h"
#include "l10n/l10n.h"
#include "ui/skins_screen/skins_screen.h"

#include <cstring>
#include <string>

namespace coop::dev::catalog_drill::detail {
namespace {

namespace CF = coop::config;
namespace CR = coop::config_registry;
namespace MC = coop::model_catalog;
namespace SS = ui::skins_screen;
namespace SD = ui::skins_screen::dev;
namespace sd = coop::dev::skins_screen_drill::detail;
namespace TU = coop::dev::drill_turns;

constexpr DWORD kShotHoldMs = 2500;   // the rig's capture of a `rig: SHOT` line

bool NoPicture(const std::string& name, const char* what) {
    return Check([&] {
        std::wstring text;
        bool pictured = false;
        if (!SD::CatalogDrawn(name, text, pictured)) return "the tile of " + name + " is not drawn";
        return pictured ? std::string(what) + " was shown as a picture" : std::string();
    });
}

// The tab left and shown again with the list's day taken as passed, the server in `mode`.
bool AskAgain(const char* mode) {
    if (!sd::Press(SD::Part::MineTab, "My skins") || !SetMode(mode)) return false;
    coop::dev::catalog_red::ForceStale();
    return sd::Press(SD::Part::CatalogTab, "Model catalog");
}

// What the line under the search says of a set that was not taken. Game thread.
std::wstring LineOfOld() {
    const MC::Status now = MC::Now();
    if (now.refused) return sd::Wide(l10n::T("GitHub limits downloads for now. Try again later."));
    char line[256] = "";
    l10n::Fmt(line, sizeof(line), l10n::T("GitHub did not answer. This list is from %s."), now.day.c_str());
    return sd::Wide(line);
}

// One failing ask over the list held: the list stays as it was, and the line says so.
bool OldSetStays(const char* mode, size_t held) {
    TU::StepIs(std::string("old-set-") + mode);
    const bool refusal = std::strcmp(mode, "429") == 0;
    if (!AskAgain(mode)) return false;
    // An ask that never comes leaves the list Ready: the core has to take catalog_red::TakeStale() in Open().
    if (!sd::WaitFor("the ask over the held list to fail", 120, [&] {
            const MC::Status now = MC::Now();
            const auto list = MC::Current();
            return (refusal ? now.refused : now.state == MC::ListState::Kept) || !list || list->size() != held;
        }))
        return false;
    sd::Drain();
    if (!Check([&] {
            const auto list = MC::Current();
            if (!list || list->size() != held) return std::string("the old list did not stay: it was changed by ") + mode;
            if (SD::CatalogStatus() != LineOfOld()) return std::string("the line does not say the list is an old one");
            return std::string();
        }))
        return false;
    TU::StepPassed();
    return true;
}

}  // namespace

bool HostileSteps() {
    TU::StepIs("bad-picture");
    if (!SetMode("badpng") || !OpenTab() || !ListUp() || !PicturesSettled() ||
        !NoPicture(kOdd, "a file that is no picture"))
        return false;
    TU::StepPassed();

    TU::StepIs("big-picture");
    const std::string farName = std::string(kFar) + "_0";
    if (!SetMode("oversize") || !Search(kFar, 5) || !PicturesSettled()) return false;
    if (Requests("oversize", farName + "_small.png") == 0) {
        TU::Invalid("the picture of %hs was never asked of the server", farName.c_str());
        return false;
    }
    if (!NoPicture(farName, "a picture over its size")) return false;
    TU::StepPassed();

    size_t held = 0;
    if (!SetMode("ok") || !sd::OnGame([&] {
            SD::TypeSearch("");
            held = MC::Current()->size();
        }))
        return false;
    for (const char* mode : {"tagsfail", "oversize", "302"}) {
        if (!OldSetStays(mode, held)) return false;
        if (!AskAgain("ok") || !sd::WaitFor("the list to be taken again", 120,
                                            [] { return MC::Now().state == MC::ListState::Ready; }))
            return false;
    }
    return OldSetStays("429", held);   // last: it holds every request back for ten minutes
}

bool PictureSteps() {
    for (const char* lang : {"en", "ru", "zh_CN"}) {
        const std::string tag = std::string("catalog-") + lang + "-";
        const bool english = std::strcmp(lang, "en") == 0;
        TU::StepIs(tag + "pictures");
        sd::OnGame([&] { CF::SetValue(CR::rows::ui_language, lang); });
        if (!sd::WaitFor("the language", 60,
                         [&] { return std::strcmp(l10n::ActiveLocale(), english ? "" : lang) == 0; }) ||
            !sd::MenuTicked() || !OpenTab() || !ListUp() || !PicturesSettled())
            return false;
        sd::Shot(tag + "list", kShotHoldMs);
        if (!Pick(kModel) || !sd::WaitFor("the large picture", 60, [] { return SD::CatalogLargeShown(); })) return false;
        sd::Shot(tag + "model", kShotHoldMs);
        if (!sd::Press(SD::Part::ShowAdult, "Show 18+") || !Pick(kAdult) ||
            !sd::WaitFor("the large picture", 60, [] { return SD::CatalogLargeShown(); }))
            return false;
        sd::Shot(tag + "adult", kShotHoldMs);
        if (!sd::Press(SD::Part::ShowAdult, "Show 18+")) return false;
        sd::OnGame([] { coop::dev::game_window::PostKeyPress(VK_ESCAPE); });
        if (!sd::MenuTicked()) return false;
        if (!Check([] { return SS::IsOpen() ? std::string("Escape did not close the screen") : std::string(); }))
            return false;
        TU::StepPassed();
    }
    return true;
}

bool SiteSteps() {
    constexpr const char* kReal = "alpha_barney";   // a small one of the site's list
    TU::StepIs("site-list");
    if (!OpenTab() || !ListUp() || !PicturesSettled()) return false;
    sd::Shot("site-list", kShotHoldMs);
    if (!Check([] {
            std::wstring text;
            bool pictured = false;
            const std::vector<std::string> shown = SD::CatalogShown();
            UE_LOGI("catalog-drill: the site lists %zu models", shown.size());
            return SD::CatalogDrawn(shown.front(), text, pictured) && pictured
                       ? std::string()
                       : "the first tile has no picture: " + shown.front();
        }))
        return false;
    TU::StepPassed();
    TU::StepIs("site-model");
    if (!sd::OnGame([&] { SD::TypeSearch(kReal); }) ||
        !sd::WaitFor("the search's answer", 60, [&] {
            const std::vector<std::string> shown = SD::CatalogShown();
            return !shown.empty() && shown.size() < 10 && shown.front() == kReal;
        }) ||
        !PicturesSettled() || !Pick(kReal) || !sd::WaitFor("the large picture", 60, [] { return SD::CatalogLargeShown(); }) ||
        !sd::Press(SD::Part::DownloadWear, "Download and wear") ||
        !sd::WaitFor("the download to end", 240, [&] {
            const MC::Stage stage = MC::JobOf(kReal).stage;
            return stage == MC::Stage::Done || stage == MC::Stage::Failed;
        }))
        return false;
    sd::Drain();
    sd::Shot("site-model", kShotHoldMs);
    if (!Check([&] {
            return sd::PartShown(SD::Part::CatalogWorn) ? std::string()
                                                        : "the model is not worn: stage " +
                                                              std::to_string(static_cast<int>(MC::JobOf(kReal).stage));
        }))
        return false;
    TU::StepPassed();
    return true;
}

}  // namespace coop::dev::catalog_drill::detail

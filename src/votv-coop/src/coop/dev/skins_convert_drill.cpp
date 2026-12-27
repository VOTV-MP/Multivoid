// coop/dev/skins_convert_drill.cpp -- see coop/dev/skins_convert_drill.h. A check is made once the event it waits on has
// passed (the click handled, the window answered, the order answered, the menu ticked); a bound only says INVALID.

#include "coop/dev/skins_convert_drill.h"

#include "drill_turns.h"  // the verdict and the game-thread waits (src-local)
#include "skins_convert_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/player/local_body.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ui/file_window.h"
#include "ui/mod_settings/mod_settings.h"
#include "ui/skins_screen/convert_list.h"
#include "ui/skins_screen/convert_words.h"
#include "ui/skins_screen/skins_screen.h"
#include "ue_wrap/engine/umg_build.h"

#include <cstdio>
#include <optional>

namespace coop::dev::skins_convert_drill {
namespace detail {
namespace {

namespace CL = ui::convert_list;
namespace SS = ui::skins_screen;
namespace SD = ui::skins_screen::dev;
namespace sd = coop::dev::skins_screen_drill::detail;
namespace TU = coop::dev::drill_turns;

}  // namespace

size_t RowCount() {
    size_t n = 0;
    sd::OnGame([&] { n = CL::Rows().size(); });
    return n;
}

uint32_t RowId(size_t i) {
    uint32_t id = 0;
    sd::OnGame([&] {
        if (i < CL::Rows().size()) id = CL::Rows()[i].id;
    });
    return id;
}

bool AllAnswered() {
    for (const CL::Row& row : CL::Rows())
        if (row.state == CL::State::Converting) return false;
    return true;
}

bool Choose(const std::vector<std::wstring>& paths, size_t rows) {
    if (!sd::OnGame([&] { ui::file_window::DevAnswer(paths); })) return false;
    if (!sd::Press(SD::Part::Choose, "Choose files")) return false;
    if (!sd::WaitFor("the chosen files' rows", 60, [rows] { return CL::Rows().size() >= rows; })) return false;
    sd::Drain();
    return !TU::Over();
}

bool PressRow(uint32_t id) {
    return sd::PressWidget("the model's row", [id] { return SD::ModelRow(id); });
}

bool OpenTab() {
    return sd::Press(SD::Part::Entry, "Skins line") && sd::Press(SD::Part::ConvertTab, "the tab Convert a model");
}

}  // namespace detail

namespace {

using namespace detail;

namespace CF  = coop::config;
namespace CR  = coop::config_registry;
namespace CL  = ui::convert_list;
namespace CW  = ui::convert_words;
namespace fs  = std::filesystem;
namespace LB  = coop::local_body;
namespace MS  = ui::mod_settings;
namespace SI  = coop::skin_import;
namespace SS  = ui::skins_screen;
namespace SD  = ui::skins_screen::dev;
namespace sd  = coop::dev::skins_screen_drill::detail;
namespace TU  = coop::dev::drill_turns;
namespace U   = ue_wrap::umg;
namespace V   = ui::skins_view;

constexpr const char* kTag = "skins-convert";
constexpr const char* kName = "mvdrill_conv";       // the name typed for the model
constexpr const char* kAddRow = "profile_add_skin";  // the Settings row's identifier

const CR::Row* SkinRow() { return CR::rows::player_skin.row; }

bool Check(const std::function<std::string()>& fault) {
    std::string why;
    if (!sd::OnGame([&] { why = fault(); })) return false;
    if (why.empty()) return !TU::Over();
    TU::Fail("%hs", why.c_str());
    return false;
}

std::wstring Counted(int ready, int notMade) {
    char line[192] = "";
    if (l10n::Fmt(line, sizeof(line), l10n::T("%1$d ready, %2$d not made"), ready, notMade) < 0) return {};
    return sd::Wide(line);
}

// Why the tab is not up with its two rows, the made one saying so; empty when it is.
std::string RowsStand() {
    if (!SS::IsOpen() || !SD::ConvertShown()) return "the tab is not the one shown";
    const std::vector<CL::Row>& rows = CL::Rows();
    if (rows.size() != 2 || !CL::Made(rows[0]) || SD::ModelRowState(rows[0].id) != sd::Wide(l10n::T("Ready")))
        return "the rows did not stand over Back";
    return {};
}

// The "+" tile to the tab, the three files chosen, a name and the mark, Convert.
bool ConvertSteps(const Models& models, std::string& skin) {
    TU::StepIs("open");
    if (!Check([] { return sd::EntryFault(sd::MainMenu()); }) || !sd::Press(SD::Part::Entry, "Skins line")) return false;
    if (!Check([] {
            return SS::IsOpen() && !SD::ConvertShown() ? std::string()
                                                       : std::string("the screen did not show on My skins");
        }))
        return false;
    if (!sd::WaitFor("the skin folder to be read", 180, &sd::AllRead)) return false;
    sd::Drain();
    TU::StepPassed();

    TU::StepIs("tile");
    if (!sd::PressTile(V::kAddKey)) return false;
    if (!Check([] {
            return SD::ConvertShown() ? std::string() : std::string("the '+' tile did not open the tab");
        }))
        return false;
    TU::StepPassed();

    TU::StepIs("choose");
    if (!Choose({models.good.wstring(), models.textures.wstring(), models.broken.wstring()}, 2)) return false;
    if (!Check([&] {
            const std::vector<CL::Row>& rows = CL::Rows();
            if (rows.size() != 2) return std::string("the textures' file got a row of its own");
            if (rows[0].mdl.filename() != models.good.filename() || rows[1].mdl.filename() != models.broken.filename())
                return std::string("the two rows are not the two models");
            if (SD::ModelChosen() != rows[0].id) return std::string("the first model added is not chosen");
            if (SD::LineNow(SD::Line::Footer) != Counted(0, 2)) return std::string("the footer does not count the rows");
            return std::string();
        }))
        return false;
    TU::StepPassed();

    TU::StepIs("name");
    sd::OnGame([] { SD::TypeModelName(kName); });
    if (!sd::Press(SD::Part::Mark, "Adults only")) return false;
    if (!Check([] {
            const std::vector<CL::Row>& rows = CL::Rows();
            return rows.size() == 2 && rows[0].title == kName && rows[0].adult
                       ? std::string()
                       : std::string("the typed name and the mark are not on the row");
        }))
        return false;
    TU::StepPassed();

    TU::StepIs("convert");
    const uint32_t made = RowId(0), refused = RowId(1);
    if (!sd::Press(SD::Part::Convert, "Convert") || !sd::WaitFor("the orders' answers", 300, &AllAnswered)) return false;
    sd::Drain();
    if (!Check([&] {
            const std::vector<CL::Row>& rows = CL::Rows();
            if (rows.size() != 2 || rows[0].outcome.end != SI::End::Made) return std::string("the good model was not made");
            if (rows[1].outcome.end != SI::End::Refused) return std::string("the broken file was not refused");
            if (SD::ModelRowState(made) != sd::Wide(l10n::T("Ready"))) return std::string("the made row does not say Ready");
            if (SD::ModelRowState(refused).empty()) return std::string("the refused model's row does not say why");
            if (SD::ModelChosen() != made) return std::string("the choice moved at Convert");
            if (SD::LineNow(SD::Line::Footer) != Counted(1, 1)) return std::string("the footer does not count the rows");
            skin = rows[0].outcome.skin;
            return std::string();
        }))
        return false;
    TU::StepPassed();

    TU::StepIs("refused");
    if (!PressRow(refused)) return false;
    if (!Check([&] {
            const std::vector<CL::Row>& rows = CL::Rows();
            const std::wstring why =
                sd::Wide(CW::Refused(rows[1].outcome, coop::text::ToUtf8(rows[1].mdl.stem().wstring())));
            return !why.empty() && SD::LineNow(SD::Line::ModelState) == why
                       ? std::string()
                       : std::string("the pane of the refused model does not say why");
        }))
        return false;
    TU::StepPassed();

    TU::StepIs("back");
    if (!sd::Press(SD::Part::Back, "Back")) return false;
    if (!Check([] { return SS::IsOpen() ? std::string("Back did not leave the screen") : std::string(); })) return false;
    if (!OpenTab() || !Check(&RowsStand)) return false;
    if (!sd::Press(SD::Part::Back, "Back")) return false;
    TU::StepPassed();
    return true;
}

// The game's Settings on our page with the Profile area open, and `pick` chosen in the skin row and not applied.
bool StagePick(const std::string& pick) {
    bool pressed = false;
    sd::OnGame([&] { pressed = MS::PressSettings(sd::MainMenu()); });
    if (!pressed) {
        TU::Invalid("the Settings button could not be pressed");
        return false;
    }
    if (!sd::WaitFor("our Settings rows", 60, [] { return MS::Built(); })) return false;
    sd::OnGame([] { MS::ExpandAreaOf(SkinRow()); });
    if (!sd::WaitFor("the Profile section", 60, [] { return MS::ProfileShown(); })) return false;
    sd::OnGame([] {
        U::ScrollWidgetIntoView(MS::Scroll(), MS::RowWidget(SkinRow()), false, U::ScrollWhere::TopOrLeft);
    });
    if (!sd::MenuTicked() || !sd::PressWidget("the skin row", [] { return MS::Control(SkinRow()); })) return false;
    size_t at = 0;
    if (!sd::WaitFor("the skin list", 60, [&] {
            for (size_t i = 0; i < MS::SkinListRows(SkinRow()); ++i)
                if (MS::SkinListName(SkinRow(), i) == pick) {
                    at = i;
                    return true;
                }
            return false;
        }))
        return false;
    sd::OnGame([&] { MS::SkinListReveal(SkinRow(), at); });
    if (!sd::MenuTicked() || !sd::PressWidget("a skin of the list", [&] { return MS::SkinListButton(SkinRow(), at); }))
        return false;
    return sd::WaitFor("the pick to be staged", 60, [&] {
        std::string staged;
        return MS::Staged(SkinRow(), staged) && staged == pick;
    });
}

// Settings' row to the tab, Wear over a staged pick, and Apply.
bool SettingsSteps(const std::string& skin) {
    TU::StepIs("settings-pick");
    if (!StagePick(sd::kBackupSkin)) return false;
    TU::StepPassed();

    TU::StepIs("settings-open");
    std::optional<int32_t> settingsPage;
    sd::OnGame([&] { U::ScrollWidgetIntoView(MS::Scroll(), MS::NamedRow(kAddRow)); });
    if (!sd::MenuTicked()) return false;
    if (!sd::PressWidget("the row Add a skin", [] { return MS::NamedControl(kAddRow); })) return false;
    if (!Check([] {
            return SS::IsOpen() && SD::ConvertShown() && SD::SwitcherNow() == std::optional<int32_t>(SD::PageIndex())
                       ? std::string()
                       : std::string("the Settings row did not open the tab");
        }))
        return false;
    if (!Check(&RowsStand)) return false;
    TU::StepPassed();

    TU::StepIs("wear");
    if (!PressRow(RowId(0)) || !sd::Press(SD::Part::ModelWear, "Wear")) return false;
    if (!sd::WaitFor("the pick to move", 60, [&] { return LB::LocalSkinName() == skin; })) return false;
    sd::Drain();
    if (!Check([] {
            return sd::PartShown(SD::Part::ModelWorn) && !sd::PartShown(SD::Part::ModelWearRow)
                       ? std::string()
                       : std::string("the pane of the worn skin still offers Wear");
        }))
        return false;
    TU::StepPassed();

    TU::StepIs("apply");
    if (!sd::Press(SD::Part::Back, "Back")) return false;
    if (!Check([] {
            return !SS::IsOpen() && SD::SwitcherNow() != std::optional<int32_t>(SD::PageIndex())
                       ? std::string()
                       : std::string("Back did not leave the screen");
        }))
        return false;
    bool applied = false;
    sd::OnGame([&] { applied = MS::DevPressApply(); });
    if (!applied) {
        TU::Invalid("Settings' Apply could not be pressed");
        return false;
    }
    sd::Drain();
    if (!sd::MenuTicked()) return false;
    if (!Check([&] {
            return LB::LocalSkinName() == skin ? std::string()
                                               : std::string("Apply wrote the older pick over the worn skin");
        }))
        return false;
    if (!Check([] {
            return MS::ProfileShown() ? std::string()
                                      : std::string("Back did not return to the Profile section of Settings");
        }))
        return false;
    TU::StepPassed();
    return true;
}

bool OnSteps(const Models& models) {
    std::string skin;
    return ConvertSteps(models, skin) && SettingsSteps(skin);
}

bool WriteModels(Models& models) {
    if (!sd::WriteModel(models.dir, models.good)) return false;
    models.textures = models.dir / L"mvdrillT.mdl";
    models.broken = models.dir / L"mvdrill_broken.mdl";
    static const char junk[] = "not a model";
    return sd::Write(models.broken, junk, sizeof(junk) - 1);
}

}  // namespace

DWORD WINAPI Thread(LPVOID) {
    const std::string arm = CF::ResolveEnum(CR::rows::skins_convert_drill);
    if (arm == "off" || CF::ReadEnv("VOTVCOOP_CAN_EPOCH").empty()) return 0;
    TU::Open(kTag, "skins_convert");
    TU::StepIs("ready");
    Models models;
    bool passed = false;
    if (!TU::Poll("the main menu", 300, &sd::MainMenuUp)) {
        TU::Invalid("the main menu never stood");
    } else if (!WriteModels(models)) {
        TU::Invalid("the models could not be written to a temporary folder");
    } else if (sd::Stage()) {
        passed = !TU::Over() && (arm == "pictures" ? PictureSteps(models)
                                 : arm == "window" ? WindowSteps()
                                                   : OnSteps(models));
        sd::OnGame([] { MS::DevPressBack(); });   // a pick still staged is dropped, however the run ended
        sd::Restore(arm == "pictures");
    }
    if (passed) TU::PassAll();
    sd::RemoveModels(models.dir);
    return 0;
}

}  // namespace coop::dev::skins_convert_drill

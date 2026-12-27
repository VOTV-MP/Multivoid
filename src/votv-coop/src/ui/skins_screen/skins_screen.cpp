// ui/skins_screen/skins_screen.cpp -- the Skins screen's page: built into the menu's switcher at the first press in a
// menu instance, its two tabs and their footer. My skins' view is made anew at the skin library's news and at the body's
// skinMoved, the orders on the player's files sent to coop/skin_import; the tab "Convert a model" is convert_page's.
// Frame work runs only for a built page that is up, or that a sibling stands over: from the main menu's tick and the
// pause menu's. See ui/skins_screen/skins_screen.h.

#include "ui/skins_screen/skins_screen.h"
#include "ui/skins_screen/skins_parts.h"

#include "coop/dev/skins_screen_red.h"
#include "coop/player/file_skin_source.h"
#include "coop/player/local_body.h"
#include "coop/player/roster.h"
#include "coop/player/skin_label.h"
#include "coop/player/skin_registry.h"
#include "coop/session/join_progress.h"
#include "coop/skin_convert/skin_convert.h"
#include "coop/skin_file/skin_library.h"
#include "coop/skin_import/skin_import.h"
#include "l10n/l10n.h"
#include "ui/mod_settings/mod_settings.h"
#include "ui/multiplayer_menu.h"
#include "ui/native_dialog.h"
#include "ui/native_keys.h"
#include "ui/native_screen_page.h"
#include "ui/native_text_field.h"
#include "ui/open_in_windows.h"
#include "ui/pause_players/pause_players.h"
#include "ui/skin_thumbs.h"
#include "ui/window_filter.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/paths.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/ui_menu.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"
#include "ue_wrap/engine/widget_state.h"

#include <windows.h>

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <optional>

namespace ui::skins_screen {
namespace {

namespace V    = ui::skins_view;
namespace Red  = coop::dev::skins_screen_red;
namespace LB   = coop::skin_file::library;
namespace SI   = coop::skin_import;
namespace NS   = ui::native_screen;
namespace U    = ue_wrap::umg;
namespace P    = ue_wrap::profile;
namespace WC   = ue_wrap::widget_click;
namespace pane = detail::pane;
namespace tiles = detail::tiles;
namespace tabs = detail::tabs;
namespace convert_page = detail::convert_page;
using detail::Tab;

constexpr const char* kTag = "skins_screen";
constexpr const char* kDeleteTag = "skins_delete";

// One menu instance's page: everything below belongs to g_menu, and is dropped at the next menu's tick or press.
ue_wrap::CachedObjRef g_menu;
ue_wrap::CachedObjRef g_root;
ue_wrap::CachedObjRef g_switcher;
NS::PageOwner g_owner(kTag);
NS::FitProbe g_fit(kTag, detail::kWindowH);
ui::native_keys::EscapeEdge g_esc;
bool g_built = false;
bool g_displaced = false;   // a sibling screen stands over the page and may hand the switcher back to it
uint32_t g_generation = 0;  // moves when a page is dropped: an answer asked for before that is not taken
void* g_backBtn = nullptr;
void* g_openBtn = nullptr;
void* g_convertBtn = nullptr;
void* g_status = nullptr;   // the footer's line
void* g_frame = nullptr;
Tab g_tab = Tab::Mine;

std::vector<V::Row> g_rows;
std::string g_want;         // the tile the player chose, by key, and its file's name: kept over every new view
std::string g_wantFile;
std::string g_chosen;       // the tile the pane shows: the wanted one, or what stands for it
bool g_busy = false;        // an order on the files is running
uint64_t g_lastEntryMs = 0;   // the main menu's last try to put the line in

bool Shown() { return g_built && g_root.Alive() && g_owner.Shown(); }

const V::Tile* Chosen() { return V::TileOf(g_rows, g_chosen); }

bool PauseMenu() {
    void* const menu = g_menu.Get();
    return menu && ue_wrap::ui_menu::IsPauseInstance(menu);
}

pane::Context MakeContext() {
    pane::Context c;
    c.mainMenu = !PauseMenu();
    coop::roster::Refresh();
    coop::roster::Snapshot snap;
    coop::roster::GetSnapshot(snap);
    c.guest = snap.inSession && !snap.localIsHost;
    c.host = snap.inSession && snap.localIsHost;
    c.backup = coop::skin_label::Of(coop::local_body::LocalBackupSkinCopy());
    c.busy = g_busy;
    return c;
}

void ShowPane() { pane::Show(Chosen(), MakeContext()); }

// The pictures of the chosen skin are asked before the rows'.
void AskChosenPicture() {
    const V::Tile* const tile = Chosen();
    if (tile && tile->kind == V::Kind::Skin && tile->state == LB::State::Ready && !tile->name.empty())
        ui::skin_thumbs::Request({tile->name}, ui::skin_thumbs::Framing::Figure);
}

// The wanted tile, else the file it was, else the worn skin, else the first skin there is.
const V::Tile* Pick() {
    if (const V::Tile* const t = V::TileOf(g_rows, g_want)) return t;
    if (!g_wantFile.empty())
        for (const V::Row& row : g_rows)
            for (const V::Tile& t : row.tiles)
                if (t.file == g_wantFile) return &t;
    if (const V::Tile* const t = V::TileOf(g_rows, coop::local_body::LocalSkinName())) return t;
    return V::FirstSkin(g_rows);
}

void Remake() {
    if (!g_built || !g_root.Alive()) return;
    std::vector<V::Listed> skins;
    for (const coop::skins::SkinEntry& e : coop::skins::Entries())
        skins.push_back({e.name, coop::skin_label::Of(e.name), coop::skins::GroupOf(e.name)});
    g_rows = V::Make(skins, LB::Entries(), coop::local_body::LocalSkinName(), LB::More());
    const V::Tile* const tile = Pick();
    g_chosen = tile ? V::KeyOf(*tile) : std::string();
    if (tile && g_chosen == g_want) g_wantFile = tile->file;
    AskChosenPicture();
    tiles::Show(g_rows, g_chosen);
    ShowPane();
}

// ---- the tabs and the footer ---------------------------------------------------------------------------------------

// The footer's line and its primary button, of the tab shown.
void ShowFooter() {
    const bool convert = g_tab == Tab::Convert;
    detail::Say(g_status, convert ? convert_page::FooterLine().c_str()
                                  : l10n::T("You can also pick a skin in Settings > Multiplayer: Profile."));
    NS::SetFooterButtonShown(g_openBtn, !convert);
    NS::SetFooterButtonShown(g_convertBtn, convert);
    if (convert)
        NS::SetFooterButtonEnabled(g_convertBtn,
                                   ui::convert_list::CountsOf(ui::convert_list::Rows()).toConvert > 0);
}

void ShowTab(Tab tab) {
    if (!Shown()) return;
    if (pane::Renaming()) {
        pane::EndRename();
        ShowPane();
    }
    convert_page::Blur();
    g_tab = tab;
    tabs::Show(tab);
    if (tab == Tab::Convert) {
        convert_page::OnShown();
        convert_page::Show();
    }
    ShowFooter();
    g_fit.MarkDirty();
}

// The rows of models, the chosen one and the worn mark are written anew.
void ShowConvert() {
    if (!Shown() || g_tab != Tab::Convert) return;
    convert_page::Show();
    ShowFooter();
}

void OnConvertNews() {
    convert_page::ListChanged();
    ShowConvert();
}

// ---- the page's own events -----------------------------------------------------------------------------------------

void Choose(const std::string& key) {
    if (!Shown()) return;
    const V::Tile* const pressed = V::TileOf(g_rows, key);
    if (pressed && pressed->kind == V::Kind::Add) {
        ShowTab(Tab::Convert);
        return;
    }
    pane::EndRename();
    g_want = g_chosen = key;
    const V::Tile* const tile = Chosen();
    g_wantFile = tile ? tile->file : std::string();
    AskChosenPicture();
    tiles::Choose(g_chosen);
    pane::Answer({}, false);
    ShowPane();
}

// [dev] The eager_mark red of the screen's drill: the mark moves to the chosen tile at the press.
void MarkAtPress() {
    for (V::Row& row : g_rows)
        for (V::Tile& t : row.tiles) t.worn = ::_stricmp(V::KeyOf(t).c_str(), g_chosen.c_str()) == 0;
    tiles::Show(g_rows, g_chosen);
    ShowPane();
}

// The one way either tab wears a skin. The mark moves when the body says its pick has (local_body::skinMoved), not at
// the press.
void WearSkin(const std::string& skin) {
    pane::Answer({}, false);
    const std::string name = Red::TakeRefusedWear() ? std::string("mvdrill_no_such_skin") : skin;   // [dev] drill
    if (Red::Is(Red::Arm::EagerMark)) MarkAtPress();
    coop::local_body::RequestSkin(name);
}

void Wear() {
    const V::Tile* const tile = Chosen();
    if (!Shown() || !tile || tile->kind != V::Kind::Skin || tile->state != LB::State::Ready || tile->name.empty()) return;
    WearSkin(tile->name);
}

void Rename() {
    const V::Tile* const tile = Chosen();
    if (!Shown() || !tile || g_busy) return;
    pane::Answer({}, false);
    pane::StartRename(tile->label);
    ShowPane();
}

void Answer(const char* line) { pane::Answer(line ? line : "", true); }

void OnRenamed(uint32_t generation, const SI::Outcome& out) {
    if (generation != g_generation) return;
    g_busy = false;
    if (!g_root.Alive()) return;   // the menu died with the widgets, and no other has ticked yet
    if ((out.end == SI::End::Made || out.end == SI::End::OldStays) && !out.skin.empty()) {
        g_want = out.skin;
        g_wantFile = out.file;
    }
    Answer(out.end == SI::End::CannotRead    ? l10n::T("The file is gone or was changed.")
           : out.end == SI::End::CannotWrite ? l10n::T("The skin cannot be saved in the folder.")
           : out.end == SI::End::OldStays    ? l10n::T("The new name is saved, but the old file is in use.")
           : out.end == SI::End::NoMemory    ? l10n::T("Not enough memory. Try again.")
           : out.end == SI::End::Refused     ? l10n::T("The file is damaged or not allowed.")
                                             : nullptr);
    Remake();
}

void Save() {
    const V::Tile* const tile = Chosen();
    if (!Shown() || !pane::Renaming() || !tile || g_busy) return;
    const std::string name = tile->name;
    const std::string title = pane::RenameText();
    if (!coop::skin_convert::HasTitle(title)) return;   // no name in it: the field stays and nothing is ordered
    pane::EndRename();
    g_busy = true;
    ShowPane();
    SI::Rename(name, title, [generation = g_generation](const SI::Outcome& out) { OnRenamed(generation, out); });
}

void Cancel() {
    pane::EndRename();
    ShowPane();
}

void OnDeleted(uint32_t generation, const SI::Outcome& out) {
    if (generation != g_generation) return;
    g_busy = false;
    if (!g_root.Alive()) return;
    if (out.end == SI::End::Made) {
        g_want = coop::local_body::LocalSkinName();   // the backup when the deleted one was worn
        g_wantFile.clear();
    }
    Answer(out.end == SI::End::CannotRead    ? l10n::T("The file is gone or was changed.")
           : out.end == SI::End::CannotWrite ? l10n::T("The file is in use. Try again.")
           : out.end == SI::End::NoMemory    ? l10n::T("Not enough memory. Try again.")
                                             : nullptr);
    Remake();
}

// `skin` is empty for a file the library refuses, which goes by its own name.
void DeleteConfirmed(uint32_t generation, const std::string& skin, const std::string& file) {
    if (generation != g_generation || g_busy || !g_root.Alive()) return;
    g_busy = true;
    pane::Answer({}, false);
    ShowPane();
    const auto done = [generation](const SI::Outcome& out) { OnDeleted(generation, out); };
    if (!skin.empty())
        SI::Remove(skin, done);
    else
        SI::RemoveFile(file, done);
}

void Delete() {
    const V::Tile* const tile = Chosen();
    if (!Shown() || !tile || tile->file.empty() || g_busy) return;
    pane::EndRename();
    char title[320] = "";
    if (l10n::Fmt(title, sizeof(title), l10n::T("Delete %s?"), tile->label.c_str()) < 0) return;
    ui::native_dialog::Spec spec;
    spec.tag = kDeleteTag;
    spec.title = title;
    // A refused file's window says first why it is refused, in the tile's words.
    if (tile->state == LB::State::Refused)
        spec.body.push_back({detail::RefusalWords(*tile), ui::native_dialog::Tone::Body, {}});
    spec.body.push_back({l10n::T("The file is deleted for good."), ui::native_dialog::Tone::Body, {}});
    if (tile->worn) spec.body.push_back({l10n::T("You will wear your backup skin."), ui::native_dialog::Tone::Body, {}});
    const std::string skin = tile->state == LB::State::Ready ? tile->name : std::string();
    const std::string file = tile->file;
    spec.buttons.push_back({l10n::Tc("button", "Cancel"), ui::native_dialog::Role::Back, nullptr});
    spec.buttons.push_back({l10n::Tc("button", "Delete"), ui::native_dialog::Role::Confirm,
                            [generation = g_generation, skin, file] { DeleteConfirmed(generation, skin, file); }});
    spec.enterAnswers = false;
    ui::native_dialog::Open(std::move(spec));
}

void OpenFolder() {
    const std::wstring data = ue_wrap::paths::ModDataDir();
    if (!data.empty()) ui::open_in_windows::ShowFolder((std::filesystem::path(data) / L"skins").wstring());
}

// ---- showing and hiding --------------------------------------------------------------------------------------------

// What every way of going down does while the widgets live.
void CloseWork() {
    ui::skin_thumbs::Hidden();
    pane::EndRename();
    convert_page::Blur();
    ui::native_dialog::Close(kDeleteTag);
}

void Hide(const char* why) {
    if (!Shown()) return;
    CloseWork();
    g_displaced = false;
    if (g_owner.Hide(g_switcher.Get(), why) == NS::PageOwner::HideResult::Closed) ui::mod_settings::SetCovered(false);
}

// The page came up, at a press or because the switcher came back to it: the folder is walked and the view made anew.
void Present(bool fresh) {
    g_displaced = false;
    ui::mod_settings::SetCovered(true);   // the page under this one may be Settings
    g_esc.Reset();   // an Escape held across the show closes nothing
    if (fresh) {
        g_want = coop::local_body::LocalSkinName();
        g_wantFile.clear();
        pane::Answer({}, false);
    }
    coop::file_skins::Refresh();
    tiles::OnShown();
    Remake();
    ShowTab(g_tab);
    g_fit.Rearm();
}

void OnFooterClicked(void* button, void*) {
    if (!Shown()) return;
    if (button == g_backBtn)
        Hide("back");
    else if (button == g_openBtn)
        OpenFolder();
    else if (button == g_convertBtn)
        ui::convert_list::Convert();
}

// ---- building and dropping -----------------------------------------------------------------------------------------

void DropPage() {
    ++g_generation;
    ui::native_dialog::Close(kDeleteTag);
    tiles::Forget();
    pane::Forget();
    convert_page::Forget();
    tabs::Forget();
    for (void* const button : {g_backBtn, g_openBtn, g_convertBtn})
        if (button) WC::Unbind(button);
    g_backBtn = g_openBtn = g_convertBtn = g_status = g_frame = nullptr;
    g_root.Reset();
    g_switcher.Reset();
    g_built = g_displaced = g_busy = false;
    g_rows.clear();
    g_want.clear();
    g_wantFile.clear();
    g_chosen.clear();
    g_owner.ForgetMenu();
    ui::mod_settings::SetCovered(false);
}

bool BuildContent(void* column, void* barDonor, void* backDonor) {
    if (!tabs::Build(column, backDonor, &ShowTab)) return false;
    void* const body = tabs::Body(Tab::Mine);
    void* const list = body ? NS::Spawn(L"VerticalBox", body) : nullptr;
    void* const side = list ? NS::Spawn(L"SizeBox", body) : nullptr;
    if (!side) return false;
    NS::AddHFill(body, list, 1.f, NS::kFill, NS::kFill);
    U::SetSizeBoxWidth(side, detail::kPaneW);
    if (void* const slot = NS::AddHFill(body, side, 0.f, NS::kFill, NS::kFill))
        NS::SetSlotPadding(slot, P::off::UHorizontalBoxSlot_Padding, detail::kBodyGapPx, 0.f, 0.f, 0.f);
    if (!tiles::Build(list, barDonor, backDonor, &Choose)) return false;
    const pane::Handlers handlers{&Wear, &Rename, &Save, &Cancel, &Delete};
    if (!pane::Build(side, backDonor, handlers)) return false;
    if (!convert_page::Build(tabs::Body(Tab::Convert), barDonor, backDonor, &WearSkin)) return false;

    void* const footer = detail::BuildBand(column, NS::kFooterBandH, nullptr);
    if (!footer) return false;
    g_backBtn = NS::BuildFooterBack(footer, backDonor, detail::Wide(l10n::T("Back")).c_str());
    void* const status = g_backBtn ? NS::BuildFooterStatus(footer) : nullptr;
    g_status = status ? NS::AddText(status, L"", 12, NS::Dim(), NS::kJustCenter, 0.f) : nullptr;
    if (!g_status) return false;
    U::SetAutoWrapText(g_status, true);
    g_openBtn = NS::BuildFooterPrimary(footer, backDonor, detail::Wide(l10n::T("Open the folder")).c_str());
    g_convertBtn = g_openBtn ? NS::BuildFooterPrimary(footer, backDonor,
                                                      detail::Wide(l10n::Tc("button", "Convert")).c_str())
                             : nullptr;
    for (void* const button : {g_backBtn, g_openBtn, g_convertBtn})
        if (!button || !WC::BindClicked(button, &OnFooterClicked)) return false;
    return true;
}

bool Build(void* menu) {
    void* const sw = NS::DonorField(menu, L"switcher_widgets");
    void* const saveSlots = NS::SwitcherChild(sw, L"ui_saveSlots_C");
    void* const settings = NS::SwitcherChild(sw, L"ui_settings_C");
    void* const barDonor = NS::DonorField(settings, L"scrollboxRoot");
    void* const backDonor = NS::DonorField(saveSlots, L"button_back");
    if (!barDonor || !backDonor) {
        UE_LOGE("%s: donors absent (ui_settings_C.scrollboxRoot=%p ui_saveSlots_C.button_back=%p) -- the screen is not "
                "built", kTag, barDonor, backDonor);
        return false;
    }
    NS::ForgetBorderDonor();
    if (void* const border = NS::DonorChild(settings, L"image_border")) NS::SetBorderDonor(border);

    NS::WindowShell shell;
    if (!NS::BuildWindowShell(sw, detail::kWindowW, detail::kWindowH, detail::Wide(l10n::T("Skins")).c_str(), shell))
        return false;
    if (!BuildContent(shell.column, barDonor, backDonor)) {
        UE_LOGE("%s: a widget or a bind failed -- the screen is not built", kTag);
        DropPage();
        return false;
    }
    U::AddChild(sw, shell.root);
    const int32_t index = U::IndexOfChild(sw, shell.root);
    if (index < 0) {
        UE_LOGE("%s: the page did not join the switcher -- it is not built", kTag);
        DropPage();
        return false;
    }
    g_frame = shell.box;
    g_root.Set(shell.root);
    g_switcher.Set(sw);
    g_owner.SetOurIndex(index);
    g_built = true;
    UE_LOGI("%s: page built (switcher index %d)", kTag, index);
    return true;
}

// ---- the frame -----------------------------------------------------------------------------------------------------

// One frame of a built page, inside a menu tick's bracket: the switcher's reconcile, Escape in the main menu, and the
// pictures while one is pending. It looks at no folder and no library.
void Frame() {
    const bool held = g_owner.Holding();
    switch (g_owner.Tick(g_switcher.Get(), true)) {
    case NS::PageOwner::Step::Closed:
        CloseWork();
        ui::mod_settings::SetCovered(false);
        g_displaced = !held;   // moved off by another screen, not by our own hide
        return;
    case NS::PageOwner::Step::Idle:
        // A screen that stood over this page hands it back straight, never through the menu's own first page: once the
        // switcher stands there, the page is no longer waited on.
        if (g_displaced && NS::ActiveIndex() == std::optional<int32_t>(0)) g_displaced = false;
        return;
    case NS::PageOwner::Step::Held:
        return;
    case NS::PageOwner::Step::Revived:
        Present(false);
        break;
    case NS::PageOwner::Step::Live:
        break;
    }
    // A join takes the player out of this menu: the page goes down, and its field and delete window with it.
    if (coop::join_progress::Active()) {
        Hide("join");
        return;
    }
    // Escape leaves the rename field first; in the pause menu the game's own Escape resumes, which closes the page.
    uint32_t press = 0;
    if (g_esc.Take(press)) {
        const bool fieldTook = ui::native_text_field::TookEscapePress(press);
        if (pane::Renaming()) {
            Cancel();
        } else if (!fieldTook && !PauseMenu()) {
            Hide("ESC");
            return;
        }
    }
    if (ui::skin_thumbs::Pending() > 0) {
        ui::skin_thumbs::Tick(true);
        tiles::TakePictures();
        pane::TakePicture();
        detail::convert_pane::TakePicture();
    }
    g_fit.Tick(g_frame, g_backBtn, "list, pane, footer");
}

// One menu tick of a built page: nothing, not even a read of the switcher, while it is down by its own hide.
void Step() {
    if (!g_owner.Shown() && !g_owner.Holding() && !g_displaced) return;
    NS::BeginMenuTick(g_switcher.Get());
    Frame();
    NS::EndMenuTick();
}

void OpenFrom(void* menu) {
    if (!menu) return;
    // One page at a time: another menu's goes first.
    if (g_built && (!g_menu.Is(menu) || !g_root.Alive())) DropPage();
    g_menu.Set(menu);
    if (!g_built && !Build(menu)) return;
    if (g_owner.Show(g_switcher.Get(), true) != NS::PageOwner::ShowResult::Shown) return;
    g_tab = Tab::Mine;
    Present(true);
}

// Settings' "Add a skin": the page opens over that menu's Settings on the converter's tab, and Back returns there.
void OnAddSkin(void* menu) {
    OpenFrom(menu);
    ShowTab(Tab::Convert);
}

// The main menu's tick: its line is put in, tried once a second until it stands, and a built page takes its step.
void OnMainFrame(void* menu) {
    if (!detail::EntryPlaced(menu)) {
        const uint64_t now = ::GetTickCount64();
        if (now - g_lastEntryMs >= 1000) {
            g_lastEntryMs = now;
            detail::PlaceEntry(menu, &OpenFrom);
        }
    }
    if (!g_built) return;
    if (!g_menu.Is(menu) || !g_root.Alive()) {
        DropPage();   // a new menu: the old page died with its own
        return;
    }
    Step();
}

void OnPauseFrame(void* menu) {
    if (!g_built || !g_menu.Is(menu)) return;
    if (!g_root.Alive()) {
        DropPage();
        return;
    }
    Step();
}

void OnPauseEntered(void* menu) { detail::PlaceEntry(menu, &OpenFrom); }

// The game's resume closes the page; one a sibling handed back to it is taken first, so that it is handed on.
void OnPauseResumed(void* menu) {
    if (!g_built || !g_menu.Is(menu)) return;
    if (g_displaced && g_root.Alive() && U::SwitcherIndex(g_switcher.Get()) == std::optional<int32_t>(g_owner.OurIndex()))
        g_owner.Adopt(g_owner.OurIndex());
    Hide("resume");
    g_displaced = false;
}

void OnNews(LB::News news) {
    if (Red::Is(Red::Arm::NoNews)) return;
    if (news == LB::News::View && Shown()) Remake();
}

void OnSkinMoved() {
    if (!Shown()) return;
    Remake();
    ShowConvert();
}

void OnFront() {
    if (Red::Is(Red::Arm::NoFront)) return;
    if (Shown()) coop::file_skins::Refresh();
}

}  // namespace

void Install() {
    static bool installed = false;
    if (installed) return;
    installed = true;
    LB::Subscribe(&OnNews);
    ui::convert_list::Install();
    ui::convert_list::Subscribe(&OnConvertNews);
    ui::mod_settings::addSkinPressed.Add(&OnAddSkin);
    coop::local_body::skinMoved.Add(&OnSkinMoved);
    ui::window_filter::cameToFront.Add(&OnFront);
    coop::multiplayer_menu::mainFrame.Add(&OnMainFrame);
    coop::multiplayer_menu::pauseFrame.Add(&OnPauseFrame);
    ui::pause_players::pauseEntered.Add(&OnPauseEntered);
    ui::pause_players::pauseResumed.Add(&OnPauseResumed);
}

bool IsOpen() { return Shown(); }

namespace dev {

void* PartNow(Part part) {
    if (part == Part::Back) return g_backBtn;
    if (part == Part::Entry) return detail::EntryButton();
    return pane::PartNow(part);
}

std::wstring LineNow(Line line) { return pane::LineNow(line); }
bool RenameShown() { return pane::Renaming(); }
std::string RenameTyped() { return pane::RenameText(); }
void TypeRename(const std::string& utf8) { pane::TypeRename(utf8); }
const std::vector<V::Row>& Rows() { return g_rows; }
std::string Chosen() { return g_chosen; }
bool Busy() { return g_busy; }
void* TileButton(const std::string& key) { return Shown() ? tiles::Reveal(key) : nullptr; }
bool TileDrawn(const std::string& key, std::wstring& name, bool& worn) { return tiles::Drawn(key, name, worn); }
std::optional<int32_t> SwitcherNow() { return g_switcher.Alive() ? U::SwitcherIndex(g_switcher.Get()) : std::nullopt; }
int32_t PageIndex() { return g_owner.OurIndex(); }

}  // namespace dev

void OnLanguageChanged() {
    detail::RelabelEntry();
    if (!g_built) return;
    Hide("the language changed");
    if (void* const root = g_root.Get())
        if (void* const parent = U::WidgetParent(root)) U::RemoveChild(parent, root);
    DropPage();
}

}  // namespace ui::skins_screen

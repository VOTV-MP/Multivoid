// ui/mod_settings/mod_settings_profile.cpp -- the Profile section's own rows: the skin and the backup skin (each a
// picture and a button that opens the kit's picture list), the name colour (a preset combo and an exact text row), and
// the tick that bakes the skin pictures while the section is on screen. See mod_settings_profile.h.

#include "mod_settings_profile.h"

#include "ui/mod_settings/mod_settings.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/player/file_skin_source.h"
#include "coop/player/local_body.h"
#include "coop/player/nick_color.h"
#include "coop/player/skin_label.h"
#include "coop/player/skin_preview.h"
#include "coop/player/skin_registry.h"
#include "coop/skin_file/skin_library.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ui/pause_menu_state.h"
#include "ui/native_screen.h"
#include "ui/native_screen_picture_list.h"
#include "ui/skin_thumbs.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/ui_menu.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"
#include "ue_wrap/engine/widget_values.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <string>
#include <vector>

namespace ui::mod_settings {

coop::subscription::SubscriberList<void*> addSkinPressed{"mod_settings::addSkinPressed"};

namespace detail::profile {
namespace {

namespace CF = coop::config;
namespace CR = coop::config_registry;
namespace LB = coop::skin_file::library;
namespace NS = ui::native_screen;
namespace ST = ui::skin_thumbs;
namespace SP = coop::skin_preview;
namespace U  = ue_wrap::umg;
namespace E  = ue_wrap::engine;
namespace P  = ue_wrap::profile;
namespace WC = ue_wrap::widget_click;

constexpr float kPicturePx = NS::PictureList::kPicturePx;   // the skin row's picture, square: the list's rows draw the same size
constexpr float kRowPx = kPicturePx + 8.f;   // the skin row: the picture and a margin of 4 above and below
constexpr float kButtonPx = 300.f;           // the skin row's button, wide enough for a skin's label uncut
constexpr float kButtonHeightPx = kRowPx;    // and as tall as the row: the picture with its margin
constexpr const char* kDefaultToken = "default";
constexpr const char* kCustomToken = "custom";

// The presets of the name colour, in the order the combo lists them after Default; Custom follows.
struct Preset {
    const char* name;   // msgid
    const char* hex;    // RRGGBB
};
constexpr Preset kPresets[] = {
    {L10N_MARK("White"), "FFFFFF"},  {L10N_MARK("Orange"), "FF8900"}, {L10N_MARK("Amber"), "FFBC00"},
    {L10N_MARK("Yellow"), "FFFF55"}, {L10N_MARK("Lime"), "7CFF5A"},   {L10N_MARK("Green"), "2ECC71"},
    {L10N_MARK("Cyan"), "3FE0FF"},   {L10N_MARK("Blue"), "4A8CFF"},   {L10N_MARK("Purple"), "A66BFF"},
    {L10N_MARK("Pink"), "FF6FD0"},   {L10N_MARK("Red"), "FF4A4A"},    {L10N_MARK("Grey"), "A5A5A5"},
};

// A skin's name as a player reads it (coop/player/skin_label), widened for a native text.
std::wstring LabelOf(const std::string& skin) {
    const std::string label = coop::skin_label::Of(skin);
    return coop::text::FromUtf8Lossy(label.data(), label.size());
}

// RRGGBB in capitals out of `s` (with or without a leading '#'); false when it is not six hex digits.
bool HexOf(const std::string& s, std::string& hex) {
    size_t from = !s.empty() && s[0] == '#' ? 1 : 0;
    if (s.size() - from != 6) return false;
    std::string out;
    for (size_t i = from; i < s.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        if (!std::isxdigit(c)) return false;
        out.push_back(static_cast<char>(std::toupper(c)));
    }
    hex = out;
    return true;
}

std::string Trimmed(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

// The colour the config row holds: false for the surfaces' own colours (an empty or malformed value), true with its RRGGBB for a
// colour. The row's own default, unset, is white (coop/player/nick_color.h).
bool ColourHeld(std::string& hex) {
    const std::string held = CF::ResolveString(CR::rows::nick_color);
    if (held == "unset") {
        hex = "FFFFFF";
        return true;
    }
    return HexOf(held, hex);
}

bool IsPreset(const std::string& hex) {
    for (const Preset& p : kPresets)
        if (hex == p.hex) return true;
    return false;
}

// ---- the two skin rows' widgets ----

// The rows differ in the skins they offer (their entry's `options`) and in what they read and write, so each is one of
// these: its widgets, the skin it shows and its open list.
struct Picker {
    size_t row = SIZE_MAX;                  // the row's index in the table
    OptionsFn offer = nullptr;              // the skins this row's list holds
    ue_wrap::CachedObjRef button, text, image;
    std::string token;                      // the skin the row shows (the staged one, or the one held)
    bool hasPicture = false;                // the image shows the skin's picture, and not a dark tile
    NS::PictureList list;
    std::vector<std::string> names;         // the open list's rows, by skin name; empty for a row that is no skin
    std::vector<std::wstring> labels;       // ... and each row's words, which the drill reads
    std::vector<bool> rowHasPicture;        // which of them show their picture
    // What the image was last given: the skin and its texture (none: the dark tile). Drawn again only when either
    // moves.
    bool drawnValid = false;
    std::string drawnToken;
    void* drawnTexture = nullptr;
};

Picker g_skinPicker, g_backupPicker;
Picker* const g_pickers[] = {&g_skinPicker, &g_backupPicker};
ChangedFn g_changed = nullptr;            // what the watches handed at the build: told when a pick changes a row
std::string g_wrote;                      // the skin Apply asked the local body for, until the body holds it
uint32_t g_skinWrites = 0;                // the requests the writer made of the local body
bool g_filesStale = false;                // the skin folder's view changed while the rows were not shown
bool g_skipSkinWrite = false;             // the dev red arm: the writer takes the pick and asks for nothing
bool g_hideBackupRow = false;             // the dev red arm: the backup skin row never stands
bool g_skipExpansionBind = false;         // the dev red arm: the area's expansion is left unbound

// The picker of the table's row `index`; null when that row is no skin row of a built screen.
Picker* PickerAt(size_t index) {
    for (Picker* const p : g_pickers)
        if (p->row == index) return p;
    return nullptr;
}

// The row's picture: the skin's own once it has one, a dark tile until then.
void ShowPicture(Picker& p) {
    void* const image = p.image.Get();
    if (!image) return;
    void* const texture = ST::TextureFor(p.token, ST::Framing::Head);
    if (p.drawnValid && p.drawnToken == p.token && p.drawnTexture == texture) return;
    p.drawnValid = true;
    p.drawnToken = p.token;
    p.drawnTexture = texture;
    if (texture) {
        U::SetImageTint(image, ue_wrap::FLinearColor{1.f, 1.f, 1.f, 1.f});
        U::SetImageTexture(image, texture);
    } else {
        U::SetImageTint(image, NS::Black());
    }
    p.hasPicture = texture != nullptr;
}

// The row shows `skin`: its label, and its picture when there is one.
void Fill(Picker& p, const std::string& skin) {
    p.token = skin;
    if (void* const text = p.text.Get()) E::SetWidgetText(text, LabelOf(skin).c_str());
    ShowPicture(p);
}

void OnPick(int row, void* user) {
    Picker& p = *static_cast<Picker*>(user);
    if (row < 0 || static_cast<size_t>(row) >= p.names.size() || p.row == SIZE_MAX) return;
    Fill(p, p.names[static_cast<size_t>(row)]);
    if (g_changed) g_changed(p.row);
}

// The player's own skin files that can be picked, in the order of their titles.
std::vector<LB::Entry> ReadyFiles() {
    std::vector<LB::Entry> files = LB::Entries();
    std::erase_if(files, [](const LB::Entry& e) { return e.state != LB::State::Ready; });
    std::stable_sort(files.begin(), files.end(),
                     [](const LB::Entry& a, const LB::Entry& b) { return ::_stricmp(a.title.c_str(), b.title.c_str()) < 0; });
    return files;
}

// The groups of a skin list, in the order they stand in.
using coop::skins::Group;
constexpr Group kGroups[] = {Group::Game, Group::Scientists, Group::Yours};

NS::PictureList::Row Line(const char* utf8, NS::PictureList::Row::Kind kind) {
    return {coop::text::FromUtf8Lossy(utf8), nullptr, kind};
}

// What the skin folder holds that cannot be picked, said under the skins that can.
std::vector<NS::PictureList::Row> FileNotes() {
    constexpr auto kGrey = NS::PictureList::Row::Kind::Disabled;
    std::vector<NS::PictureList::Row> notes;
    for (const LB::Entry& e : LB::Entries()) {
        if (e.state == LB::State::Ready) continue;
        char line[512];
        const char* const form = e.state == LB::State::Checking ? l10n::T("%s: checking...")
                                                                : l10n::T("%s: damaged or not allowed");
        if (l10n::Fmt(line, sizeof(line), form, e.file.c_str()) >= 0) notes.push_back(Line(line, kGrey));
    }
    if (LB::More()) notes.push_back(Line(l10n::T("Only the first 200 skin files are shown."), kGrey));
    return notes;
}

void AskPictures();

// The skins the row offers under their groups' headings, each with its picture or none yet, in the kit's list under its
// button. A group with nothing in it has no heading.
void OpenList(Picker& p) {
    coop::file_skins::Refresh();   // an opened list reads the skin folder again
    AskPictures();                 // ... and a file's picture that failed is asked again
    std::vector<Option> offered;
    if (p.offer) p.offer(offered);
    p.names.clear();
    p.labels.clear();
    std::vector<NS::PictureList::Row> rows;
    int selected = -1;
    const auto add = [&](NS::PictureList::Row row, const std::string& name) {
        p.labels.push_back(row.label);
        rows.push_back(std::move(row));
        p.names.push_back(name);
    };
    for (const Group group : kGroups) {
        std::vector<NS::PictureList::Row> notes;
        if (group == Group::Yours && &p == &g_skinPicker) notes = FileNotes();
        const auto in = [group](const Option& o) { return coop::skins::GroupOf(o.token) == group; };
        if (notes.empty() && std::none_of(offered.begin(), offered.end(), in)) continue;
        add(Line(coop::skin_label::HeadingOf(group), NS::PictureList::Row::Kind::Heading), {});
        for (const Option& o : offered) {
            if (!in(o)) continue;
            if (o.token == p.token) selected = static_cast<int>(rows.size());
            add({o.label, ST::TextureFor(o.token, ST::Framing::Head)}, o.token);
        }
        for (NS::PictureList::Row& note : notes) add(std::move(note), {});
    }
    if (rows.empty()) {
        UE_LOGW("%s: the skin list has no skin to show", kTag);
        return;
    }
    p.rowHasPicture.assign(rows.size(), false);
    for (size_t i = 0; i < rows.size(); ++i) p.rowHasPicture[i] = p.names[i].empty() || rows[i].texture != nullptr;
    if (!p.list.Open(p.button.Get(), rows, selected, &OnPick, &p)) UE_LOGW("%s: the skin list did not open", kTag);
}

// A skin row's button was pressed: that row's list.
void OnButton(void* widget, void*) {
    for (Picker* const p : g_pickers)
        if (p->button.Is(widget)) OpenList(*p);
}

// A picture that came after the list opened goes into its row.
void FeedList(Picker& p) {
    for (size_t i = 0; i < p.names.size(); ++i) {
        if (p.rowHasPicture[i]) continue;
        if (void* const t = ST::TextureFor(p.names[i], ST::Framing::Head)) {
            p.list.SetTexture(static_cast<int>(i), t);
            p.rowHasPicture[i] = true;
        }
    }
}

// ---- the tick ----

// "On screen" comes from the screen's own events: the Settings press (OnScreenUp), every way out of the screen (OnScreenGone: its
// Back, and the game's Escape, which calls the screen's resume) and the pause menu closing (read here from its tick stamp, one
// atomic load); the Profile area's expansion comes from the area's own OnExpansionChanged. The area's state is read once, when
// the screen comes up: no event announces what it was built as.
bool g_shown = false;                     // the Profile section's pictures are on screen
bool g_screenUp = false;                  // the settings screen is the page of the menu the player pressed Settings in
bool g_pauseScreen = false;               // ... and that menu is the pause menu
bool g_expanded = false;                  // the Profile area is open
bool g_expansionBound = false;            // the area's OnExpansionChanged is bound for this screen (the drill reads it)
bool g_covered = false;                   // another page stands over the screen and hands it back (SetCovered)
ue_wrap::CachedObjRef g_menu;             // the menu whose Settings holds the screen

// Where OnExpansionChanged carries the area's new state (the area is at +0): the layout widget_click checks before it binds.
constexpr size_t kExpansionStateAt = 8;

void OnExpansion(void* area, void* params) {
    g_expanded = params ? *(static_cast<const uint8_t*>(params) + kExpansionStateAt) != 0 : AreaExpanded(area);
}

// The surface that shows the pictures is on screen: the settings screen is up on our page and the Profile area is open.
bool EvaluateShown() { return !g_covered && ScreenUp() && PageShown() == Page::Ours && g_expanded; }

// The baker is asked for the pictures of the catalog's skins and of the skin files; it knows which it has.
void AskPictures() {
    std::vector<std::string> names;
    for (const coop::skins::SkinEntry& e : coop::skins::Entries()) names.push_back(e.name);
    for (const LB::Entry& e : ReadyFiles()) names.push_back(e.name);
    ST::Request(names, ST::Framing::Head);
}

// What the folder's reading changed: new pictures are asked for and the rows' labels and pictures filled again. An open
// list is left as it is.
void TakeFiles() {
    g_filesStale = false;
    AskPictures();
    for (Picker* const p : g_pickers)
        if (p->button.Get() && !p->token.empty()) Fill(*p, p->token);
}

// The skin library's news: a changed view is taken now when the rows are shown, else when they next are.
void OnSkinNews(LB::News news) {
    if (news != LB::News::View) return;
    if (g_shown) TakeFiles();
    else g_filesStale = true;
}

// The section just came on screen: the skin folder is read again, and the pictures are asked for.
void OnShown() {
    coop::file_skins::Refresh();
    if (g_filesStale) TakeFiles();
    else AskPictures();
}

}  // namespace

bool ScreenUp() {
    if (!g_screenUp) return false;
    Section& sec = Sec();
    if (!sec.built || !sec.settings.Get() || (g_pauseScreen && !ui::pause_menu_state::IsPauseMenuOpen())) {
        g_screenUp = false;
        g_expanded = false;
        return false;
    }
    return true;
}

// ---- values ----

std::string SkinRead() {
    if (!g_wrote.empty()) {
        if (coop::local_body::LocalSkinNameCopy() == g_wrote) g_wrote.clear();
        else return g_wrote;
    }
    return coop::local_body::LocalSkinNameCopy();
}

coop::config::SetResult SkinWrite(const std::string& token) {
    if (!coop::skins::IsValidSkinName(token)) return coop::config::SetResult::Refused;
    if (g_skipSkinWrite) return coop::config::SetResult::Saved;
    ++g_skinWrites;
    coop::local_body::RequestSkin(token);
    g_wrote = token;
    return coop::config::SetResult::Saved;
}

uint32_t SkinWrites() { return g_skinWrites; }

std::string BackupRead() { return coop::local_body::LocalBackupSkinCopy(); }

coop::config::SetResult BackupWrite(const std::string& token) {
    return coop::local_body::RequestBackupSkin(token) ? coop::config::SetResult::Saved : coop::config::SetResult::Refused;
}

void OptionsSkin(std::vector<Option>& out) {
    for (const coop::skins::SkinEntry& e : coop::skins::Entries()) out.push_back({e.name, LabelOf(e.name)});
    for (const LB::Entry& e : ReadyFiles()) out.push_back({e.name, LabelOf(e.name)});
}

void OptionsBackupSkin(std::vector<Option>& out) {
    OptionsSkin(out);
    std::erase_if(out, [](const Option& o) { return coop::skins::ShippedNumber(o.token) == 0; });
}

bool Shows(const coop::config_registry::Row* row, ChosenFn chosen) {
    if (row != CR::rows::player_backup_skin.row) return true;
    return !g_hideBackupRow && coop::skins::OthersMayLack(chosen(CR::rows::player_skin.row));
}

bool Reads(const coop::config_registry::Row* row) { return row == CR::rows::player_skin.row; }

std::string ColourPresetRead() {
    std::string hex;
    if (!ColourHeld(hex)) return kDefaultToken;
    return IsPreset(hex) ? hex : kCustomToken;
}

coop::config::SetResult ColourPresetWrite(const std::string&) { return coop::config::SetResult::Saved; }

std::string ColourTextRead() {
    std::string hex;
    return ColourHeld(hex) ? "#" + hex : std::string();
}

coop::config::SetResult ColourTextWrite(const std::string& token) {
    const std::string t = Trimmed(token);
    std::string text;
    if (!t.empty()) {
        std::string hex;
        if (!HexOf(t, hex)) return coop::config::SetResult::Refused;
        text = coop::nick_color::IniTextFor(coop::nick_color::Pack(
            static_cast<uint8_t>(std::strtoul(hex.substr(0, 2).c_str(), nullptr, 16)),
            static_cast<uint8_t>(std::strtoul(hex.substr(2, 2).c_str(), nullptr, 16)),
            static_cast<uint8_t>(std::strtoul(hex.substr(4, 2).c_str(), nullptr, 16))));
    }
    return CF::SetValue(CR::rows::nick_color, text.c_str());
}

void OptionsColour(std::vector<Option>& out) {
    out.push_back({kDefaultToken, coop::text::FromUtf8Lossy(l10n::Tc("settings row", "None of my own"))});
    for (const Preset& p : kPresets) out.push_back({p.hex, coop::text::FromUtf8Lossy(l10n::T(p.name))});
    out.push_back({kCustomToken, coop::text::FromUtf8Lossy(l10n::T("Custom"))});
}

LinkAction ColourLink(Link changed, const std::string& token) {
    LinkAction a;
    if (changed == Link::ColourPreset) {
        // A preset (or Default) is written through the exact row; Custom leaves the exact text as the player has it.
        if (token == kCustomToken) return a;
        a.touch = a.stage = true;
        a.token = token == kDefaultToken ? std::string() : "#" + token;
        return a;
    }
    // The exact text drives the combo's widget, which is not staged: a colour that matches a preset selects it, an empty text
    // selects Default, and anything else says nothing (the exact row refuses it at Apply).
    const std::string t = Trimmed(token);
    std::string hex;
    if (t.empty()) {
        a.touch = true;
        a.token = kDefaultToken;
    } else if (HexOf(t, hex)) {
        a.touch = true;
        a.token = IsPreset(hex) ? hex : kCustomToken;
    }
    return a;
}

// ---- the skin rows ----

// A skin row's slot, set in a SizeBox of the picture's row height in the section's body. The slot's height is the
// game's own (its Blueprint root is a canvas whose page switcher is stretched to fill it, so no child of a page makes
// the row any taller than the 32 its fixed children measure); the box is what lays the row out at kRowPx and moves the
// rows below down.
bool AttachPicture(void* body, void* row) {
    void* const box = NS::Spawn(L"SizeBox", body);
    if (!box) return false;
    U::SetSizeBoxHeight(box, kRowPx);
    return U::SetContent(box, row) && U::AddChild(body, box);
}

bool BuildPicture(size_t index, const Entry& e, void* row, void* button, ChangedFn changed, const char** why) {
    Picker& picker = e.row == CR::rows::player_skin.row ? g_skinPicker : g_backupPicker;
    void* const text = NS::DonorField(Sec().row[index].Get(), L"text_button");
    if (!ExpectClass(text, L"TextBlock", L"text_button", why)) return false;
    void* const box = NS::Spawn(L"HorizontalBox", button);
    void* const frame = box ? NS::Spawn(L"SizeBox", box) : nullptr;
    void* const image = frame ? NS::Spawn(L"Image", frame) : nullptr;
    if (!image) {
        *why = "the skin row's picture could not be made";
        return false;
    }
    U::SetSizeBoxWidth(frame, kPicturePx);
    U::SetSizeBoxHeight(frame, kPicturePx);
    U::SetContent(frame, image);
    U::SetImageTintRaw(image, NS::Black());
    // The button's own label moves beside the picture: the button holds one child, which is now the pair.
    if (!U::RemoveChild(button, text)) {
        *why = "the skin row's label could not be taken off the game's button";
        return false;
    }
    if (void* s = NS::AddHFill(box, frame, 0.f, NS::kLeft, NS::kCenter))
        NS::SetSlotPadding(s, P::off::UHorizontalBoxSlot_Padding, 0.f, 0.f, 8.f, 0.f);
    NS::AddHFill(box, text, 1.f, NS::kLeft, NS::kCenter);
    if (!U::AddChild(button, box) || !WC::BindClicked(button, &OnButton)) {
        *why = "the skin row's picture could not be put into the game's button, or its click bound";
        return false;
    }
    // The button's content fills the button: the picture is kPicturePx, not what a padded content slot leaves of it.
    U::SetSlotPaddingLive(NS::ReadPtr(box, P::off::UWidget_Slot), 0.f, 0.f, 0.f, 0.f);
    // The game's row is a canvas (canvas_v_res) 32 high holding the label, the hover button, the underline and the page
    // switcher, with the button on its page 32 high and 150 wide, right-aligned. The canvas takes the row's height, which
    // centres the label (its content slot centres vertically) and lays the underline at the row's foot; the button takes a
    // width for the label and its own height, centred in the row. The canvas is not a variable of the Blueprint (a field read
    // finds nothing), so it is taken from the slot's widget tree.
    const float whole[4] = {0.f, 0.f, 0.f, kRowPx};   // FMargin: left, top, right, and the canvas's height (anchored to the top)
    void* const canvas = NS::DonorChild(row, L"canvas_v_res");
    void* const canvasSlot = NS::ReadPtr(canvas, P::off::UWidget_Slot);
    void* const slot = NS::ReadPtr(button, P::off::UWidget_Slot);
    const ue_wrap::FVector2D size{kButtonPx, kButtonHeightPx};
    const ue_wrap::FVector2D position{-kButtonPx, (kRowPx - kButtonHeightPx) * 0.5f};
    if (!canvasSlot) {
        *why = "the skin row's canvas_v_res or its slot was not found in the slot's widget tree";
        return false;
    }
    if (!U::CallOneValue(canvasSlot, L"CanvasPanelSlot", L"SetOffsets", &whole, sizeof(whole))) {
        *why = "the skin row's canvas_v_res refused CanvasPanelSlot::SetOffsets";
        return false;
    }
    if (!slot || !U::CallOneValue(slot, L"CanvasPanelSlot", L"SetPosition", &position, sizeof(position)) ||
        !U::CallOneValue(slot, L"CanvasPanelSlot", L"SetSize", &size, sizeof(size))) {
        *why = "the skin row's button refused CanvasPanelSlot::SetPosition or SetSize";
        return false;
    }
    picker.row = index;
    picker.offer = e.options;
    picker.button.Set(button);
    picker.text.Set(text);
    picker.image.Set(image);
    g_changed = changed;
    return true;
}

void FillPicture(size_t index, const std::string& token) {
    if (Picker* const p = PickerAt(index)) Fill(*p, token);
}

std::string PictureToken(size_t index) {
    const Picker* const p = PickerAt(index);
    return p ? p->token : std::string();
}

void OnOpened() { g_wrote.clear(); }

void OnScreenUp(void* menu) {
    g_screenUp = true;
    g_covered = false;
    g_menu.Set(menu);
    g_pauseScreen = ue_wrap::ui_menu::IsPauseInstance(menu);
    void* const area = Sec().area[kProfile].Get();
    // The expansion arrives as the area's own event from here on; what it was built as is read once.
    g_expansionBound = !g_skipExpansionBind && WC::BindDelegate(area, L"OnExpansionChanged", &OnExpansion);
    if (!g_expansionBound && !g_skipExpansionBind)
        UE_LOGE("%s: the Profile area's expansion could not be bound: the section's pictures are not baked", kTag);
    g_expanded = AreaExpanded(area);
}

void OnScreenGone(void* screen) {
    if (!Sec().settings.Is(screen)) return;
    g_screenUp = false;
    g_expanded = false;
}

void OnMenuKey(void* menu) {
    if (!g_screenUp || g_covered) return;
    void* const settings = Sec().settings.Get();
    if (!settings || NS::DonorField(menu, L"umg_settings") != settings) return;
    void* const switcher = NS::DonorField(menu, kMenuSwitcher);
    const std::optional<int32_t> page = U::SwitcherIndex(switcher);
    if (!page) return;   // not readable says nothing of the screen
    // The settings screen, or the Binds screen over it (its Back returns to the settings screen), is the page.
    if (*page == U::IndexOfChild(switcher, settings) || *page == U::IndexOfChild(switcher, NS::DonorField(menu, L"umg_keybinds")))
        return;
    OnScreenGone(settings);
}

void AddSkin() {
    if (void* const menu = g_menu.Get(); menu && ScreenUp()) addSkinPressed.Call(menu);
}

// Uncovered, the switcher is read once as for a key: a page that did not hand the screen back left it.
void SetCovered(bool covered) {
    g_covered = covered;
    if (void* const menu = covered ? nullptr : g_menu.Get()) OnMenuKey(menu);
}

void OnUnmade() {
    g_screenUp = false;
    g_pauseScreen = false;
    g_expanded = false;
    g_expansionBound = false;
    for (Picker* const p : g_pickers) {
        p->list.Close();
        p->button.Reset();
        p->text.Reset();
        p->image.Reset();
        p->row = SIZE_MAX;
        p->offer = nullptr;
        p->token.clear();
        p->names.clear();
        p->hasPicture = false;
        p->drawnValid = false;
    }
    g_changed = nullptr;
    g_shown = false;
}

// One step of what the Profile section needs each frame: the preview mannequin and the thumbnails' world-change take (every
// world, sections or not), then, while the Profile section is on screen, the bake of the pictures and the open lists' picks.
void Tick() {
    SP::Tick();
    const bool shown = EvaluateShown();
    if (shown && !g_shown) OnShown();
    if (!shown && g_shown) ST::Hidden();
    g_shown = shown;
    ST::Tick(shown);
    for (Picker* const p : g_pickers) {
        if (!shown) {
            p->list.Close();
            continue;
        }
        if (!p->hasPicture && !p->token.empty()) ShowPicture(*p);
        if (p->list.IsOpen()) FeedList(*p);
        p->list.Tick();
    }
}

size_t TakeSkinMoved() {
    g_wrote.clear();
    return g_skinPicker.row;
}

void SubscribeSkins() { LB::Subscribe(&OnSkinNews); }

}  // namespace detail::profile

namespace {

// The picker of a skin row, for the drill's reads; null for another row.
detail::profile::Picker* PickerOf(const coop::config_registry::Row* skinRow) {
    if (skinRow == coop::config_registry::rows::player_skin.row) return &detail::profile::g_skinPicker;
    if (skinRow == coop::config_registry::rows::player_backup_skin.row) return &detail::profile::g_backupPicker;
    return nullptr;
}

// The open list's row of its i-th skin, past the rows that are no skin; the row count when there is none.
size_t SkinRow(const detail::profile::Picker& p, size_t i) {
    for (size_t row = 0; row < p.names.size(); ++row)
        if (!p.names[row].empty() && i-- == 0) return row;
    return p.names.size();
}

}  // namespace

void TickProfile() { detail::profile::Tick(); }

void SetCovered(bool covered) { detail::profile::SetCovered(covered); }

void DevSkipSkinWrite(bool on) { detail::profile::g_skipSkinWrite = on; }

void DevHideBackupRow(bool on) { detail::profile::g_hideBackupRow = on; }

void DevSkipExpansionBind(bool on) { detail::profile::g_skipExpansionBind = on; }

bool ProfileShown() { return detail::profile::g_shown; }

bool ProfileExpansionBound() { return detail::profile::g_expansionBound; }

bool ProfileAreaExpanded() { return detail::AreaExpanded(detail::Sec().area[detail::kProfile].Get()); }

void* ProfileHeader() { return detail::AreaHeader(detail::Sec().area[detail::kProfile].Get()); }

bool SkinListOpen(const coop::config_registry::Row* skinRow) {
    const detail::profile::Picker* const p = PickerOf(skinRow);
    return p && p->list.IsOpen();
}

size_t SkinListRows(const coop::config_registry::Row* skinRow) {
    if (!SkinListOpen(skinRow)) return 0;
    const std::vector<std::string>& names = PickerOf(skinRow)->names;
    return static_cast<size_t>(std::count_if(names.begin(), names.end(), [](const std::string& n) { return !n.empty(); }));
}

std::string SkinListName(const coop::config_registry::Row* skinRow, size_t i) {
    const detail::profile::Picker* const p = PickerOf(skinRow);
    if (!p) return {};
    const size_t row = SkinRow(*p, i);
    return row < p->names.size() ? p->names[row] : std::string();
}

void* SkinListButton(const coop::config_registry::Row* skinRow, size_t i) {
    detail::profile::Picker* const p = PickerOf(skinRow);
    return p ? p->list.RowButton(static_cast<int>(SkinRow(*p, i))) : nullptr;
}

void SkinListReveal(const coop::config_registry::Row* skinRow, size_t i) {
    detail::profile::Picker* const p = PickerOf(skinRow);
    if (p) p->list.Reveal(static_cast<int>(SkinRow(*p, i)));
}

bool SkinListLine(const coop::config_registry::Row* skinRow, size_t line, std::wstring& label, std::string& name) {
    const detail::profile::Picker* const p = PickerOf(skinRow);
    if (!p || !p->list.IsOpen() || line >= p->labels.size() || line >= p->names.size()) return false;
    label = p->labels[line];
    name = p->names[line];
    return true;
}

}  // namespace ui::mod_settings

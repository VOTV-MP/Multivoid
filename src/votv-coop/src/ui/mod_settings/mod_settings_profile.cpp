// ui/mod_settings/mod_settings_profile.cpp -- the Profile section's own rows: the skin (a picture and a button that opens the kit's
// picture list), the name colour (a preset combo and an exact text row), and the tick that bakes the skin pictures while the
// section is on screen. See mod_settings_profile.h.

#include "mod_settings_profile.h"

#include "ui/mod_settings/mod_settings.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/player/local_body.h"
#include "coop/player/nick_color.h"
#include "coop/player/skin_preview.h"
#include "coop/player/skin_registry.h"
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

#include <cctype>
#include <cstdint>
#include <cwctype>
#include <cstdlib>
#include <optional>
#include <string>
#include <vector>

namespace ui::mod_settings {
namespace detail::profile {
namespace {

namespace CF = coop::config;
namespace CR = coop::config_registry;
namespace NS = ui::native_screen;
namespace ST = ui::skin_thumbs;
namespace SP = coop::skin_preview;
namespace U  = ue_wrap::umg;
namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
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

std::wstring Wide(const std::string& s) { return std::wstring(s.begin(), s.end()); }   // a skin name is [A-Za-z0-9_-]

// A skin's label: its name with the underscores as spaces and the first letter in capitals.
std::wstring LabelOf(const std::string& name) {
    std::wstring w = Wide(name);
    for (wchar_t& c : w)
        if (c == L'_') c = L' ';
    if (!w.empty()) w[0] = static_cast<wchar_t>(std::towupper(w[0]));
    return w;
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

// ---- the skin row's widgets ----

size_t g_row = SIZE_MAX;                  // the skin row's index in the table
ChangedFn g_changed = nullptr;            // what the watches handed at the build: told when a pick changes the row
ue_wrap::CachedObjRef g_button, g_text, g_image;
std::string g_token;                      // the skin the row shows (the staged one, or the worn one)
std::string g_wrote;                      // the skin Apply asked the local body for, until the body holds it
bool g_hasPicture = false;                // the image shows the skin's picture, and not a dark tile
NS::PictureList g_list;
std::vector<std::string> g_names;         // the open list's rows, by skin name
std::vector<bool> g_rowHasPicture;        // which of them show their picture
uint32_t g_skinWrites = 0;                // the requests the writer made of the local body
bool g_skipSkinWrite = false;             // the dev red arm: the writer takes the pick and asks for nothing
bool g_skipExpansionBind = false;         // the dev red arm: the area's expansion is left unbound

// What the image was last given: the skin and its texture (none: the dark tile). Drawn again only when either moves.
bool g_drawnValid = false;
std::string g_drawnToken;
void* g_drawnTexture = nullptr;

// The row's picture: the skin's own once it has one, a dark tile until then.
void ShowPicture() {
    void* const image = g_image.Get();
    if (!image) return;
    void* const texture = ST::TextureFor(g_token);
    if (g_drawnValid && g_drawnToken == g_token && g_drawnTexture == texture) return;
    g_drawnValid = true;
    g_drawnToken = g_token;
    g_drawnTexture = texture;
    if (texture) {
        U::SetImageTint(image, ue_wrap::FLinearColor{1.f, 1.f, 1.f, 1.f});
        U::SetImageTexture(image, texture);
    } else {
        U::SetImageTint(image, NS::Black());
    }
    g_hasPicture = texture != nullptr;
}

void OnPick(int row, void*) {
    if (row < 0 || static_cast<size_t>(row) >= g_names.size() || g_row == SIZE_MAX) return;
    FillPicture(g_names[static_cast<size_t>(row)]);
    if (g_changed) g_changed(g_row);
}

// The button was pressed: the usable skins, each with its picture or none yet, in the kit's list under the button.
void OnButton(void* /*widget*/, void*) {
    g_names.clear();
    std::vector<NS::PictureList::Row> rows;
    int selected = -1;
    for (const coop::skins::SkinEntry& e : coop::skins::Entries()) {
        if (coop::skins::UsabilityOf(e.name) != coop::skins::Usable::Yes) continue;
        if (e.name == g_token) selected = static_cast<int>(g_names.size());
        g_names.push_back(e.name);
        rows.push_back({LabelOf(e.name), ST::TextureFor(e.name)});
    }
    if (rows.empty()) {
        UE_LOGW("%s: the skin list has no usable skin to show yet", kTag);
        return;
    }
    g_rowHasPicture.assign(rows.size(), false);
    for (size_t i = 0; i < rows.size(); ++i) g_rowHasPicture[i] = rows[i].texture != nullptr;
    if (!g_list.Open(g_button.Get(), rows, selected, &OnPick, nullptr)) UE_LOGW("%s: the skin list did not open", kTag);
}

// A picture that came after the list opened goes into its row.
void FeedList() {
    for (size_t i = 0; i < g_names.size(); ++i) {
        if (g_rowHasPicture[i]) continue;
        if (void* const t = ST::TextureFor(g_names[i])) {
            g_list.SetTexture(static_cast<int>(i), t);
            g_rowHasPicture[i] = true;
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
size_t g_requested = 0;                   // how many usable skins the last request carried

// Where OnExpansionChanged carries the area's new state (the area is at +0): the layout widget_click checks before it binds.
constexpr size_t kExpansionStateAt = 8;

bool AreaExpanded(void* area) {
    static R::BoolOffset expanded{L"bIsExpanded"};
    int32_t off = 0;
    uint8_t mask = 0;
    return area && expanded.Of(area, off, mask) && (*(static_cast<const uint8_t*>(area) + off) & mask) != 0;
}

void OnExpansion(void* area, void* params) {
    g_expanded = params ? *(static_cast<const uint8_t*>(params) + kExpansionStateAt) != 0 : AreaExpanded(area);
}

// The surface that shows the pictures is on screen: the settings screen is up and the Profile area is open.
bool EvaluateShown() {
    if (!g_screenUp) return false;
    Section& sec = Sec();
    if (!sec.built || !sec.settings.Get() || (g_pauseScreen && !ui::pause_menu_state::IsPauseMenuOpen())) {
        g_screenUp = false;
        g_expanded = false;
        return false;
    }
    return g_expanded;
}

// Every usable skin asked of the baker; asked again when the engine settles one more.
void RequestUsable() {
    size_t usable = 0;
    for (const coop::skins::SkinEntry& e : coop::skins::Entries())
        if (coop::skins::UsabilityOf(e.name) == coop::skins::Usable::Yes) ++usable;
    if (usable == g_requested) return;
    g_requested = usable;
    std::vector<std::string> names;
    names.reserve(usable);
    for (const coop::skins::SkinEntry& e : coop::skins::Entries())
        if (coop::skins::UsabilityOf(e.name) == coop::skins::Usable::Yes) names.push_back(e.name);
    ST::Request(names);
}

// The section just came on screen: the catalog is scanned again (a pak may have been added) and its names handed to the engine's
// verdicts.
void OnShown() {
    std::vector<std::string> names;
    for (const coop::skins::SkinEntry& e : coop::skins::Entries(true)) names.push_back(e.name);
    coop::skins::RequestUsabilityScan(std::move(names));
    g_requested = SIZE_MAX;
}

}  // namespace

// ---- values ----

std::string SkinRead() {
    if (!g_wrote.empty()) {
        if (coop::local_body::LocalSkinNameCopy() == g_wrote) g_wrote.clear();
        else return g_wrote;
    }
    return coop::local_body::LocalSkinNameCopy();
}

bool SkinWrite(const std::string& token) {
    if (!coop::skins::IsValidSkinName(token)) return false;
    if (g_skipSkinWrite) return true;
    ++g_skinWrites;
    coop::local_body::RequestSkin(token);
    g_wrote = token;
    return true;
}

uint32_t SkinWrites() { return g_skinWrites; }

std::string ColourPresetRead() {
    std::string hex;
    if (!ColourHeld(hex)) return kDefaultToken;
    return IsPreset(hex) ? hex : kCustomToken;
}

bool ColourPresetWrite(const std::string&) { return true; }

std::string ColourTextRead() {
    std::string hex;
    return ColourHeld(hex) ? "#" + hex : std::string();
}

bool ColourTextWrite(const std::string& token) {
    const std::string t = Trimmed(token);
    std::string text;
    if (!t.empty()) {
        std::string hex;
        if (!HexOf(t, hex)) return false;
        text = coop::nick_color::IniTextFor(coop::nick_color::Pack(
            static_cast<uint8_t>(std::strtoul(hex.substr(0, 2).c_str(), nullptr, 16)),
            static_cast<uint8_t>(std::strtoul(hex.substr(2, 2).c_str(), nullptr, 16)),
            static_cast<uint8_t>(std::strtoul(hex.substr(4, 2).c_str(), nullptr, 16))));
    }
    return CF::SetValue(CR::rows::nick_color, text.c_str()) != CF::SetResult::Refused;
}

void OptionsColour(std::vector<Option>& out) {
    out.push_back({kDefaultToken, coop::text::FromUtf8Lossy(l10n::T("Default"))});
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

// ---- the skin row ----

// The skin row's slot, set in a SizeBox of the picture's row height in the section's body. The slot's height is the game's own
// (its Blueprint root is a canvas whose page switcher is stretched to fill it, so no child of a page makes the row any taller than
// the 32 its fixed children measure); the box is what lays the row out at kRowPx and moves the rows below down.
bool AttachPicture(void* body, void* row) {
    void* const box = NS::Spawn(L"SizeBox", body);
    if (!box) return false;
    U::SetSizeBoxHeight(box, kRowPx);
    return U::SetContent(box, row) && U::AddChild(body, box);
}

bool BuildPicture(size_t index, void* row, void* button, ChangedFn changed, const char** why) {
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
    g_row = index;
    g_changed = changed;
    g_button.Set(button);
    g_text.Set(text);
    g_image.Set(image);
    return true;
}

void FillPicture(const std::string& token) {
    g_token = token;
    if (void* const text = g_text.Get()) E::SetWidgetText(text, LabelOf(token).c_str());
    ShowPicture();
}

std::string PictureToken() { return g_token; }

void OnOpened() { g_wrote.clear(); }

void OnScreenUp(void* menu) {
    g_screenUp = true;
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

bool OnMenuKey(void* menu) {
    if (!g_screenUp) return false;
    void* const settings = Sec().settings.Get();
    if (!settings || NS::DonorField(menu, L"umg_settings") != settings) return false;
    void* const switcher = NS::DonorField(menu, kMenuSwitcher);
    const std::optional<int32_t> page = U::SwitcherIndex(switcher);
    if (!page) return false;   // not readable says nothing of the screen
    // The settings screen, or the Binds screen over it (its Back returns to the settings screen), is the page.
    if (*page == U::IndexOfChild(switcher, settings) || *page == U::IndexOfChild(switcher, NS::DonorField(menu, L"umg_keybinds")))
        return false;
    OnScreenGone(settings);
    return true;
}

void OnUnmade() {
    g_screenUp = false;
    g_pauseScreen = false;
    g_expanded = false;
    g_expansionBound = false;
    g_drawnValid = false;
    g_list.Close();
    g_button.Reset();
    g_text.Reset();
    g_image.Reset();
    g_row = SIZE_MAX;
    g_changed = nullptr;
    g_token.clear();
    g_names.clear();
    g_hasPicture = false;
    g_shown = false;
}

// One step of what the Profile section needs each frame: the preview mannequin and the thumbnails' world-change take (every
// world, sections or not), then, while the Profile section is on screen, the skin verdicts and the bake of the pictures, and the
// open list's picks.
void Tick() {
    SP::Tick();
    const bool shown = EvaluateShown();
    if (shown && !g_shown) OnShown();
    if (!shown && g_shown) ST::Hidden();
    g_shown = shown;
    if (shown) {
        coop::skins::ResolvePending(2);
        RequestUsable();
    }
    ST::Tick(shown);
    if (!shown) {
        g_list.Close();
        return;
    }
    if (!g_hasPicture && !g_token.empty()) ShowPicture();
    if (g_list.IsOpen()) FeedList();
    g_list.Tick();
}

bool AreaIsOpen() { return AreaExpanded(Sec().area[kProfile].Get()); }

void* AreaHeader() { return NS::DonorField(Sec().area[kProfile].Get(), L"HeaderContent"); }

}  // namespace detail::profile

void TickProfile() { detail::profile::Tick(); }

void DevSkipSkinWrite(bool on) { detail::profile::g_skipSkinWrite = on; }

void DevSkipExpansionBind(bool on) { detail::profile::g_skipExpansionBind = on; }

bool ProfileShown() { return detail::profile::g_shown; }

bool ProfileExpansionBound() { return detail::profile::g_expansionBound; }

bool ProfileAreaExpanded() { return detail::profile::AreaIsOpen(); }

void* ProfileHeader() { return detail::profile::AreaHeader(); }

bool SkinListOpen() { return detail::profile::g_list.IsOpen(); }

size_t SkinListRows() { return detail::profile::g_list.IsOpen() ? detail::profile::g_names.size() : 0; }

std::string SkinListName(size_t row) {
    return row < detail::profile::g_names.size() ? detail::profile::g_names[row] : std::string();
}

void* SkinListButton(size_t row) { return detail::profile::g_list.RowButton(static_cast<int>(row)); }

}  // namespace ui::mod_settings

// ui/skins_screen/skins_pane.cpp -- the right side of the Skins screen: the chosen skin's figure, its name, its file,
// who would see it, Wear (or the word Worn), and for a file of the player's own Rename and Delete, with the field that
// stands in the name's place. Every widget is made once per page; a choice writes its words and its visibility. See
// ui/skins_screen/skins_parts.h.

#include "ui/skins_screen/skins_parts.h"

#include "coop/player/skin_registry.h"
#include "coop/skin_convert/skin_convert.h"
#include "coop/skin_file/skin_library.h"
#include "l10n/l10n.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ui/native_text_field.h"
#include "ui/skin_thumbs.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"
#include "ue_wrap/engine/widget_state.h"

#include <optional>

namespace ui::skins_screen::detail::pane {
namespace {

namespace V   = ui::skins_view;
namespace LB  = coop::skin_file::library;
namespace NS  = ui::native_screen;
namespace ST  = ui::skin_thumbs;
namespace NTF = ui::native_text_field;
namespace E   = ue_wrap::engine;
namespace U   = ue_wrap::umg;
namespace P   = ue_wrap::profile;
namespace WC  = ue_wrap::widget_click;

using ue_wrap::FLinearColor;

constexpr float kPadPx = 3.f;                                          // inside the pane's frame
constexpr float kInnerW = kPaneW - 2.f * (NS::kNativeRingPx + kPadPx);
constexpr float kWearH = 34.f;
constexpr float kRowH = 32.f;                                          // a row of two buttons, and the field

struct Widgets {
    void* figure = nullptr;
    void* picture = nullptr;
    void* name = nullptr;
    void* file = nullptr;
    void* adult = nullptr;
    void* state = nullptr;
    void* who = nullptr;
    void* wearRow = nullptr;
    void* wornBox = nullptr;
    void* later = nullptr;
    void* renameBox = nullptr;
    void* guests = nullptr;
    void* actions = nullptr;
    void* answer = nullptr;
    void* wear = nullptr;
    void* rename = nullptr;
    void* remove = nullptr;
    void* save = nullptr;
    void* cancel = nullptr;
};

Widgets g_w;
Handlers g_handlers;
NTF::Field* g_field = nullptr;
std::optional<V::Tile> g_tile;      // what the pane shows
bool g_pictured = false;
bool g_renaming = false;
std::string g_renameKey;            // the tile being renamed

void Vis(void* widget, bool shown) { E::SetWidgetVisibility(widget, shown ? 4 : 1); }   // SelfHitTestInvisible / Collapsed

// One line of text under the last, `top` under it; wraps at the pane's width.
void* Line(void* column, int size, const FLinearColor& colour, float top) {
    void* const text = NS::AddText(column, L"", size, colour, NS::kJustLeft, 0.f);
    if (!text) return nullptr;
    U::SetAutoWrapText(text, true);
    NS::SetSlotPadding(NS::SlotOf(text), P::off::UVerticalBoxSlot_Padding, 0.f, top, 0.f, 0.f);
    return text;
}

void Say(void* line, const char* utf8) {
    const bool any = utf8 && *utf8;
    if (any) E::SetWidgetText(line, Wide(utf8).c_str());
    E::SetWidgetVisibility(line, any ? 3 : 1);
}

// Two buttons side by side under what stands above.
void* Row(void* column) {
    void* const row = NS::Spawn(L"HorizontalBox", column);
    if (!row) return nullptr;
    if (void* const slot = NS::AddVFill(column, row, 0.f, NS::kFill, NS::kTop))
        NS::SetSlotPadding(slot, P::off::UVerticalBoxSlot_Padding, 0.f, 6.f, 0.f, 0.f);
    return row;
}

// The two buttons of a row share the pane's width, so that no word pushes the second one out of it.
constexpr float kPairGap = 6.f;
constexpr float kPairW = kInnerW - kPairGap;

void* PairButton(void* row, void* donor, const char* label, float share, bool first) {
    void* box = nullptr;
    void* const button =
        NS::BuildSizedButton(row, donor, Wide(label).c_str(), NS::kFooterBtnPx, kPairW * share, kRowH, &box);
    if (button && first) NS::SetSlotPadding(NS::SlotOf(box), P::off::UHorizontalBoxSlot_Padding, 0.f, 0.f, kPairGap, 0.f);
    return button;
}

void OnClicked(void* widget, void*) {
    void (*const press)() = widget == g_w.wear     ? g_handlers.wear
                            : widget == g_w.rename ? g_handlers.rename
                            : widget == g_w.remove ? g_handlers.remove
                            : widget == g_w.save   ? g_handlers.save
                            : widget == g_w.cancel ? g_handlers.cancel
                                                   : nullptr;
    if (press) press();
}

// The field stops where a skin file's title does.
void OnTyped(void*) {
    const std::string& typed = NTF::Text(g_field);
    if (typed.size() <= coop::skin_convert::kTitleBytes) return;
    size_t cut = coop::skin_convert::kTitleBytes;
    while (cut > 0 && (static_cast<unsigned char>(typed[cut]) & 0xC0) == 0x80) --cut;   // a codepoint whole
    NTF::SetText(g_field, typed.substr(0, cut));
}

void OnEntered(void*) {
    if (g_renaming && g_handlers.save) g_handlers.save();
}

// The line who would see the skin if it were worn, empty for a skin every install has.
std::string WhoSees(const V::Tile& tile, const Context& context) {
    char line[512] = "";
    if (!tile.file.empty()) {
        if (tile.adult) return l10n::T("Others see your backup skin: adult skins are not shared yet.");
        const char* const form = context.guest
                                     ? l10n::T("Only you see it. Others see your backup skin: %s.")
                                     : l10n::T("Guests who allow player skins see it. Others see your backup skin: %s.");
        if (l10n::Fmt(line, sizeof(line), form, context.backup.c_str()) < 0) return {};
    } else if (coop::skins::OthersMayLack(tile.name)) {
        if (l10n::Fmt(line, sizeof(line), l10n::T("Players without this pack see your backup skin: %s."),
                      context.backup.c_str()) < 0)
            return {};
    }
    return line;
}

bool BuildFigure(void* column) {
    g_w.figure = NS::Spawn(L"SizeBox", column);
    void* const layers = g_w.figure ? NS::Spawn(L"Overlay", g_w.figure) : nullptr;
    void* const face = layers ? NS::Spawn(L"Image", layers) : nullptr;
    g_w.picture = face ? NS::Spawn(L"Image", layers) : nullptr;
    if (!g_w.picture) return false;
    U::SetImageTintRaw(face, NS::RowBg());
    for (void* const image : {face, g_w.picture}) {
        E::SetWidgetVisibility(image, 3);
        if (void* const slot = U::AddChild(layers, image))
            U::SetSlotAlign(slot, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kFill, NS::kFill);
    }
    U::SetSizeBoxWidth(g_w.figure, kFigureW);
    U::SetSizeBoxHeight(g_w.figure, kFigureH);
    U::SetContent(g_w.figure, layers);
    NS::AddVFill(column, g_w.figure, 0.f, NS::kCenter, NS::kTop);
    return true;
}

// The plain word that stands where Wear stood, for the skin that is worn.
bool BuildWorn(void* column) {
    g_w.wornBox = NS::Spawn(L"SizeBox", column);
    void* const frame = g_w.wornBox ? NS::AddFramedBox(g_w.wornBox, NS::RowBg(), 2.f) : nullptr;
    void* const word = frame ? NS::Spawn(L"TextBlock", frame) : nullptr;
    if (!word) return false;
    U::StyleTextBlock(word, NS::kPickListBtnPx, NS::Srgb(0x5C, 0xD0, 0x6A), NS::kJustCenter);
    E::SetWidgetText(word, Wide(l10n::T("Worn")).c_str());
    E::SetWidgetVisibility(word, 3);
    if (void* const slot = U::AddChild(frame, word))
        U::SetSlotAlign(slot, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kFill, NS::kCenter);
    U::SetSizeBoxHeight(g_w.wornBox, kWearH);
    U::SetContent(g_w.wornBox, frame);
    if (void* const slot = NS::AddVFill(column, g_w.wornBox, 0.f, NS::kFill, NS::kTop))
        NS::SetSlotPadding(slot, P::off::UVerticalBoxSlot_Padding, 0.f, 6.f, 0.f, 0.f);
    return true;
}

bool BuildRename(void* column, void* soundDonor) {
    g_w.renameBox = NS::Spawn(L"VerticalBox", column);
    if (!g_w.renameBox) return false;
    if (void* const slot = NS::AddVFill(column, g_w.renameBox, 0.f, NS::kFill, NS::kTop))
        NS::SetSlotPadding(slot, P::off::UVerticalBoxSlot_Padding, 0.f, 4.f, 0.f, 0.f);
    g_field = NTF::Create(g_w.renameBox, L"", static_cast<int32_t>(coop::skin_convert::kTitleBytes), kInnerW);
    if (!g_field) return false;
    U::SetSizeBoxHeight(NTF::Box(g_field), kRowH);
    NTF::SetOnChange(g_field, &OnTyped, nullptr);
    NTF::SetOnSubmit(g_field, &OnEntered, nullptr);
    g_w.guests = Line(g_w.renameBox, 11, NS::Amber(), 3.f);
    void* const row = Row(g_w.renameBox);
    if (!g_w.guests || !row) return false;
    g_w.save = PairButton(row, soundDonor, l10n::Tc("button", "Save"), 0.5f, true);
    g_w.cancel = PairButton(row, soundDonor, l10n::Tc("button", "Cancel"), 0.5f, false);
    return g_w.save && g_w.cancel;
}

}  // namespace

bool Build(void* holder, void* soundDonor, const Handlers& handlers) {
    Forget();
    g_handlers = handlers;
    void* const frame = NS::AddFramedBox(holder, NS::Panel(), 2.f);
    void* const column = frame ? NS::Spawn(L"VerticalBox", frame) : nullptr;
    if (!column) return false;
    if (void* const slot = U::AddChild(frame, column)) {
        constexpr float kIn = NS::kNativeRingPx + kPadPx;
        U::SetSlotAlign(slot, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kFill, NS::kFill);
        NS::SetSlotPadding(slot, P::off::UOverlaySlot_Padding, kIn, kIn, kIn, kIn);
    }
    U::SetContent(holder, frame);

    if (!BuildFigure(column)) return false;
    g_w.name = Line(column, 17, NS::Value(), 4.f);
    if (!g_w.name || !BuildRename(column, soundDonor)) return false;   // the field stands where the name does
    g_w.file = Line(column, 11, NS::Dim(), 2.f);
    g_w.adult = Line(column, 11, NS::Amber(), 2.f);
    g_w.state = Line(column, 11, NS::Text(), 2.f);
    g_w.who = Line(column, 11, NS::Text(), 3.f);
    if (!g_w.file || !g_w.adult || !g_w.state || !g_w.who) return false;

    g_w.wearRow = Row(column);
    g_w.wear = g_w.wearRow ? NS::BuildSizedButton(g_w.wearRow, soundDonor, Wide(l10n::Tc("button", "Wear")).c_str(),
                                                  NS::kPickListBtnPx, kInnerW, kWearH)
                           : nullptr;
    if (!g_w.wear || !BuildWorn(column)) return false;
    g_w.later = Line(column, 11, NS::Dim(), 3.f);
    if (!g_w.later) return false;

    g_w.actions = Row(column);
    g_w.rename = g_w.actions ? PairButton(g_w.actions, soundDonor, l10n::Tc("button", "Rename"), 0.6f, true) : nullptr;
    g_w.remove = g_w.rename ? PairButton(g_w.actions, soundDonor, l10n::Tc("button", "Delete"), 0.4f, false) : nullptr;
    if (!g_w.remove) return false;

    // What answers to an order stands at the pane's foot.
    void* const slack = NS::Spawn(L"SizeBox", column);
    if (!slack) return false;
    NS::AddVFill(column, slack, 1.f, NS::kFill, NS::kFill);
    g_w.answer = Line(column, 11, NS::Text(), 2.f);
    if (!g_w.answer) return false;

    for (void* const button : {g_w.wear, g_w.rename, g_w.remove, g_w.save, g_w.cancel})
        if (!WC::BindClicked(button, &OnClicked)) return false;
    Vis(g_w.renameBox, false);
    Answer({}, false);
    Show(nullptr, {});
    return true;
}

void Forget() {
    for (void* const button : {g_w.wear, g_w.rename, g_w.remove, g_w.save, g_w.cancel})
        if (button) WC::Unbind(button);
    NTF::Release(g_field);
    g_field = nullptr;
    g_w = {};
    g_handlers = {};
    g_tile.reset();
    g_pictured = g_renaming = false;
    g_renameKey.clear();
}

void Show(const V::Tile* tile, const Context& context) {
    if (!g_w.figure) return;
    if (g_renaming && (!tile || V::KeyOf(*tile) != g_renameKey)) EndRename();
    g_tile = tile ? std::optional<V::Tile>(*tile) : std::nullopt;
    const bool has = tile != nullptr;
    const bool ready = has && tile->state == LB::State::Ready;
    const bool refused = has && tile->state == LB::State::Refused;
    const bool own = has && !tile->file.empty();

    Vis(g_w.figure, has);
    g_pictured = false;
    E::SetWidgetVisibility(g_w.picture, 1);
    TakePicture();

    Say(g_w.name, has && !g_renaming ? tile->label.c_str() : "");
    char line[320] = "";
    if (own && l10n::Fmt(line, sizeof(line), l10n::T("File: %s"), tile->file.c_str()) < 0) line[0] = '\0';
    Say(g_w.file, line);
    Say(g_w.adult, own && ready && tile->adult ? l10n::T("Adults only") : "");
    Say(g_w.state, refused                                        ? RefusalWords(*tile)
                   : has && tile->state == LB::State::Checking    ? l10n::T("checking...")
                                                                  : "");
    E::SetTextBlockColorDispatch(g_w.state, refused ? NS::Bad() : NS::Dim());
    Say(g_w.who, ready ? WhoSees(*tile, context).c_str() : "");

    const bool worn = ready && tile->worn;
    Vis(g_w.wearRow, ready && !worn && !g_renaming);
    Vis(g_w.wornBox, worn && !g_renaming);
    Say(g_w.later, worn && !g_renaming && context.mainMenu ? l10n::T("You will wear it in the game.") : "");

    Vis(g_w.renameBox, g_renaming);
    // Only a skin that is given out is downloaded: the worn file of a host, unless its body is an adult one.
    Say(g_w.guests, g_renaming && context.host && worn && own && !tile->adult ? l10n::T("Guests download it again.") : "");

    Vis(g_w.actions, own && !g_renaming && (ready || refused));
    NS::SetFooterButtonEnabled(g_w.wear, !context.busy);
    NS::SetFooterButtonShown(g_w.rename, ready && !tile->name.empty());
    NS::SetFooterButtonEnabled(g_w.rename, !context.busy);
    NS::SetFooterButtonEnabled(g_w.remove, !context.busy);
}

void Answer(const std::string& utf8, bool refusal) {
    if (!g_w.answer) return;
    if (!utf8.empty()) E::SetTextBlockColorDispatch(g_w.answer, refusal ? NS::Bad() : NS::Text());
    Say(g_w.answer, utf8.c_str());
}

void StartRename(const std::string& title) {
    if (!g_field || !g_tile || g_renaming) return;
    g_renaming = true;
    g_renameKey = V::KeyOf(*g_tile);
    Vis(g_w.renameBox, true);
    NTF::SetText(g_field, title);
    NTF::Focus(g_field);
}

void EndRename() {
    if (!g_renaming) return;
    g_renaming = false;
    g_renameKey.clear();
    NTF::Blur(g_field);
    Vis(g_w.renameBox, false);
}

bool Renaming() { return g_renaming; }

std::string RenameText() { return NTF::Text(g_field); }

void TypeRename(const std::string& utf8) {
    if (g_renaming) NTF::SetText(g_field, utf8);
}

void* PartNow(dev::Part part) {
    switch (part) {
    case dev::Part::Wear:    return g_w.wear;
    case dev::Part::WearRow: return g_w.wearRow;
    case dev::Part::WornBox: return g_w.wornBox;
    case dev::Part::Rename:  return g_w.rename;
    case dev::Part::Delete:  return g_w.remove;
    case dev::Part::Save:    return g_w.save;
    case dev::Part::Cancel:  return g_w.cancel;
    case dev::Part::Entry:
    case dev::Part::Back:    break;   // not the pane's
    }
    return nullptr;
}

std::wstring LineNow(dev::Line line) {
    void* const widget = line == dev::Line::Name    ? g_w.name
                         : line == dev::Line::File  ? g_w.file
                         : line == dev::Line::State ? g_w.state
                                                    : g_w.later;
    std::wstring out;
    if (widget && ue_wrap::umg::WidgetVisibility(widget) != std::optional<uint8_t>(1))
        ui::mod_settings::calls::GetText(widget, L"TextBlock", L"GetText", out);
    return out;
}

void TakePicture() {
    if (g_pictured || !g_w.picture || !g_tile || g_tile->state != LB::State::Ready || g_tile->name.empty()) return;
    void* const texture = ST::TextureFor(g_tile->name, ST::Framing::Figure);
    if (!texture) return;
    g_pictured = true;
    U::SetImageTexture(g_w.picture, texture);
    E::SetWidgetVisibility(g_w.picture, 3);
}

}  // namespace ui::skins_screen::detail::pane

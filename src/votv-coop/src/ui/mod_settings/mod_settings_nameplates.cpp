// ui/mod_settings/mod_settings_nameplates.cpp -- the Nameplates section's own parts: the state that opens the Custom rows only while
// the style is Custom (a closed row shows the shown style's own value and, not being enabled, stages nothing), the Copy to Custom
// row, and the preview plate, built by the same composer as the plates over a player (with the style Off, a line that says no
// plate is shown). See mod_settings_nameplates.h.

#include "mod_settings_nameplates.h"
#include "mod_settings_cheats.h"
#include "mod_settings_part.h"

#include "ui/mod_settings/mod_settings.h"

#include "coop/config/config_registry.h"
#include "coop/player/nick_color.h"
#include "coop/player/plate_style.h"
#include "l10n/l10n.h"
#include "coop/text/utf8_codec.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ui/nameplate_compose.h"
#include "ui/native_screen.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"
#include "ue_wrap/engine/widget_values.h"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <iterator>
#include <string>

namespace ui::mod_settings {
namespace detail::nameplates {
namespace {

namespace CR  = coop::config_registry;
namespace PS  = coop::plate_style;
namespace NC  = ui::nameplate_compose;
namespace NS  = ui::native_screen;
namespace U   = ue_wrap::umg;
namespace E   = ue_wrap::engine;
namespace FIO = ue_wrap::field_io;
namespace WC  = ue_wrap::widget_click;

constexpr size_t kNone = static_cast<size_t>(-1);
constexpr float kPreviewScale = 2.f;       // the preview plate's scale at the size row's 1; it grows with the row as a player's does
constexpr float kPreviewPx = 190.f;        // the preview's height at size 1 (a plate with its stats and the caption); a bigger size adds to it
constexpr int32_t kButtonPage = 3;         // the slot's variableType whose page is a button

// The table's places of the style row, the size row and the Custom rows, in PS::Element order.
struct Places {
    size_t preset = kNone;
    size_t size = kNone;
    size_t element[PS::kElementCount];
    bool   found = false;
};

const Places& Where() {
    static Places p = [] {
        Places w;
        for (size_t& e : w.element) e = kNone;
        const CR::Row* const rows[] = {
            CR::rows::ui_plate_name_font.row, CR::rows::ui_plate_name_colour.row, CR::rows::ui_plate_ping.row,
            CR::rows::ui_plate_health.row,    CR::rows::ui_plate_health_place.row,   CR::rows::ui_plate_health_colours.row,
            CR::rows::ui_plate_hunger.row,
            CR::rows::ui_plate_sleep.row,     CR::rows::ui_plate_voice.row,       CR::rows::ui_plate_bubble.row,
            CR::rows::ui_plate_backdrop.row,  CR::rows::ui_plate_away.row};
        static_assert(std::size(rows) == PS::kElementCount, "a row per element");
        size_t n = 0;
        const Entry* entries = Entries(n);
        size_t seen = 0;
        for (size_t i = 0; i < n; ++i) {
            if (entries[i].row == CR::rows::ui_plate_preset.row) {
                w.preset = i;
                ++seen;
            }
            if (entries[i].row == CR::rows::ui_plate_size.row) {
                w.size = i;
                ++seen;
            }
            for (int k = 0; k < PS::kElementCount; ++k)
                if (entries[i].row == rows[k]) {
                    w.element[k] = i;
                    ++seen;
                }
        }
        w.found = seen == 2 + PS::kElementCount;
        return w;
    }();
    return p;
}

bool IsElement(size_t index) {
    const Places& w = Where();
    if (!w.found) return false;
    for (size_t e : w.element)
        if (e == index) return true;
    return false;
}

bool g_gateOff = false;     // the dev red arm: a closed row stays enabled, so it stages as an open one does

ue_wrap::CachedObjRef g_copyRow, g_copyButton, g_previewBox, g_caption, g_holder, g_outer;
const char* g_copyWhy = nullptr;   // the reason the Copy to Custom row's words begin with, null for none
bool                  g_captionNone = false;   // the caption says that no plate is shown
bool                  g_offDraws = false;      // the dev red arm: the preview draws under Off too
NC::Composed          g_plate;          // the preview plate's widgets
float                 g_plateScale = 0.f;    // the size row the preview plate was built at
bool                  g_plateSaid = false;   // a failed build was said once

// The value the player sees in a row, none past the table's end.
std::string Shown(size_t index) {
    size_t n = 0;
    const Entry* entries = Entries(n);
    return index < n ? ChosenToken(index, entries[index]) : std::string();
}

// The style the staged style row names; one the parse refuses is the row's default, as the plate itself reads it.
PS::PresetId ShownPreset() {
    PS::PresetId id = PS::DefaultPreset();
    const Places& w = Where();
    if (w.found) PS::ParsePreset(Shown(w.preset).c_str(), id);
    return id;
}

// ESlateVisibility, as the state pass sets it on the rows.
constexpr uint8_t kCollapsedVis = 1, kSelfHitTestInvisibleVis = 4;
// The style a state pass read once: its Custom rows are judged against it, so the ini is read once and not once a row.
bool          g_inPass = false;
PS::PresetId  g_passId{};   // read inside a pass only, which sets it first
// The Copy to Custom row and the preview follow the search too: what each was last given (visibility + 1), and the game's answer
// for the Copy row's own label under the text it was asked with.
uint8_t       g_copyVis = 0, g_previewVis = 0;
std::wstring  g_copyQuery;
bool          g_copyMatch = true;

// The spec the preview draws: a style's own table, or the Custom rows as shown.
PS::PlateSpec ShownSpec() {
    const PS::PresetId id = ShownPreset();
    if (id != PS::PresetId::Custom) return PS::Preset(id);
    const Places& w = Where();
    std::string tokens[PS::kElementCount];
    const char* ptrs[PS::kElementCount];
    for (int k = 0; k < PS::kElementCount; ++k) {
        tokens[k] = Shown(w.element[k]);
        ptrs[k] = tokens[k].c_str();
    }
    return PS::FromTokens(id, ptrs);
}

NC::PlateData Sample(const char* nick) {
    NC::PlateData d;
    d.nick = nick;
    const uint32_t own = coop::nick_color::LocalPacked();
    d.nickRgb = coop::nick_color::IsCustom(own) ? (own & 0xFFFFFFu) : 0xFFFFFFu;
    d.pingMs = 48;
    d.healthPct = 35;
    d.alive = true;
    d.foodPct = 62;
    d.sleepPct = 80;
    d.voice = NC::Voice::Speaking;
    d.away = true;
    return d;
}

// The size row as shown, what the preview plate is scaled by.
float ShownSize() { return std::strtof(Shown(Where().size).c_str(), nullptr); }

const char* CaptionText(bool none) {
    return none ? l10n::T("No nameplates are shown.") : l10n::T("Preview (enlarged)");
}

// The preview follows the style shown: a new spec is a new tree (the tree depends on the spec), then the sample is written.
// With the style Off there is no tree, and the caption says so.
void Preview() {
    void* const holder = g_holder.Get();
    void* const outer = g_outer.Get();
    if (!holder || !outer || !Where().found) return;
    const bool none = ShownPreset() == PS::PresetId::Off && !g_offDraws;
    if (void* const caption = g_caption.Get(); caption && none != g_captionNone) {
        E::SetWidgetText(caption, coop::text::FromUtf8Lossy(CaptionText(none)).c_str());
        g_captionNone = none;
    }
    if (none) {
        if (g_plate.root) U::RemoveChild(holder, g_plate.root);
        g_plate = NC::Composed{};
        return;
    }
    const PS::PlateSpec spec = ShownSpec();
    const float size = ShownSize();
    if (!g_plate.root || !(spec == g_plate.spec) || size != g_plateScale) {
        if (g_plate.root) U::RemoveChild(holder, g_plate.root);
        g_plate = NC::Composed{};
        g_plateScale = size;
        if (void* const box = g_previewBox.Get()) U::SetSizeBoxHeight(box, kPreviewPx * std::max(1.f, size));
        if (!NC::Build(g_plate, outer, holder, spec, kPreviewScale * size)) {
            if (!g_plateSaid) UE_LOGW("%s: the preview plate did not build", kTag);
            g_plateSaid = true;
            g_plate = NC::Composed{};
            return;
        }
        g_plateSaid = false;
    }
    NC::Update(g_plate, Sample("Player"));
}

// A ready style is one with a table to copy: not Custom, and not Off.
bool ReadyStyle(PS::PresetId id) { return id != PS::PresetId::Custom && id != PS::PresetId::Off; }

void OnCopyClick(void* /*widget*/, void*) { Copy(); }

std::wstring CopyLabel() { return coop::text::FromUtf8Lossy(l10n::T("Copy to Custom")); }

// Why the Copy button does not answer under the style shown; null while it does.
const char* CopyClosed() {
    const PS::PresetId id = ShownPreset();
    if (ReadyStyle(id)) return nullptr;
    return id == PS::PresetId::Off ? L10N_MARK("No nameplates are shown.") : L10N_MARK("The style is already Custom.");
}

// The Copy to Custom row's words under the pointer: why its button is closed, then what the button does.
bool DescribeCopy(void* row) {
    g_copyWhy = CopyClosed();
    std::wstring text;
    if (g_copyWhy) text = coop::text::FromUtf8Lossy(l10n::T(g_copyWhy)) + L"\n\n";
    text += coop::text::FromUtf8Lossy(
        l10n::T("Fills the Custom rows with the style shown above and switches the style to Custom. Nothing is saved until you "
                "press Apply."));
    return FIO::WriteTextProperty(row, L"description", text.c_str());
}

// The Copy button answers while the shown style is a ready one: there is a style to copy. Closed, its row says why.
void EnableCopy() {
    if (void* const button = g_copyButton.Get()) U::SetWidgetEnabled(button, ReadyStyle(ShownPreset()));
    void* const row = g_copyRow.Get();
    if (row && CopyClosed() != g_copyWhy && !DescribeCopy(row))
        UE_LOGW("%s: the Copy to Custom row's description could not be written", kTag);
}

// The Copy to Custom row's three texts. The row's beginCalc writes the name and the button's into its widgets, now and at every
// later call of the game's.
bool WriteCopyWords(void* row) {
    return FIO::WriteTextProperty(row, L"name", CopyLabel().c_str()) && DescribeCopy(row) &&
           FIO::WriteTextProperty(row, L"buttonText", coop::text::FromUtf8Lossy(l10n::T("Copy")).c_str());
}

void OnRelabel() {
    if (void* const row = g_copyRow.Get()) {
        if (!WriteCopyWords(row) || !calls::Void(row, nullptr, L"beginCalc"))
            UE_LOGW("%s: the Copy to Custom row could not be relabelled", kTag);
    }
    if (void* const caption = g_caption.Get())
        E::SetWidgetText(caption, coop::text::FromUtf8Lossy(CaptionText(g_captionNone)).c_str());
    g_copyQuery.clear();   // the next pass asks the search about the new label
}

}  // namespace

bool AfterRow(size_t index, void* settings, void* body, const char** why) {
    const Places& w = Where();
    if (!w.found || index != w.preset) return true;
    void* const row = CreateWidget(settings, L"uicomp_settingsSlot_C");
    if (!ExpectClass(row, L"uicomp_settingsSlot_C", L"the Copy to Custom row", why)) return false;
    void* const button = NS::DonorField(row, L"Button_button");
    if (!ExpectClass(button, L"Button", L"Button_button", why)) return false;
    const bool ok = FIO::WriteIntProperty(row, L"variableIndex", kFreeIndex) && FIO::WriteIntProperty(row, L"variableType", kButtonPage) &&
                    FIO::WriteNameProperty(row, L"specialCase", kSpecialCase) && FIO::WriteObjectProperty(row, L"parent", settings) &&
                    WriteCopyWords(row);
    if (!ok || !calls::Void(row, nullptr, L"beginCalc") || !U::AddChild(body, row)) {
        *why = "the Copy to Custom row's fields could not be set or the row could not be attached";
        return false;
    }
    if (!WC::BindClicked(button, &OnCopyClick)) {
        *why = "the Copy to Custom button's click could not be bound";
        return false;
    }
    g_copyRow.Set(row);
    g_copyButton.Set(button);
    return true;
}

bool EndSection(int section, void* settings, void* body, const char** why) {
    if (section != kNameplates || !Where().found) return true;
    void* const box = NS::Spawn(L"SizeBox", body);
    void* const border = box ? NS::Spawn(L"Border", box) : nullptr;
    void* const vbox = border ? NS::Spawn(L"VerticalBox", border) : nullptr;
    void* const caption = vbox ? NS::Spawn(L"TextBlock", vbox) : nullptr;
    void* const holder = vbox ? NS::Spawn(L"VerticalBox", vbox) : nullptr;
    const ue_wrap::FLinearColor flat{0.04f, 0.04f, 0.05f, 1.f};
    if (!holder || !U::CallOneValue(border, L"Border", L"SetBrushColor", &flat, sizeof(flat)) || !U::SetContent(border, vbox) ||
        !U::SetContent(box, border)) {
        *why = "the preview's box could not be made";
        return false;
    }
    U::SetSizeBoxHeight(box, kPreviewPx);
    U::StyleTextBlock(caption, 14, NS::Text(), 1, U::FontFace::Ui);
    E::SetWidgetText(caption, coop::text::FromUtf8Lossy(CaptionText(false)).c_str());
    if (!NS::AddVFill(vbox, caption, 0.f, NS::kCenter, NS::kFill) || !NS::AddVFill(vbox, holder, 1.f, NS::kCenter, NS::kCenter) ||
        !U::AddChild(body, box)) {
        *why = "the preview's box could not be attached";
        return false;
    }
    g_previewBox.Set(box);
    g_caption.Set(caption);
    g_holder.Set(holder);
    g_outer.Set(settings);
    g_captionNone = false;
    // A plate held from before belonged to another holder (another screen): it is gone with it, and this holder starts empty.
    g_plate = NC::Composed{};
    g_plateSaid = false;
    g_copyVis = g_previewVis = 0;
    g_copyQuery.clear();
    return true;
}

bool ElementState(const Entry& e, RowState& out) {
    const Places& w = Where();
    if (!w.found) return false;
    size_t n = 0;
    const size_t index = static_cast<size_t>(&e - Entries(n));
    if (index == w.size) {   // open for every style but Off; closed, it keeps what is staged for it
        const bool off = (g_inPass ? g_passId : ShownPreset()) == PS::PresetId::Off;
        out = {true, !off, true, nullptr, off ? L10N_MARK("The style is Off, so there is no plate to size.") : nullptr};
        return true;
    }
    if (!IsElement(index)) return false;
    out = {true, true, true, nullptr};
    const PS::PresetId id = g_inPass ? g_passId : ShownPreset();
    if (id == PS::PresetId::Custom) return true;
    // Under Off the Copy button is closed too, so there is no style to copy from: the preview's own words say why.
    const char* const reason = id == PS::PresetId::Off ? L10N_MARK("No nameplates are shown.")
                                                       : L10N_MARK("To change it, press Copy to Custom.");
    for (int k = 0; k < PS::kElementCount; ++k)
        if (w.element[k] == index) {
            const char* const shown = PS::ElementToken(PS::Preset(id), static_cast<PS::Element>(k));
            out = {true, g_gateOff, true, shown, g_gateOff ? nullptr : reason};
        }
    return true;
}

void OnStaged(size_t index) {
    cheats_row::OnStaged(index);
    const Places& w = Where();
    if (!w.found || (index != w.preset && index != w.size && !IsElement(index))) return;
    EnableCopy();
    Preview();
    if (index == w.preset) ApplyStates();   // the Custom rows open or close with the style
}

void OnFilled() {
    EnableCopy();
    Preview();
}

// The Copy to Custom row answers the game's search by its own label; the preview shows while one of the section's rows does.
static void ApplyAlong(bool* shows) {
    const Places& w = Where();
    Section& sec = Sec();
    void* const settings = sec.settings.Get();
    if (!w.found || !settings) return;
    const auto rowShown = [&](size_t i) { return i != kNone && sec.vis[i] != 0 && sec.vis[i] != kCollapsedVis + 1; };
    bool any = rowShown(w.preset) || rowShown(w.size);
    for (size_t e : w.element) any = any || rowShown(e);
    bool copyShown = true;
    if (!sec.filterQuery.empty()) {
        if (sec.filterQuery != g_copyQuery) {
            g_copyQuery = sec.filterQuery;
            g_copyMatch = true;
            calls::FilterWidget(settings, CopyLabel().c_str(), g_copyQuery.c_str(), g_copyMatch);
        }
        copyShown = g_copyMatch;
    } else {
        g_copyQuery.clear();
    }
    const auto put = [](void* widget, uint8_t& applied, bool shown) {
        const uint8_t vis = shown ? kSelfHitTestInvisibleVis : kCollapsedVis;
        if (!widget || applied == vis + 1) return;
        E::SetWidgetVisibility(widget, vis);
        applied = static_cast<uint8_t>(vis + 1);
    };
    put(g_copyRow.Get(), g_copyVis, copyShown);
    size_t n = 0;
    if (copyShown && g_copyRow.Get()) shows[Entries(n)[w.preset].section] = true;   // the only match may be this row
    put(g_previewBox.Get(), g_previewVis, any);
}

void OnPass(bool* shows) {
    g_inPass = shows == nullptr;
    if (g_inPass)
        g_passId = ShownPreset();
    else
        ApplyAlong(shows);
}

void OnUnmade() {
    g_copyRow.Reset();
    g_copyButton.Reset();
    g_previewBox.Reset();
    g_caption.Reset();
    g_holder.Reset();
    g_outer.Reset();
    g_plate = NC::Composed{};
    g_plateSaid = false;
    g_copyVis = g_previewVis = 0;
    g_copyQuery.clear();
}

void Register() {
    part::Hooks h;
    h.afterRow = &AfterRow;
    h.endSection = &EndSection;
    h.filled = &OnFilled;
    h.staged = &OnStaged;
    h.unmade = &OnUnmade;
    h.pass = &OnPass;
    h.relabel = &OnRelabel;
    part::Register(h);
}

void Copy() {
    const Places& w = Where();
    if (!w.found) return;
    const PS::PresetId id = ShownPreset();
    if (!ReadyStyle(id)) return;   // the rows already are Custom's, or the style is Off
    const PS::PlateSpec& spec = PS::Preset(id);
    for (int k = 0; k < PS::kElementCount; ++k) StageToken(w.element[k], PS::ElementToken(spec, static_cast<PS::Element>(k)));
    StageToken(w.preset, PS::PresetToken(PS::PresetId::Custom));
    FillToken(w.preset, PS::PresetToken(PS::PresetId::Custom));
    EnableCopy();
    Preview();
    UE_LOGI("%s: COPY staged the %s style's rows into Custom", kTag, PS::PresetToken(id));
}

}  // namespace detail::nameplates

int NameplatePreviewHealth() {
    const ui::nameplate_compose::Composed& c = detail::nameplates::g_plate;
    if (!c.root) return -1;
    if (c.barFill) return 3;
    if (c.healthDim) return 2;
    return c.healthText ? 1 : 0;
}


bool DevNameplatePick(const coop::config_registry::Row* row, const std::string& token, size_t nth) {
    size_t n = 0;
    const detail::Entry* entries = detail::Entries(n);
    for (size_t i = 0; i < n; ++i)
        if (entries[i].row == row && nth-- == 0) {
            detail::FillToken(i, token);
            detail::OnChange(i);
            return true;
        }
    return false;
}


void* NameplateCopyRow() { return detail::nameplates::g_copyRow.Get(); }

void* NameplateCopyButton() { return detail::nameplates::g_copyButton.Get(); }

void* NameplatePreviewBox() { return detail::nameplates::g_previewBox.Get(); }

void* NameplatePreviewCaption() { return detail::nameplates::g_caption.Get(); }

float NameplatePreviewScale() {
    const ui::nameplate_compose::Composed& c = detail::nameplates::g_plate;
    return c.root ? c.scale : 0.f;
}

void DevNameplateOffDraws(bool on) { detail::nameplates::g_offDraws = on; }

void DevNameplateGateOff(bool off) {
    detail::nameplates::g_gateOff = off;
    detail::ApplyStates();
}

void DevDropStage() {
    detail::DropStage();
    detail::FillAll();
    detail::ForgetApplied();
    detail::ApplyStates();
}

}  // namespace ui::mod_settings

// ui/skins_screen/convert_pane.cpp -- the right side of the tab "Convert a model": the chosen model's name and mark
// while they can still be written into the file, why no skin was made of it, and for a made one its figure, what the
// conversion changed and Wear. Every widget is made once per page; a choice writes its words and its visibility. See
// ui/skins_screen/skins_parts.h.

#include "ui/skins_screen/skins_parts.h"

#include "coop/dev/skins_convert_red.h"
#include "coop/player/local_body.h"
#include "coop/skin_convert/skin_convert.h"
#include "coop/skin_file/skin_library.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ui/native_screen_rows.h"
#include "ui/native_text_field.h"
#include "ui/skin_thumbs.h"
#include "ui/skins_screen/convert_words.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"

#include <cstring>

namespace ui::skins_screen::detail::convert_pane {
namespace {

namespace CL  = ui::convert_list;
namespace CW  = ui::convert_words;
namespace CV  = coop::skin_convert;
namespace RedC = coop::dev::skins_convert_red;
namespace LB  = coop::skin_file::library;
namespace NS  = ui::native_screen;
namespace NSR = ui::native_screen_rows;
namespace NTF = ui::native_text_field;
namespace ST  = ui::skin_thumbs;
namespace E   = ue_wrap::engine;
namespace U   = ue_wrap::umg;
namespace P   = ue_wrap::profile;
namespace WC  = ue_wrap::widget_click;

struct Widgets {
    void* edit = nullptr;       // the box of a model whose skin is not made
    void* tick = nullptr;
    void* tickImage = nullptr;
    void* state = nullptr;
    void* remove = nullptr;
    void* made = nullptr;       // ... and of one whose skin is
    void* figure = nullptr;
    void* picture = nullptr;
    void* name = nullptr;
    void* wearRow = nullptr;
    void* wear = nullptr;
    void* wornBox = nullptr;
    void* notes = nullptr;
    void* past = nullptr;
};

Widgets g_w;
NTF::Field* g_field = nullptr;
WearFn g_wear = nullptr;
uint32_t g_id = 0;      // the row shown, 0 for none
bool g_adult = false;   // its mark
std::string g_skin;     // its listed skin, empty while there is none
bool g_pictured = false;

void Vis(void* widget, bool shown) { E::SetWidgetVisibility(widget, shown ? 4 : 1); }   // SelfHitTestInvisible / Collapsed

// A box of the pane's column, shown or collapsed whole.
void* Box(void* column, const wchar_t* cls, float top) {
    void* const box = NS::Spawn(cls, column);
    if (!box) return nullptr;
    if (void* const slot = NS::AddVFill(column, box, 0.f, NS::kFill, NS::kTop))
        NS::SetSlotPadding(slot, P::off::UVerticalBoxSlot_Padding, 0.f, top, 0.f, 0.f);
    return box;
}

void OnClicked(void* widget, void*) {
    if (!g_id) return;
    if (widget == g_w.tick)
        CL::SetAdult(g_id, !g_adult);
    else if (widget == g_w.remove)
        CL::Remove(g_id);
    else if (widget == g_w.wear && g_wear && !g_skin.empty())
        g_wear(g_skin);
}

// The field stops where a skin file's title does.
void OnTyped(void*) {
    const std::string& typed = NTF::Text(g_field);
    if (typed.size() > CV::kTitleBytes) {
        NTF::SetText(g_field, coop::text::CapUtf8Bytes(typed, CV::kTitleBytes));
        return;
    }
    if (g_id) CL::SetTitle(g_id, typed);
}

bool BuildEdit(void* column, void* soundDonor) {
    g_w.edit = Box(column, L"VerticalBox", 0.f);
    void* const label = g_w.edit ? Line(g_w.edit, 11, NS::Dim(), 0.f) : nullptr;
    if (!label) return false;
    Say(label, l10n::T("Name"));
    g_field = NTF::Create(g_w.edit, L"", static_cast<int32_t>(CV::kTitleBytes), kPaneInnerW);
    if (!g_field) return false;
    U::SetSizeBoxHeight(NTF::Box(g_field), kRowH);
    NTF::SetOnChange(g_field, &OnTyped, nullptr);

    void* const mark = Box(g_w.edit, L"HorizontalBox", 6.f);
    if (!mark || !NS::AddText(mark, Wide(l10n::T("Adults only")).c_str(), 12, NS::Text(), NS::kJustLeft, 1.f)) return false;
    g_w.tick = NSR::BuildCheckButton(NSR::Row{nullptr, mark}, &g_w.tickImage);
    void* const written = Line(g_w.edit, 11, NS::Dim(), 2.f);
    g_w.state = Line(g_w.edit, 11, NS::Text(), 6.f);
    if (!g_w.tick || !written || !g_w.state) return false;
    Say(written, l10n::T("The name and this mark are written into the file."));

    void* const row = Box(g_w.edit, L"HorizontalBox", 8.f);
    g_w.remove = row ? NS::BuildSizedButton(row, soundDonor, Wide(l10n::T("Remove from the list")).c_str(),
                                            NS::kFooterBtnPx, kPaneInnerW, kRowH)
                     : nullptr;
    return g_w.remove != nullptr;
}

bool BuildMade(void* column, void* soundDonor) {
    g_w.made = Box(column, L"VerticalBox", 0.f);
    if (!g_w.made) return false;
    g_w.figure = BuildFigure(g_w.made, &g_w.picture);
    g_w.name = g_w.figure ? Line(g_w.made, 17, NS::Value(), 4.f) : nullptr;
    g_w.wearRow = g_w.name ? Box(g_w.made, L"HorizontalBox", 6.f) : nullptr;
    g_w.wear = g_w.wearRow ? NS::BuildSizedButton(g_w.wearRow, soundDonor, Wide(l10n::Tc("button", "Wear")).c_str(),
                                                  NS::kPickListBtnPx, kPaneInnerW, kWearH)
                           : nullptr;
    g_w.wornBox = g_w.wear ? BuildWornBox(g_w.made) : nullptr;
    g_w.notes = g_w.wornBox ? Line(g_w.made, 11, NS::Text(), 6.f) : nullptr;
    g_w.past = g_w.notes ? Line(g_w.made, 11, NS::Amber(), 4.f) : nullptr;
    return g_w.past != nullptr;
}

void ShowEdit(const CL::Row& row) {
    const bool busy = row.state == CL::State::Converting;
    g_adult = row.adult;
    if (busy) NTF::Blur(g_field);
    U::SetWidgetEnabled(NTF::Box(g_field), !busy);
    U::SetWidgetEnabled(g_w.tick, !busy);
    NS::SetFooterButtonEnabled(g_w.remove, !busy);
    NSR::SetCheck(g_w.tickImage, row.adult);
    const StateWords state = StateOf(row);
    E::SetTextBlockColorDispatch(g_w.state, state.colour);
    Say(g_w.state, state.text.c_str());
}

void ShowMade(const CL::Row& row) {
    const bool listed = !row.outcome.pastList && !row.outcome.skin.empty();
    if (listed) g_skin = row.outcome.skin;
    Say(g_w.name, row.title.c_str());
    Vis(g_w.figure, listed);
    if (listed) ST::Request({g_skin}, ST::Framing::Figure);

    const bool worn = listed && ::_stricmp(coop::local_body::LocalSkinName().c_str(), g_skin.c_str()) == 0;
    Vis(g_w.wearRow, listed && !worn);
    Vis(g_w.wornBox, worn);

    std::string notes;
    for (const std::string& line : CW::Notes(row.outcome)) notes += (notes.empty() ? "" : "\n") + line;
    Say(g_w.notes, notes.c_str());
    char past[320] = "";
    if (row.outcome.pastList &&
        l10n::Fmt(past, sizeof(past), l10n::T("It is not on the list: the folder holds more than %d skins."),
                  static_cast<int>(LB::kMaxListed)) < 0)
        past[0] = '\0';
    Say(g_w.past, past);
}

}  // namespace

StateWords StateOf(const CL::Row& row) {
    if (CL::Made(row)) return {l10n::T("Ready"), NS::Good()};
    if (row.state == CL::State::Converting) return {l10n::T("converting..."), NS::Dim()};
    if (!CV::HasTitle(row.title)) return {CW::NoName(), NS::Bad()};
    if (row.state != CL::State::Answered) return {{}, NS::Dim()};
    if (RedC::Is(RedC::Arm::SilentRefusal)) return {{}, NS::Bad()};   // [dev] drill
    return {CW::Refused(row.outcome, coop::text::ToUtf8(row.mdl.stem().wstring())), NS::Bad()};
}

bool Build(void* holder, void* soundDonor, WearFn wear) {
    Forget();
    g_wear = wear;
    void* const column = BuildPaneColumn(holder);
    if (!column || !BuildEdit(column, soundDonor) || !BuildMade(column, soundDonor)) return false;
    for (void* const button : {g_w.tick, g_w.remove, g_w.wear})
        if (!WC::BindClicked(button, &OnClicked)) return false;
    Show(nullptr);
    return true;
}

void Forget() {
    for (void* const button : {g_w.tick, g_w.remove, g_w.wear})
        if (button) WC::Unbind(button);
    NTF::Release(g_field);
    g_field = nullptr;
    g_w = {};
    g_wear = nullptr;
    g_id = 0;
    g_skin.clear();
    g_adult = g_pictured = false;
}

void Show(const CL::Row* row) {
    if (!g_w.made) return;
    // The field takes a row's name once, at the choice: what is typed afterwards is the name.
    if (!row || row->id != g_id) {
        NTF::Blur(g_field);
        g_id = row ? row->id : 0;
        if (row) NTF::SetText(g_field, row->title);
    }
    const bool made = row && CL::Made(*row);
    Vis(g_w.edit, row && !made);
    Vis(g_w.made, made);
    g_skin.clear();
    g_pictured = false;
    E::SetWidgetVisibility(g_w.picture, 1);
    if (made)
        ShowMade(*row);
    else if (row)
        ShowEdit(*row);
    TakePicture();
}

void Blur() { NTF::Blur(g_field); }

void TakePicture() {
    if (g_pictured || !g_w.picture || g_skin.empty()) return;
    void* const texture = ST::TextureFor(g_skin, ST::Framing::Figure);
    if (!texture) return;
    g_pictured = true;
    U::SetImageTexture(g_w.picture, texture);
    E::SetWidgetVisibility(g_w.picture, 3);
}

// ---- [dev] the drill's ---------------------------------------------------------------------------------------------

void* PartNow(dev::Part part) {
    switch (part) {
    case dev::Part::Mark:         return g_w.tick;
    case dev::Part::Remove:       return g_w.remove;
    case dev::Part::ModelWear:    return g_w.wear;
    case dev::Part::ModelWearRow: return g_w.wearRow;
    case dev::Part::ModelWorn:    return g_w.wornBox;
    default:                      return nullptr;
    }
}

std::wstring StateNow() { return Said(g_w.state); }

void TypeName(const std::string& utf8) {
    if (g_id) NTF::SetText(g_field, utf8);
}

}  // namespace ui::skins_screen::detail::convert_pane

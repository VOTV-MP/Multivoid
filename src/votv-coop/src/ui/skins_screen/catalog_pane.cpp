// ui/skins_screen/catalog_pane.cpp -- the right side of the tab "Model catalog": the chosen model's picture (the small one
// until the large one is there), its name and numbers, and what can be done with it: download, cancel, wear, or why it
// was not made. Every widget is made once per page; a choice or news writes its words and its visibility. See
// ui/skins_screen/skins_parts.h.

#include "ui/skins_screen/skins_parts.h"

#include "coop/mod_data/data_place.h"
#include "coop/player/local_body.h"
#include "coop/skin_file/skin_library.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ui/skins_screen/convert_words.h"
#include "ue_wrap/core/gc_pin.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace ui::skins_screen::detail::catalog_pane {
namespace {

namespace CW = ui::convert_words;
namespace LB = coop::skin_file::library;
namespace MC = coop::model_catalog;
namespace SI = coop::skin_import;
namespace NS = ui::native_screen;
namespace E  = ue_wrap::engine;
namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;
namespace R  = ue_wrap::reflection;
namespace WC = ue_wrap::widget_click;

constexpr float kShownH = 220.f;   // the picture: with every line under it the pane still holds its buttons
constexpr float kShownAspect = 0.625f;   // of the catalog's pictures, width over height

struct Widgets {
    void* hint = nullptr;
    void* figure = nullptr;
    void* picture = nullptr;
    void* name = nullptr;
    void* stats = nullptr;
    void* adult = nullptr;
    void* note = nullptr;
    void* state = nullptr;
    void* offer = nullptr;       // the two download buttons
    void* wearIt = nullptr;      // download and wear
    void* only = nullptr;
    void* cancelRow = nullptr;
    void* cancel = nullptr;
    void* wearRow = nullptr;
    void* wear = nullptr;
    void* wornBox = nullptr;
    void* notes = nullptr;
    void* past = nullptr;
};

Widgets g_w;
Handlers g_handlers;
std::string g_name;    // the model shown, empty for none
std::string g_skin;    // its listed skin, empty while there is none
ue_wrap::GcPin g_large;
R::SlotId g_largeSlot;
std::string g_largeName;
std::string g_unread;  // the large picture that made no texture

void Vis(void* widget, bool shown) { E::SetWidgetVisibility(widget, shown ? 4 : 1); }   // SelfHitTestInvisible / Collapsed

void* LargeTexture() {
    return g_large.Held() && R::IsLiveAt(g_large.Raw(), g_largeSlot) ? g_large.Raw() : nullptr;
}

void OnClicked(void* widget, void*) {
    if (widget == g_w.wearIt && g_handlers.download)
        g_handlers.download(true);
    else if (widget == g_w.only && g_handlers.download)
        g_handlers.download(false);
    else if (widget == g_w.cancel && g_handlers.cancel)
        g_handlers.cancel();
    else if (widget == g_w.wear && g_handlers.wear && !g_skin.empty())
        g_handlers.wear(g_skin);
}

// Why a download failed, in the player's words; empty when there is nothing to say. UTF-8.
std::string Why(MC::Trouble trouble) {
    switch (trouble) {
    case MC::Trouble::Refused: return l10n::T("GitHub limits downloads for now. Try again later.");
    case MC::Trouble::NotThere: return l10n::T("The site does not have this model any more.");
    case MC::Trouble::NoFolder: return l10n::T("There is no folder for downloaded files.");
    case MC::Trouble::Disk: {
        char line[1024];
        const std::string folder = coop::text::ToUtf8(coop::data_place::DownloadedDir());
        if (l10n::Fmt(line, sizeof(line), l10n::T("The file could not be saved. Folder: %s"), folder.c_str()) < 0)
            return {};
        return line;
    }
    case MC::Trouble::None:
    case MC::Trouble::Net: break;
    }
    return l10n::T("The model could not be downloaded. Try again.");
}

// The faces and lines of a model: its picture's place, its name and numbers.
bool BuildAbout(void* column) {
    g_w.hint = Line(column, 11, NS::Text(), 8.f);
    void* const box = g_w.hint ? NS::Spawn(L"SizeBox", column) : nullptr;
    void* const layers = box ? NS::Spawn(L"Overlay", box) : nullptr;
    void* const face = layers ? NS::Spawn(L"Image", layers) : nullptr;
    void* const shownBox = face ? NS::Spawn(L"SizeBox", layers) : nullptr;
    g_w.picture = shownBox ? NS::Spawn(L"Image", shownBox) : nullptr;
    if (!g_w.picture) return false;
    g_w.figure = box;
    U::SetImageTintRaw(face, NS::RowBg());
    E::SetWidgetVisibility(face, 3);
    E::SetWidgetVisibility(g_w.picture, 1);
    U::SetSizeBoxWidth(box, kPaneInnerW);
    U::SetSizeBoxHeight(box, kShownH);
    U::SetSizeBoxWidth(shownBox, kShownH * kShownAspect);
    U::SetSizeBoxHeight(shownBox, kShownH);
    U::SetContent(shownBox, g_w.picture);
    Layer(layers, face, NS::kFill, NS::kFill, 0.f, 0.f, 0.f, 0.f);
    Layer(layers, shownBox, NS::kCenter, NS::kCenter, 0.f, 0.f, 0.f, 0.f);
    U::SetContent(box, layers);
    NS::AddVFill(column, box, 0.f, NS::kCenter, NS::kTop);

    g_w.name = Line(column, 17, NS::Value(), 4.f);
    g_w.stats = g_w.name ? Line(column, 11, NS::Dim(), 2.f) : nullptr;
    g_w.adult = g_w.stats ? Line(column, 11, NS::Amber(), 2.f) : nullptr;
    g_w.note = g_w.adult ? Line(column, 11, NS::Text(), 4.f) : nullptr;
    g_w.state = g_w.note ? Line(column, 11, NS::Text(), 4.f) : nullptr;
    return g_w.state != nullptr;
}

void* OneButton(void* row, void* donor, const char* label, int32_t fontPx, float widthPx, float heightPx) {
    return row ? NS::BuildSizedButton(row, donor, Wide(label).c_str(), fontPx, widthPx, heightPx) : nullptr;
}

bool BuildActions(void* column, void* soundDonor) {
    g_w.offer = BuildBox(column, L"VerticalBox", 6.f);
    if (!g_w.offer) return false;
    g_w.wearIt = OneButton(BuildBox(g_w.offer, L"HorizontalBox", 0.f), soundDonor, l10n::T("Download and wear"),
                           NS::kPickListBtnPx, kPaneInnerW, kWearH);
    g_w.only = OneButton(BuildBox(g_w.offer, L"HorizontalBox", 4.f), soundDonor, l10n::T("Download only"),
                         NS::kFooterBtnPx, kPaneInnerW * 0.65f, kRowH);
    g_w.cancelRow = BuildBox(column, L"HorizontalBox", 6.f);
    g_w.cancel = OneButton(g_w.cancelRow, soundDonor, l10n::Tc("button", "Cancel"), NS::kFooterBtnPx,
                           kPaneInnerW * 0.5f, kRowH);
    g_w.wearRow = BuildBox(column, L"HorizontalBox", 6.f);
    g_w.wear = OneButton(g_w.wearRow, soundDonor, l10n::Tc("button", "Wear"), NS::kPickListBtnPx, kPaneInnerW, kWearH);
    g_w.wornBox = g_w.wear ? BuildWornBox(column) : nullptr;
    g_w.notes = g_w.wornBox ? Line(column, 11, NS::Text(), 6.f) : nullptr;
    g_w.past = g_w.notes ? Line(column, 11, NS::Amber(), 4.f) : nullptr;
    return g_w.wearIt && g_w.only && g_w.cancel && g_w.past;
}

}  // namespace

bool Build(void* holder, void* soundDonor, const Handlers& handlers) {
    Forget();
    g_handlers = handlers;
    void* const column = BuildPaneColumn(holder);
    if (!column || !BuildAbout(column) || !BuildActions(column, soundDonor)) return false;
    for (void* const button : {g_w.wearIt, g_w.only, g_w.cancel, g_w.wear})
        if (!WC::BindClicked(button, &OnClicked)) return false;
    Show(nullptr, MC::Job{});
    return true;
}

void Forget() {
    for (void* const button : {g_w.wearIt, g_w.only, g_w.cancel, g_w.wear})
        if (button) WC::Unbind(button);
    g_w = {};
    g_handlers = {};
    g_name.clear();
    g_skin.clear();
    LetGo();
}

void Show(const MC::Entry* entry, const MC::Job& job) {
    if (!g_w.hint) return;
    const bool has = entry != nullptr;
    g_name = has ? entry->name : std::string();
    Say(g_w.hint, has ? "" : l10n::T("Choose a model on the left."));
    Vis(g_w.figure, has);
    Say(g_w.name, has ? entry->name.c_str() : "");
    char line[320] = "";
    if (has) {
        char size[32];
        std::snprintf(size, sizeof(size), "%.1f", std::max(0.1, entry->size / (1024.0 * 1024.0)));
        if (l10n::Fmt(line, sizeof(line), l10n::T("Polygons: %1$d. File size: %2$s MB."),
                      static_cast<int>(entry->polys), size) < 0)
            line[0] = '\0';
    }
    Say(g_w.stats, line);
    Say(g_w.adult, has && entry->adult ? l10n::T("18+: the others see your backup skin.") : "");

    const MC::Stage stage = has ? job.stage : MC::Stage::None;
    const bool running = stage == MC::Stage::Downloading || stage == MC::Stage::Converting;
    // A skin deleted or renamed since is not made any more: the model is offered again.
    LB::State held{};
    const bool listed = stage == MC::Stage::Done && !job.outcome.skin.empty() && LB::Find(job.outcome.skin, held);
    const bool ended = stage == MC::Stage::Done && (job.outcome.end == SI::End::Made || job.outcome.end == SI::End::Held);
    const bool made = ended && (listed || job.outcome.pastList);
    const bool idle = has && !running && !made;
    const bool folder = !idle || MC::FolderThere();
    Say(g_w.note, idle && folder && (ended || stage == MC::Stage::None || stage == MC::Stage::Cancelled)
                      ? l10n::T("The model is added to \"My skins\".")
                      : "");

    std::string state;
    bool bad = false;
    if (stage == MC::Stage::Downloading)
        state = l10n::T("Downloading...");
    else if (stage == MC::Stage::Converting)
        state = l10n::T("Converting...");
    else if (idle) {
        bad = true;
        if (!folder) state = l10n::T("There is no folder for downloaded files.");
        else if (stage == MC::Stage::Done && !ended) state = CW::Refused(job.outcome, entry->name);
        else if (stage == MC::Stage::Failed) state = Why(job.trouble);
    }
    E::SetTextBlockColorDispatch(g_w.state, bad ? NS::Bad() : NS::Text());
    Say(g_w.state, state.c_str());
    if (bad && !state.empty()) Say(g_w.stats, "");   // a long reason takes its room, so the buttons stay on the pane

    Vis(g_w.offer, idle);
    NS::SetFooterButtonEnabled(g_w.wearIt, folder);
    NS::SetFooterButtonEnabled(g_w.only, folder);
    Vis(g_w.cancelRow, stage == MC::Stage::Downloading);

    g_skin = made && listed ? job.outcome.skin : std::string();
    const bool worn = !g_skin.empty() && ::_stricmp(coop::local_body::LocalSkinName().c_str(), g_skin.c_str()) == 0;
    Vis(g_w.wearRow, !g_skin.empty() && !worn);
    Vis(g_w.wornBox, worn);

    std::string notes;
    if (made)
        for (const std::string& each : CW::Notes(job.outcome)) notes += (notes.empty() ? "" : "\n") + each;
    Say(g_w.notes, notes.c_str());
    char past[320] = "";
    if (made && !listed &&
        l10n::Fmt(past, sizeof(past), l10n::T("It is not on the list: the folder holds more than %d skins."),
                  static_cast<int>(LB::kMaxListed)) < 0)
        past[0] = '\0';
    Say(g_w.past, past);
    ShowPicture();
}

bool TakeLarge() {
    if (g_name.empty() || LargeSettled(g_name)) return false;
    std::shared_ptr<const std::string> bytes;
    if (MC::PictureOf(g_name, MC::Size::Large, bytes) != MC::Picture::There || !bytes) return false;
    void* const texture =
        U::CreateTextureFromImageBytes(reinterpret_cast<const uint8_t*>(bytes->data()), bytes->size());
    MC::ReleasePicture(g_name, MC::Size::Large);
    LetGo();
    if (!texture || !g_large.Pin(texture)) {
        UE_LOGW("catalog_pane: the large picture of '%s' did not become a texture", g_name.c_str());
        g_unread = g_name;
        return false;
    }
    g_largeSlot = R::SlotOf(texture);
    g_largeName = g_name;
    return true;
}

bool LargeSettled(const std::string& name) { return name == g_unread || (name == g_largeName && LargeTexture()); }

void ShowPicture() {
    if (!g_w.picture) return;
    void* texture = nullptr;
    if (!g_name.empty()) texture = g_name == g_largeName ? LargeTexture() : nullptr;
    if (!texture && !g_name.empty()) texture = catalog_tiles::Texture(g_name);
    if (texture) U::SetImageTexture(g_w.picture, texture);
    E::SetWidgetVisibility(g_w.picture, texture ? 3 : 1);
}

void LetGo() {
    g_large.Release();
    g_largeSlot = {};
    g_largeName.clear();
}

// ---- [dev] the drill's ---------------------------------------------------------------------------------------------

void* PartNow(dev::Part part) {
    switch (part) {
    case dev::Part::DownloadWear:   return g_w.wearIt;
    case dev::Part::DownloadOnly:   return g_w.only;
    case dev::Part::CancelDownload: return g_w.cancel;
    case dev::Part::CatalogWear:    return g_w.wear;
    case dev::Part::CatalogWearRow: return g_w.wearRow;
    case dev::Part::CatalogWorn:    return g_w.wornBox;
    default:                        return nullptr;
    }
}

std::wstring StateNow() { return Said(g_w.state); }

bool LargeShown() { return !g_name.empty() && g_name == g_largeName && LargeTexture(); }

}  // namespace ui::skins_screen::detail::catalog_pane

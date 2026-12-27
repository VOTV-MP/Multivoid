// ui/skins_screen/catalog_page.cpp -- the tab "Model catalog": the search and the adult switch over a line that says how
// the list stands, the tiles (catalog_tiles) beside the chosen model (catalog_pane), and under them who keeps the catalog
// and who sees the player's address. The list is coop/model_catalog's and is filtered here (catalog_filter); pictures are
// asked of it in one wish a moment after the last row was bound. See ui/skins_screen/skins_parts.h.

#include "ui/skins_screen/skins_parts.h"

#include "coop/model_catalog/model_catalog.h"
#include "l10n/l10n.h"
#include "ui/native_screen_rows.h"
#include "ui/native_text_field.h"
#include "ui/open_in_windows.h"
#include "ui/skins_screen/catalog_filter.h"
#include "ui/skins_screen/skins_screen.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"
#include "ue_wrap/engine/world_identity.h"

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <set>

namespace ui::skins_screen::detail::catalog_page {
namespace {

namespace CF    = ui::catalog_filter;
namespace MC    = coop::model_catalog;
namespace SI    = coop::skin_import;
namespace NS    = ui::native_screen;
namespace NSR   = ui::native_screen_rows;
namespace NTF   = ui::native_text_field;
namespace E     = ue_wrap::engine;
namespace U     = ue_wrap::umg;
namespace P     = ue_wrap::profile;
namespace WC    = ue_wrap::widget_click;
namespace tiles = catalog_tiles;
namespace pane  = catalog_pane;

constexpr float kGapPx = 4.f;          // under the head and under the status line
constexpr float kStatusH = 18.f;
constexpr float kFootH = 34.f;         // a line and, when the words run long, a second
constexpr float kMiddleH = kBodyH - kRowH - kStatusH - 2.f * kGapPx - kFootH;
constexpr float kBodyW = kWindowW - 2.f * (NS::kNativeRingPx + kInsetPx);
constexpr float kAdultW = 190.f;       // the switch beside the search field
constexpr int32_t kSearchChars = 64;
constexpr uint64_t kWishDelayMs = 150;
constexpr uint64_t kLargeDelayMs = 300;
constexpr const char* kSiteShown = "wootguy.github.io/pmodels";
constexpr const char* kSiteUrl = "https://wootguy.github.io/pmodels/";

NTF::Field* g_search = nullptr;
void* g_adultButton = nullptr;
void* g_adultImage = nullptr;
void* g_status = nullptr;
void* g_link = nullptr;
void* g_linkText = nullptr;
std::shared_ptr<const MC::List> g_list;
size_t g_found = 0;
bool g_adult = false;          // the switch: off at each start of the game, kept by nothing
std::string g_chosen;          // the model the pane shows
std::set<std::string> g_wears; // asked to be worn, until their jobs end
bool g_open = false;           // the tab is up
// The wish for pictures: due a moment after the last row was bound or a choice was made, and again, with the large one,
// a moment after the choice. The list raises no scroll event, so the last bind is what starts the wait.
uint64_t g_wishAt = 0;
uint64_t g_largeAt = 0;
bool g_largeDue = false;
bool g_news = false;           // a picture may have come
WearFn g_wear = nullptr;

const MC::Entry* Chosen() {
    if (!g_list || g_chosen.empty()) return nullptr;
    const auto it = std::lower_bound(g_list->begin(), g_list->end(), g_chosen,
                                     [](const MC::Entry& e, const std::string& name) { return e.name < name; });
    return it != g_list->end() && it->name == g_chosen ? &*it : nullptr;
}

// A choice the list no longer holds, or an adult one while they are hidden, is dropped.
void DropHiddenChoice() {
    if (!g_list) return;
    const MC::Entry* const e = Chosen();
    if (e && (g_adult || !e->adult)) return;
    g_chosen.clear();
    tiles::Choose(g_chosen);
}

void ShowPane() {
    const MC::Entry* const e = Chosen();
    pane::Show(e, e ? MC::JobOf(e->name) : MC::Job{});
}

// The line under the search, and the sentence over a list with nothing in it.
void ShowStatus() {
    if (!g_status) return;
    const MC::Status now = MC::Now();
    char line[256] = "";
    if (now.refused)
        std::snprintf(line, sizeof(line), "%s", l10n::T("GitHub limits downloads for now. Try again later."));
    else if (!g_list)
        std::snprintf(line, sizeof(line), "%s",
                      now.state == MC::ListState::Failed
                          ? l10n::T("The list could not be loaded. Open the tab again to retry.")
                          : l10n::T("Loading the list..."));
    else if (now.state == MC::ListState::Kept) {
        if (l10n::Fmt(line, sizeof(line), l10n::T("GitHub did not answer. This list is from %s."), now.day.c_str()) < 0)
            line[0] = '\0';
    } else if (l10n::Fmt(line, sizeof(line), l10n::T("Found: %d"), static_cast<int>(g_found)) < 0) {
        line[0] = '\0';
    }
    Say(g_status, line);
    tiles::Note(g_list && g_found == 0 ? l10n::T("Nothing found.") : "");
}

void Refilter(bool toTop) {
    std::vector<uint32_t> shown;
    if (g_list) shown = CF::Indices(*g_list, g_search ? NTF::Text(g_search) : std::string(), g_adult);
    g_found = shown.size();
    tiles::Show(g_list, std::move(shown), toTop);
    ShowStatus();
}

// The catalog's list when it is another than the one shown.
bool TakeList() {
    std::shared_ptr<const MC::List> list = MC::Current();
    if (list == g_list) return false;
    g_list = std::move(list);
    DropHiddenChoice();
    Refilter(false);
    return true;
}

void SendWish() {
    std::vector<std::string> smalls;
    tiles::Wanted(g_chosen, smalls);
    std::string large;
    if (g_largeDue && !g_chosen.empty() && !pane::LargeSettled(g_chosen)) large = g_chosen;
    MC::WantPictures(std::move(smalls), std::move(large));
}

void ArmWish() {
    g_wishAt = ::GetTickCount64() + kWishDelayMs;
    g_news = true;
}

// The chosen model's large picture is wished for a moment after the choice.
void ArmLarge() {
    g_largeDue = false;
    g_largeAt = ::GetTickCount64() + kLargeDelayMs;
}

// The made skin of a job, empty while it has none that is listed.
std::string ListedSkin(const MC::Job& job) {
    const bool made = job.stage == MC::Stage::Done &&
                      (job.outcome.end == SI::End::Made || job.outcome.end == SI::End::Held);
    return made && !job.outcome.pastList ? job.outcome.skin : std::string();
}

// The jobs asked to be worn that have ended: worn while the screen is up, else the skin only lies in My skins.
void TakeWears(bool screenUp) {
    for (auto it = g_wears.begin(); it != g_wears.end();) {
        const MC::Job job = MC::JobOf(*it);
        if (job.stage == MC::Stage::None || job.stage == MC::Stage::Downloading || job.stage == MC::Stage::Converting) {
            ++it;
            continue;
        }
        it = g_wears.erase(it);
        const std::string skin = ListedSkin(job);
        if (screenUp && job.wear && !skin.empty() && g_wear) g_wear(skin);
    }
}

// ---- the page's own events -----------------------------------------------------------------------------------------

void Choose(const std::string& name) {
    if (!g_open) return;
    g_chosen = name;
    ArmLarge();
    ArmWish();
    tiles::Choose(g_chosen);
    ShowPane();
}

void Download(bool wear) {
    if (!g_open || g_chosen.empty()) return;
    if (wear)
        g_wears.insert(g_chosen);
    else
        g_wears.erase(g_chosen);
    MC::Download(g_chosen, wear);
    ShowPane();
}

void Cancel() {
    if (!g_open || g_chosen.empty()) return;
    g_wears.erase(g_chosen);
    MC::Cancel(g_chosen);
    ShowPane();
}

void Wear(const std::string& skin) {
    if (g_open && g_wear) g_wear(skin);
}

void OnSearch(void*) { Refilter(true); }

void OnClicked(void* widget, void*) {
    if (widget == g_link) {
        ui::open_in_windows::Url(kSiteUrl);
        return;
    }
    if (widget != g_adultButton) return;
    g_adult = !g_adult;
    NSR::SetCheck(g_adultImage, g_adult);
    DropHiddenChoice();
    Refilter(true);
    ShowPane();
}

void OnHovered(void* widget, void*) {
    if (widget == g_link) E::SetTextBlockColorDispatch(g_linkText, NS::Hover());
}

void OnUnhovered(void* widget, void*) {
    if (widget == g_link) E::SetTextBlockColorDispatch(g_linkText, NS::Accent());
}

// Game thread, inside the world identity's refresh: the textures are let go and no picture is asked any more.
void OnWorldChange() noexcept {
    tiles::LetGo();
    pane::LetGo();
    MC::Close();
    g_wishAt = g_largeAt = 0;
    g_largeDue = g_news = false;
}

// ---- building ------------------------------------------------------------------------------------------------------

// A box of `height` under the last in `column`, holding a `cls`, which is returned.
void* Band(void* column, const wchar_t* cls, float height, float top) {
    void* const box = BuildBox(column, L"SizeBox", top);
    void* const inner = box ? NS::Spawn(cls, box) : nullptr;
    if (!inner) return nullptr;
    U::SetSizeBoxHeight(box, height);
    U::SetContent(box, inner);
    return inner;
}

bool BuildHead(void* column) {
    void* const head = Band(column, L"HorizontalBox", kRowH, 0.f);
    if (!head) return false;
    g_search = NTF::Create(head, Wide(l10n::T("Search by name")).c_str(), kSearchChars, kBodyW - kAdultW - kBodyGapPx);
    if (!g_search) return false;
    U::SetSizeBoxHeight(NTF::Box(g_search), kRowH);
    NTF::SetOnChange(g_search, &OnSearch, nullptr);

    void* const box = NS::Spawn(L"SizeBox", head);
    void* const frame = box ? NS::AddFramedBox(box, NS::RowBg(), 2.f) : nullptr;
    void* const line = frame ? NS::Spawn(L"HorizontalBox", frame) : nullptr;
    if (!line) return false;
    U::SetSizeBoxWidth(box, kAdultW);
    U::SetContent(box, frame);
    if (void* const slot = NS::AddHFill(head, box, 0.f, NS::kFill, NS::kFill))
        NS::SetSlotPadding(slot, P::off::UHorizontalBoxSlot_Padding, kBodyGapPx, 0.f, 0.f, 0.f);
    if (void* const slot = U::AddChild(frame, line)) {
        U::SetSlotAlign(slot, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kFill, NS::kCenter);
        NS::SetSlotPadding(slot, P::off::UOverlaySlot_Padding, kInsetPx, 0.f, kInsetPx, 0.f);
    }
    g_adultButton = NSR::BuildCheckButton(NSR::Row{nullptr, line}, &g_adultImage);
    void* const word = g_adultButton
                           ? NS::AddText(line, Wide(l10n::T("Show 18+")).c_str(), 12, NS::Text(), NS::kJustLeft, 0.f)
                           : nullptr;
    if (!word) return false;
    NS::SetHSlot(NS::SlotOf(word), 1.f, NS::kLeft, NS::kCenter);
    NSR::SetCheck(g_adultImage, g_adult);

    void* const status = Band(column, L"VerticalBox", kStatusH, kGapPx);
    g_status = status ? Line(status, 11, NS::Dim(), 2.f) : nullptr;
    return g_status && WC::BindClicked(g_adultButton, &OnClicked);
}

// The line under the list and the pane: who keeps the catalog, with the site as a button, and who sees the address.
bool BuildFoot(void* column) {
    void* const foot = Band(column, L"VerticalBox", kFootH, 0.f);
    if (!foot) return false;
    void* const ruleBox = Band(foot, L"Overlay", 1.f, 0.f);
    void* const rule = ruleBox ? Image(ruleBox, NS::Border()) : nullptr;
    if (!rule) return false;
    Layer(ruleBox, rule, NS::kFill, NS::kFill, 0.f, 0.f, 0.f, 0.f);
    void* const line = BuildBox(foot, L"HorizontalBox", 3.f);
    if (!line) return false;

    const std::string said = l10n::T("The catalog is kept by wootguy (%s). Each model has its own author. Files come "
                                     "from GitHub, which sees your IP address.");
    const size_t at = said.find("%s");
    const std::string before = at == std::string::npos ? said : said.substr(0, at);
    const std::string after = at == std::string::npos ? std::string() : said.substr(at + 2);
    void* const first = NS::AddText(line, Wide(before.c_str()).c_str(), 11, NS::Dim(), NS::kJustLeft, 0.f);
    g_link = first ? NS::Spawn(L"Button", line) : nullptr;
    g_linkText = g_link ? Label(g_link, Wide(kSiteShown).c_str(), 11, NS::Accent(), NS::kJustLeft) : nullptr;
    if (!g_linkText || !U::WrapFlat(g_link, g_linkText)) return false;
    NS::AddHFill(line, g_link, 0.f, NS::kLeft, NS::kTop);
    void* const rest = NS::AddText(line, Wide(after.c_str()).c_str(), 11, NS::Dim(), NS::kJustLeft, 0.f);
    if (!rest) return false;
    NS::SetHSlot(NS::SlotOf(first), 0.f, NS::kLeft, NS::kTop);
    NS::SetHSlot(NS::SlotOf(rest), 1.f, NS::kFill, NS::kTop);
    U::SetAutoWrapText(rest, true);
    return WC::BindClicked(g_link, &OnClicked) && WC::BindDelegate(g_link, L"OnHovered", &OnHovered) &&
           WC::BindDelegate(g_link, L"OnUnhovered", &OnUnhovered);
}

bool BuildMiddle(void* column, void* barDonor, void* soundDonor) {
    void* const middle = Band(column, L"HorizontalBox", kMiddleH, kGapPx);
    void* const list = middle ? NS::Spawn(L"VerticalBox", middle) : nullptr;
    void* const side = list ? NS::Spawn(L"SizeBox", middle) : nullptr;
    if (!side) return false;
    NS::AddHFill(middle, list, 1.f, NS::kFill, NS::kFill);
    U::SetSizeBoxWidth(side, kPaneW);
    if (void* const slot = NS::AddHFill(middle, side, 0.f, NS::kFill, NS::kFill))
        NS::SetSlotPadding(slot, P::off::UHorizontalBoxSlot_Padding, kBodyGapPx, 0.f, 0.f, 0.f);
    const tiles::Events events{&Choose, &ArmWish};
    if (!tiles::Build(list, barDonor, soundDonor, kMiddleH, events)) return false;
    const pane::Handlers handlers{&Download, &Cancel, &Wear};
    return pane::Build(side, soundDonor, handlers);
}

}  // namespace

bool Build(void* body, void* barDonor, void* soundDonor, WearFn wear) {
    Forget();
    static const bool listening = ue_wrap::world_identity::AddWorldChangeListener(&OnWorldChange);
    (void)listening;
    g_wear = wear;
    void* const column = NS::Spawn(L"VerticalBox", body);
    if (!column) return false;
    NS::AddHFill(body, column, 1.f, NS::kFill, NS::kFill);
    return BuildHead(column) && BuildMiddle(column, barDonor, soundDonor) && BuildFoot(column);
}

void Forget() {
    Left();
    for (void* const button : {g_adultButton, g_link})
        if (button) WC::Unbind(button);
    NTF::Release(g_search);
    g_search = nullptr;
    g_adultButton = g_adultImage = g_status = g_link = g_linkText = nullptr;
    tiles::Forget();
    pane::Forget();
    g_list.reset();
    g_wears.clear();
    g_wear = nullptr;
}

void Shown() {
    if (!g_status) return;
    g_open = true;
    MC::Open();
    tiles::OnShown();
    g_list = MC::Current();
    DropHiddenChoice();
    Refilter(false);
    tiles::Choose(g_chosen);
    ShowPane();
    if (!g_chosen.empty()) ArmLarge();
    ArmWish();
}

void Left() {
    if (!g_open) return;
    g_open = false;
    NTF::Blur(g_search);
    MC::Close();
    tiles::LetGo();
    pane::LetGo();
    g_wishAt = g_largeAt = 0;
    g_largeDue = g_news = false;
}

void Closed() {
    Left();
    g_wears.clear();
}

void Frame() {
    if (!g_open) return;
    if (g_wishAt || g_largeAt) {
        const uint64_t now = ::GetTickCount64();
        bool wish = false;
        if (g_wishAt && now >= g_wishAt) {
            g_wishAt = 0;
            wish = true;
        }
        if (g_largeAt && now >= g_largeAt) {
            g_largeAt = 0;
            g_largeDue = wish = true;
        }
        if (wish) {
            SendWish();
            g_news = true;   // some may be held already
        }
    }
    if (!g_news) return;
    if (tiles::TakePicture(g_chosen) || pane::TakeLarge())
        pane::ShowPicture();
    else
        g_news = false;
}

void Changed(bool screenUp, bool onTab) {
    TakeWears(screenUp);
    if (!onTab || !g_open) return;
    if (!TakeList()) ShowStatus();
    g_news = true;
    ShowPane();
}

void Refresh() {
    if (g_open) ShowPane();
}

// ---- [dev] the drill's ---------------------------------------------------------------------------------------------

void* PartNow(dev::Part part) {
    switch (part) {
    case dev::Part::CatalogTab: return tabs::Button(Tab::Catalog);
    case dev::Part::ShowAdult:  return g_adultButton;
    default:                    return pane::PartNow(part);
    }
}

}  // namespace ui::skins_screen::detail::catalog_page

// [dev] What the drill reads of the tab (ui/skins_screen/skins_screen.h).
namespace ui::skins_screen::dev {

namespace page = ui::skins_screen::detail::catalog_page;

bool CatalogUp() { return page::g_open; }
void TypeSearch(const std::string& utf8) {
    if (page::g_search) ui::native_text_field::SetText(page::g_search, utf8);
}
std::vector<std::string> CatalogShown() { return detail::catalog_tiles::Names(); }
std::string CatalogChosen() { return page::g_chosen; }
std::wstring CatalogStatus() { return detail::Said(page::g_status); }
std::wstring CatalogState() { return detail::catalog_pane::StateNow(); }
void* CatalogTile(const std::string& name) { return detail::catalog_tiles::Reveal(name); }
bool CatalogDrawn(const std::string& name, std::wstring& text, bool& pictured) {
    return detail::catalog_tiles::Drawn(name, text, pictured);
}
int CatalogPending() { return detail::catalog_tiles::Pending(); }
bool CatalogLargeShown() { return detail::catalog_pane::LargeShown(); }

}  // namespace ui::skins_screen::dev

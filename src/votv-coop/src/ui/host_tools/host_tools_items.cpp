// ui/host_tools/host_tools_items.cpp -- see ui/host_tools/host_tools_items.h. The left pane is
// ui/host_tools/host_tools_item_list; this file is the tab and the picked item's pane.

#include "ui/host_tools/host_tools_items.h"

#include "coop/cheats/cheat_request.h"
#include "coop/cheats/item_catalog.h"
#include "coop/dev/dev_gate.h"
#include "coop/net/protocol.h"
#include "coop/permissions/grants_core.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster_ledger.h"
#include "coop/session/local_grants.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ui/host_tools/host_tools_item_list.h"
#include "ui/host_tools/host_tools_rows.h"
#include "ui/host_tools/host_tools_tab.h"
#include "ui/host_tools/spawn_menu_tools.h"
#include "ui/native_screen.h"
#include "ui/native_text_field.h"
#include "ui/native_window_frame.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"
#include "ue_wrap/hotbar/icons.h"

#define NOMINMAX
#include <windows.h>   // GetTickCount64

#include <cstdint>

namespace ui::host_tools {
namespace {

namespace CH  = coop::cheats;
namespace E   = ue_wrap::engine;
namespace G   = coop::permissions::grants;
namespace LG  = coop::session::local_grants;
namespace NS  = ui::native_screen;
namespace P   = ue_wrap::profile;
namespace RK  = ui::host_tools::row_kit;
namespace RL  = coop::roster_ledger;
namespace SMT = ui::host_tools::spawn_menu_tools;
namespace TF  = ui::native_text_field;
namespace U   = ue_wrap::umg;
namespace WC  = ue_wrap::widget_click;
namespace WF  = ui::native_window_frame;

constexpr float kBoxH = 30.f, kCountW = 80.f, kPictureSidePx = 160.f, kPanePadPx = 14.f;
constexpr int32_t kNamePx = 28;
constexpr int kCountMax = 4;   // the Count box's length
// The host's own act may spawn this many at once (coop/cheats/cheat_run's bound); a request is held to kCheatMaxCount.
constexpr int kHostMaxCount = 50;
constexpr uint64_t kReadEveryMs = 250, kPictureEveryMs = 500;
constexpr uint8_t kCollapsed = 1, kHitTestInvisible = 3;

std::wstring Wide(const std::string& s) { return coop::text::FromUtf8Lossy(s.data(), s.size()); }

class Items final : public Tab {
public:
    const char* Name() const override { return L10N_MARK("Items"); }
    bool Offered() const override { return coop::dev_gate::Allowed() || LG::Has(G::Projected::Cheats); }
    bool TwoPane() const override { return true; }
    bool Build(const TabParts& parts) override;
    void Show() override;
    void Hide() override;
    void Tick() override;
    void Forget() override;

    bool Built() const { return built_; }
    void Picked(bool doubled);
    void ShowTarget();
    void StepTarget();
    void PlayerGone(uint16_t playerNo);
    void Spawn(int target);
    int TargetSlot() const;
    void Pane();
    void ReadAct();
    void ReadMenu();
    void ReadPicture();

    void CatalogListed() { if (built_) list_.Load(); }

    // ---- what the drill reads
    bool Listed() const { return built_ && list_.Listed(); }
    int ShownCount() { return built_ ? list_.Count() : 0; }
    std::string NameAt(int rank) const { return list_.NameAt(rank); }
    ui::native_row_list::List* BuiltList() { return built_ ? &list_.Rows() : nullptr; }
    std::string Selected() const { return list_.Picked(); }
    void* SearchBox() const { return list_.DevSearchBox(); }
    bool SearchFocused() const { return built_ && list_.DevSearchFocused(); }
    TF::Field* count_ = nullptr;
    void* spawnButton_ = nullptr;
    void* picture_ = nullptr;
    bool pictureShown_ = false;
    void* targetButton_ = nullptr;
    RK::Check menuCheck_;
    int menuPainted_ = -1;       // what the Sandbox square shows, -1 while the row is not offered

private:
    bool BuildDetail(void* column, void* buttonDonor);

    ItemList list_;
    RK::Row countRow_, targetRow_, menuRow_;
    void* title_ = nullptr;
    void* pick_ = nullptr;
    void* pictureBox_ = nullptr;
    void (*statusNote_)(const std::string&) = nullptr;   // the window's status line
    std::string menuTitle_;
    uint16_t targetNo_ = 0;      // the chosen player's number, never reused in a session; 0 is in front
    int spawnEnabled_ = -1;      // -1 never written
    bool built_ = false;
    uint64_t readAt_ = 0;
    uint64_t pictureAt_ = 0;
};

Items g_items;

void OnPicked(bool doubled) { g_items.Picked(doubled); }
void OnCountBoxChanged(void*) { g_items.ReadAct(); }
void OnTarget(void*, void*) { g_items.StepTarget(); }
void OnSpawn(void*, void*) { g_items.Spawn(g_items.TargetSlot()); }

void OnMenuCheck(void*, void*) {
    const SMT::Panel menu = SMT::Read();
    if (menu.offered) SMT::SetSwitch(!menu.on);
}

void OnListed() { g_items.CatalogListed(); }

void OnSlotReplaced(int, const RL::Row& outgoing, const RL::Row&) {
    if (!g_items.Built()) return;
    g_items.PlayerGone(outgoing.playerNo);
    g_items.ShowTarget();
}

void OnNick(int, const std::wstring&) {
    if (g_items.Built()) g_items.ShowTarget();
}

// ---- the right pane -----------------------------------------------------------------------------------------------------

int Items::TargetSlot() const {
    const int local = coop::players::Registry::Get().LocalPeerId();
    for (int s = 0; targetNo_ != 0 && s < RL::kMaxSlots; ++s)
        if (s != local && RL::Get(s).playerNo == targetNo_) return s;
    return coop::net::kCheatInFront;
}

void Items::ShowTarget() {
    const int slot = TargetSlot();
    if (slot == coop::net::kCheatInFront) targetNo_ = 0;   // the chosen player left
    RK::SetButtonLabel(targetButton_, slot == coop::net::kCheatInFront ? std::string(l10n::T("In front of me"))
                                                                       : coop::text::ToUtf8(RL::DisplayName(slot)));
}

void Items::PlayerGone(uint16_t playerNo) {
    if (playerNo != 0 && playerNo == targetNo_) targetNo_ = 0;
}

// "In front of me", then every other player by slot, then round again.
void Items::StepTarget() {
    const int local = coop::players::Registry::Get().LocalPeerId();
    const int current = TargetSlot();
    targetNo_ = 0;
    for (int s = current == coop::net::kCheatInFront ? 0 : current + 1; s < RL::kMaxSlots; ++s) {
        if (s == local || !RL::Occupied(s)) continue;
        targetNo_ = RL::Get(s).playerNo;
        break;
    }
    ShowTarget();
}

void Items::Spawn(int target) {
    const int count = TF::Number(count_);
    if (list_.Picked().empty() || !CH::CanAsk(count)) return;
    CH::SpawnItem(list_.Picked(), count, target);
}

void Items::Picked(bool doubled) {
    Pane();
    ReadAct();
    if (doubled) Spawn(TargetSlot());   // as [Spawn] does: where "Spawn at" says
}

void Items::Pane() {
    const bool picked = !list_.Picked().empty();
    RK::SetShown(title_, picked);
    RK::SetShown(pictureBox_, picked);
    RK::SetShown(pick_, !picked);
    if (!picked) return;
    RK::SetText(title_, list_.Picked());
    pictureShown_ = false;
    E::SetWidgetVisibility(picture_, kCollapsed);
    pictureAt_ = 0;
    ReadPicture();
}

// The game publishes its icon textures after its names, with no signal: asked again until the picked row's is there.
void Items::ReadPicture() {
    if (pictureShown_ || list_.Picked().empty()) return;
    const uint64_t now = ::GetTickCount64();
    if (pictureAt_ != 0 && now - pictureAt_ < kPictureEveryMs) return;
    pictureAt_ = now;
    void* const texture = ue_wrap::hotbar::IconTexture(Wide(list_.Picked()));
    if (!texture || !U::SetImageTexture(picture_, texture)) return;
    E::SetWidgetVisibility(picture_, kHitTestInvisible);
    pictureShown_ = true;
}

// A client's mirror of the host's bucket refills with time, so whether a request may go is asked, not told.
void Items::ReadAct() {
    const bool canAsk = CH::CanAsk(TF::Number(count_));
    const int enabled = canAsk && !list_.Picked().empty() ? 1 : 0;
    if (enabled != spawnEnabled_) {
        spawnEnabled_ = enabled;
        U::SetWidgetEnabled(spawnButton_, enabled != 0);
    }
    statusNote_(canAsk ? std::string()
                       : std::string(l10n::T("Not available right now: the host is not ready for another request")));
}

// The mode the running world was read in and the game's name of the key have no signal; spawn_menu_tools reads them on the
// game thread at most twice a second, when asked.
void Items::ReadMenu() {
    const SMT::Panel menu = SMT::Read();
    RK::SetShown(menuRow_.box, menu.offered);
    menuPainted_ = -1;
    if (!menu.offered) return;
    char title[128];
    if (l10n::Fmt(title, sizeof(title), l10n::T("Sandbox menu on %s in this mode"), menu.key[0] ? menu.key : "?") >= 0 &&
        menuTitle_ != title) {
        menuTitle_ = title;
        RK::SetText(menuRow_.title, menuTitle_);
    }
    RK::PaintCheck(menuCheck_, menu.on);
    menuPainted_ = menu.on ? 1 : 0;
}

// ---- the tab -------------------------------------------------------------------------------------------------------------

bool Items::BuildDetail(void* column, void* buttonDonor) {
    title_ = NS::AddText(column, L"", kNamePx, NS::Text(), NS::kJustLeft, 0.f);
    pick_ = NS::AddText(column, Wide(l10n::T("Pick an item from the list; a double-click spawns it.")).c_str(),
                        WF::kBodyPx, NS::Dim(), NS::kJustLeft, 0.f);
    pictureBox_ = NS::Spawn(L"SizeBox", column);
    void* const frame = pictureBox_ ? NS::Spawn(L"Overlay", pictureBox_) : nullptr;
    if (!title_ || !pick_ || !frame) return false;
    WF::Face(title_);
    WF::Face(pick_);
    U::SetAutoWrapText(pick_, true);
    NS::SetSlotPadding(NS::SlotOf(title_), P::off::UVerticalBoxSlot_Padding, kPanePadPx, 10.f, kPanePadPx, 4.f);
    NS::SetSlotPadding(NS::SlotOf(pick_), P::off::UVerticalBoxSlot_Padding, kPanePadPx, 10.f, kPanePadPx, 4.f);
    U::SetSizeBoxWidth(pictureBox_, kPictureSidePx);
    U::SetSizeBoxHeight(pictureBox_, kPictureSidePx);
    U::SetContent(pictureBox_, frame);
    NS::AddVFill(column, pictureBox_, 0.f, NS::kLeft, NS::kTop);
    NS::SetSlotPadding(NS::SlotOf(pictureBox_), P::off::UVerticalBoxSlot_Padding, kPanePadPx, 0.f, 0.f, 8.f);
    if (!WF::FillImage(frame, nullptr, NS::Border())) return false;
    void* const black = WF::FillImage(frame, nullptr, NS::Black());
    picture_ = black ? NS::Spawn(L"Image", frame) : nullptr;
    if (!picture_) return false;
    NS::SetSlotPadding(NS::SlotOf(black), P::off::UOverlaySlot_Padding, 2.f, 2.f, 2.f, 2.f);
    U::AddChild(frame, picture_);
    WF::CenterSlot(picture_, NS::kFill, NS::kFill);
    NS::SetSlotPadding(NS::SlotOf(picture_), P::off::UOverlaySlot_Padding, 4.f, 4.f, 4.f, 4.f);

    const int maxCount = coop::dev_gate::Allowed() ? kHostMaxCount : coop::net::kCheatMaxCount;
    char bounds[64];
    if (!RK::Add(column, l10n::T("Count"), std::string(), countRow_) ||
        !RK::Add(column, l10n::T("Spawn at"), std::string(), targetRow_) ||
        l10n::Fmt(bounds, sizeof(bounds), l10n::T("1 to %d"), maxCount) < 0)
        return false;
    RK::SetText(countRow_.note, bounds);
    count_ = TF::Create(countRow_.controls, L"", kCountMax, kCountW);
    if (!count_) return false;
    TF::SetDigits(count_, 1, maxCount);
    TF::SetText(count_, "1");
    TF::SetOnChange(count_, &OnCountBoxChanged, nullptr);
    U::SetSizeBoxHeight(TF::Box(count_), kBoxH);
    targetButton_ = RK::AddButton(targetRow_.controls, buttonDonor, l10n::T("In front of me"));

    void* const line = NS::Spawn(L"HorizontalBox", column);
    spawnButton_ = line ? RK::AddButton(line, buttonDonor, l10n::T("Spawn")) : nullptr;
    if (!targetButton_ || !spawnButton_) return false;
    NS::AddVFill(column, line, 0.f, NS::kFill, NS::kTop);
    NS::SetSlotPadding(NS::SlotOf(line), P::off::UVerticalBoxSlot_Padding, kPanePadPx, 12.f, 0.f, 12.f);

    if (!RK::Add(column, std::string(),
                 l10n::T("The game opens this menu only in Sandbox. With this on, holding its key opens it here too; it goes "
                         "off again when you join or leave a game."),
                 menuRow_) ||
        !RK::AddCheck(menuRow_.controls, menuCheck_))
        return false;
    RK::SetShown(menuRow_.box, false);
    return WC::BindClicked(targetButton_, &OnTarget) && WC::BindClicked(spawnButton_, &OnSpawn) &&
           WC::BindClicked(menuCheck_.button, &OnMenuCheck);
}

bool Items::Build(const TabParts& parts) {
    statusNote_ = parts.statusNote;
    if (!list_.Build(parts.head, parts.list, parts.barDonor, &OnPicked) || !BuildDetail(parts.detail, parts.buttonDonor))
        return false;
    built_ = true;
    return true;
}

void Items::Show() {
    CH::item_catalog::RequestRefresh();   // the list is read, and watched, only from an ask
    list_.Load();
    list_.Shown();
    Pane();
    ShowTarget();
    ReadMenu();
    ReadAct();
    readAt_ = ::GetTickCount64();
}

void Items::Hide() {
    list_.Blur();
    TF::Blur(count_);
}

void Items::Tick() {
    ReadPicture();
    const uint64_t now = ::GetTickCount64();
    if (now - readAt_ < kReadEveryMs) return;
    readAt_ = now;
    ReadAct();
    ReadMenu();
}

void Items::Forget() {
    for (void* button : {targetButton_, spawnButton_, menuCheck_.button})
        if (button) WC::Unbind(button);
    TF::Release(count_);
    list_.Forget();
    count_ = nullptr;
    targetButton_ = spawnButton_ = title_ = pick_ = pictureBox_ = picture_ = nullptr;
    countRow_ = targetRow_ = menuRow_ = RK::Row{};
    menuCheck_ = RK::Check{};
    menuTitle_.clear();
    targetNo_ = 0;
    spawnEnabled_ = -1;
    menuPainted_ = -1;
    pictureShown_ = false;
    built_ = false;
    readAt_ = pictureAt_ = 0;
}

}  // namespace

Tab& ItemsTab() { return g_items; }

namespace items {

void Install() {
    static bool installed = false;
    if (installed) return;
    installed = true;
    CH::item_catalog::listed.Add(&OnListed);
    RL::SubscribeSlotReplaced(&OnSlotReplaced);
    RL::SubscribeNick(&OnNick);
}

bool DevListed() { return g_items.Listed(); }
int DevCount() { return g_items.ShownCount(); }
std::string DevNameAt(int rank) { return g_items.NameAt(rank); }

int DevRankOf(const std::string& name) {
    for (int i = 0; i < DevCount(); ++i)
        if (g_items.NameAt(i) == name) return i;
    return -1;
}

ui::native_row_list::List* DevList() { return g_items.BuiltList(); }
void* DevSearchBox() { return g_items.SearchBox(); }
void* DevCountBox() { return TF::Box(g_items.count_); }
int DevCountValue() { return TF::Number(g_items.count_); }
std::string DevCountText() { return TF::Text(g_items.count_); }
void* DevSpawnButton() { return g_items.spawnButton_; }
std::string DevSelected() { return g_items.Selected(); }
void* DevPicture() { return g_items.picture_; }
bool DevPictureShown() { return g_items.pictureShown_; }
bool DevSearchFocused() { return g_items.SearchFocused(); }
bool DevCountFocused() { return g_items.Built() && TF::Focused(g_items.count_); }
void* DevTargetButton() { return g_items.targetButton_; }
int DevTargetSlot() { return g_items.TargetSlot(); }
void* DevMenuCheck() { return g_items.menuCheck_.button; }
int DevMenuPainted() { return g_items.menuPainted_; }

}  // namespace items
}  // namespace ui::host_tools

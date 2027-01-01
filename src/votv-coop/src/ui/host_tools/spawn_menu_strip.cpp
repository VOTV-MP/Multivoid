// ui/host_tools/spawn_menu_strip.cpp -- see ui/host_tools/spawn_menu_strip.h.

#include "ui/host_tools/spawn_menu_strip.h"

#include "coop/cheats/cheat_request.h"
#include "coop/cheats/menu_click.h"
#include "coop/cheats/world_cheats.h"
#include "coop/dev/dev_gate.h"
#include "coop/net/protocol.h"
#include "coop/notice/hint_feed.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster_ledger.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/class_ready.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/size_box_limits.h"
#include "ue_wrap/engine/spawn_menu.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_state.h"
#include "ue_wrap/engine/widget_click.h"
#include "ue_wrap/engine/widget_values.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/facts/function_row.h"
#include "ui/native_screen.h"

#include <cstdio>
#include <iterator>
#include <string>

namespace ui::host_tools::spawn_menu_strip {
namespace {

namespace CH = coop::cheats;
namespace E  = ue_wrap::engine;
namespace GT = ue_wrap::game_thread;
namespace MC = coop::cheats::menu_click;
namespace NS = ui::native_screen;
namespace P  = ue_wrap::profile;
namespace R  = ue_wrap::reflection;
namespace RL = coop::roster_ledger;
namespace SM = ue_wrap::spawn_menu;
namespace U  = ue_wrap::umg;
namespace WC = ue_wrap::widget_click;
namespace sg = ue_wrap::script_gate;

// The key's press (the game opens the menu inside it) and the verb the menu's click reaches.
UE_FACT_FN(kRowMenuPress, "spawn_menu_strip", L"mainPlayer_C", L"InpActEvt_spawnmenu_K2Node_InputActionEvent_2", Declared);
UE_FACT_FN(kRowSpawnVerb, "spawn_menu_strip", L"mainGamemode_C", L"spawnPropThroughGamemode", Declared);
constexpr int kTagSpawn = 0x534D5354;  // 'SMST'
constexpr const char* kHold = "the spawn menu's strip";

constexpr int kCounts[] = {1, 5, 10, 25, 50};
constexpr int kFontPx = 15;                  // the tabs' label size
constexpr int kLabelPx = 16;                 // "Show spoilers"
constexpr float kButtonH = 28.f;
constexpr float kCountW = 64.f, kTargetW = 220.f;   // the least widths: a longer label (a player's name) widens its button
constexpr float kGapPx = 12.f;               // between the check box and the strip

size_t g_countAt = 0;                        // into kCounts
uint16_t g_targetNo = 0;                     // the chosen player's number, never reused in a session; 0 = in front
int g_lastAsked = -1;                        // [dev] the target of the last request the strip made
ue_wrap::CachedObjRef g_menu, g_row, g_countButton, g_targetButton;
int Chosen() { return kCounts[g_countAt]; }
bool g_watching = false;                     // the pre stands and the gate is held: while a strip does
void* g_pressFn = nullptr;

// The slot the player numbered `playerNo` holds now, or kCheatInFront when no other player has that number. A slot is
// given to the next joiner, so the choice is kept by number and the slot is looked up when it is used.
int SlotHolding(uint16_t playerNo) {
    if (playerNo != 0)
        for (int s = 1; s < RL::kMaxSlots; ++s)
            if (RL::Get(s).playerNo == playerNo) return s;
    return coop::net::kCheatInFront;
}

void SetButtonText(void* button, const std::wstring& text) {
    if (void* const label = button ? U::ChildAt(button, 0) : nullptr) E::SetWidgetText(label, text.c_str());
}

std::wstring Wide(const char* utf8) { return coop::text::FromUtf8Lossy(utf8); }

void ShowCount() { SetButtonText(g_countButton.Get(), std::to_wstring(Chosen())); }

std::wstring InFront() { return Wide(l10n::T("In front of me")); }

void ShowTarget() {
    const int slot = SlotHolding(g_targetNo);
    if (slot == coop::net::kCheatInFront) g_targetNo = 0;
    SetButtonText(g_targetButton.Get(),
                  slot == coop::net::kCheatInFront ? InFront() : RL::DisplayName(slot));
}

// The chosen player left, or their slot went to another: the choice is "in front of me" again.
void OnSlotReplaced(int, const RL::Row& outgoing, const RL::Row&) {
    if (g_targetNo == 0 || outgoing.playerNo != g_targetNo) return;
    g_targetNo = 0;
    ShowTarget();
}

void OnCountClicked(void*, void*) {
    g_countAt = (g_countAt + 1) % std::size(kCounts);
    ShowCount();
}

// "In front of me", then every other player by slot, then round again.
void OnTargetClicked(void*, void*) {
    const int current = SlotHolding(g_targetNo);
    g_targetNo = 0;
    for (int s = current == coop::net::kCheatInFront ? 1 : current + 1; s < RL::kMaxSlots; ++s)
        if (RL::Occupied(s)) {
            g_targetNo = RL::Get(s).playerNo;
            break;
        }
    ShowTarget();
}

// A spawn the strip asked for did not come off: one line to the host, who otherwise sees only a click do nothing.
// `who` is the chosen player's name, empty for "in front of me".
void SayFailure(coop::net::CheatReason reason, const std::string& who) {
    if (reason == coop::net::CheatReason::Ok) return;
    char line[192];
    const char* text = l10n::T("Could not spawn that item.");
    // The host's own spawn is refused for nothing but the game's mode (coop/cheats/cheat_run).
    if (reason == coop::net::CheatReason::Refused) return CH::SayModeRefused();
    if (reason == coop::net::CheatReason::NotReady) {
        text = l10n::T("The game is not ready for that yet. Try again in a moment.");
    } else if (reason == coop::net::CheatReason::NoTarget && !who.empty()) {
        l10n::Fmt(line, sizeof(line), l10n::T("%s is still loading."), who.c_str());
        text = line;
    }
    coop::hint_feed::Say(text, coop::hint_feed::Kind::Refusal);
}

// The host's pre on the menu's spawn: one prop in front of the player is the game's own; anything else is asked.
sg::Verdict OnSpawnPre(const sg::Call& call) {
    if (!MC::FromMenu(call) || !coop::cheats::world_cheats::On() || !coop::dev_gate::Allowed() ||
        call.callerObject != g_menu.Get())
        return sg::Verdict::Run;
    const int slot = SlotHolding(g_targetNo);   // a player who left is "in front of me": OnSlotReplaced
    if (Chosen() == 1 && slot == coop::net::kCheatInFront) return sg::Verdict::Run;
    R::FName row{};
    if (!MC::Row(call, row)) return sg::Verdict::Run;
    if (MC::VehicleOf(call, row) != MC::Vehicle::None) {
        coop::hint_feed::Say(l10n::T("This one spawns one at a time, in front of you."), coop::hint_feed::Kind::Refusal);
        return sg::Verdict::Run;
    }
    std::string who;
    if (slot != coop::net::kCheatInFront) who = coop::text::ToUtf8(RL::DisplayName(slot));
    g_lastAsked = slot;
    CH::SpawnItem(MC::RowName(row), Chosen(), slot,
                  [who](coop::net::CheatReason reason) { SayFailure(reason, who); });
    return sg::Verdict::Cancel;
}

void Watch() {
    if (g_watching) return;
    sg::Acquire(kHold);
    g_watching = true;
    if (!sg::WatchName(kRowSpawnVerb, kTagSpawn, &OnSpawnPre, nullptr))
        UE_LOGE("spawn_menu_strip: the watch on the menu's spawn was refused -- the count and the player are not used");
}

// The strip goes with its widget: the watch, the gate and the click bindings are given back.
void Drop() {
    if (g_watching) {
        sg::UnwatchName(kRowSpawnVerb, kTagSpawn, &OnSpawnPre, nullptr);
        sg::Release(kHold);
        g_watching = false;
    }
    if (void* const b = g_countButton.Raw()) WC::UnbindClicked(b);
    if (void* const b = g_targetButton.Raw()) WC::UnbindClicked(b);
    g_menu.Reset();
    g_row.Reset();
    g_countButton.Reset();
    g_targetButton.Reset();
}

// The strip leaves a menu that stays.
void TakeOut() {
    void* const row = g_row.Get();
    if (void* const parent = row ? U::WidgetParent(row) : nullptr) U::RemoveChild(parent, row);
    Drop();
}

// net.cheats went off: a Sandbox game's menu is the game's own and stays.
void OnCheatsChanged(bool on) {
    if (!on) TakeOut();
}

// A new world starts from the defaults.
void OnWorldChange() noexcept {
    Drop();
    g_countAt = 0;
    g_targetNo = 0;
}

void* MemberOf(void* widget, const wchar_t* name) { return NS::DonorField(widget, name); }

// A label in the white of "Show spoilers", at its size and at its inset from the row's top, so the two share a baseline.
bool Label(void* row, const char* text, float left) {
    void* const t = NS::AddText(row, Wide(text).c_str(), kLabelPx, NS::Text(), NS::kJustLeft, 0.f);
    if (!t) return false;
    NS::SetSlotPadding(NS::SlotOf(t), P::off::UHorizontalBoxSlot_Padding, left, 4.f, 8.f, 0.f);
    return true;
}

// A dark button with orange text, the look of the game's tabs, cloned from one. It takes no keyboard focus.
void* Button(void* row, void* tabButton, const std::wstring& text, float minWidth) {
    void* box = nullptr;
    void* const b = NS::BuildSizedButton(row, tabButton, text.c_str(), kFontPx, 0.f, kButtonH, &box);
    if (!b) return nullptr;
    if (!U::SetSizeBoxMinWidth(box, minWidth))
        UE_LOGW("spawn_menu_strip: a button's least width did not set -- it is only as wide as its label");
    int32_t off = -1;
    uint8_t mask = 0;
    if (R::FindBoolProperty(R::ClassOf(b), L"IsFocusable", off, mask) && off >= 0)
        *(static_cast<uint8_t*>(b) + off) &= static_cast<uint8_t>(~mask);   // before Slate builds the button
    return b;
}

// The strip on the canvas that holds "Show spoilers", just right of it.
bool Build(void* menu) {
    void* const box = MemberOf(menu, L"CheckBox_spoiler");
    void* const slotOfBox = box ? NS::SlotOf(box) : nullptr;
    void* const canvas = NS::ReadPtr(slotOfBox, static_cast<int32_t>(P::off::UPanelSlot_Parent));
    void* const tabs = MemberOf(menu, L"hb_tabs");
    void* const tab = tabs ? U::ChildAt(tabs, 0) : nullptr;
    void* const tabButton = tab ? MemberOf(tab, L"Button_button") : nullptr;
    if (!canvas || !R::NameEquals(R::NameOf(R::ClassOf(canvas)), L"CanvasPanel") || !tabButton) return false;
    void* const row = NS::Spawn(L"HorizontalBox", canvas);
    if (!row || !Label(row, l10n::T("Count"), 0.f)) return false;
    void* const count = Button(row, tabButton, std::to_wstring(Chosen()), kCountW);
    if (!count || !Label(row, l10n::T("Spawn at"), 16.f)) return false;
    void* const target = Button(row, tabButton, InFront(), kTargetW);
    if (!target || !WC::BindClicked(count, &OnCountClicked) || !WC::BindClicked(target, &OnTargetClicked)) return false;
    void* const slot = U::AddChild(canvas, row);
    const float anchors[4] = {1.f, 0.f, 1.f, 0.f};     // the canvas's right edge
    const float place[4] = {kGapPx, 0.f, 0.f, 32.f};
    const bool autoSize = true;
    if (!slot || !U::CallOneValue(slot, L"CanvasPanelSlot", L"SetAnchors", anchors, sizeof(anchors)) ||
        !U::CallOneValue(slot, L"CanvasPanelSlot", L"SetOffsets", place, sizeof(place)) ||
        !U::CallOneValue(slot, L"CanvasPanelSlot", L"SetAutoSize", &autoSize, sizeof(autoSize))) {
        if (slot) U::RemoveChild(canvas, row);
        return false;
    }
    g_menu.Set(menu);
    g_row.Set(row);
    g_countButton.Set(count);
    g_targetButton.Set(target);
    Watch();
    UE_LOGI("spawn_menu_strip: Count and Spawn at are in the spawn menu");
    return true;
}

// The key's press ran to its end, so a menu the game opens itself is up by now.
void OnPressSeen(void* self, void*, void*) {
    GT::Post([self] {
        if (self == coop::players::Registry::Get().Local() && SM::Visible()) OnMenuShown();
    });
}

bool OnPlayerClass(void*, void* const* classes) {
    const ue_wrap::facts::Resolved press = ue_wrap::facts::ResolveOn(kRowMenuPress, classes[0]);
    if (!press || !GT::RegisterPostObserver(press, &OnPressSeen)) return false;
    g_pressFn = press.Fn();
    return true;
}

void OnPlayerClassGone(void*) {
    if (g_pressFn) GT::UnregisterObservers(g_pressFn, &OnPressSeen);
    g_pressFn = nullptr;
}

}  // namespace

void Install() {
    coop::cheats::world_cheats::AddChangeListener(&OnCheatsChanged);
    GT::Post([] {
        static bool sInstalled = false;
        if (sInstalled) return;
        sInstalled = true;
        ue_wrap::world_identity::AddWorldChangeListener(&OnWorldChange);
        RL::SubscribeSlotReplaced(&OnSlotReplaced);
        static const wchar_t* const kNames[] = {L"mainPlayer_C"};
        if (!ue_wrap::class_ready::Watch(kNames, 1, &OnPlayerClass, &OnPlayerClassGone, nullptr))
            UE_LOGE("spawn_menu_strip: the wait for mainPlayer_C was refused -- a menu the game opens has no strip");
    });
}

void OnMenuShown() {
    // A guest's menu gets none, and with net.cheats off nobody's does.
    if (!coop::cheats::world_cheats::On() || !coop::dev_gate::Allowed()) return;
    void* const menu = SM::Widget();
    if (!menu) return;
    if (g_menu.Get() == menu) {
        ShowTarget();   // a player may have been renamed since it was last up
        return;
    }
    Drop();
    static bool sSaid = false;
    if (!Build(menu) && !sSaid) {
        sSaid = true;
        UE_LOGW("spawn_menu_strip: the spawn menu did not take the strip (said once)");
    }
}

void OnLanguageChanged() { TakeOut(); }   // the next one is built in the words of its day

void ResetChoices() {
    g_countAt = 0;
    g_targetNo = 0;
    ShowCount();
    ShowTarget();
}

void* CountButton() { return g_countButton.Get(); }
void* TargetButton() { return g_targetButton.Get(); }
int Count() { return Chosen(); }
int Target() { return SlotHolding(g_targetNo); }
int LastAsked() { return g_lastAsked; }
std::wstring InFrontText() { return InFront(); }

}  // namespace ui::host_tools::spawn_menu_strip

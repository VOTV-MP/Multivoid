// coop/dev/spawn_menu_drill_acts.cpp -- the spawn menu drill's instruments: see coop/dev/spawn_menu_drill_detail.h.

#include "coop/dev/spawn_menu_drill_detail.h"

#include "coop/cheats/cheat_run.h"
#include "coop/cheats/menu_click.h"
#include "coop/commands/command_sync.h"
#include "coop/dev/drill_chat.h"
#include "coop/dev/drill_cursor.h"
#include "coop/dev/game_window.h"
#include "coop/input/game_key_use.h"
#include "coop/net/session_serial.h"
#include "coop/permissions/grants_core.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster_ledger.h"
#include "coop/session/local_grants.h"
#include "coop/text/utf8_codec.h"
#include "harness/screenshot.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/spawn_menu.h"
#include "ue_wrap/facts/function_row.h"
#include "ui/host_tools/spawn_menu_tools.h"
#include "ui/native_pointer.h"

#include <windows.h>

#include <cwchar>
#include <vector>

namespace coop::dev::spawn_menu_drill::detail {

State g;

namespace {

namespace CH    = coop::cheats;
namespace DC    = coop::dev::drill_chat;
namespace E     = ue_wrap::engine;
namespace G     = coop::permissions::grants;
namespace GT    = ue_wrap::game_thread;
namespace GW    = coop::dev::game_window;
namespace LG    = coop::session::local_grants;
namespace PC    = coop::dev::posted_click;
namespace R     = ue_wrap::reflection;
namespace RV    = coop::rig_verdict;
namespace SM    = ue_wrap::spawn_menu;
namespace Tools = ui::host_tools::spawn_menu_tools;
namespace sg    = ue_wrap::script_gate;

constexpr const char* kVerdict = "spawn-menu";
constexpr const wchar_t* kRow = L"cube";    // the prop the menu's click spawns
constexpr const wchar_t* kSlotClick = L"BndEvt__Button_41_K2Node_ComponentBoundEvent_0_OnButtonClickedEvent__DelegateSignature";

// The key's events, counted after their bodies ran, and the menu's spawn bodies that ran in this game.
UE_FACT_FN(kRowPress, "spawn_menu_drill", L"mainPlayer_C", L"InpActEvt_spawnmenu_K2Node_InputActionEvent_2", Declared);
UE_FACT_FN(kRowRelease, "spawn_menu_drill", L"mainPlayer_C", L"InpActEvt_spawnmenu_K2Node_InputActionEvent_3", Declared);
UE_FACT_FN(kRowBody, "spawn_menu_drill", L"mainGamemode_C", L"spawnPropThroughGamemode", Declared);
constexpr int kTagPress = 0x534D4450;    // 'SMDP'
constexpr int kTagRelease = 0x534D4452;  // 'SMDR'
constexpr int kTagBody = 0x534D4442;     // 'SMDB'

uint32_t g_presses = 0, g_releases = 0, g_bodies = 0, g_marks = 0;

void OnPressRan(const sg::Call&) { ++g_presses; }
void OnReleaseRan(const sg::Call&) { ++g_releases; }
void OnBodyRan(const sg::Call& c) {
    if (CH::menu_click::FromMenu(c)) ++g_bodies;
}

unsigned g_menuKey = 0;

uint64_t Now() { return ::GetTickCount64(); }
std::string At(const std::string& why) { return "step " + std::to_string(g.step) + ": " + why; }

void KeyUp() {
    if (g.keyHeld) GW::PostKeyUp(g_menuKey);
    g.keyHeld = false;
}

}  // namespace

void Sub(int sub) { g.sub = sub; g.at = Now(); }
bool Late(uint64_t bound) { return Now() - g.at > bound; }
void Step(int step) {
    g.step = step;
    g.said = false;
    Sub(0);
    UE_LOGI("%s step %d", kTag, step);
}

void* Local() { return coop::players::Registry::Get().Local(); }

// ---- the ending -------------------------------------------------------------------------------------------------

// Every ending gives back what the drill holds; the host, the judge, then says the verdict, its own or the one a client
// told it. A client logs what it measured at once and tells the host; only the host can say PASS.
void End(bool host, RV::Outcome how, const std::string& why) {
    const char* const role = host ? "host" : "client";
    const char* const word = how == RV::Outcome::Pass ? "PASS" : how == RV::Outcome::Fail ? "FAIL" : "INVALID";
    if (how == RV::Outcome::Pass) UE_LOGI("%s %s PASS -- %s", kTag, role, why.c_str());
    else if (how == RV::Outcome::Fail) UE_LOGE("%s %s FAIL: %s", kTag, role, why.c_str());
    else UE_LOGW("%s %s INVALID -- %s", kTag, role, why.c_str());
    KeyUp();
    ui::native_pointer::Release();
    Tools::SetSwitch(false);
    if (host) {
        HostPut("unset");
        RV::Say(kVerdict, how, "%s", why.c_str());
    } else {
        DC::Say("smd end " + std::string(word) + " " + why);
    }
    g.done = true;
}
bool Fail(const std::string& why) { End(g.host, RV::Outcome::Fail, At(why)); return false; }
bool Invalid(const std::string& why) { End(g.host, RV::Outcome::Invalid, At(why)); return false; }

// Waits one posted task: what was posted before this call has run when it answers true. Sub `s`, `s`+1.
bool Drained(int s) {
    if (g.sub == s) {
        g.mark = g_marks;
        GT::Post([] { ++g_marks; });
        Sub(s + 1);
    } else if (g.sub == s + 1) {
        if (g_marks != g.mark) return true;
        if (Late(kEventBoundMs)) Invalid("a posted task never ran");
    }
    return false;
}

// The host's entry about the client in slot 1, written by the command a person types: "true", "false" or "unset".
void HostPut(const char* value) {
    const coop::roster_ledger::Row& row = coop::roster_ledger::Get(kSlot);
    if (!row.occupied()) return;
    const std::string node = G::kProjected[static_cast<size_t>(G::Projected::Cheats)].node;
    const std::string head = "mv user #" + std::to_string(row.playerNo) + " permission ";
    coop::command_sync::Submit(std::string(value) == "unset" ? head + "unset " + node : head + "set " + node + " " + value);
}

bool Watched() {
    static const bool watched = sg::WatchName(kRowPress, kTagPress, nullptr, &OnPressRan) &&
                                sg::WatchName(kRowRelease, kTagRelease, nullptr, &OnReleaseRan) &&
                                sg::WatchName(kRowBody, kTagBody, nullptr, &OnBodyRan);
    return watched;
}

uint32_t Bodies() { return g_bodies; }

void Reset() {
    KeyUp();
    ui::native_pointer::Release();
    g = State{};
    g_presses = g_releases = g_bodies = g_marks = 0;
}

// ---- what the drill reads ---------------------------------------------------------------------------------------

bool CursorShown() {
    void* const local = Local();
    void* const pc = local ? E::GetController(local) : nullptr;
    int32_t off = -1;
    uint8_t mask = 0;
    if (!pc || !R::FindBoolProperty(R::ClassOf(pc), L"bShowMouseCursor", off, mask)) return false;
    return (*(static_cast<const uint8_t*>(pc) + off) & mask) != 0;
}

int CountRow() {
    static const R::FName row = ue_wrap::fname_utils::StringToFName(kRow);
    int n = 0;
    const int32_t total = R::NumObjects();
    for (int32_t i = 0; i < total; ++i) {
        void* const o = R::ObjectAt(i);
        if (!o || !R::IsLive(o) || !ue_wrap::prop::IsDescendantOfProp(o) ||
            R::NameStartsWith(R::NameOf(o), L"Default__"))
            continue;
        const R::FName name = ue_wrap::prop::GetPropName(o);
        if (name.ComparisonIndex == row.ComparisonIndex && name.Number == row.Number) ++n;
    }
    return n;
}

bool SpawnCube() {
    static const R::FName row = ue_wrap::fname_utils::StringToFName(kRow);
    return SM::SpawnRow(row) || Invalid("the menu's spawn() could not be driven");
}

namespace {

bool IsRefusedRow(const wchar_t* row) { return !CH::ItemOpenToPlayers(coop::text::ToUtf8(row)); }
bool IsCubeRow(const wchar_t* row) { return std::wcscmp(row, kRow) == 0; }

bool Drawn(void* widget) {
    const int32_t off = R::FindPropertyOffset(R::ClassOf(widget), L"Visibility");
    if (off < 0) return false;
    const uint8_t v = *(static_cast<const uint8_t*>(widget) + off);
    return v == 0 || v == 3 || v == 4;
}

}  // namespace

bool ToolHalf(bool& shown) {
    return SM::ReadToolHalf(SM::Widget(), shown) || Invalid("the menu's toolgun half was not found");
}

// The search box is covered by a button until it is pressed; the press is what marks the menu as searching.
bool ClickSearchBox() {
    void* const menu = SM::Widget();
    const int32_t off = menu ? R::FindPropertyOffset(R::ClassOf(menu), L"Button_search") : -1;
    void* const button = off < 0 ? nullptr : *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(menu) + off);
    return Click(button, "the search box");
}

bool SearchHeld() { return SM::HeldByBox(); }

// The refused rows' slots, and how many of them are not collapsed.
void RefusedSlots(int& total, int& drawn) {
    std::vector<void*> slots;
    SM::CollectSlots(SM::Widget(), &IsRefusedRow, slots);
    total = static_cast<int>(slots.size());
    drawn = 0;
    for (void* s : slots) drawn += Drawn(s) ? 1 : 0;
}

R::FName ToolgunSpawn() {
    void* const menu = SM::Widget();
    const int32_t off = menu ? R::FindPropertyOffset(R::ClassOf(menu), L"toolgunSpawn") : -1;
    return off < 0 ? R::FName{} : *reinterpret_cast<const R::FName*>(static_cast<const uint8_t*>(menu) + off);
}

// The click on the cube's slot with Alt held, as the slot's own button runs it.
bool AltClickCube() {
    std::vector<void*> slots;
    SM::CollectSlots(SM::Widget(), &IsCubeRow, slots);
    void* const fn = slots.empty() ? nullptr : R::FindFunction(R::ClassOf(slots[0]), kSlotClick);
    void* const local = Local();
    int32_t off = -1;
    uint8_t mask = 0;
    if (!fn || !local || !R::FindBoolProperty(R::ClassOf(local), L"input_alt", off, mask))
        return Invalid("no cube slot, or no Alt field to hold");
    uint8_t* const alt = static_cast<uint8_t*>(local) + off;
    const uint8_t was = *alt;
    *alt = static_cast<uint8_t>(was | mask);
    ue_wrap::ParamFrame f(fn);
    const bool ran = f.valid() && ue_wrap::Call(slots[0], f);
    *alt = was;
    return ran || Invalid("the slot's click could not be driven");
}

void CallFilterList() {
    void* const menu = SM::Widget();
    void* const fn = menu ? R::FindFunction(R::ClassOf(menu), L"filterList") : nullptr;
    if (!fn) return;
    ue_wrap::ParamFrame f(fn);
    if (f.valid()) ue_wrap::Call(menu, f);
}

// ---- the menu key -----------------------------------------------------------------------------------------------

bool ReadKey() {
    const coop::input::game_key_use::Table table = coop::input::game_key_use::ReadTable();
    if (!table.readable) return false;
    for (const auto& row : table.rows)
        if (row.need == 0 && !g_menuKey && row.action == "spawnmenu") g_menuKey = row.vk;
    return g_menuKey != 0;
}

// The key goes down, its press runs, and what the press posted has run. Sub `s`..`s`+3.
bool Press(int s) {
    if (g.sub == s) {
        g.base = g_presses;
        GW::PostKeyDown(g_menuKey);
        g.keyHeld = true;
        Sub(s + 1);
    } else if (g.sub == s + 1) {
        if (g_presses != g.base) Sub(s + 2);
        else if (Late(kEventBoundMs)) Invalid("the menu key's press never reached the game");
    } else {
        return Drained(s + 2);
    }
    return false;
}

// The key comes up, its release runs, and what it posted has run. Sub `s`..`s`+3.
bool ReleaseKey(int s) {
    if (g.sub == s) {
        g.base = g_releases;
        KeyUp();
        Sub(s + 1);
    } else if (g.sub == s + 1) {
        if (g_releases != g.base) Sub(s + 2);
        else if (Late(kEventBoundMs)) Invalid("the menu key's release never reached the game");
    } else {
        return Drained(s + 2);
    }
    return false;
}

bool Opened(const char* what) { return SM::Visible() || Fail(std::string(what) + ": the menu is not up"); }
bool Closed(const char* what) {
    return (!SM::Visible() && !CursorShown()) || Fail(std::string(what) + ": the menu or its cursor is left");
}

// A click by posted messages on `widget`, the pointer held. True once the click has been handled to its end.
bool Click(void* widget, const char* what) {
    if (!widget) return Invalid(std::string("no ") + what + " to click");
    switch (g.click) {
    case 0:
        coop::dev::drill_cursor::EnsureInstalled();
        if (!coop::dev::drill_cursor::Installed()) return Invalid("the drill cursor is not installed: run with drill_cursor=1");
        ui::native_pointer::Hold();
        g.aim = PC::Aim{};
        g.click = 1;
        break;
    case 1: {
        const PC::Aimed aimed = PC::AimAtWidget(g.aim, widget);
        if (aimed == PC::Aimed::NoWindow) return Invalid("the game window was not found");
        if (aimed == PC::Aimed::Covered) return Fail(std::string(what) + ": " + PC::kCoveredText);
        if (aimed == PC::Aimed::On) g.click = 2;
        break;
    }
    case 2: {
        const PC::Pressed pressed = PC::PostDown(g.aim, widget);
        if (pressed == PC::Pressed::NoWindow) return Invalid("the game window was not found");
        g.click = pressed == PC::Pressed::Sent ? 3 : 1;
        break;
    }
    case 3: {
        const PC::Landing landing = PC::AwaitPress(g.aim, widget, what);
        if (landing == PC::Landing::GaveUp) return Invalid(PC::kNeverPressedText);
        if (landing == PC::Landing::Lost) g.click = 1;
        if (landing == PC::Landing::Landed) {
            if (!PC::PostUp(g.aim)) return Invalid("the game window was not found");
            g.click = 4;
        }
        break;
    }
    default:
        if (PC::ClickHandled(g.aim)) {
            g.click = 0;
            ui::native_pointer::Release();
            return true;
        }
        break;
    }
    if (g.click != 0 && Late(kEventBoundMs)) Invalid(std::string("the click on ") + what + " did not finish");
    return false;
}

bool NoEffect(const std::string& why) {
    const char* const lost = PC::LostClick();
    return lost ? Invalid(lost) : Fail(why);
}

// A picture once a few frames have painted what is up. Sub `s`, `s`+1.
bool Picture(int s, const wchar_t* file) {
    if (g.sub == s) {
        g.ticks = 0;
        Sub(s + 1);
    } else if (g.sub == s + 1) {
        if (++g.ticks < 60) return false;
        UE_LOGI("%s picture %ls %s", kTag, file, harness::screenshot::CaptureNamed(file) ? "written" : "NOT written");
        return true;
    }
    return false;
}

// The bits this step runs under have arrived from this session's host.
bool Bits(bool menu, bool cheats) {
    if (LG::AppliedSerial() == coop::net::session_serial::Current() && LG::Has(G::Projected::SandboxMenu) == menu &&
        LG::Has(G::Projected::Cheats) == cheats)
        return true;
    if (Late(kEventBoundMs)) Invalid("the host's word about this player never arrived");
    return false;
}

// This peer's cube count reaches `want`; more is a failure at once. Counted every thirtieth tick.
bool Holds(int want, const char* what) {
    if (++g.ticks % 30 != 1) return false;
    const int n = CountRow();
    if (n == want) return true;
    if (n > want) return Fail(std::string(what) + ": " + std::to_string(n) + " here, not " + std::to_string(want));
    if (Late(kEventBoundMs)) Invalid(std::string(what) + ": the props never arrived");
    return false;
}

}  // namespace coop::dev::spawn_menu_drill::detail

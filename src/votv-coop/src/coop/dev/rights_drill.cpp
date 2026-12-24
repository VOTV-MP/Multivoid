// coop/dev/rights_drill.cpp -- see coop/dev/rights_drill.h.

#include "coop/dev/rights_drill.h"

#include "births_drill_internal.h"  // the live instances of a creature class and the refusal lines, read as that drill reads them

#include "coop/cheats/cheat_request.h"
#include "coop/cheats/sandbox_gate.h"
#include "coop/commands/command_sync.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/dev/game_window.h"
#include "coop/input/game_key_use.h"
#include "coop/net/session.h"
#include "coop/net/session_serial.h"
#include "coop/permissions/grants_core.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster_ledger.h"
#include "coop/session/local_grants.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/desk/dish_writers.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/engine/spawn_menu.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/game_mode.h"
#include "ue_wrap/world/world_singleton.h"
#include "ui/join_cover.h"

#include <windows.h>

#include <cstdint>
#include <string>
#include <vector>

namespace coop::dev::rights_drill {
namespace {

namespace BD = coop::dev::births_drill::detail;
namespace CH = coop::cheats;
namespace DC = coop::dev::drill_chat;
namespace E  = ue_wrap::engine;
namespace G  = coop::permissions::grants;
namespace GM = ue_wrap::game_mode;
namespace GW = coop::dev::game_window;
namespace LG = coop::session::local_grants;
namespace R  = ue_wrap::reflection;
namespace RV = coop::rig_verdict;
namespace SG = coop::cheats::sandbox_gate;
namespace sg = ue_wrap::script_gate;

constexpr const char* kTag = "[RIGHTS-DRILL]";
constexpr const char* kVerdict = "rights";
constexpr uint64_t kStepBoundMs = 120000;   // a peer waiting on the other: INVALID only
constexpr uint64_t kEventBoundMs = 20000;   // a posted key, a grants bit or a birth reaching this peer: INVALID only
constexpr int kSlot = 1;
constexpr const wchar_t* kRow = L"cube";    // the prop the menu's click spawns

enum class Arm : uint8_t { Off, Sandbox, Story };

// The game's own events of the two menus' keys, counted after their bodies ran (a refused body counts nothing): what a
// press did is then there to read.
UE_FACT_FN(kRowPress, "rights_drill", L"mainPlayer_C", L"InpActEvt_spawnmenu_K2Node_InputActionEvent_2", Declared);
UE_FACT_FN(kRowRelease, "rights_drill", L"mainPlayer_C", L"InpActEvt_spawnmenu_K2Node_InputActionEvent_3", Declared);
UE_FACT_FN(kRowCheatPress, "rights_drill", L"mainPlayer_C", L"InpActEvt_cheatmenu_K2Node_InputActionEvent_12", Declared);
constexpr int kTagPress = 0x52444B50;        // 'RDKP'
constexpr int kTagRelease = 0x52444B52;      // 'RDKR'
constexpr int kTagCheatPress = 0x52444B43;   // 'RDKC'

uint32_t g_presses = 0, g_releases = 0, g_cheatPresses = 0;

void OnPressRan(const sg::Call&) { ++g_presses; }
void OnReleaseRan(const sg::Call&) { ++g_releases; }
void OnCheatPressRan(const sg::Call&) { ++g_cheatPresses; }

struct State {
    int step = 0;            // the script's step, 1-based; 0 before the peers are ready
    int sub = 0;             // where inside it
    uint64_t at = 0;         // when the sub-step began
    bool done = false;
    uint32_t base = 0;       // a counter's value before the act being judged
    int born = 0;            // cube rows counted before the act
    bool said = false;       // this step's go or ok is said
    bool answered = false;   // the host's answer to the raw request arrived
    uint8_t reason = 0;
};
State g;
unsigned g_menuKey = 0, g_cheatKey = 0;
BD::Seen g_zombies;       // step 8: the zombies before the press
uint64_t g_lines = 0;     // step 8: the refusal lines before the press

Arm ArmNow() {
    static const Arm arm = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::rights_drill);
        return v == "sandbox" ? Arm::Sandbox : v == "story" ? Arm::Story : Arm::Off;
    }();
    return arm;
}

uint64_t Now() { return ::GetTickCount64(); }
void Sub(int sub) { g.sub = sub; g.at = Now(); }
bool Late(uint64_t bound) { return Now() - g.at > bound; }
void Step(int step) {
    g.step = step;
    g.said = false;
    Sub(0);
    UE_LOGI("%s step %d", kTag, step);
}

void* Local() { return coop::players::Registry::Get().Local(); }

// ---- what the drill reads ---------------------------------------------------------------------------------------

bool DrawnByte(void* widget) {
    if (!widget) return false;
    const int32_t off = R::FindPropertyOffset(R::ClassOf(widget), L"Visibility");
    if (off < 0) return false;
    const uint8_t v = *(static_cast<const uint8_t*>(widget) + off);
    return v == 0 || v == 3 || v == 4;
}

void* ObjectMember(void* obj, const wchar_t* name) {
    if (!obj) return nullptr;
    const int32_t off = R::FindPropertyOffset(R::ClassOf(obj), name);
    return off < 0 ? nullptr : *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(obj) + off);
}

bool CheatMenuShown() {
    return DrawnByte(ObjectMember(ObjectMember(ue_wrap::world_singleton::Gamemode(), L"playerInterface"), L"umg_cheatMenu"));
}

// The mouse cursor the game shows while one of its menus holds the input.
bool CursorShown() {
    void* const local = Local();
    void* const pc = local ? E::GetController(local) : nullptr;
    int32_t off = -1;
    uint8_t mask = 0;
    if (!pc || !R::FindBoolProperty(R::ClassOf(pc), L"bShowMouseCursor", off, mask)) return false;
    return (*(static_cast<const uint8_t*>(pc) + off) & mask) != 0;
}

// Every live prop whose props-table row is the drill's.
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

// ---- the ending -------------------------------------------------------------------------------------------------

void HostPut(const char* value);   // the host's entry about the client

// Every ending. The host is the judge: it takes its entry about the client back and then says the verdict, its own or the
// one a client told it, so the entry is gone before the verdict ends the run. A client logs what it measured at once and
// tells the host; only the host can say PASS.
void End(bool host, RV::Outcome how, const std::string& why) {
    const char* const role = host ? "host" : "client";
    const char* const word = how == RV::Outcome::Pass ? "PASS" : how == RV::Outcome::Fail ? "FAIL" : "INVALID";
    if (how == RV::Outcome::Pass) UE_LOGI("%s %s PASS -- %s", kTag, role, why.c_str());
    else if (how == RV::Outcome::Fail) UE_LOGE("%s %s FAIL: %s", kTag, role, why.c_str());
    else UE_LOGW("%s %s INVALID -- %s", kTag, role, why.c_str());
    if (host) {
        HostPut("unset");
        RV::Say(kVerdict, how, "%s", why.c_str());
    } else {
        DC::Say("rightsdrill end " + std::string(word) + " " + why);
    }
    CH::SetResultObserver(nullptr);
    g.done = true;
}
void Fail(const std::string& why) { End(false, RV::Outcome::Fail, "step " + std::to_string(g.step) + ": " + why); }
void Invalid(bool host, const std::string& why) {
    End(host, RV::Outcome::Invalid, "step " + std::to_string(g.step) + ": " + why);
}

// ---- the keys ---------------------------------------------------------------------------------------------------

bool ReadKeys() {
    const coop::input::game_key_use::Table table = coop::input::game_key_use::ReadTable();
    if (!table.readable) return false;
    for (const auto& row : table.rows) {
        if (row.need != 0) continue;
        if (!g_menuKey && row.action == "spawnmenu") g_menuKey = row.vk;
        if (!g_cheatKey && row.action == "cheatmenu") g_cheatKey = row.vk;
    }
    return g_menuKey && g_cheatKey;
}

// ---- the client's acts ------------------------------------------------------------------------------------------

// The bits this step runs under have arrived from this session's host. False while they have not: before any word of
// the host's, every bit reads false, which is also what a denial reads.
bool BitsAre(bool menu, bool cheats) {
    return LG::AppliedSerial() == coop::net::session_serial::Current() &&
           LG::Has(G::Projected::SandboxMenu) == menu && LG::Has(G::Projected::Cheats) == cheats;
}

// A press the module must refuse: done when its refusal is counted, with nothing opened. Sub `s` posts, `s`+1 judges,
// `s`+2 waits for the release. True once all three have passed.
bool RefusedKey(int s, unsigned vk, SG::Route route, const char* what) {
    if (g.sub == s) {
        g.base = SG::Refusals(route);
        GW::PostKeyDown(vk);
        Sub(s + 1);
    } else if (g.sub == s + 1) {
        const bool shown = route == SG::Route::CheatKey ? CheatMenuShown() : ue_wrap::spawn_menu::Visible();
        if (shown) { GW::PostKeyUp(vk); Fail(std::string(what) + " opened though its key is to be refused"); return false; }
        if (SG::Refusals(route) > g.base) {
            g.base = g_releases;
            GW::PostKeyUp(vk);
            Sub(s + 2);
        } else if (Late(kEventBoundMs)) {
            GW::PostKeyUp(vk);
            Invalid(false, std::string(what) + ": the press was neither refused nor opened anything");
        }
    } else if (g.sub == s + 2) {
        // Only the spawn menu's release has an event of its own to wait for.
        if (route != SG::Route::CheatKey && g_releases == g.base) {
            if (Late(kEventBoundMs)) Invalid(false, std::string(what) + ": the release never ran");
            return false;
        }
        if (CursorShown()) { Fail(std::string(what) + " left the mouse cursor on"); return false; }
        return true;
    }
    return false;
}

// A press that opens the menu, the game's own way; the key stays down. A press that ran with no menu is the failure; the
// bound only says no press arrived. Sub `s`, `s`+1.
bool OpenByKey(int s, const char* what) {
    if (g.sub == s) {
        g.base = g_presses;
        GW::PostKeyDown(g_menuKey);
        Sub(s + 1);
    } else if (g.sub == s + 1) {
        if (ue_wrap::spawn_menu::Visible()) return true;
        if (g_presses != g.base) {
            GW::PostKeyUp(g_menuKey);
            Fail(std::string(what) + ": the key's press ran and the menu did not open");
        } else if (Late(kEventBoundMs)) {
            GW::PostKeyUp(g_menuKey);
            Invalid(false, std::string(what) + ": the press never reached the game");
        }
    }
    return false;
}

// The release, after which the menu is down and the cursor gone. Sub `s`, `s`+1.
bool Release(int s, const char* what) {
    if (g.sub == s) {
        g.base = g_releases;
        GW::PostKeyUp(g_menuKey);
        Sub(s + 1);
    } else if (g.sub == s + 1) {
        if (g_releases == g.base) {
            if (Late(kEventBoundMs)) Invalid(false, std::string(what) + ": the release never ran");
            return false;
        }
        if (ue_wrap::spawn_menu::Visible() || CursorShown()) { Fail(std::string(what) + ": the release left the menu or its cursor"); return false; }
        return true;
    }
    return false;
}

// The toolgun's primary use, on a gun of this peer's own, called as the player's click calls it. True when the module
// refused it.
bool GunRefused() {
    void* const local = Local();
    ue_wrap::FVector at{};
    if (!local || !E::TryGetActorLocation(local, at)) { Invalid(false, "no local player to hold a toolgun"); return false; }
    namespace CR = ue_wrap::class_resolve;
    CR::ResolveClass(ue_wrap::dish_writers::kToolgunClass, CR::AnyFamily(), CR::Load::Immediate);
    at.Z += 100.f;
    void* const gun = ue_wrap::dish_writers::SpawnToolgun(at);
    void* const equip = gun ? R::FindFunction(R::ClassOf(gun), L"playerHoldPre") : nullptr;
    void* const use = gun ? R::FindFunction(R::ClassOf(gun), L"playerHandUse_LMB") : nullptr;
    if (!equip || !use) { Invalid(false, "no toolgun, or it has no equip or use function"); return false; }
    ue_wrap::ParamFrame held(equip);
    held.Set<void*>(L"player", local);
    ue_wrap::Call(gun, held);   // the gun takes its menu here, as when a hand takes it
    const uint32_t before = SG::Refusals(SG::Route::Gun);
    ue_wrap::ParamFrame press(use);
    press.Set<void*>(L"player", local);
    ue_wrap::Call(gun, press);
    if (SG::Refusals(SG::Route::Gun) == before) { Fail("the toolgun's use ran for a player without the right"); return false; }
    return true;
}

void OnResult(const coop::net::CheatResultPayload& p) {
    g.answered = true;
    g.reason = p.reason;
}

// Ask the host for a point and judge its answer. Sub `s`, `s`+1.
bool Asked(int s, coop::net::CheatReason want) {
    if (g.sub == s) {
        if (!CH::CanAsk()) {
            if (Late(kEventBoundMs)) Invalid(false, "no request could be sent");
            return false;
        }
        g.answered = false;
        CH::SetResultObserver(&OnResult);
        CH::AddPoints(1);
        Sub(s + 1);
    } else if (g.sub == s + 1) {
        if (!g.answered) {
            if (Late(kEventBoundMs)) Invalid(false, "the host never answered the request");
            return false;
        }
        if (g.reason != static_cast<uint8_t>(want)) {
            Fail("a raw cheat request was answered " + std::to_string(g.reason) + ", not " +
                 std::to_string(static_cast<int>(want)));
            return false;
        }
        return true;
    }
    return false;
}

// The camera down at the ground, where the menu's click spawns.
void AimDown() {
    void* const local = Local();
    void* const pc = local ? E::GetController(local) : nullptr;
    if (!pc) return;
    ue_wrap::FRotator rot = E::GetControlRotation(pc);
    rot.Pitch = -19.f;
    E::SetControlRotation(pc, rot);
}

// A creature in the game's own menu: without the cheats tools it is refused at its birth with the line and an item is this
// player's own; with them it is asked of the host and no line stands.
bool SandboxCreature() {
    static const R::FName zombie = ue_wrap::fname_utils::StringToFName(L"zombie");
    static const R::FName item = ue_wrap::fname_utils::StringToFName(kRow);
    if (g.sub == 0) {
        if (BitsAre(true, false)) { AimDown(); Sub(1); }
        else if (Late(kEventBoundMs)) Invalid(false, "the default right never reached this player");
        return false;
    }
    if (g.sub <= 2) {
        if (Now() - g.at < 1000 && g.sub == 1) return false;
        if (OpenByKey(1, "before the right")) Sub(3);
        return false;
    }
    if (g.sub == 3) {
        BD::Load(BD::Kind::Zombie);
        g_zombies = BD::Live(BD::Kind::Zombie);
        g_lines = BD::HintRefusals();
        g.answered = false;
        CH::SetResultObserver(&OnResult);
        const int cubes = CountRow();
        if (!ue_wrap::spawn_menu::SpawnRow(zombie) || !ue_wrap::spawn_menu::SpawnRow(item)) {
            Invalid(false, "the menu's spawn() could not be driven");
            return false;
        }
        if (!BD::NewSince(BD::Kind::Zombie, g_zombies).empty()) { Fail("this player bore a zombie without the right"); return false; }
        if (BD::HintRefusals() == g_lines) { Fail("the creature was not refused with its line"); return false; }
        if (CountRow() != cubes + 1) { Fail("the item was not this player's own birth without the right"); return false; }
        Sub(4);
        return false;
    }
    if (g.sub <= 5) {
        if (Release(4, "before the right")) { DC::Say("rightsdrill cheats"); Sub(6); }
        return false;
    }
    if (g.sub == 6) {
        if (BitsAre(true, true)) {
            if (g.answered) { Fail("the creature was asked of the host without the right"); return false; }
            Sub(7);
        } else if (Late(kEventBoundMs)) {
            Invalid(false, "the permission never reached this player");
        }
        return false;
    }
    if (g.sub <= 8) {
        if (OpenByKey(7, "with the right")) Sub(9);
        return false;
    }
    if (g.sub == 9) {
        if (!CH::CanAsk()) {
            if (Late(kEventBoundMs)) Invalid(false, "no request could be sent");
            return false;
        }
        g_zombies = BD::Live(BD::Kind::Zombie);
        g_lines = BD::HintRefusals();
        g.answered = false;
        if (!ue_wrap::spawn_menu::SpawnRow(zombie)) { Invalid(false, "the menu's spawn() could not be driven"); return false; }
        if (!BD::NewSince(BD::Kind::Zombie, g_zombies).empty()) { Fail("this player bore his own zombie with the right"); return false; }
        Sub(10);
        return false;
    }
    if (g.sub == 10) {
        if (BD::HintRefusals() != g_lines) { Fail("the creature was refused with its line though the right is held"); return false; }
        if (!g.answered) {
            if (Late(kEventBoundMs)) Invalid(false, "the host's answer about the Sandbox menu's creature never came");
            return false;
        }
        if (g.reason != static_cast<uint8_t>(coop::net::CheatReason::Ok)) {
            Fail("the creature was answered " + std::to_string(g.reason) + ", not Ok");
            return false;
        }
        Sub(11);
        return false;
    }
    return Release(11, "with the right");
}

// The client's step, ticked while it is the current one. True when it has passed.
bool SandboxClient() {
    switch (g.step) {
    case 1:   // MEASURE: the three cancels, the player denied
        if (g.sub == 0) {
            if (BitsAre(false, false)) Sub(1);
            else if (Late(kEventBoundMs)) Invalid(false, "the denial never reached this player");
            return false;
        }
        if (g.sub >= 1 && g.sub <= 3) {
            if (RefusedKey(1, g_menuKey, SG::Route::MenuKey, "the spawn menu")) Sub(4);
            return false;
        }
        if (g.sub >= 4 && g.sub <= 6) {
            if (RefusedKey(4, g_cheatKey, SG::Route::CheatKey, "the cheat menu")) Sub(7);
            return false;
        }
        if (!GunRefused()) return false;
        UE_LOGI("%s client MEASURE key=refused cheatkey=refused gun=refused menu_visible=%d cheat_visible=%d cursor=%d",
                kTag, ue_wrap::spawn_menu::Visible() ? 1 : 0, CheatMenuShown() ? 1 : 0, CursorShown() ? 1 : 0);
        return true;
    case 2:   // the default in Sandbox: the key opens the menu and a click is born
        if (g.sub == 0) {
            if (BitsAre(true, false)) Sub(1);
            else if (Late(kEventBoundMs)) Invalid(false, "the default right never reached this player");
            return false;
        }
        if (g.sub <= 2) {
            if (OpenByKey(1, "by default")) Sub(3);
            return false;
        }
        if (g.sub == 3) {
            const int before = CountRow();
            static const R::FName row = ue_wrap::fname_utils::StringToFName(kRow);
            if (!ue_wrap::spawn_menu::SpawnRow(row)) { Invalid(false, "the menu's spawn() could not be driven"); return false; }
            g.born = CountRow();
            if (g.born != before + 1) { Fail("the menu's click made no prop with the right held"); return false; }
            Sub(4);
            return false;
        }
        return Release(4, "by default");
    case 3:   // an open menu closes when the right goes
        if (g.sub == 0) {
            if (BitsAre(true, false)) Sub(1);
            else if (Late(kEventBoundMs)) Invalid(false, "the right never reached this player");
            return false;
        }
        if (g.sub <= 2) {
            if (OpenByKey(1, "before the denial")) { DC::Say("rightsdrill open"); Sub(3); }
            return false;
        }
        if (g.sub == 3) {
            if (!LG::Has(G::Projected::SandboxMenu)) {
                // The bits are in, and their observers have run: whatever closes the menu has.
                if (ue_wrap::spawn_menu::Visible() || CursorShown()) {
                    GW::PostKeyUp(g_menuKey);
                    Fail("the open menu did not close when the right went");
                    return false;
                }
                Sub(4);
            } else if (Late(kEventBoundMs)) {
                GW::PostKeyUp(g_menuKey);
                Invalid(false, "the denial never reached this player");
            }
            return false;
        }
        return Release(4, "after the denial");
    case 4: {   // the click of a denied player makes nothing
        const int before = CountRow();
        const uint32_t refused = SG::Refusals(SG::Route::Click);
        static const R::FName row = ue_wrap::fname_utils::StringToFName(kRow);
        if (!ue_wrap::spawn_menu::SpawnRow(row)) { Invalid(false, "the menu's spawn() could not be driven"); return false; }
        if (CountRow() != before || SG::Refusals(SG::Route::Click) == refused) {
            Fail("the menu's click was not refused without the right");
            return false;
        }
        return true;
    }
    case 5:   // allowed by name while the setting is no: the menu opens, the cheat menu's key is refused all the same
        if (g.sub == 0) {
            if (BitsAre(true, true)) Sub(1);
            else if (Late(kEventBoundMs)) Invalid(false, "the permission never reached this player");
            return false;
        }
        if (g.sub <= 3) {
            if (RefusedKey(1, g_cheatKey, SG::Route::CheatKey, "the cheat menu, for a player who holds both rights,"))
                Sub(4);
            return false;
        }
        if (g.sub <= 5) {
            if (OpenByKey(4, "allowed by name")) Sub(6);
            return false;
        }
        return Release(6, "allowed by name");
    case 6:   // the host's own cheat menu: nothing for this peer
        return true;
    case 7:   // by_mode gives the menu in Sandbox, never the cheat tools
        if (g.sub == 0) {
            if (BitsAre(true, false)) Sub(1);
            else if (Late(kEventBoundMs)) Invalid(false, "the default right never reached this player");
            return false;
        }
        return Asked(1, coop::net::CheatReason::Off);
    case 8:   // a creature in the game's own menu, before and with the cheats right
        return SandboxCreature();
    default: return false;
    }
}

bool StoryClient() {
    switch (g.step) {
    case 1:   // the default in story mode: the key opens nothing, a request is refused
        if (g.sub == 0) {
            if (BitsAre(false, false)) Sub(1);
            else if (Late(kEventBoundMs)) Invalid(false, "the default right never reached this player");
            return false;
        }
        if (g.sub == 1) {
            g.base = g_presses;
            GW::PostKeyDown(g_menuKey);
            Sub(2);
            return false;
        }
        if (g.sub == 2) {
            if (g_presses == g.base) {
                if (Late(kEventBoundMs)) { GW::PostKeyUp(g_menuKey); Invalid(false, "the press never reached the game"); }
                return false;
            }
            // The event ran this frame or an earlier one, so its body is done.
            if (ue_wrap::spawn_menu::Visible()) { GW::PostKeyUp(g_menuKey); Fail("the menu opened in story mode"); return false; }
            Sub(3);
            return false;
        }
        if (g.sub <= 4) {
            if (Release(3, "in story mode")) Sub(5);
            return false;
        }
        return Asked(5, coop::net::CheatReason::Off);
    case 2:   // the setting yes: the request runs
        if (g.sub == 0) {
            if (BitsAre(true, true)) Sub(1);
            else if (Late(kEventBoundMs)) Invalid(false, "the setting's yes never reached this player");
            return false;
        }
        return Asked(1, coop::net::CheatReason::Ok);
    default: return false;
    }
}

int LastStep() { return ArmNow() == Arm::Sandbox ? 8 : 2; }

void ClientTick() {
    if (g.step == 0) {
        // A posted key under the join cover is lost, so the first press waits until the cover is off the screen.
        bool covered = false;
        if (!coop::net_pump::HasAnnouncedWorldReady() || !DC::SeenHas("rightsdrill go 1") || ui::join_cover::Up() ||
            (ui::join_cover::ReadInViewport(covered) && covered)) return;
        if (!ReadKeys()) { Invalid(false, "the game binds no plain key to spawnmenu or cheatmenu"); return; }
        Step(1);
    }
    if (g.said) {   // this step passed: wait for the next one
        if (g.step >= LastStep()) return;
        if (DC::SeenHas("rightsdrill go " + std::to_string(g.step + 1))) Step(g.step + 1);
        return;
    }
    if (ArmNow() == Arm::Sandbox ? SandboxClient() : StoryClient()) {
        DC::Say("rightsdrill ok " + std::to_string(g.step));
        g.said = true;
        if (g.step >= LastStep()) End(false, RV::Outcome::Pass, "every step of this peer's script passed");
    }
}

// ---- the host ---------------------------------------------------------------------------------------------------

// The host's entry about the client in slot 1, written by the command a person types: "true", "false" or "unset".
void HostPut(const char* value) {
    const coop::roster_ledger::Row& row = coop::roster_ledger::Get(kSlot);
    if (!row.occupied()) return;
    const std::string node = G::kProjected[static_cast<size_t>(G::Projected::Cheats)].node;
    const std::string head = "mv user #" + std::to_string(row.playerNo) + " permission ";
    coop::command_sync::Submit(std::string(value) == "unset" ? head + "unset " + node : head + "set " + node + " " + value);
}

void HostSetting(const char* token) {
    coop::config::SetForSession(::coop::config_registry::rows::net_allow_player_cheats, token);
}

// What the host puts in force before the client's step runs.
void HostSetUp(int step) {
    if (ArmNow() == Arm::Story) {
        HostPut("unset");
        HostSetting(step == 1 ? "by_mode" : "yes");
        return;
    }
    switch (step) {
    case 1: HostSetting("by_mode"); HostPut("false"); break;
    case 2: HostPut("unset"); g.born = CountRow(); break;
    case 5: HostSetting("no"); HostPut("true"); break;
    case 7: HostSetting("by_mode"); HostPut("unset"); break;
    case 8:   // the client puts the right in force itself, by asking for it in chat, after its first press
        BD::Load(BD::Kind::Zombie);
        g_zombies = BD::Live(BD::Kind::Zombie);
        break;
    default: break;
    }
}

// The host's own cheat menu opens on its key, which the gate is not there to refuse. True once it opened and shut. A
// press that ran with no menu is the failure; a bound only says INVALID.
bool HostCheatMenu() {
    if (g.sub == 0) {
        g.base = g_cheatPresses;
        GW::PostKeyPress(g_cheatKey);
        Sub(1);
        return false;
    }
    if (g.sub == 1) {
        if (CheatMenuShown()) {
            GW::PostKeyPress(g_cheatKey);
            Sub(2);
        } else if (g_cheatPresses != g.base) {
            End(true, RV::Outcome::Fail,
                "step " + std::to_string(g.step) + ": the cheat key's press ran and the menu did not open on the host");
        } else if (Late(kEventBoundMs)) {
            Invalid(true, "the host's cheat key never reached the game");
        }
        return false;
    }
    if (!CheatMenuShown()) return true;
    if (Late(kEventBoundMs)) Invalid(true, "the host's cheat menu did not shut again");
    return false;
}

void HostTick(coop::net::Session& s) {
    std::string told;
    if (DC::SeenRestOf("rightsdrill end FAIL ", &told)) { End(true, RV::Outcome::Fail, "client, " + told); return; }
    if (DC::SeenRestOf("rightsdrill end INVALID ", &told)) { End(true, RV::Outcome::Invalid, "client, " + told); return; }
    if (g.step == 0) {
        if (!s.IsSlotWorldReady(kSlot) || !coop::roster_ledger::Get(kSlot).occupied()) return;
        HostPut("unset");   // what a run of this drill cut short left in the host's permission file
        const int mode = GM::ReadLocal();
        const int want = ArmNow() == Arm::Sandbox ? GM::kSandbox : GM::kStory;
        if (mode != want) {
            End(true, RV::Outcome::Invalid,
                "the host's world is mode " + GM::NameOrOrdinal(mode) + ", not " + GM::NameOrOrdinal(want) +
                    ": start the host with --host-fresh, and new_game_mode=sandbox for a Sandbox world");
            return;
        }
        if (!ReadKeys()) { Invalid(true, "the game binds no plain key to spawnmenu or cheatmenu"); return; }
        Step(1);
    }
    if (!g.said) {
        HostSetUp(g.step);
        DC::Say("rightsdrill go " + std::to_string(g.step));
        g.said = true;
        Sub(0);
        return;
    }
    if (ArmNow() == Arm::Sandbox) {
        // Step 3's denial is put while the client holds its menu open.
        if (g.step == 3 && g.sub == 0 && DC::SeenHas("rightsdrill open")) { HostPut("false"); Sub(1); return; }
        // Step 8's grant is put after the client's press without it.
        if (g.step == 8 && g.sub == 0 && DC::SeenHas("rightsdrill cheats")) { HostPut("true"); Sub(1); return; }
        if (g.step == 6 && g.sub < 3) {
            if (HostCheatMenu()) Sub(3);
            return;
        }
    }
    if (!DC::SeenHas("rightsdrill ok " + std::to_string(g.step))) {
        if (Late(kStepBoundMs)) Invalid(true, "the client never finished the step");
        return;
    }
    // The click born on the client of step 2 is born here too.
    if (ArmNow() == Arm::Sandbox && g.step == 2 && CountRow() != g.born + 1) {
        if (Late(kStepBoundMs)) Invalid(true, "the client's click was never born on the host");
        return;
    }
    // And the creature the client asked for is born here, once: his ok came after the host's answer, so the count is final.
    if (ArmNow() == Arm::Sandbox && g.step == 8) {
        const std::vector<void*> born = BD::NewSince(BD::Kind::Zombie, g_zombies);
        if (born.size() != 1) {
            End(true, RV::Outcome::Fail, "step 8: " + std::to_string(born.size()) + " zombies here for one ask");
            return;
        }
        E::DestroyActor(born[0]);
    }
    if (g.step >= LastStep()) { End(true, RV::Outcome::Pass, "every step passed on both peers"); return; }
    Step(g.step + 1);
}

}  // namespace

void Tick(coop::net::Session* session) {
    if (ArmNow() == Arm::Off || g.done || !session || !session->running()) return;
    static const bool watched = sg::WatchName(kRowPress, kTagPress, nullptr, &OnPressRan) &&
                                sg::WatchName(kRowRelease, kTagRelease, nullptr, &OnReleaseRan) &&
                                sg::WatchName(kRowCheatPress, kTagCheatPress, nullptr, &OnCheatPressRan);
    if (!watched) { Invalid(session->role() == coop::net::Role::Host, "the script gate refused a watch"); return; }
    if (session->role() == coop::net::Role::Host) HostTick(*session);
    else ClientTick();
}

void OnDisconnect() {
    CH::SetResultObserver(nullptr);
    g = State{};
    g_presses = g_releases = g_cheatPresses = 0;
}

}  // namespace coop::dev::rights_drill

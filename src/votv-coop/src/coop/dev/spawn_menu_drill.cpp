// coop/dev/spawn_menu_drill.cpp -- see coop/dev/spawn_menu_drill.h. The script; its instruments are
// spawn_menu_drill_acts.cpp.

#include "coop/dev/spawn_menu_drill.h"

#include "coop/cheats/cheat_request.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/dev/game_window.h"
#include "coop/dev/spawn_menu_drill_detail.h"
#include "coop/net/session.h"
#include "coop/permissions/grants_core.h"
#include "coop/player/roster_ledger.h"
#include "coop/session/local_grants.h"
#include "coop/session/net_pump.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/spawn_menu.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/world/game_mode.h"
#include "ui/host_tools/spawn_menu_strip.h"
#include "ui/host_tools/spawn_menu_tools.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ui/pause_menu_state.h"

#include <windows.h>

#include <string>

namespace coop::dev::spawn_menu_drill {
namespace {

using namespace detail;

namespace CH    = coop::cheats;
namespace DC    = coop::dev::drill_chat;
namespace G     = coop::permissions::grants;
namespace GM    = ue_wrap::game_mode;
namespace GW    = coop::dev::game_window;
namespace LG    = coop::session::local_grants;
namespace R     = ue_wrap::reflection;
namespace RV    = coop::rig_verdict;
namespace SM    = ue_wrap::spawn_menu;
namespace Strip = ui::host_tools::spawn_menu_strip;
namespace Tools = ui::host_tools::spawn_menu_tools;

enum class Arm : uint8_t { Off, Story, Sandbox };

Arm ArmNow() {
    static const Arm arm = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::spawn_menu_drill);
        return v == "sandbox" ? Arm::Sandbox : v == "story" ? Arm::Story : Arm::Off;
    }();
    return arm;
}

// ---- the client's steps -----------------------------------------------------------------------------------------

// The guest's own Sandbox menu: the game's, whatever the host allows. Sub 1..8.
bool GuestsOwnMenu() {
    if (g.sub <= 4) {
        if (Press(1)) Sub(5);
        return false;
    }
    if (g.sub == 5) {
        if (!Opened("the guest's own menu")) return false;
        if (Strip::CountButton()) return Fail("the guest's own menu carries the strip");
        bool half = false;
        if (!ToolHalf(half)) return false;
        if (!half) return Fail("the guest's own menu lost its toolgun half");
        const uint32_t bodies = Bodies();
        if (!SpawnCube()) return false;
        if (Bodies() != bodies + 1) return Fail("the guest's click in his own menu did not run in his game");
        Sub(6);
        return false;
    }
    if (!ReleaseKey(6)) return false;
    return Closed("the guest's own release");
}

bool SandboxClient() {
    switch (g.step) {
    case 1:   // by default: the switch is not offered, the menu is the game's
        if (g.sub == 0) {
            if (Bits(true, false)) {
                if (Tools::OfferedNow()) return Fail("the switch is offered to a guest in Sandbox");
                Sub(1);
            }
            return false;
        }
        return GuestsOwnMenu();
    case 2:   // cheats allowed: no strip still
        if (g.sub == 0) {
            if (Bits(true, true)) Sub(1);
            return false;
        }
        return GuestsOwnMenu();
    case 3:   // the host's strip: five born at the host arrive here
        if (g.sub == 0) {
            g.born = CountRow();
            DC::Say("smd base");
            g.ticks = 0;
            Sub(1);
            return false;
        }
        return Holds(g.born + 5, "the host's five");
    default: return false;
    }
}

bool StoryClient() {
    switch (g.step) {
    case 1:   // the switch off: nothing opens, and a guest without the right is not offered it
        if (g.sub == 0) {
            if (Bits(false, false)) {
                if (Tools::OfferedNow()) return Fail("the switch is offered to a guest without the Sandbox menu");
                Sub(1);
            }
            return false;
        }
        if (g.sub <= 4) {
            if (Press(1)) Sub(5);
            return false;
        }
        if (g.sub == 5) {
            if (SM::Visible()) return Fail("the key opened the menu in story mode with the switch off");
            Sub(6);
            return false;
        }
        if (!ReleaseKey(6)) return false;
        return Closed("with the switch off");
    case 2:   // the host's own switch: nothing for this peer
        return true;
    case 3:   // Count 5 at this guest
        if (g.sub == 0) {
            g.born = CountRow();
            DC::Say("smd base");
            g.ticks = 0;
            Sub(1);
            return false;
        }
        return Holds(g.born + 5, "the host's five at this guest");
    case 4:   // allowed: his switch opens a trimmed menu whose click is the host's
        if (g.sub == 0) {
            if (Bits(true, true)) {
                if (!Tools::OfferedNow()) return Fail("the switch is not offered to a guest with the Sandbox menu");
                Tools::SetSwitch(true);
                Sub(1);
            }
            return false;
        }
        if (g.sub <= 2) {
            if (Drained(1)) Sub(3);
            return false;
        }
        if (g.sub <= 6) {
            if (Press(3)) Sub(7);
            return false;
        }
        if (g.sub == 7) {
            if (!Opened("the guest's switch")) return false;
            bool half = false;
            if (!ToolHalf(half)) return false;
            if (half) return Fail("the guest's menu shows its toolgun half");
            int total = 0, drawn = 0;
            RefusedSlots(total, drawn);
            if (!total) return Invalid("the menu lists no row a player is not offered");
            if (drawn) return Fail(std::to_string(drawn) + " refused rows are drawn in the guest's menu");
            CallFilterList();   // what a tab's press runs: the page is laid out again
            RefusedSlots(total, drawn);
            if (drawn) return Fail(std::to_string(drawn) + " refused rows are drawn after the page was laid out again");
            const R::FName spawner = ToolgunSpawn();
            const uint32_t bodies = Bodies();
            if (!AltClickCube()) return false;
            const R::FName after = ToolgunSpawn();
            if (after.ComparisonIndex != spawner.ComparisonIndex || after.Number != spawner.Number)
                return Fail("an Alt-click set the guest's toolgun spawner");
            if (Bodies() != bodies) return Fail("an Alt-click spawned in the guest's game");
            UE_LOGI("%s client guest menu: %d refused rows collapsed, Alt-click dropped", kTag, total);
            g.born = CountRow();
            if (!SpawnCube()) return false;
            if (Bodies() != bodies) return Fail("the guest's click ran in his own game");
            g.ticks = 0;
            Sub(8);
            return false;
        }
        if (g.sub == 8) {
            if (Holds(g.born + 1, "the click's one prop")) Sub(9);
            return false;
        }
        if (!ReleaseKey(9)) return false;
        return Closed("the guest's release");
    case 5:   // the right going closes the open menu
        if (g.sub == 0) {
            if (Bits(true, true)) Sub(1);
            return false;
        }
        if (g.sub <= 4) {
            if (Press(1)) Sub(5);
            return false;
        }
        if (g.sub == 5) {
            if (!Opened("before the denial")) return false;
            DC::Say("smd open");
            Sub(6);
            return false;
        }
        if (g.sub == 6) {
            // The bits are in and their observers have run, so whatever closes the menu has.
            if (!LG::Has(G::Projected::SandboxMenu)) {
                if (!Closed("after the denial")) return false;
                Sub(7);
            } else if (Late(kEventBoundMs)) {
                Invalid("the denial never reached this player");
            }
            return false;
        }
        return ReleaseKey(7);
    default: return false;
    }
}

int ClientLastStep() { return ArmNow() == Arm::Sandbox ? 3 : 5; }
int HostLastStep() { return ArmNow() == Arm::Sandbox ? 3 : 8; }

void ClientTick() {
    if (g.step == 0) {
        if (!coop::net_pump::HasAnnouncedWorldReady() || !DC::SeenHas("smd go 1")) return;
        if (!ReadKey()) { Invalid("the game binds no plain key to spawnmenu"); return; }
        Step(1);
    }
    if (g.said) {   // this step passed: wait for the next one
        if (g.step >= ClientLastStep()) return;
        if (DC::SeenHas("smd go " + std::to_string(g.step + 1))) Step(g.step + 1);
        return;
    }
    const bool passed = ArmNow() == Arm::Sandbox ? SandboxClient() : StoryClient();
    if (passed && !g.done) {
        DC::Say("smd ok " + std::to_string(g.step));
        g.said = true;
        if (g.step >= ClientLastStep()) End(false, RV::Outcome::Pass, "every step of this peer's script passed");
    }
}

// ---- the host's steps -------------------------------------------------------------------------------------------

// The requests of the client the host has answered, whatever the answer.
uint32_t Asks() {
    uint32_t n = 0;
    for (int r = 0; r < static_cast<int>(coop::net::CheatReason::Count); ++r)
        n += CH::AnsweredFor(kSlot, static_cast<coop::net::CheatReason>(r));
    return n;
}

// What the host puts in force before the client's step runs.
void HostSetUp(int step) {
    if (ArmNow() == Arm::Sandbox) {
        if (step == 1) {
            coop::config::SetForSession(::coop::config_registry::rows::net_allow_player_cheats, "by_mode");
            HostPut("unset");
        } else if (step == 2) {
            HostPut("true");
        }
    } else if (step == 1) {
        coop::config::SetForSession(::coop::config_registry::rows::net_allow_player_cheats, "by_mode");
        HostPut("unset");
    } else if (step == 4) {
        HostPut("true");
    }
    g.born = CountRow();
    g.answered = Asks();
}

// The strip's count turned to 5 and, when `atGuest`, its player to the guest. Sub `s`..`s`+4.
bool SetStrip(int s, bool atGuest) {
    if (g.sub == s) {
        if (!Strip::CountButton()) return Fail("the host's menu has no strip");
        Sub(s + 1);
    } else if (g.sub == s + 1) {
        if (Click(Strip::CountButton(), "the Count button")) Sub(s + 2);
    } else if (g.sub == s + 2) {
        if (Strip::Count() != 5) return NoEffect("a click on Count did not turn it to 5");
        if (!atGuest) return true;
        Sub(s + 3);
    } else if (g.sub == s + 3) {
        if (Click(Strip::TargetButton(), "the Spawn at button")) Sub(s + 4);
    } else if (g.sub == s + 4) {
        if (Strip::Target() != kSlot) return NoEffect("a click on Spawn at did not turn it to the guest");
        return true;
    }
    return false;
}

// The host's click under the strip bears five, told apart by the count before it and the request's own answer. Sub `s`..
bool SpawnFive(int s) {
    if (g.sub == s) {
        g.born = CountRow();
        if (!SpawnCube()) return false;
        Sub(s + 1);
    } else if (g.sub <= s + 2) {
        if (Drained(s + 1)) Sub(s + 3);
    } else if (g.sub == s + 3) {
        const int n = CountRow() - g.born;
        const CH::Status st = CH::LastStatus();
        if (n != 5 || st.done != 5)
            return Fail("Count 5 bore " + std::to_string(n) + " (the request says " + std::to_string(st.done) + ")");
        return true;
    }
    return false;
}

// A click into the search box keeps the menu up past the key's release, until the next press.
bool SearchKeepsTheMenu() {
    if (g.sub <= 3) {
        if (Press(0)) Sub(4);
        return false;
    }
    if (g.sub == 4) {
        if (!Opened("before the search box")) return false;
        Sub(5);
        return false;
    }
    if (g.sub == 5) {
        if (ClickSearchBox()) Sub(6);
        return false;
    }
    if (g.sub == 6) {
        if (!SearchHeld()) return NoEffect("a click on the search box did not put the cursor in it");
        Sub(7);
        return false;
    }
    if (g.sub <= 10) {
        if (ReleaseKey(7)) Sub(11);
        return false;
    }
    if (g.sub == 11) {
        if (!Opened("after the release, with the search box clicked")) return false;
        Sub(12);
        return false;
    }
    if (g.sub <= 15) {
        if (Press(12)) Sub(16);
        return false;
    }
    if (!ReleaseKey(16)) return false;
    return Closed("the release after the next press");
}

// The words on the strip's Spawn at button.
bool TargetLabel(std::wstring& out) {
    void* const button = Strip::TargetButton();
    void* const label = button ? ue_wrap::umg::ChildAt(button, 0) : nullptr;
    return label && ui::mod_settings::calls::GetText(label, L"TextBlock", L"GetText", out);
}

// The chosen player's row is dropped as a departure drops it, and the pump fills the slot again under a new number, as
// it does for the next joiner: the strip is back to "in front of me" and its next click asks nothing at that slot. The
// last step, since the guest's session does not outlive it.
bool DepartedTargetIsForgotten() {
    if (g.sub == 0) {
        if (Strip::Target() != kSlot) return Invalid("the strip no longer aims at the guest");
        g.dropped = coop::roster_ledger::Get(kSlot).playerNo;
        HostPut("unset");   // while the row still names the player
        Sub(1);
        return false;
    }
    if (g.sub <= 2) {
        if (Drained(1)) Sub(3);
        return false;
    }
    if (g.sub == 3) Sub(5);
    if (g.sub == 4) {   // after sub 9: the slot has its next player
        const uint16_t now = coop::roster_ledger::Get(kSlot).playerNo;
        if (now == 0 || now == g.dropped) {
            if (Late(kEventBoundMs)) Invalid("the slot was not filled again");
            return false;
        }
        if (Strip::Target() != coop::net::kCheatInFront) return Fail("the strip aims at the slot's next player");
        Sub(10);
        return false;
    }
    if (g.sub <= 8) {
        if (Press(5)) Sub(9);
        return false;
    }
    if (g.sub == 9) {
        if (!Opened("before the player's row is dropped")) return false;
        // Dropped while the menu is held up: only the strip's own notice of a player leaving can turn the button's words.
        std::wstring before, after;
        if (!TargetLabel(before) || before == Strip::InFrontText()) return Invalid("the Spawn at button does not read the guest's name");
        coop::roster_ledger::ClearRow(kSlot);
        if (Strip::Target() != coop::net::kCheatInFront) return Fail("dropping the player left the strip aimed at them");
        if (!TargetLabel(after)) return Invalid("the Spawn at button could not be read");
        if (after != Strip::InFrontText()) return Fail("the Spawn at button still names a player who left");
        Sub(4);
        return false;
    }
    if (g.sub <= 13) {
        if (SpawnFive(10)) Sub(14);
        return false;
    }
    if (g.sub == 14) {
        if (Strip::LastAsked() != coop::net::kCheatInFront) return Fail("the next click still spawned at that slot");
        Sub(15);
        return false;
    }
    if (!ReleaseKey(15)) return false;
    return Closed("the host's last release");
}

// The host's own part of a step, run while or after the client's: true when it has passed.
bool SandboxHost() {
    switch (g.step) {
    case 1:
        if (Tools::OfferedNow()) return Fail("the switch is offered to the host in Sandbox");
        return true;
    case 2: return true;
    case 3:   // the game's own menu carries the strip
        if (g.sub == 0) {
            if (DC::SeenHas("smd base")) Sub(1);
            return false;
        }
        if (g.sub <= 4) {
            if (Press(1)) Sub(5);
            return false;
        }
        if (g.sub == 5) {
            if (Opened("the host's own menu")) Sub(10);
            return false;
        }
        if (g.sub <= 14) {
            if (SetStrip(10, false)) Sub(20);
            return false;
        }
        if (g.sub <= 23) {
            if (SpawnFive(20)) Sub(30);
            return false;
        }
        if (g.sub <= 31) {
            if (Picture(30, L"spawn-menu-strip-sandbox.png")) Sub(40);
            return false;
        }
        if (!ReleaseKey(40)) return false;
        return Closed("the host's release in Sandbox");
    default: return false;
    }
}

bool StoryHost() {
    switch (g.step) {
    case 1:   // the control: the switch off
        if (g.sub == 0) {
            if (!Tools::OfferedNow()) return Fail("the switch is not offered to the host in story mode");
            Sub(1);
            return false;
        }
        if (g.sub <= 4) {
            if (Press(1)) Sub(5);
            return false;
        }
        if (g.sub == 5) {
            if (SM::Visible()) return Fail("the key opened the menu in story mode with the switch off");
            Sub(6);
            return false;
        }
        if (!ReleaseKey(6)) return false;
        return Closed("with the switch off");
    case 2:   // on: the menu is up while the key is held
        if (g.sub == 0) {
            Tools::SetSwitch(true);
            Sub(1);
            return false;
        }
        if (g.sub <= 2) {
            if (Drained(1)) Sub(3);
            return false;
        }
        if (g.sub <= 6) {
            if (Press(3)) Sub(7);
            return false;
        }
        if (g.sub == 7) {
            if (!Opened("the host's switch")) return false;
            if (!Strip::CountButton()) return Fail("the host's menu has no strip");
            Sub(8);
            return false;
        }
        if (g.sub <= 9) {
            if (Picture(8, L"spawn-menu-strip.png")) Sub(10);
            return false;
        }
        if (!ReleaseKey(10)) return false;
        return Closed("the host's release");
    case 3:   // Count 5 at the guest
        if (g.sub == 0) {
            if (DC::SeenHas("smd base")) Sub(1);
            return false;
        }
        if (g.sub <= 4) {
            if (Press(1)) Sub(5);
            return false;
        }
        if (g.sub == 5) {
            if (Opened("the host's switch")) Sub(10);
            return false;
        }
        if (g.sub <= 14) {
            if (SetStrip(10, true)) Sub(20);
            return false;
        }
        if (g.sub <= 23) {
            if (SpawnFive(20)) Sub(30);
            return false;
        }
        if (g.sub == 30) {
            if (Opened("still held, after the clicks")) Sub(31);
            return false;
        }
        if (!ReleaseKey(31)) return false;
        return Closed("the host's release after the clicks");
    case 4: return true;
    case 5:   // the denial is put while the client holds its menu open
        if (g.sub == 0) {
            if (DC::SeenHas("smd open")) {
                HostPut("false");
                Sub(1);
            }
            return false;
        }
        return true;
    case 6:   // the pause menu takes the menu and keeps its cursor
        if (g.sub <= 3) {
            if (Press(0)) Sub(4);
            return false;
        }
        if (g.sub == 4) {
            if (!Opened("before the pause menu")) return false;
            GW::PostKeyPress(VK_ESCAPE);
            Sub(5);
            return false;
        }
        if (g.sub == 5) {
            if (ui::pause_menu_state::IsPauseMenuOpen()) Sub(6);
            else if (Late(kEventBoundMs)) Invalid("Escape opened no pause menu");
            return false;
        }
        if (g.sub <= 7) {
            if (Drained(6)) Sub(8);
            return false;
        }
        if (g.sub == 8) {
            if (SM::Visible()) return Fail("the menu stayed up under the pause menu");
            if (!CursorShown()) return Fail("the pause menu lost its cursor");
            GW::PostKeyPress(VK_ESCAPE);
            Sub(9);
            return false;
        }
        if (g.sub == 9) {
            if (!ui::pause_menu_state::IsPauseMenuOpen()) Sub(10);
            else if (Late(kEventBoundMs)) Invalid("Escape did not shut the pause menu");
            return false;
        }
        return ReleaseKey(10);
    case 7: return SearchKeepsTheMenu();
    case 8: return DepartedTargetIsForgotten();
    default: return false;
    }
}

void HostTick(coop::net::Session& s) {
    std::string told;
    if (DC::SeenRestOf("smd end FAIL ", &told)) { End(true, RV::Outcome::Fail, "client, " + told); return; }
    if (DC::SeenRestOf("smd end INVALID ", &told)) { End(true, RV::Outcome::Invalid, "client, " + told); return; }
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
        if (!ReadKey()) { Invalid("the game binds no plain key to spawnmenu"); return; }
        Step(1);
    }
    if (!g.said) {
        HostSetUp(g.step);
        DC::Say("smd go " + std::to_string(g.step));
        g.said = true;
        Sub(0);
        return;
    }
    // The host's own part runs first and is held done at sub -1; then the client's word is waited for.
    if (g.sub >= 0) {
        const bool passed = ArmNow() == Arm::Sandbox ? SandboxHost() : StoryHost();
        if (passed && !g.done) Sub(-1);
        return;
    }
    if (g.step <= ClientLastStep() && !DC::SeenHas("smd ok " + std::to_string(g.step))) {
        if (Late(kStepBoundMs)) Invalid("the client never finished the step");
        return;
    }
    // The guest's click and Alt-click of this step: one request answered, one prop born.
    if (ArmNow() == Arm::Story && g.step == 4) {
        if (Asks() != g.answered + 1) {
            Fail("the guest's click was not one request answered by the host");
            return;
        }
        if (CountRow() != g.born + 1) { Fail("the guest's click did not bear one prop at the host"); return; }
    }
    // A guest's click in his own Sandbox menu asks nothing of the host.
    if (ArmNow() == Arm::Sandbox && g.step <= 2 && Asks() != g.answered) {
        Fail("the guest's click in his own Sandbox menu was asked of the host");
        return;
    }
    if (g.step >= HostLastStep()) { End(true, RV::Outcome::Pass, "every step passed on both peers"); return; }
    Step(g.step + 1);
}

}  // namespace

void Tick(coop::net::Session* session) {
    if (ArmNow() == Arm::Off || g.done || !session || !session->running()) return;
    g.host = session->role() == coop::net::Role::Host;
    if (!Watched()) { Invalid("the script gate refused a watch"); return; }
    if (g.host) HostTick(*session);
    else ClientTick();
}

void OnDisconnect() {
    if (ArmNow() != Arm::Off) Reset();
}

}  // namespace coop::dev::spawn_menu_drill

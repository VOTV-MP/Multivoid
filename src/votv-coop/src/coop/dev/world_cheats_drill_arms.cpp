// coop/dev/world_cheats_drill_arms.cpp -- what each arm of the world_cheats drill does on the host, on a guest and alone
// (world_cheats_drill_detail.h). The peers talk in lobby-chat lines that begin "wcd ". A check that a line was NOT said
// waits for the echo of a line of its own first, so every row said before it has been read.

#include "world_cheats_drill_detail.h"

#include "coop/cheats/cheat_request.h"
#include "coop/cheats/cheat_rights.h"
#include "coop/cheats/cheat_run.h"
#include "coop/cheats/item_catalog.h"
#include "coop/cheats/self_teleport.h"
#include "coop/cheats/world_cheats.h"
#include "coop/commands/command_sync.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/dev/freecam.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/permissions/grants_core.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster_ledger.h"
#include "coop/player/shelter_spot.h"
#include "coop/session/join_progress.h"
#include "coop/session/local_grants.h"
#include "coop/session/net_pump.h"
#include "coop/session/teleport_client.h"
#include "coop/world/event_fire_sync.h"
#include "ue_wrap/engine/spawn_menu.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/world/economy.h"
#include "ue_wrap/world/game_mode.h"
#include "ui/host_tools/host_tools_window.h"
#include "ui/host_tools/spawn_menu_strip.h"
#include "ui/host_tools/spawn_menu_tools.h"
#include "ui/menu_key.h"
#include "ui/mod_keys.h"

#include <windows.h>

#include <cmath>
#include <cstring>
#include <vector>

namespace coop::dev::world_cheats_drill::detail {
namespace {

namespace CH    = coop::cheats;
namespace WC    = coop::cheats::world_cheats;
namespace CR    = coop::config_registry;
namespace DC    = coop::dev::drill_chat;
namespace LG    = coop::session::local_grants;
namespace ST    = coop::cheats::self_teleport;
namespace SM    = ue_wrap::spawn_menu;
namespace Strip = ui::host_tools::spawn_menu_strip;
namespace Tools = ui::host_tools::spawn_menu_tools;
namespace W     = ui::host_tools::window;
using coop::permissions::grants::Projected;

constexpr const char* kJoinLine = "Cheats are on in this ";   // its end is "game."
constexpr const char* kSettingLine = "Server setting changed: Cheats";
constexpr const char* kRightLine = "You may use cheats in this ";          // a guest's own right, given
constexpr const char* kLostLine = "You may no longer use cheats in this ";   // and taken

size_t Rows(const char* prefix) {
    std::vector<std::string> rests;
    DC::SeenRestsOf(prefix, &rests);
    return rests.size();
}

int32_t Points() {
    int32_t p = 0;
    ue_wrap::economy::ReadPoints(&p);
    return p;
}

// The drill counts lines in the chat, so this peer's lines on rules and on its own right go there and not to popups.
void LinesToChat() {
    SetRow(CR::rows::ui_messages_rules, "chat");
    SetRow(CR::rows::ui_messages_answers, "chat");
}

bool OwnJoinOver() {
    return coop::net_pump::HasAnnouncedWorldReady() &&
           coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle;
}

bool InWorld() {
    ue_wrap::FVector at{};
    return OwnJoinOver() && LocalAt(at);
}

// A new game puts the host and a guest on one spot at the gate, where a /tp between them moves nobody. The first guest of
// the arms that judge a move goes to the base's bed first, by the game's own teleport.
bool StandsApart() {
    const Arm arm = ArmNow();
    if ((arm != Arm::On && arm != Arm::Off) || coop::players::Registry::Get().LocalPeerId() != 1) return true;
    if (!g.placed) {
        g.placed = true;
        const auto bed = coop::shelter_spot::Choose(coop::players::Registry::Get().Local());
        if (bed.kind != coop::shelter_spot::Kind::Bed) { Invalid("no bed spot to put this guest at"); return false; }
        g.at = {bed.x, bed.y, bed.z};
        if (!coop::teleport_client::ApplyLocally({bed.x, bed.y, bed.z, 0.f, 0.f, 0.f}))
            Invalid("this guest was not put at the bed");
        return false;
    }
    ue_wrap::FVector at{};
    return Wait(LocalAt(at) && std::fabs(at.X - g.at.X) + std::fabs(at.Y - g.at.Y) < 500.f, "this guest at the bed");
}

// True once this guest's join is over, and said to the host as "wcd s<slot> in": a switch moved before that reaches the
// guest as the state it joined with, with no line.
bool ComeIn() {
    if (!Wait(InWorld() && WC::SayChangeLine(), "this guest's join")) return false;
    if (!StandsApart()) return false;
    DC::Say("wcd s" + std::to_string(coop::players::Registry::Get().LocalPeerId()) + " in");
    return true;
}

void OnResult(const coop::net::CheatResultPayload& p) {
    if (p.reason == static_cast<uint8_t>(coop::net::CheatReason::Ok)) ++g.okAnswers;
    else if (p.reason == static_cast<uint8_t>(coop::net::CheatReason::Off)) ++g.offAnswers;
}

void Baselines() {
    g.points = Points();
    g.crowbars = Crowbars();
    g.fires = coop::event_fire_sync::HostFireCount();
}

bool NothingMoved(std::string& why) {
    if (Points() != g.points) why = "the balance moved";
    else if (Crowbars() != g.crowbars) why = "a crowbar was spawned";
    else if (coop::event_fire_sync::HostFireCount() != g.fires) why = "an event fired";
    else return true;
    return false;
}

void ThreeRequests() {
    CH::SpawnItem("crowbar", 1, coop::net::kCheatInFront);
    CH::AddPoints(5);
    CH::FireEvent(kBindEvent);
}

// ---- off: the host, a guest (slot 1) and a third player who reads ------------------------------------------------

void HostOff(coop::net::Session& s) {
    std::string why;
    switch (g.step) {
    case 0:
        if (!Wait(s.IsSlotWorldReady(1) && s.IsSlotWorldReady(2) && DC::SeenHas("wcd s1 in") && DC::SeenHas("wcd s2 in"),
                  "two guests joined"))
            return;
        LabelsSavedOn();
        g.hostSet = true;
        coop::command_sync::Submit("mv group default permission set multivoid.tp true");
        Next();
        return;
    case 1:
        if (!Wait(BindStands(), "the event bind")) return;
        Baselines();
        // The doors first: the red opens the switch they ask, and a door is what it must be caught at.
        if (!HostDoorsRefuse(why) || !LocalDoorsRefuse(why)) { Fail(why); return; }
        if (WC::On()) { Fail("cheats are on with net.cheats off"); return; }
        Next();
        return;
    case 2:
        if (++g.ticks < 3) return;
        if (!CameraStayedShut(why) || !KeysStayTheGames(why) || !NothingMoved(why)) { Fail(why); return; }
        if (!LocalAt(g.at)) { Invalid("the host's place is unread"); return; }
        g.refusals = WC::Refusals();
        coop::command_sync::Submit("tp " + NickOf(1));
        Next();
        return;
    case 3: {
        if (Moved(g.at)) { Fail("/tp moved the host"); return; }
        if (!Wait(WC::Refusals() > g.refusals, "/tp's refusal")) return;
        const ST::Landings o = ST::Outcomes();
        g.landed = o.landed;
        g.landingRefused = o.refused;
        ST::Unstuck();
        Next();
        return;
    }
    case 4: {
        const ST::Landings o = ST::Outcomes();
        if (o.refused > g.landingRefused) { Invalid("Unstuck found no floor here"); return; }
        if (!Wait(o.landed > g.landed, "Unstuck's landing")) return;
        DC::Say("wcd go");
        Next();
        return;
    }
    case 5:
        if (!Wait(DC::SeenHas("wcd s1 done"), "the guest's refusals")) return;
        coop::command_sync::Submit("tphere " + NickOf(1));
        Next();
        return;
    case 6:
        if (!Wait(DC::SeenHas("wcd s1 moved") && DC::SeenHas("wcd s2 read"), "/tphere moving one and telling another")) return;
        Pass("every door refused on the host and a guest, the keys stayed the game's, Unstuck and /tphere worked and a "
             "third player read of it");
        return;
    }
}

// A guest with cheats off tries every door and asks the host three cheats, steps 0..3. True at step 4, all refused.
bool GuestRefused(bool waitForHost) {
    std::string why;
    switch (g.step) {
    case 0:
        if (!ComeIn()) return false;
        LabelsSavedOn();
        CH::SetResultObserver(&OnResult);
        Next();
        return false;
    case 1:
        if (waitForHost && !Wait(DC::SeenHas("wcd go"), "the host's go")) return false;
        if (!Wait(BindStands(), "the event bind")) return false;
        // The arm of the guest's own row asks the switch first, its red being the switch; the other's red is the doors'.
        if (!waitForHost && WC::On()) { Fail("cheats are on for this guest with the host's off"); return false; }
        if (!LocalDoorsRefuse(why)) { Fail(why); return false; }
        if (WC::On()) { Fail("cheats are on for this guest with the host's off"); return false; }
        Next();
        return false;
    case 2:
        if (++g.ticks < 3) return false;
        if (!CameraStayedShut(why) || !KeysStayTheGames(why)) { Fail(why); return false; }
        ThreeRequests();
        Next();
        return false;
    case 3:
        if (g.okAnswers > 0) { Fail("the host ran a guest's cheat with cheats off"); return false; }
        if (!Wait(g.offAnswers == 3, "three requests answered Off")) return false;
        Next();
        return false;
    default:
        return true;
    }
}

void GuestOff() {
    if (!GuestRefused(true)) return;
    switch (g.step) {
    case 4:
        if (!LocalAt(g.at)) { Invalid("this guest's place is unread"); return; }
        coop::command_sync::Submit("tp " + NickOf(0));
        Next();
        return;
    case 5:
        if (Moved(g.at)) { Fail("/tp moved a guest"); return; }
        if (!Wait(DC::SeenHas("Cheats are off in this game."), "/tp's answer")) return;
        DC::Say("wcd s1 done");
        Next();
        return;
    case 6:
        if (!Wait(Moved(g.at), "/tphere moving this guest")) return;
        DC::Say("wcd s1 moved");
        g.done = true;
        return;
    }
}

void ThirdOff() {
    switch (g.step) {
    case 0:
        if (!ComeIn()) return;
        Next();
        return;
    case 1:
        if (!Wait(DC::SeenHas("brought " + NickOf(1) + " to them."), "the line about /tphere")) return;
        DC::Say("wcd s2 read");
        g.done = true;
        return;
    }
}

// ---- on: turned on, used, turned off again ----------------------------------------------------------------------

void HostOn(coop::net::Session& s) {
    switch (g.step) {
    case 0:
        CH::item_catalog::RequestRefresh();
        if (!Wait(s.IsSlotWorldReady(1) && DC::SeenHas("wcd s1 in"), "a guest joined")) return;
        if (WC::On()) { Fail("cheats are on before the host turned them on"); return; }
        g.hostSet = true;
        coop::command_sync::Submit("mv group default permission set multivoid.tp true");
        coop::command_sync::Submit("mv group default permission set multivoid.dev.local.freecam true");
        coop::command_sync::Submit("set net.cheats yes");
        Next();
        return;
    case 1:
        if (!Wait(WC::On() && Rows(kSettingLine) >= 1, "cheats on and the host's line")) return;
        Next();
        return;
    case 2: {
        if (!Wait(DC::SeenHas("wcd s1 got"), "the guest's line on its right")) return;
        const std::string node = "multivoid.dev.local.cheats";
        const std::string head = "mv user #" + std::to_string(coop::roster_ledger::Get(1).playerNo) + " permission ";
        g.userUnset = head + "unset " + node;
        coop::command_sync::Submit(head + "set " + node + " false");
        // The free camera goes with it: the guest is left with nothing in the Tools window.
        coop::command_sync::Submit("mv group default permission unset multivoid.dev.local.freecam");
        Next();
        return;
    }
    case 3:
        if (!Wait(DC::SeenHas("wcd s1 lost"), "the guest's line on losing its right")) return;
        coop::command_sync::Submit(g.userUnset);
        g.userUnset.clear();
        coop::command_sync::Submit("mv group default permission set multivoid.dev.local.freecam true");
        Next();
        return;
    case 4:
        if (!Wait(DC::SeenHas("wcd s1 armed"), "the guest's camera, switch and window")) return;
        coop::command_sync::Submit("set net.cheats no");
        Next();
        return;
    case 5:
        if (!Wait(DC::SeenHas("wcd s1 fell"), "everything ending on the guest")) return;
        if (WC::On()) { Fail("cheats are still on on the host"); return; }
        if (CH::rights::SenderMayCheat(s, 1)) { Fail("the guest still holds the cheat tools"); return; }
        if (Rows(kSettingLine) != 2) { Fail("the host did not read one line for each change"); return; }
        Pass("on for both, the guest was told its right, its loss and its return, the loss closed its Tools window and left "
             "it the key, points, /tp and the camera worked; off ended the camera, the switch, the window and the bits with "
             "no word on the right");
        return;
    }
}

void GuestOn() {
    switch (g.step) {
    case 0:
        if (!ComeIn()) return;
        CH::SetResultObserver(&OnResult);
        Next();
        return;
    case 1:
        if (!Wait(WC::On() && LG::Has(Projected::Cheats) && LG::Has(Projected::SandboxMenu) &&
                      LG::Has(Projected::Freecam) && LG::Has(Projected::Tp),
                  "cheats on with this guest's bits"))
            return;
        Next();
        return;
    case 2:
        if (!Wait(Rows(kSettingLine) >= 1, "the line that cheats went on")) return;
        if (Rows(kSettingLine) > 1) { Fail("the change was said twice"); return; }
        Next();
        return;
    case 3:
        if (!Wait(Rows(kRightLine) >= 1, "the line that this guest may use cheats")) return;
        if (Rows(kRightLine) > 1 || Rows(kLostLine) != 0) { Fail("the guest's right was said twice, or as lost"); return; }
        if (!ui::menu_key::OnPress(ui::mod_keys::CheatMenuVk(), true)) {
            Fail("the menu key was not taken from a guest with the right");
            return;
        }
        Next();
        return;
    case 4:
        if (!Wait(W::IsOpen(), "the Tools window at the menu key")) return;
        DC::Say("wcd s1 got");
        Next();
        return;
    case 5:
        if (!Wait(!LG::Has(Projected::Cheats) && !LG::Has(Projected::Freecam) && Rows(kLostLine) >= 1,
                  "the right and the camera taken and the line that says it"))
            return;
        if (!WC::On()) { Fail("the switch went off where only this guest's right was taken"); return; }
        if (Rows(kLostLine) > 1) { Fail("the lost right was said twice"); return; }
        if (W::IsOpen()) { Fail("the Tools window stayed up with nothing of this guest's in it"); return; }
        if (ui::menu_key::OnPress(ui::mod_keys::CheatMenuVk(), true)) {
            Fail("the menu key was taken from a guest with no right");
            return;
        }
        if (std::strcmp(ui::menu_key::DevAnswer(), ui::menu_key::kAnswerNoContent) != 0 || W::IsOpen()) {
            Fail(std::string("a guest with no right pressed the menu key: ") + ui::menu_key::DevAnswer());
            return;
        }
        DC::Say("wcd s1 lost");
        Next();
        return;
    case 6:
        if (!Wait(LG::Has(Projected::Cheats) && LG::Has(Projected::Freecam) && Rows(kRightLine) >= 2,
                  "the right given back and its line"))
            return;
        g.points = Points();
        CH::AddPoints(7);
        Next();
        return;
    case 7:
        if (g.offAnswers > 0) { Fail("the host refused a guest's points with cheats on"); return; }
        if (!Wait(g.okAnswers >= 1 && Points() == g.points + 7, "the points reaching this guest")) return;
        if (!LocalAt(g.at)) { Invalid("this guest's place is unread"); return; }
        coop::command_sync::Submit("tp " + NickOf(0));
        Next();
        return;
    case 8:
        if (!Wait(Moved(g.at), "/tp moving this guest")) return;
        coop::dev::freecam::SetActive(true);
        Next();
        return;
    case 9:
        if (!Wait(coop::dev::freecam::IsActive() && Tools::OfferedNow(), "the camera flying and the switch offered")) return;
        Tools::SetSwitch(true);
        W::Open();
        Next();
        return;
    case 10:
        if (!Wait(Tools::Read().on && W::IsOpen(), "the switch armed and the window up")) return;
        DC::Say("wcd s1 armed");
        Next();
        return;
    case 11:
        if (!Wait(!WC::On() && !LG::Has(Projected::Cheats), "cheats going off")) return;
        if (++g.ticks < 3) return;
        if (coop::dev::freecam::IsActive()) { Fail("the camera still flies"); return; }
        if (Tools::Read().on) { Fail("the spawn menu switch is still armed"); return; }
        if (W::IsOpen()) { Fail("the Tools window is still up"); return; }
        if (LG::Has(Projected::SandboxMenu) || LG::Has(Projected::Freecam) || LG::Has(Projected::Tp)) {
            Fail("a cheat grant bit stands with cheats off");
            return;
        }
        if (!Wait(Rows(kSettingLine) >= 2, "the line that cheats went off")) return;
        DC::Say("wcd s1 quiet");
        Next();
        return;
    case 12:
        // The echo of its own line: every row said before it has been read, so a line not there was not said.
        if (!Wait(DC::SeenHas("wcd s1 quiet"), "this guest's own line")) return;
        if (Rows(kLostLine) != 1 || Rows(kRightLine) != 2) { Fail("the switch going off was told as a right lost or given"); return; }
        DC::Say("wcd s1 fell");
        g.done = true;
        return;
    }
}

// ---- own: a guest whose own ini says on -------------------------------------------------------------------------

void HostOwn(coop::net::Session& s) {
    switch (g.step) {
    case 0:
        if (!Wait(s.IsSlotWorldReady(1), "a guest in the world")) return;
        if (WC::On()) { Fail("the host's cheats are on"); return; }
        Next();
        return;
    case 1:
        if (!Wait(DC::SeenHas("wcd s1 done"), "the guest's refusals")) return;
        if (CH::rights::SenderMayCheat(s, 1)) { Fail("the guest holds the cheat tools"); return; }
        Pass("a guest whose own ini says on was refused every act");
        return;
    }
}

void GuestOwn() {
    if (!GuestRefused(false)) return;
    DC::Say("wcd s1 done");
    g.done = true;
}

// ---- join: one guest joins while on, one while it goes off ------------------------------------------------------

void HostJoin(coop::net::Session& s) {
    switch (g.step) {
    case 0:
        if (s.connectedPeerCount() > 0 || s.pendingPeerCount() > 0) { Invalid("a guest was here before cheats went on"); return; }
        {
            ue_wrap::FVector at{};
            if (!Wait(LocalAt(at), "the host's world")) return;
        }
        g.hostSet = true;
        coop::command_sync::Submit("set net.cheats yes");
        Next();
        return;
    case 1:
        if (!Wait(DC::SeenHas("wcd s1 first"), "the first guest's join")) return;
        Next();
        return;
    case 2:
        if (s.IsSlotWorldReady(2)) { Invalid("the second guest was in the world before cheats went off"); return; }
        if (!Wait(s.IsSlotReady(2), "the second guest's lanes")) return;
        // The host's tick after this one, in the same frame, sends him the settings snapshot with cheats on; the change
        // goes a frame later, so that it reaches him as a change while his world loads.
        if (++g.ticks < 2) return;
        coop::command_sync::Submit("set net.cheats no");
        Next();
        return;
    case 3:
        if (!Wait(DC::SeenHas("wcd s1 off") && DC::SeenHas("wcd s2 second"), "both guests' lines")) return;
        Pass("the first guest read the join line once, the second joined as it went off and read neither line");
        return;
    }
}

void FirstJoin() {
    switch (g.step) {
    case 0:
        if (!Wait(InWorld() && WC::On(), "this guest's join with cheats on")) return;
        DC::Say("wcd s1 mark");
        Next();
        return;
    case 1:
        if (!Wait(DC::SeenHas("wcd s1 mark"), "this guest's own line")) return;
        if (Rows(kJoinLine) != 1) { Fail("the join line was read " + std::to_string(Rows(kJoinLine)) + " times, not once"); return; }
        if (Rows(kSettingLine) != 0) { Fail("a setting line was read at the join"); return; }
        DC::Say("wcd s1 first");
        Next();
        return;
    case 2:
        if (!Wait(!WC::On() && Rows(kSettingLine) >= 1, "the line that cheats went off")) return;
        if (Rows(kSettingLine) != 1 || Rows(kJoinLine) != 1) { Fail("more than one line for the change"); return; }
        DC::Say("wcd s1 off");
        g.done = true;
        return;
    }
}

void SecondJoin() {
    switch (g.step) {
    case 0:
        if (!Wait(InWorld(), "this guest's world")) return;
        DC::Say("wcd s2 mark");
        Next();
        return;
    case 1:
        if (!Wait(DC::SeenHas("wcd s2 mark"), "this guest's own line")) return;
        if (WC::On()) { Fail("cheats are on for a guest who joined as they went off"); return; }
        if (Rows(kJoinLine) != 0 || Rows(kSettingLine) != 0) { Fail("a line about cheats was read at this join"); return; }
        DC::Say("wcd s2 second");
        g.done = true;
        return;
    }
}

// ---- sandbox: off in a Sandbox game -----------------------------------------------------------------------------

// The strip is the host's own: a guest's menu never has one, so it is judged here, on the menu the Sandbox game opens.
void HostSandbox(coop::net::Session& s) {
    void* const player = coop::players::Registry::Get().Local();
    switch (g.step) {
    case 0:
        if (!Wait(s.IsSlotWorldReady(1) && DC::SeenHas("wcd s1 in"), "a guest joined")) return;
        if (ue_wrap::game_mode::ReadLocal() != ue_wrap::game_mode::kSandbox) {
            Invalid("not a Sandbox world: start the host with --host-fresh and new_game_mode=sandbox");
            return;
        }
        if (WC::On()) { Fail("cheats are on with net.cheats off"); return; }
        if (!SM::Open(player)) { Invalid("the Sandbox menu did not open"); return; }
        Next();
        return;
    case 1:
        if (++g.ticks < 3) return;
        Strip::OnMenuShown();
        if (Strip::CountButton()) { Fail("the strip stands on the menu with cheats off"); return; }
        g.hostSet = true;
        coop::command_sync::Submit("set net.cheats yes");
        Next();
        return;
    case 2:
        if (!Wait(WC::On(), "cheats on")) return;
        Strip::OnMenuShown();
        if (!Strip::CountButton()) { Fail("no strip on the menu with cheats on"); return; }
        coop::command_sync::Submit("set net.cheats no");
        Next();
        return;
    case 3:
        if (!Wait(!WC::On(), "cheats off again")) return;
        if (Strip::CountButton()) { Fail("the strip stayed on the menu when cheats went off"); return; }
        SM::Close(player);
        Pass("in a Sandbox game the menu had no strip with cheats off, one with them on, and lost it with off");
        return;
    }
}

}  // namespace

void HostTick(coop::net::Session& s) {
    DC::SeenHas("wcd ");   // the history of the chat's rows starts with the first read
    if (g.step == 0 && g.stepAt == 0) LinesToChat();
    switch (ArmNow()) {
        case Arm::Off:     HostOff(s); return;
        case Arm::On:      HostOn(s); return;
        case Arm::Own:     HostOwn(s); return;
        case Arm::Join:    HostJoin(s); return;
        case Arm::Sandbox: HostSandbox(s); return;
        default:           return;
    }
}

void PeerTick(coop::net::Session&) {
    DC::SeenHas("wcd ");
    if (g.step == 0 && g.stepAt == 0) LinesToChat();
    const uint8_t slot = coop::players::Registry::Get().LocalPeerId();
    if (slot == coop::players::kPeerIdUnknown) return;
    const bool first = slot == 1;
    switch (ArmNow()) {
        case Arm::Off:     if (first) GuestOff(); else ThirdOff(); return;
        case Arm::On:      GuestOn(); return;
        case Arm::Own:     GuestOwn(); return;
        case Arm::Join:    if (first) FirstJoin(); else SecondJoin(); return;
        case Arm::Sandbox: if (g.step == 0 && ComeIn()) Next(); return;   // the host judges alone
        default:           return;
    }
}

void SoloTick() {
    namespace WI = ue_wrap::world_identity;
    std::string why;
    switch (g.step) {
    case 0: {
        ue_wrap::FVector at{};
        if (!Wait(SoloWorldSaid() && WI::CurrentWorldKind() == WI::WorldKind::Gameplay && LocalAt(at), "a solo world")) return;
        LabelsSavedOn();
        Next();
        return;
    }
    case 1:
        if (!Wait(BindStands(), "the event bind")) return;
        if (WC::On()) { Fail("cheats are on with net.cheats off"); return; }
        Baselines();
        if (!HostDoorsRefuse(why) || !LocalDoorsRefuse(why)) { Fail(why); return; }
        Next();
        return;
    case 2:
        if (++g.ticks < 3) return;
        if (!CameraStayedShut(why) || !KeysStayTheGames(why) || !NothingMoved(why)) { Fail(why); return; }
        // Alone, the ask a tool makes is told no as well.
        CH::SpawnItem("crowbar", 1, coop::net::kCheatInFront,
                      [](coop::net::CheatReason r) { g.told = static_cast<int>(r); });
        Next();
        return;
    case 3:
        if (!Wait(g.told >= 0, "the answer to the ask")) return;
        if (g.told != static_cast<int>(coop::net::CheatReason::Off) || Crowbars() != g.crowbars) {
            Fail("alone with cheats off, a tool's ask was not told no");
            return;
        }
        SetRow(CR::rows::net_cheats, "1");
        Next();
        return;
    case 4: {
        if (!Wait(WC::On(), "cheats going on alone")) return;
        CH::Request points;
        points.op = coop::net::CheatOp::Points;
        points.amount = 7;
        if (CH::Run(points, 0).reason != coop::net::CheatReason::Ok || Points() != g.points + 7) {
            Fail("points were not added alone with cheats on");
            return;
        }
        if (!ui::menu_key::OnPress(ui::mod_keys::CheatMenuVk(), true)) { Fail("the menu key was not taken with cheats on"); return; }
        Next();
        return;
    }
    case 5:
        if (!Wait(W::IsOpen(), "the Tools window")) return;
        SetRow(CR::rows::net_cheats, "0");
        Next();
        return;
    case 6:
        if (!Wait(!WC::On() && !W::IsOpen(), "cheats going off and the window with them")) return;
        Pass("alone: off refused every door, told a tool's ask no and left the keys to the game; on ran points and F1; "
             "off closed the window");
        return;
    }
}

}  // namespace coop::dev::world_cheats_drill::detail

// coop/dev/world_cheats_drill_acts.cpp -- the cheat doors the world_cheats drill knocks on, and what they need standing
// (world_cheats_drill_detail.h). A door is judged by the switch's own refusal count around the call: one that does not
// ask the switch leaves the count where it was.

#include "world_cheats_drill_detail.h"

#include "coop/cheats/cheat_run.h"
#include "coop/cheats/self_teleport.h"
#include "coop/cheats/world_cheats.h"
#include "coop/commands/command_sync.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/dev_gate.h"
#include "coop/dev/event_force.h"
#include "coop/dev/event_trigger.h"
#include "coop/dev/force_weather.h"
#include "coop/dev/freecam.h"
#include "coop/dev/object_overlay.h"
#include "coop/dev/pos_hud.h"
#include "coop/dev/restore_vitals.h"
#include "coop/dev/set_clock.h"
#include "coop/dev/spawn_npc.h"
#include "coop/net/protocol.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster_ledger.h"
#include "coop/session/teleport_client.h"
#include "coop/text/utf8_codec.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ui/event_binds.h"
#include "ui/host_tools/host_tools_window.h"
#include "ui/host_tools/spawn_menu_tools.h"
#include "ui/menu_key.h"
#include "ui/mod_keys.h"

#include <windows.h>

#include <cmath>

namespace coop::dev::world_cheats_drill::detail {
namespace {

namespace CH = coop::cheats;
namespace WC = coop::cheats::world_cheats;
namespace CR = coop::config_registry;
namespace EB = ui::event_binds;
namespace R  = ue_wrap::reflection;

constexpr float kMovedCm = 200.f;

// True when the call of `act` was refused by the switch; else false with `why` naming the door.
template <class Act>
bool Refused(const char* what, Act act, std::string& why) {
    const uint32_t before = WC::Refusals();
    act();
    if (WC::Refusals() != before) return true;
    why = std::string(what) + " did not ask the switch";
    return false;
}

bool RunRefused(CH::Request r, const char* what, std::string& why) {
    CH::Outcome o;
    if (!Refused(what, [&] { o = CH::Run(r, 0); }, why)) return false;
    if (o.reason == coop::net::CheatReason::Off) return true;
    why = std::string(what) + " was not answered Off";
    return false;
}

template <class Row>
void Keep(std::vector<std::pair<const Row*, std::string>>& written, const Row& row, const char* value) {
    bool kept = false;
    for (const auto& [r, was] : written) kept = kept || r == &row;
    if (!kept) written.emplace_back(&row, coop::config::BelowSessionText(*row.row));
    coop::config::SetValue(row, value);
}

}  // namespace

void SetRow(const CR::FlagRow& row, const char* value) { Keep(g.written, row, value); }
void SetRow(const CR::EnumRow& row, const char* value) { Keep(g.writtenChoices, row, value); }

void LabelsSavedOn() {
    SetRow(CR::rows::devkeys, "1");
    coop::dev_gate::ReadDevKeys();
    SetRow(CR::rows::object_overlay, "1");
}

bool BindStands() {
    if (!g.bindsSaved) {
        g.savedBinds = EB::DevSaveBinds();
        g.bindsSaved = true;
        EB::ClearEventBind(kBindEvent);
        EB::BeginEventBindCapture(kBindEvent);
        EB::RecordEventBindKey(kBindKey, 0);
    }
    return !EB::EventBindText(kBindEvent).empty();
}

bool HostDoorsRefuse(std::string& why) {
    CH::Request spawn;
    spawn.op = coop::net::CheatOp::SpawnItem;
    spawn.name = "crowbar";
    CH::Request points;
    points.op = coop::net::CheatOp::Points;
    points.amount = 5;
    CH::Request event;
    event.op = coop::net::CheatOp::Event;
    event.name = kBindEvent;
    return RunRefused(spawn, "the host's item spawn", why) && RunRefused(points, "the host's points", why) &&
           RunRefused(event, "the host's event", why);
}

bool LocalDoorsRefuse(std::string& why) {
    namespace D = coop::dev;
    const auto& events = D::event_trigger::Events();
    if (events.empty()) {
        why = "the event list is empty";
        return false;
    }
    const bool doors =
        Refused("the kerfur spawn", [] { D::spawn_npc::SpawnKerfurOmega(); }, why) &&
        Refused("the killer wisp on a client", [] { D::spawn_npc::SpawnKillerWispOnClient(); }, why) &&
        Refused("the killer wisp", [] { D::spawn_npc::SpawnKillerWisp(); }, why) &&
        Refused("the vent crawler", [] { D::spawn_npc::SpawnVentCrawler(); }, why) &&
        Refused("the geom octa", [] { D::spawn_npc::SpawnGeomOcta(); }, why) &&
        Refused("the eyer", [] { D::spawn_npc::SpawnEyer(); }, why) &&
        Refused("the free camera's teleport", [] { D::freecam::DevTeleport(); }, why) &&
        Refused("the clock set", [] { D::set_clock::SetClock(1, 12, 0); }, why) &&
        Refused("the forced event", [] { D::event_force::ForceNow(kBindEvent); }, why) &&
        Refused("the event trigger", [&] { D::event_trigger::Trigger(events.front()); }, why) &&
        Refused("the snow", [] { D::force_weather::SetSnow(true); }, why) &&
        Refused("the vitals restore", [] { D::restore_vitals::Restore(); }, why) &&
        Refused("one player's vitals restore", [] { D::restore_vitals::RestoreFor(1); }, why) &&
        Refused("the teleport to a player", [] { CH::self_teleport::ToPlayer(1); }, why) &&
        Refused("bringing everyone here", [] { coop::teleport_client::TeleportClientsToHost(); }, why) &&
        Refused("the position readout", [] { D::pos_hud::SetVisible(true); }, why);
    if (!doors) return false;
    if (D::pos_hud::IsVisible()) why = "the position readout is up";
    else if (D::object_overlay::IsEnabled()) why = "object labels saved as on draw";
    else if (ui::host_tools::spawn_menu_tools::OfferedNow()) why = "the spawn menu switch is offered";
    else {
        g.refusals = WC::Refusals();
        D::freecam::SetActive(true);
        return true;
    }
    return false;
}

bool CameraStayedShut(std::string& why) {
    if (coop::dev::freecam::IsActive()) why = "the free camera flies";
    else if (WC::Refusals() == g.refusals) why = "the free camera did not ask the switch";
    else return true;
    return false;
}

bool KeysStayTheGames(std::string& why) {
    if (ui::menu_key::OnPress(ui::mod_keys::CheatMenuVk(), true)) why = "the menu key was taken from the game";
    else if (ui::host_tools::window::IsOpen()) why = "the Tools window is up";
    else if (EB::PressEventBindKey(kBindKey, 0, false)) why = "the bound event key was taken from the game";
    else return true;
    return false;
}

bool LocalAt(ue_wrap::FVector& out) {
    void* const player = coop::players::Registry::Get().Local();
    return player && ue_wrap::engine::TryGetActorLocation(player, out);
}

bool Moved(const ue_wrap::FVector& from) {
    ue_wrap::FVector now{};
    if (!LocalAt(now)) return false;
    return std::fabs(now.X - from.X) + std::fabs(now.Y - from.Y) + std::fabs(now.Z - from.Z) > kMovedCm;
}

int Crowbars() {
    int n = 0;
    for (void* o : R::FindObjectsByClass(L"prop_crowbar_C"))
        if (o && R::IsLive(o) && !R::NameStartsWith(R::NameOf(o), L"Default__")) ++n;
    return n;
}

std::string NickOf(int slot) { return coop::text::ToUtf8(coop::roster_ledger::DisplayName(slot)); }

void CleanUp() {
    for (const auto& [row, was] : g.written) coop::config::SetValue(*row, was.c_str());
    g.written.clear();
    for (const auto& [row, was] : g.writtenChoices) coop::config::SetValue(*row, was.c_str());
    g.writtenChoices.clear();
    coop::dev_gate::ReadDevKeys();
    if (g.bindsSaved) EB::DevRestoreBinds(g.savedBinds);
    g.bindsSaved = false;
    if (!g.userUnset.empty()) coop::command_sync::Submit(g.userUnset);
    g.userUnset.clear();
    if (!g.hostSet) return;
    g.hostSet = false;
    coop::command_sync::Submit("reset net.cheats");
    coop::command_sync::Submit("mv group default permission unset multivoid.tp");
    coop::command_sync::Submit("mv group default permission unset multivoid.dev.local.freecam");
}

}  // namespace coop::dev::world_cheats_drill::detail

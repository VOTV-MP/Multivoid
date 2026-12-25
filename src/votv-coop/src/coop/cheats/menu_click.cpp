// coop/cheats/menu_click.cpp -- see coop/cheats/menu_click.h.

#include "coop/cheats/menu_click.h"

#include "coop/cheats/cheat_request.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/dev_gate.h"
#include "coop/notice/hint_feed.h"
#include "coop/permissions/grants_core.h"
#include "coop/player/level_visit.h"
#include "coop/session/local_grants.h"
#include "coop/text/utf8_codec.h"
#include "coop/world/shared_births.h"  // IsShared
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/spawn_menu.h"
#include "ue_wrap/world/votv_lib.h"

#include <cstring>

namespace coop::cheats::menu_click {
namespace {

namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;

void* g_spawnFn = nullptr;   // ui_spawnmenu_C::spawn, as last seen calling the verb

bool IsMenuSpawn(void* fn) {
    static const R::FName s_spawn = ue_wrap::fname_utils::StringToFName(L"spawn");
    const R::FName& n = R::NameOf(fn);
    if (n.ComparisonIndex != s_spawn.ComparisonIndex || n.Number != s_spawn.Number) return false;
    void* const owner = R::OuterOf(fn);
    return owner && R::NameEquals(R::NameOf(owner), L"ui_spawnmenu_C");
}

// The dev red arm (spawn_menu_break=ask): a guest's click is left to run here, and the spawn menu drill's step for it
// must fail. It acts only in a process the test rig started, which carries the run's epoch.
bool AskBroken() {
    static const bool broken = [] {
        if (coop::config::ResolveEnum(coop::config_registry::rows::spawn_menu_break) != "ask") return false;
        if (coop::config::ReadEnv("VOTVCOOP_CAN_EPOCH").empty()) {
            UE_LOGW("menu_click: spawn_menu_break=ask is ignored outside a process the test rig started");
            return false;
        }
        return true;
    }();
    return broken;
}

// Whether the row spawns a shared thing, a creature or a listed world actor, told by the class the game's list names
// for it.
bool RowIsShared(const sg::Call& call, const R::FName& row) {
    ue_wrap::votv_lib::PropObject obj;
    return call.object && ue_wrap::votv_lib::PropToObject(row, call.object, obj) &&
           coop::shared_births::IsShared(obj.objectClass);
}

// The red arm (dev row cheat_creature_ask_off=menu): the click is asked as before the point, in front of this player, and
// the game's own menu is left alone.
bool PointAskOff() {
    static const bool off = coop::config::ResolveEnum(coop::config_registry::rows::cheat_creature_ask_off) == "menu";
    return off;
}

}  // namespace

bool FromMenu(const sg::Call& call) {
    if (!call.callerFunction) return false;
    if (call.callerFunction == g_spawnFn) return true;
    if (!IsMenuSpawn(call.callerFunction)) return false;
    g_spawnFn = call.callerFunction;
    return true;
}

void* SpawnFn() { return g_spawnFn; }

bool Row(const sg::Call& call, R::FName& out) {
    static void* sFn = nullptr;
    static int32_t sPropOff = -1;
    static bool sSaid = false;
    if (call.function != sFn) {
        sFn = call.function;
        sPropOff = R::FindParamOffset(call.function, L"prop");
    }
    if (sPropOff < 0 || !call.locals) {
        if (!sSaid) {
            sSaid = true;
            UE_LOGW("menu_click: the spawn verb's prop parameter is not found -- the menu's row is not read (said once)");
        }
        return false;
    }
    out = *reinterpret_cast<const R::FName*>(call.locals + sPropOff);
    return true;
}

bool Pin(const sg::Call& call, ue_wrap::FTransform& out) {
    static void* sFn = nullptr;
    static int32_t sPinOff = -1;
    static bool sSaid = false;
    if (call.function != sFn) {
        sFn = call.function;
        sPinOff = R::FindParamOffset(call.function, L"InputPin");
    }
    if (sPinOff < 0 || !call.locals) {
        if (!sSaid) {
            sSaid = true;
            UE_LOGW("menu_click: the spawn verb's InputPin is not found -- the menu's point is not read (said once)");
        }
        return false;
    }
    std::memcpy(&out, call.locals + sPinOff, sizeof(out));
    return true;
}

Vehicle VehicleOf(const sg::Call& call, const R::FName& row) {
    ue_wrap::votv_lib::PropObject obj;
    if (!call.object || !ue_wrap::votv_lib::PropToObject(row, call.object, obj) || !obj.objectClass) return Vehicle::None;
    void* atvCls = ue_wrap::object_index::ClassByName(L"ATV_C");
    if (!atvCls || !R::IsDescendantOfAny(obj.objectClass, &atvCls, 1)) return Vehicle::None;
    return R::NameEquals(R::NameOf(obj.objectClass), L"car1_witch_C") ? Vehicle::WitchBroom : Vehicle::Atv;
}

std::string RowName(const R::FName& row) { return coop::text::ToUtf8(R::ToString(row)); }

sg::Verdict OnGuestClick(const sg::Call& call) {
    // In another map nothing is asked: what a guest's menu makes there is his own, and the host cannot make it for him.
    if (coop::level_visit::Visiting()) return sg::Verdict::Run;
    // Only a client of a running session is a guest.
    if (coop::dev_gate::Allowed() || AskBroken()) return sg::Verdict::Run;
    // "We opened it" is the engine layer's own word.
    const bool ours = ue_wrap::spawn_menu::IsOpen();
    R::FName row{};
    // A row that cannot be read cannot be asked for, and our menu's own spawn is not the way round; the game's own menu is
    // not ours to stop.
    if (!Row(call, row)) return ours ? sg::Verdict::Cancel : sg::Verdict::Run;
    if (VehicleOf(call, row) != Vehicle::None) return sg::Verdict::Run;   // the ATV ask's own
    // In the game's own menu only a shared thing is the host's: an item stays the player's own birth there.
    if (!ours && !(!PointAskOff() && coop::session::local_grants::Has(coop::permissions::grants::Projected::Cheats) &&
                   RowIsShared(call, row)))
        return sg::Verdict::Run;
    if (!CanAsk()) {
        coop::hint_feed::Say(StatusLine(HeldBack()), coop::hint_feed::Kind::Refusal);
        UE_LOGI("menu_click: this player's click is held back here (not ready, or too many at once)");
        return sg::Verdict::Cancel;
    }
    ue_wrap::FTransform pin;
    if (!Pin(call, pin)) return ours ? sg::Verdict::Cancel : sg::Verdict::Run;
    const std::string name = RowName(row);
    if (PointAskOff()) {
        SpawnItem(name, 1, coop::net::kCheatInFront);
        return sg::Verdict::Cancel;
    }
    UE_LOGI("menu_click: this player's click on '%s' is asked of the host at (%.0f, %.0f, %.0f)", name.c_str(), pin.TX,
            pin.TY, pin.TZ);
    SpawnItemAt(name, ue_wrap::FVector{pin.TX, pin.TY, pin.TZ},
                ue_wrap::engine::QuatToRotator(pin.RotX, pin.RotY, pin.RotZ, pin.RotW).Yaw);
    return sg::Verdict::Cancel;
}

}  // namespace coop::cheats::menu_click

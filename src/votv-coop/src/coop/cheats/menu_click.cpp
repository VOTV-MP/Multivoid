// coop/cheats/menu_click.cpp -- see coop/cheats/menu_click.h.

#include "coop/cheats/menu_click.h"

#include "coop/cheats/cheat_request.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/dev_gate.h"
#include "coop/net/protocol.h"
#include "coop/notice/hint_feed.h"
#include "coop/session/net_pump.h"
#include "coop/text/utf8_codec.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/engine/spawn_menu.h"
#include "ue_wrap/world/votv_lib.h"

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

Vehicle VehicleOf(const sg::Call& call, const R::FName& row) {
    ue_wrap::votv_lib::PropObject obj;
    if (!call.object || !ue_wrap::votv_lib::PropToObject(row, call.object, obj) || !obj.objectClass) return Vehicle::None;
    void* atvCls = ue_wrap::object_index::ClassByName(L"ATV_C");
    if (!atvCls || !R::IsDescendantOfAny(obj.objectClass, &atvCls, 1)) return Vehicle::None;
    return R::NameEquals(R::NameOf(obj.objectClass), L"car1_witch_C") ? Vehicle::WitchBroom : Vehicle::Atv;
}

std::string RowName(const R::FName& row) { return coop::text::ToUtf8(R::ToString(row)); }

sg::Verdict OnGuestClick(const sg::Call& call) {
    // "We opened it" is the engine layer's own word; only a client of a running session is a guest.
    if (!ue_wrap::spawn_menu::IsOpen() || coop::dev_gate::Allowed() || AskBroken()) return sg::Verdict::Run;
    R::FName row{};
    // A row that cannot be read cannot be asked for, and the guest's own spawn is not the way round.
    if (!Row(call, row)) return sg::Verdict::Cancel;
    if (VehicleOf(call, row) != Vehicle::None) return sg::Verdict::Run;   // the ATV ask's own
    if (!CanAsk()) {
        Status s;
        s.valid = true;
        s.reason = coop::net_pump::IsWorldSettled() ? coop::net::CheatReason::Rate : coop::net::CheatReason::NotReady;
        coop::hint_feed::Say(StatusLine(s), coop::hint_feed::Kind::Refusal);
        UE_LOGI("menu_click: this player's click is held back here (not ready, or too many at once)");
        return sg::Verdict::Cancel;
    }
    const std::string name = RowName(row);
    UE_LOGI("menu_click: this player's click on '%s' is asked of the host", name.c_str());
    SpawnItem(name, 1, coop::net::kCheatInFront);
    return sg::Verdict::Cancel;
}

}  // namespace coop::cheats::menu_click

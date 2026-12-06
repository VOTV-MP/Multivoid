// coop/props/prop_act_run.cpp -- see coop/props/prop_act_run.h.

#include "coop/props/prop_act_run.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"

namespace coop::prop_act_run {

namespace R = ue_wrap::reflection;

bool RunAction(void* prop, uint8_t action, void* player) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(prop), L"actionOptionIndex"));
    return f.valid() && f.Set<void*>(L"player", player) && f.Set<uint8_t>(L"action", action) && ue_wrap::Call(prop, f);
}

void* BodyOf(uint8_t slot) {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(slot);
    void* const body = rp && rp->valid() ? rp->GetActor() : nullptr;
    return body && R::IsLive(body) ? body : nullptr;
}

bool PreOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::prop_act_hostrun_pre_off);
    return s;
}

bool ClientWritersOn() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::prop_act_client_writers_on);
    return s;
}

}  // namespace coop::prop_act_run

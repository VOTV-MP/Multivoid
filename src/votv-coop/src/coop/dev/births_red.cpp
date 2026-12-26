// coop/dev/births_red.cpp -- see coop/dev/births_red.h.

#include "coop/dev/births_red.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "ue_wrap/core/log.h"

#include <string>

namespace coop::dev::births_red {
namespace {

int g_inStep = 0;  // game thread

// Asked at every deferred spawn of a guest's game, so the row is read once.
const std::string& Arm() {
    static const std::string arm = [] {
        std::string v = coop::config::ResolveEnum(coop::config_registry::rows::births_red);
        if (v != "off" && coop::config::ReadEnv("VOTVCOOP_CAN_EPOCH").empty()) {
            UE_LOGW("births: births_red=%hs is ignored outside a process the test rig started", v.c_str());
            v = "off";
        }
        return v;
    }();
    return arm;
}

}  // namespace

bool GuestBears() { return Arm() == "guest"; }
bool LoadStruck() { return Arm() == "load"; }
bool TableStruck() { return Arm() == "table"; }
bool BringsStruck() { return Arm() == "brings"; }
bool HostLeavesOut() { return g_inStep > 0 && Arm() == "host"; }

InStep::InStep() { ++g_inStep; }
InStep::~InStep() { --g_inStep; }

}  // namespace coop::dev::births_red

// coop/dev/show_red.cpp -- see coop/dev/show_red.h.

#include "coop/dev/show_red.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "ue_wrap/core/log.h"

#include <cstdint>
#include <string>

namespace coop::dev::show_red {
namespace {

enum class Arm : uint8_t { None, Mark, NoSend, States, Held, Birth, Reveal, Aged, NoSkin, BornShown, ClimbZero,
                           NoHound, KeepSolid };

bool g_heldArmed = false;

// Asked from hot paths, so the row is read and judged once.
Arm Red() {
    static const Arm arm = [] {
        const std::string v = coop::config::ResolveEnum(coop::config_registry::rows::show_drill_red);
        if (v == "none") return Arm::None;
        if (coop::config::ReadEnv("VOTVCOOP_CAN_EPOCH").empty()) {
            UE_LOGW("show: show_drill_red=%hs is ignored outside a process the test rig started", v.c_str());
            return Arm::None;
        }
        UE_LOGW("show: red arm %hs is on -- a part of the creature shows is broken on purpose", v.c_str());
        if (v == "mark") return Arm::Mark;
        if (v == "nosend") return Arm::NoSend;
        if (v == "states") return Arm::States;
        if (v == "held") return Arm::Held;
        if (v == "birth") return Arm::Birth;
        if (v == "aged") return Arm::Aged;
        if (v == "noskin") return Arm::NoSkin;
        if (v == "bornshown") return Arm::BornShown;
        if (v == "climbzero") return Arm::ClimbZero;
        if (v == "nohound") return Arm::NoHound;
        if (v == "keepsolid") return Arm::KeepSolid;
        return Arm::Reveal;
    }();
    return arm;
}

}  // namespace

bool DrillOn() {
    static const bool on = coop::config::ResolveEnum(coop::config_registry::rows::show_drill) != "off";
    return on;
}

bool MarksOwnRuns() { return Red() == Arm::Mark; }
bool SendsNothing() { return Red() == Arm::NoSend; }
bool DropsStates() { return Red() == Arm::States; }
bool DropsHeld() { return g_heldArmed && Red() == Arm::Held; }
bool DropsBirthActs() { return Red() == Arm::Birth; }
bool RevealsHidden() { return Red() == Arm::Reveal; }
bool PlaysHeldAsSent() { return Red() == Arm::Aged; }
bool LeavesOutSkin() { return DrillOn() && Red() == Arm::NoSkin; }
bool LeavesOutShow() { return DrillOn() && Red() == Arm::NoHound; }
bool BornShown() { return DrillOn() && Red() == Arm::BornShown; }
bool ClimbsFromZero() { return DrillOn() && Red() == Arm::ClimbZero; }
bool RevealsSolid() { return DrillOn() && Red() == Arm::KeepSolid; }

void ArmHeld() { g_heldArmed = true; }

}  // namespace coop::dev::show_red

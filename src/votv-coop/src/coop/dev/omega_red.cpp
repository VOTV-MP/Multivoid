// coop/dev/omega_red.cpp -- see coop/dev/omega_red.h.

#include "coop/dev/omega_red.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "ue_wrap/core/log.h"

#include <cstdint>
#include <string>

namespace coop::dev::omega_red {
namespace {

enum class Arm : uint8_t { None, Row, Looks, Ask, Held, Order, Give, Box };

// Asked from the graph's gate, so the row is read and judged once.
Arm Red() {
    static const Arm arm = [] {
        const std::string v = coop::config::ResolveEnum(coop::config_registry::rows::omega_red);
        if (v == "off") return Arm::None;
        if (coop::config::ReadEnv("VOTVCOOP_CAN_EPOCH").empty()) {
            UE_LOGW("omega: omega_red=%hs is ignored outside a process the test rig started", v.c_str());
            return Arm::None;
        }
        UE_LOGW("omega: red arm %hs is on -- a part of the kerfur Omega's copy is broken on purpose", v.c_str());
        if (v == "row") return Arm::Row;
        if (v == "looks") return Arm::Looks;
        if (v == "held") return Arm::Held;
        if (v == "order") return Arm::Order;
        if (v == "give") return Arm::Give;
        if (v == "box") return Arm::Box;
        return Arm::Ask;
    }();
    return arm;
}

}  // namespace

bool RowOff() { return Red() == Arm::Row; }
bool LooksOff() { return Red() == Arm::Looks || Red() == Arm::Row; }
bool AskOff() { return Red() == Arm::Ask; }
bool HeldOff() { return Red() == Arm::Held; }
bool BindHeldBack() { return Red() == Arm::Order; }
bool GiveOff() { return Red() == Arm::Give; }
bool ContentsWaitOff() { return Red() == Arm::Box; }

}  // namespace coop::dev::omega_red

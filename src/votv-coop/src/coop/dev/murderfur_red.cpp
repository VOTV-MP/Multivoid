// coop/dev/murderfur_red.cpp -- see coop/dev/murderfur_red.h.

#include "coop/dev/murderfur_red.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "ue_wrap/core/log.h"

#include <string>

namespace coop::dev::murderfur_red {
namespace {

Red Read() {
    const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::murderfur_red);
    if (v == "off") return Red::Off;
    UE_LOGW("murderfur: red arm %hs is on -- a part of the murder kerfur's lane is broken on purpose", v.c_str());
    return v == "brain"   ? Red::Brain
           : v == "event" ? Red::Event
           : v == "bind"  ? Red::Bind
           : v == "look"  ? Red::Look
           : v == "aim"   ? Red::Aim
           : v == "claim" ? Red::Claim
           : v == "hit"   ? Red::Hit
           : v == "serve" ? Red::Serve
           : v == "retarget" ? Red::Retarget
           : v == "grave"    ? Red::Grave
           : v == "step"     ? Red::Step
           : v == "timer"    ? Red::Timer
           : v == "kind"     ? Red::Kind
           : v == "birth"    ? Red::Birth
           : v == "join"     ? Red::Join
           : v == "census"   ? Red::Census
           : v == "alone"    ? Red::Alone
           : v == "ask"      ? Red::Ask
           : v == "finish"   ? Red::Finish
                             : Red::Off;
}

}  // namespace

bool Is(Red red) {
    static const Red on = Read();  // asked from hot paths, so the row is read and judged once
    return on == red;
}

}  // namespace coop::dev::murderfur_red

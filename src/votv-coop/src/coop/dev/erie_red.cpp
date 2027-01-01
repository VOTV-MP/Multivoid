// coop/dev/erie_red.cpp -- see coop/dev/erie_red.h.

#include "coop/dev/erie_red.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "ue_wrap/core/log.h"

#include <string>

namespace coop::dev::erie_red {
namespace {

Red Read() {
    const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::erie_red);
    if (v == "off") return Red::Off;
    UE_LOGW("erie: red arm %hs is on -- a part of the living Erie's lane is broken on purpose", v.c_str());
    return v == "noask"        ? Red::NoAsk
           : v == "noclaim"    ? Red::NoClaim
           : v == "swingboth"  ? Red::SwingBoth
           : v == "nospend"    ? Red::NoSpend
           : v == "nohash"     ? Red::NoHash
           : v == "notool"     ? Red::NoTool
           : v == "collect"    ? Red::Collect
           : v == "nohold"     ? Red::NoHold
           : v == "nothrow"    ? Red::NoThrow
           : v == "noletgo"    ? Red::NoLetGo
           : v == "noleave"    ? Red::NoLeave
           : v == "latemark"   ? Red::LateMark
           : v == "noattached" ? Red::NoAttached
           : v == "noserve"    ? Red::NoServe
           : v == "nopropmesh" ? Red::NoPropMesh
           : v == "nocarry"    ? Red::NoCarry
           : v == "noflat"     ? Red::NoFlat
           : v == "nomeshturn" ? Red::NoMeshTurn
           : v == "letgo"      ? Red::LetGo
           : v == "noback"     ? Red::NoBack
                               : Red::Off;
}

}  // namespace

bool Is(Red red) {
    static const Red on = Read();  // asked from hot paths, so the row is read and judged once
    return on == red;
}

}  // namespace coop::dev::erie_red

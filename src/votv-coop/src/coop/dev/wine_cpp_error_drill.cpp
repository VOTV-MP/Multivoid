// coop/dev/wine_cpp_error_drill.cpp -- see coop/dev/wine_cpp_error_drill.h.

#include "coop/dev/wine_cpp_error_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/wine_cpp_error.h"

#include <string>
#include <system_error>

namespace coop::dev::wine_cpp_error_drill {
namespace {

namespace WE = ue_wrap::wine_cpp_error;
namespace RV = coop::rig_verdict;

constexpr const char* kTag = "wine_cpp_error";
constexpr int kDeadlock = 5;  // the library's code for a thread that joins itself

std::string Mode() { return coop::config::ResolveEnum(coop::config_registry::rows::wine_cpp_error_drill); }

}  // namespace

bool Red() { return Mode() == "red"; }

void Run() {
    if (Mode() == "off") return;
    if (!WE::OnWine()) {
        RV::Say(kTag, RV::Outcome::Invalid, "this is Windows, whose own library throws");
        return;
    }
    const WE::Import import = WE::FindImport();
    if (!import.call) {
        RV::Say(kTag, RV::Outcome::Invalid, "neither the game's exe nor UE4SS.dll imports std::_Throw_Cpp_error");
        return;
    }
    if (!import.ours) {
        RV::Say(kTag, RV::Outcome::Fail, "an import is still Wine's stub; it is called now, and the boot goes no further");
        ue_wrap::log::Flush();
    }
    try {
        import.call(kDeadlock);
        UE_LOGW("wine_cpp_error drill: the call returned");
        if (import.ours) RV::Say(kTag, RV::Outcome::Fail, "the call returned instead of throwing");
    } catch (const std::system_error& e) {
        if (!import.ours) return;
        const bool right = e.code() == std::errc::resource_deadlock_would_occur;
        RV::Say(kTag, right ? RV::Outcome::Pass : RV::Outcome::Fail, "the call threw std::system_error '%s'", e.what());
    }
}

}  // namespace coop::dev::wine_cpp_error_drill

// coop/dev/nameplate_probe.cpp -- see coop/dev/nameplate_probe.h for WHY. The row, the log and the verdict; the arms are
// nameplate_probe_glyphs.cpp, nameplate_probe_letters_arm.cpp and nameplate_probe_cost.cpp, the widgets nameplate_probe_plates.cpp.

#include "coop/dev/nameplate_probe.h"

#include "nameplate_probe_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/presented_frame.h"
#include "coop/session/rig_verdict.h"
#include "ue_wrap/core/log.h"

#include <cstdarg>
#include <cstdio>
#include <string>

namespace coop::dev::nameplate_probe {
namespace {

constexpr const char* kTag = "nameplate-probe";

enum class Mode { Off, Glyphs, Cost, Letters };

Mode CurMode() {
    static const Mode m = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::nameplate_probe);
        if (v == "glyphs") return Mode::Glyphs;
        if (v == "cost") return Mode::Cost;
        if (v == "letters") return Mode::Letters;
        return Mode::Off;
    }();
    return m;
}

}  // namespace

namespace detail {

void Fact(const char* fmt, ...) {
    char line[512];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(line, sizeof(line), fmt, args);
    va_end(args);
    UE_LOGW("[nameplate_probe] %s", line);
}

void Pass(const char* fmt, ...) {
    char why[384];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(why, sizeof(why), fmt, args);
    va_end(args);
    coop::rig_verdict::Say(kTag, coop::rig_verdict::Outcome::Pass, "%s", why);
}

void Fail(const char* fmt, ...) {
    char why[384];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(why, sizeof(why), fmt, args);
    va_end(args);
    UE_LOGE("[nameplate_probe] FAIL -- %s", why);
    coop::rig_verdict::Say(kTag, coop::rig_verdict::Outcome::Fail, "%s", why);
}

void Invalid(const char* fmt, ...) {
    char why[384];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(why, sizeof(why), fmt, args);
    va_end(args);
    UE_LOGE("[nameplate_probe] INVALID -- %s", why);
    coop::rig_verdict::Say(kTag, coop::rig_verdict::Outcome::Invalid, "%s", why);
}

}  // namespace detail

void OnBoot() {
    // The 'cost' arm is the one that times presented frames.
    if (CurMode() == Mode::Cost) coop::dev::presented_frame::Need("frame_gaps/nameplate_probe");
}

void Tick() {
    switch (CurMode()) {
        case Mode::Glyphs: detail::GlyphsTick(); return;
        case Mode::Letters: detail::LettersArmTick(); return;
        case Mode::Cost:
        case Mode::Off: return;
    }
}

void TickSession(coop::net::Session& session) {
    if (CurMode() == Mode::Cost) detail::CostTick(session);
}

}  // namespace coop::dev::nameplate_probe

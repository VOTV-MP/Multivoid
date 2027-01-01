// coop/dev/furfur_drill.cpp -- see coop/dev/furfur_drill.h. The arm's name, the log, the one verdict and the words.
//
// Every verdict is the host's and is decided by an event: its own lane's count moving, or a guest's answer to an order
// (sent behind the lane's own messages on the one ordered stream). A bound says only INVALID, and the first verdict
// ends the drill: nothing of it runs after.

#include "coop/dev/furfur_drill.h"

#include "furfur_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/net/session.h"
#include "coop/player/roster.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/log.h"

#include <windows.h>

#include <cstdarg>
#include <cstdio>
#include <string>

namespace coop::dev::furfur_drill::detail {

namespace RV = coop::rig_verdict;
namespace DM = coop::dev::drill_marker;

namespace {

bool g_ended = false, g_started = false;

std::string Format(const char* fmt, va_list ap) {
    char buf[500];
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    return buf;
}

void Decide(RV::Outcome outcome, const std::string& text) {
    if (g_ended) return;
    g_ended = true;
    const std::string tag = std::string("furfur-") + ArmName(TheArm());
    RV::Say(tag.c_str(), outcome, "%s", text.c_str());
}

}  // namespace

Arm TheArm() {
    static const Arm arm = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::furfur_drill);
        for (Arm a : {Arm::Seen, Arm::Own, Arm::Last, Arm::Alone, Arm::Skull, Arm::Every, Arm::Toilet})
            if (v == ArmName(a)) return a;
        return Arm::Off;
    }();
    return arm;
}

const char* ArmName(Arm arm) {
    switch (arm) {
    case Arm::Seen: return "seen";
    case Arm::Own: return "own";
    case Arm::Last: return "last";
    case Arm::Alone: return "alone";
    case Arm::Skull: return "skull";
    case Arm::Every: return "every";
    case Arm::Toilet: return "toilet";
    default: return "off";
    }
}

uint64_t Now() { return ::GetTickCount64(); }

void Fact(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    const std::string text = Format(fmt, ap);
    va_end(ap);
    UE_LOGI("furfur_drill: [%c] %s", coop::roster::LocalIsHost() ? 'H' : 'C', text.c_str());
}

#define FURFUR_VERDICT(name, outcome)             \
    void name(const char* fmt, ...) {             \
        va_list ap;                               \
        va_start(ap, fmt);                        \
        const std::string text = Format(fmt, ap); \
        va_end(ap);                               \
        Decide(outcome, text);                    \
    }
FURFUR_VERDICT(Invalid, RV::Outcome::Invalid)
FURFUR_VERDICT(Fail, RV::Outcome::Fail)
FURFUR_VERDICT(Pass, RV::Outcome::Pass)
#undef FURFUR_VERDICT

bool Ended() { return g_ended; }

// The token: bit 31 an answer, 24..30 the command, 20..23 the slot, 8..19 the order's number, 0..7 the value.
uint32_t OrderWord(Cmd cmd, int slot, uint32_t seq) {
    return (static_cast<uint32_t>(cmd) << 24) | (static_cast<uint32_t>(slot & 0xF) << 20) | ((seq & 0xFFF) << 8);
}

uint32_t AnswerWord(Cmd cmd, int slot, uint32_t seq, uint32_t value) {
    return 0x80000000u | OrderWord(cmd, slot, seq) | (value & 0xFF);
}

Word ReadWord(uint32_t token) {
    return Word{static_cast<Cmd>((token >> 24) & 0x7F), static_cast<int>((token >> 20) & 0xF), (token >> 8) & 0xFFF,
                token & 0xFF, (token & 0x80000000u) != 0};
}

}  // namespace coop::dev::furfur_drill::detail

namespace coop::dev::furfur_drill {

void Tick(coop::net::Session* session) {
    namespace D = detail;
    if (!session || D::TheArm() == D::Arm::Off) return;
    if (!D::g_started) {
        D::g_started = true;
        coop::dev::drill_marker::Enable();
    }
    if (coop::roster::LocalIsHost()) D::HostTick(*session);
    else D::ClientTick(*session);
}

}  // namespace coop::dev::furfur_drill

// coop/dev/furfur_drill.cpp -- see coop/dev/furfur_drill.h. The arms, the log, the verdicts and the words; the halves are
// furfur_drill_host.cpp and furfur_drill_client.cpp.
//
// Every verdict is the host's, decided by an event: its own lane's count moving where the lane acts, or a client's word
// (sent behind the lane's own messages on the one ordered stream). A bound only says INVALID, and an arm's verdict ends
// that arm: nothing of it runs after.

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

coop::net::Session* g_session = nullptr;
bool g_ended = false, g_started = false;

char Who() { return coop::roster::LocalIsHost() ? 'H' : 'C'; }

std::string Format(const char* fmt, va_list ap) {
    char buf[500];
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    return buf;
}

void Say(Arm arm, RV::Outcome outcome, const std::string& text) {
    const std::string tag = std::string("furfur-") + ArmName(arm);
    RV::Say(tag.c_str(), outcome, "%s", text.c_str());
}

}  // namespace

const Arm* Arms(int& count) {
    static Arm arms[kMaxArms] = {};
    static const int n = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::furfur_drill);
        if (v == "all") {
            const Arm all[kMaxArms] = {Arm::Seen, Arm::Haunt, Arm::Forged, Arm::Skull, Arm::Join};
            for (int i = 0; i < kMaxArms; ++i) arms[i] = all[i];
            return kMaxArms;
        }
        const Arm one = v == "seen" ? Arm::Seen : v == "haunt" ? Arm::Haunt : v == "forged" ? Arm::Forged
                      : v == "join" ? Arm::Join : v == "skull" ? Arm::Skull : Arm::Off;
        arms[0] = one;
        return one == Arm::Off ? 0 : 1;
    }();
    count = n;
    return arms;
}

const char* ArmName(Arm arm) {
    switch (arm) {
    case Arm::Seen: return "seen";
    case Arm::Haunt: return "haunt";
    case Arm::Forged: return "forged";
    case Arm::Skull: return "skull";
    case Arm::Join: return "join";
    default: return "off";
    }
}

bool On() {
    int n = 0;
    Arms(n);
    return n > 0;
}

uint64_t Now() { return ::GetTickCount64(); }

void Fact(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    const std::string text = Format(fmt, ap);
    va_end(ap);
    UE_LOGI("[FURFUR-DRILL] [%c] %s", Who(), text.c_str());
}

#define FURFUR_VERDICT(name, outcome)             \
    void name(Arm arm, const char* fmt, ...) {    \
        va_list ap;                               \
        va_start(ap, fmt);                        \
        const std::string text = Format(fmt, ap); \
        va_end(ap);                               \
        Say(arm, outcome, text);                  \
    }
FURFUR_VERDICT(Invalid, RV::Outcome::Invalid)
FURFUR_VERDICT(Fail, RV::Outcome::Fail)
FURFUR_VERDICT(Pass, RV::Outcome::Pass)
#undef FURFUR_VERDICT

void EndAll() {
    if (g_session) DM::Send(*g_session, DM::Tag::kFurfur, kEnded);
    g_ended = true;
    Fact("batch DONE");
}

bool Ended() { return g_ended; }

bool PeerSaid(uint32_t word) {
    const uint32_t n = DM::Count(DM::Tag::kFurfur);
    for (uint32_t k = 0; k < n; ++k)
        if (DM::TokenAt(DM::Tag::kFurfur, k) == word) return true;
    return false;
}

uint32_t PeerLast(uint32_t bit) {
    const uint32_t n = DM::Count(DM::Tag::kFurfur);
    for (uint32_t k = n; k > 0; --k) {
        const uint32_t t = DM::TokenAt(DM::Tag::kFurfur, k - 1);
        if (t & bit) return t & ~bit;
    }
    return 0;
}

void Tick(coop::net::Session* session) {
    if (!session || !On()) return;
    g_session = session;
    if (!g_started) {
        g_started = true;
        DM::Enable();
    }
    if (g_ended) return;
    if (coop::roster::LocalIsHost()) HostTick(*session);
    else if (PeerSaid(kEnded)) g_ended = true;
    else ClientTick(*session);
}

}  // namespace coop::dev::furfur_drill::detail

namespace coop::dev::furfur_drill {

void Tick(coop::net::Session* session) { detail::Tick(session); }

void OnDisconnect() {}

}  // namespace coop::dev::furfur_drill

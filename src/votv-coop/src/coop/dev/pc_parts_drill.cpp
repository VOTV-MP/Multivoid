// coop/dev/pc_parts_drill.cpp -- the entry and what every half shares; see coop/dev/pc_parts_drill.h.

#include "coop/dev/pc_parts_drill.h"

#include "pc_parts_drill_detail.h"  // co-located private header (src tree, not include/)

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/net/session.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/body_contacts.h"  // ContactRenewals

#include <cstdarg>
#include <cstdio>
#include <string>

namespace coop::dev::pc_parts_drill {
namespace {

namespace DM = coop::dev::drill_marker;
namespace RV = coop::rig_verdict;

constexpr DM::Tag kMarker = DM::Tag::kPcParts;

bool     g_host = false;
bool     g_stopped = false;
uint32_t g_read = 0;  // the markers consumed

void Drain() {
    for (uint32_t count = DM::Count(kMarker); g_read < count; ++g_read) {
        const uint32_t token = DM::TokenAt(kMarker, g_read);
        const uint32_t word = token >> 24;
        const uint32_t arg = token & 0xFFFFFF;
        if (!g_host) detail::client::OnWord(word, arg);
        else if (detail::ArmNow() == detail::Arm::Late) detail::late::OnWord(static_cast<detail::Word>(word), arg);
        else if (detail::ArmNow() == detail::Arm::Gone) detail::gone::OnWord(static_cast<detail::Word>(word), arg);
        else detail::host::OnWord(static_cast<detail::Word>(word), arg);
    }
}

}  // namespace

namespace detail {

Arm ArmNow() {
    static const Arm arm = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::pc_parts_drill);
        return v == "run" ? Arm::Run : v == "late" ? Arm::Late : v == "resets" ? Arm::Resets : v == "pairs" ? Arm::Pairs
               : v == "rest" ? Arm::Rest : v == "held" ? Arm::Held : v == "alone" ? Arm::Alone
               : v == "woken" ? Arm::Woken : v == "gone" ? Arm::Gone : Arm::Off;
    }();
    return arm;
}

bool MissRed() {
    static const bool miss = coop::config::ResolveString(::coop::config_registry::rows::pc_parts_red) == "miss";
    return miss;
}

bool PairsRed() {
    static const bool pairs = coop::config::ResolveString(::coop::config_registry::rows::pc_parts_red) == "pairs";
    return pairs;
}

bool HandRed() {
    static const bool hand = coop::config::ResolveString(::coop::config_registry::rows::pc_parts_red) == "hand";
    return hand;
}

const char* NameOf(Step s) {
    switch (s) {
    case Step::Measure:       return "measure";
    case Step::ClientCarries: return "client-carries-mouse";
    case Step::HostCarries:   return "host-carries-keyboard";
    case Step::ClientThrows:  return "client-throws-mouse";
    case Step::HostCase:      return "host-carries-case";
    case Step::ClientResets:  return "client-resets";
    case Step::ClientRemoves: return "client-removes-keyboard";
    case Step::HostResets:    return "host-resets-mouse-held";
    case Step::GuestLeaves:   return "guest-leaves-holding";
    case Step::AloneResets:   return "host-alone-resets";
    case Step::Late:          return "late-join";
    case Step::HostWakes:     return "host-wakes-keyboard";
    case Step::GoneBefore:    return "gone-before-join";
    case Step::GoneNow:       return "gone-with-guest";
    case Step::GoneBin:       return "out-of-bin";
    }
    return "none";
}

void SendWord(coop::net::Session& s, uint32_t word, uint32_t arg) {
    const uint32_t token = (word << 24) | (arg & 0xFFFFFF);
    const bool sent = g_host ? DM::SendToSlot(s, 1, kMarker, token) : DM::Send(s, kMarker, token);
    if (!sent) Finish(RV::Outcome::Invalid, "the drill's word %u was not sent", word);
}

void Finish(RV::Outcome outcome, const char* fmt, ...) {
    if (g_stopped) return;
    g_stopped = true;
    char why[360] = {};
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(why, sizeof(why), fmt, args);
    va_end(args);
    const char* const arm = ArmNow() == Arm::Late     ? "late"
                            : ArmNow() == Arm::Resets ? "resets"
                            : ArmNow() == Arm::Pairs  ? "pairs"
                            : ArmNow() == Arm::Rest   ? "rest"
                            : ArmNow() == Arm::Held   ? "held"
                            : ArmNow() == Arm::Alone  ? "alone"
                            : ArmNow() == Arm::Woken  ? "woken"
                            : ArmNow() == Arm::Gone   ? "gone"
                                                      : "run";
    const char* const word = outcome == RV::Outcome::Pass ? "PASS" : outcome == RV::Outcome::Fail ? "FAIL" : "INVALID";
    UE_LOGI("pc-parts-drill: %s %s: (%s) %s", arm, word, g_host ? "host" : "client", why);
    UE_LOGI("pc-parts-drill: %llu contact renewals in this process",
            static_cast<unsigned long long>(ue_wrap::engine::ContactRenewals()));
    RV::Say("pc-parts", outcome, "%s", why);
}

}  // namespace detail

void Install(coop::net::Session& session) {
    if (detail::ArmNow() == detail::Arm::Off) return;
    g_host = session.role() == coop::net::Role::Host;
    DM::Enable();
}

void Tick(coop::net::Session* session) {
    if (detail::ArmNow() == detail::Arm::Off || !session || !session->running()) return;
    g_host = session->role() == coop::net::Role::Host;
    Drain();
    if (g_stopped) return;
    // The host ticks with nobody connected too: the step after the leave and the late and gone arms' stagings have no peer.
    if (!g_host) {
        if (session->connected()) detail::client::Tick(*session);
    } else if (detail::ArmNow() == detail::Arm::Late) {
        detail::late::Tick(*session);
    } else if (detail::ArmNow() == detail::Arm::Gone) {
        detail::gone::Tick(*session);
    } else if (detail::ArmNow() == detail::Arm::Pairs) {
        detail::pairs::Tick();
    } else if (detail::ArmNow() == detail::Arm::Alone) {
        detail::alone::Tick();
    } else {
        detail::host::Tick(*session);
    }
}

void OnDisconnect() {
    if (detail::ArmNow() == detail::Arm::Off || g_host) return;
    g_read = DM::Count(kMarker);
    g_stopped = false;
    detail::client::Reset();
}

}  // namespace coop::dev::pc_parts_drill

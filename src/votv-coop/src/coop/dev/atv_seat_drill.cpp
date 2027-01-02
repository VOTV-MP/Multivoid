// coop/dev/atv_seat_drill.cpp -- the thread, the verdict and the waits of the ATV seat drill; see coop/dev/atv_seat_drill.h. The
// order the steps run in is atv_seat_drill_script.cpp, the machinery they share atv_seat_drill_steps.cpp.
//
// Each peer decides on its own events; the first FAIL or INVALID is said at once, marked for the others, and no later step runs.

#include "coop/dev/atv_seat_drill.h"

#include "atv_seat_drill_detail.h"

#include "coop/dev/atv_seat_arm.h"
#include "coop/player/players_registry.h"
#include "coop/session/rig_verdict.h"

#include "harness/autotest.h"   // IsClientRole

#include "ue_wrap/core/log.h"

#include <atomic>
#include <cstdint>
#include <string>

namespace coop::dev::atv_seat_drill {


namespace detail {

namespace RV = coop::rig_verdict;

namespace {

std::atomic<bool> g_ended{false};
Role g_me = kHost;
const char kEndMark[] = "atvseat_end";

// The run's end, said once by the peer that decided it and marked for the others: 'F' FAIL, 'I' INVALID, 'P' PASS.
void End(char kind, const std::string& text) {
    if (g_ended.exchange(true)) return;
    PS::Mark(kEndMark, std::string(1, kind) + " " + text);
    RV::Say(kTag, kind == 'F' ? RV::Outcome::Fail : kind == 'P' ? RV::Outcome::Pass : RV::Outcome::Invalid, "%s", text.c_str());
}

}  // namespace

std::wstring g_key;
float g_topCmPerS = 0.f;

const char* RoleName(Role r) { return r == kHost ? "host" : r == kC1 ? "c1" : "c2"; }
Role MyRole() { return g_me; }
bool Crash() { return coop::dev::atv_seat_arm::Is("crash") || coop::dev::atv_seat_arm::Is("throw_off"); }
bool Trio() {
    using coop::dev::atv_seat_arm::Is;
    return Is("trio") || Is("resend_rows_off") || Is("rejoin_rows_off") || Crash();
}
int Peers() { return Trio() ? 3 : 2; }
int32_t Tag() { return DE::KeyTag(g_key); }

std::string Narrow(const std::wstring& w) {
    std::string s;
    for (const wchar_t c : w) s.push_back(c < 128 ? static_cast<char>(c) : '?');
    return s;
}

std::string Mk(const std::string& id, const char* what) { return id + "_" + what; }

bool Aborted() {
    if (g_ended.load()) return true;
    std::string text;
    if (!PS::Peek(kEndMark, text)) return false;
    g_ended.store(true);
    UE_LOGI("atv-seat: the run was ended by another peer: %s", text.c_str());
    return true;
}

void Fail(const std::string& step, const char* red, const std::string& why) {
    const bool named = red && *red && coop::dev::atv_seat_arm::Is(red);
    const std::string text = "step " + step + (named ? std::string(" (") + red + ")" : std::string()) + " on the " + RoleName(g_me) +
                             ": " + why;
    UE_LOGI("atv-seat: %s FAIL", text.c_str());
    End('F', text);
}

void Invalid(const std::string& why) {
    UE_LOGI("atv-seat: INVALID on the %s: %s", RoleName(g_me), why.c_str());
    End('I', std::string("on the ") + RoleName(g_me) + ": " + why);
}

void StepPass(const std::string& step, const std::string& what) {
    UE_LOGI("atv-seat: step %s PASS (%s): %s", step.c_str(), RoleName(g_me), what.c_str());
}

void Pass(const std::string& what) { End('P', what); }

bool PollFn(const char* what, int boundS, const std::function<int()>& fn) {
    for (int i = 0; i < boundS * 10; ++i) {
        if (Aborted()) return false;
        const int r = fn();
        if (r > 0) return true;
        if (r < 0) return false;
        PS::detail::SleepStep();
    }
    if (!Aborted()) Invalid(std::string(what) + " not within " + std::to_string(boundS) + " s");
    return false;
}

// Says what this peer is about to wait for, so a stall names itself in the log at once. Every wait on a peer's mark goes through
// PollFn, which also ends the wait the moment another peer has ended the run (the end mark).
bool AwaitMark(const std::string& name, std::string& out, int boundS) {
    UE_LOGI("atv-seat: %s waits for %s (%d s)", RoleName(g_me), name.c_str(), boundS);
    return PollFn(("the signal '" + name + "'").c_str(), boundS, [&] { return PS::Peek(name.c_str(), out) ? 1 : 0; });
}

}  // namespace detail

DWORD WINAPI Thread(LPVOID /*arg*/) {
    // The drill is the host's and the client's of slot 1, and of slot 2 in the three-peer flow. A client learns its slot at its join.
    detail::Role role = detail::kHost;
    if (harness::autotest::IsClientRole()) {
        uint8_t slot = coop::players::kPeerIdUnknown;
        for (int i = 0; i < 2400; ++i) {
            slot = coop::players::Registry::Get().LocalPeerId();
            if (slot != coop::players::kPeerIdUnknown) break;
            ::Sleep(100);
        }
        if (slot < detail::kC1 || slot >= detail::Peers()) {
            UE_LOGI("atv-seat: this client is slot %d: it takes no part", static_cast<int>(slot));
            return 0;
        }
        role = static_cast<detail::Role>(slot);
    }
    if (!harness::autotest::peer_signal::Begin(detail::kTag)) return 0;
    detail::g_me = role;
    UE_LOGI("atv-seat: the %s starts (%s)", detail::RoleName(role), coop::dev::atv_seat_arm::Value().c_str());
    if (role == detail::kHost) detail::RunHost();
    else detail::RunClient(role);
    return 0;
}

}  // namespace coop::dev::atv_seat_drill

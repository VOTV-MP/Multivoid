// coop/dev/end_drill.cpp -- see coop/dev/end_drill.h. The arms, the words, the verdict, the watch on an end and the
// order of the host's legs; the legs, the guest and the host alone are in this file's siblings.

#include "coop/dev/end_drill.h"

#include "end_drill_detail.h"  // co-located private header (src tree, not include/)

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/dev/end_red.h"
#include "coop/element/death_seam.h"
#include "coop/net/session.h"
#include "coop/props/prop_snapshot.h"
#include "coop/save/join_window_baseline.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/rig_verdict.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"

#include <windows.h>

#include <cstdarg>
#include <cstdio>
#include <string>

namespace coop::dev::end_drill {
namespace {

namespace DM = coop::dev::drill_marker;
namespace DS = coop::element::death_seam;
namespace R  = ue_wrap::reflection;
namespace RV = coop::rig_verdict;
using detail::Leg;
using detail::Word;

enum class Arm : uint8_t { Off, Run, Alone };

Arm CurrentArm() {
    static const Arm arm = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::end_drill);
        return v == "run" ? Arm::Run : v == "alone" ? Arm::Alone : Arm::Off;
    }();
    return arm;
}

constexpr const char* kTag = "end-drill";
constexpr uint64_t kBoundMs = 90000;   // a step whose event never comes says INVALID after this

coop::net::Session* g_session = nullptr;
bool     g_isHost = false, g_ended = false;
uint32_t g_markBase = 0, g_read = 0;

// The watched end.
void*   g_watch = nullptr;
int32_t g_watchIdx = -1;
bool    g_endSeen = false;
void  (*g_atEnd)() = nullptr;

// The host's order.
enum class Name : uint8_t {
    Npc, NpcSeen, Clump, Repile, EyerHost, EyerGuest, Hook, Mirror, Prop, Burst, ScanOrder, DestroyCall, Settle, Count
};
constexpr const char* kNames[] = {"npc",  "npc-seen", "clump", "repile", "eyer-host",  "eyer-guest", "hook",
                                  "mirror", "prop",   "burst", "scan-order", "k2",     "settle"};
constexpr bool kHasControl[] = {true, true, true, false, true, false, true, false, true, true, false, false, false};
int      g_leg = -1;               // -1 before the first leg
Leg      g_run;
bool     g_ready = false;          // the guest's READY word
uint64_t g_readySince = 0;         // from the guest's slot being world-ready

void Heard(void* actor, int32_t index) {
    detail::BurstHeard(actor, index);
    if (!g_watch || actor != g_watch || index != g_watchIdx) return;
    g_watch = nullptr;
    g_endSeen = true;
    if (g_atEnd) g_atEnd();
}
void OnElementEnd(const DS::Death& death) { Heard(death.actor, death.actorIndex); }
void OnClassEnd(const DS::ActorEnd& end) { Heard(end.actor, end.actorIndex); }

void Say(RV::Outcome outcome, const char* fmt, va_list ap) {
    if (g_ended) return;
    g_ended = true;
    char buf[400];
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    coop::dev::end_red::Clear();
    RV::Say(kTag, outcome, "%s", buf);
    if (g_session && g_isHost && g_session->connected()) detail::Send(Word::kDone);
}

void StartRun(int leg, bool control) {
    g_leg = leg;
    g_run = Leg{};
    g_run.control = control;
    g_run.since = ::GetTickCount64();
    g_run.what = "the leg's first step";
    UE_LOGI("end-drill: leg %s%s", kNames[leg], control ? " (control)" : "");
}

bool RunLeg() {
    switch (static_cast<Name>(g_leg)) {
    case Name::Npc:       return detail::NpcTick(g_run, /*byDestroy=*/false);
    case Name::NpcSeen:   return detail::NpcTick(g_run, /*byDestroy=*/true);
    case Name::Clump:     return detail::ClumpTick(g_run);
    case Name::Repile:    return detail::RepileTick(g_run);
    case Name::EyerHost:  return detail::EyerHostTick(g_run);
    case Name::EyerGuest: return detail::EyerGuestTick(g_run);
    case Name::Hook:      return detail::HookTick(g_run);
    case Name::Mirror:    return detail::MirrorTick(g_run);
    case Name::Prop:      return detail::PropTick(g_run);
    case Name::Burst:     return detail::BurstTick(g_run, /*scanOrder=*/false);
    case Name::ScanOrder: return detail::BurstTick(g_run, /*scanOrder=*/true);
    case Name::DestroyCall: return detail::DestroyCallTick(g_run);
    case Name::Settle:    return detail::SettleTick(g_run);
    default:              return false;
    }
}

// Before the first leg: the guest's world is up and its join is over, and this host's world has settled.
bool HostReady() {
    if (!g_session->connected() || !g_session->IsSlotWorldReady(1)) return false;
    const uint64_t now = ::GetTickCount64();
    if (!g_readySince) g_readySince = now;
    Word w;
    uint32_t v = 0;
    while (detail::NextWord(w, v))
        if (w == Word::kReady) g_ready = true;
    const bool ready = g_ready && coop::prop_snapshot::IsBracketClosed(1) &&
                       !coop::join_window_baseline::IsLateWindowOpen(1) && coop::host_world_settle::Settled() &&
                       detail::Me();
    if (!ready && now - g_readySince > kBoundMs)
        detail::Invalid("before the first leg: %s did not come",
                        g_ready ? "the end of the join and the host's settle" : "the guest's ready word");
    return ready;
}

void HostTick() {
    if (g_leg < 0) {
        if (HostReady()) StartRun(0, kHasControl[0]);
        return;
    }
    const bool done = RunLeg();
    if (g_ended) return;
    if (!done) {
        if (::GetTickCount64() - g_run.since > kBoundMs)
            detail::Invalid("leg %s%s: %s did not come", kNames[g_leg], g_run.control ? " (control)" : "", g_run.what);
        return;
    }
    coop::dev::end_red::Clear();
    if (g_run.control) {
        UE_LOGI("end-drill: the control of %s saw its fault", kNames[g_leg]);
        StartRun(g_leg, false);
        return;
    }
    UE_LOGI("end-drill: leg %s passed", kNames[g_leg]);
    const int next = g_leg + 1;
    if (next == static_cast<int>(Name::Count))
        return detail::Pass("every lane heard its actor's end and the peer's copy went");
    StartRun(next, kHasControl[next]);
}

}  // namespace

namespace detail {

coop::net::Session* Sess() { return g_session; }

void Send(Word w, uint32_t value) {
    const uint32_t token = static_cast<uint32_t>(w) | (value << 8);
    if (g_session && !DM::Send(*g_session, DM::Tag::kEnds, token))
        UE_LOGW("end-drill: word %u refused by the send", static_cast<unsigned>(w));
}

bool NextWord(Word& w, uint32_t& value) {
    if (DM::Count(DM::Tag::kEnds) - g_markBase <= g_read) return false;
    const uint32_t token = DM::TokenAt(DM::Tag::kEnds, g_markBase + g_read);
    ++g_read;
    w = static_cast<Word>(token & 0xFFu);
    value = token >> 8;
    if (g_isHost && w == Word::kUnmeasured) {
        Invalid("the guest could not measure; its own line says why");
        return false;
    }
    return true;
}

void Pass(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    Say(RV::Outcome::Pass, fmt, ap);
    va_end(ap);
}

void Fail(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    Say(RV::Outcome::Fail, fmt, ap);
    va_end(ap);
}

void Invalid(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    Say(RV::Outcome::Invalid, fmt, ap);
    va_end(ap);
}

bool Ended() { return g_ended; }
bool RunArm() { return CurrentArm() == Arm::Run; }

void Watch(void* actor, void (*atEnd)()) {
    g_watch = actor;
    g_watchIdx = actor ? R::InternalIndexOf(actor) : -1;
    g_atEnd = atEnd;
    g_endSeen = false;
}

bool EndSeen() { return g_endSeen; }

bool HearClass(void* cls) { return cls && DS::SubscribeClass(R::ToString(R::NameOf(cls)).c_str(), &OnClassEnd); }

void Step(Leg& leg, int step, const char* what) {
    leg.step = step;
    leg.what = what;
    leg.since = ::GetTickCount64();
}

void Remake(Leg& leg, const char* why) {
    coop::dev::end_red::Clear();
    Watch(nullptr);
    if (++leg.remade > kMaxRemade) {
        Invalid("%s, %d times over", why, leg.remade);
        return;
    }
    UE_LOGI("end-drill: %s -- a new one (%d of %d)", why, leg.remade, kMaxRemade);
    Step(leg, 0, "a new one");
}

void Take(Leg& leg, void* actor) {
    leg.actor.Set(actor);
    leg.raw = actor;
}

}  // namespace detail

void Install(coop::net::Session* session) {
    if (CurrentArm() == Arm::Off) return;
    g_session = session;
    DM::Enable();
    static bool s_heard = false;
    if (!s_heard)
        s_heard = DS::Install() && DS::Subscribe(coop::element::ElementType::Npc, &OnElementEnd) &&
                  DS::Subscribe(coop::element::ElementType::Prop, &OnElementEnd) &&
                  DS::SubscribeClass(L"eyer_C", &OnClassEnd) && DS::SubscribeClass(L"hook_C", &OnClassEnd);
}

void Tick(coop::net::Session* session) {
    const Arm arm = CurrentArm();
    if (arm == Arm::Off || g_ended || !session || !session->running()) return;
    g_session = session;
    g_isHost = session->role() == coop::net::Role::Host;
    if (arm == Arm::Alone) {
        if (g_isHost) detail::AloneTick();
        return;
    }
    if (g_isHost) HostTick();
    else detail::GuestTick();
}

void OnDisconnect() {
    if (CurrentArm() == Arm::Off) return;
    coop::dev::end_red::Clear();
    detail::Watch(nullptr);
    detail::ResetGuest();
    detail::ResetAlone();
    detail::ResetRepile();
    detail::ResetBurst();
    detail::ResetSettle();
    detail::ResetWire();
    g_run = Leg{};
    g_leg = -1;
    g_ended = g_isHost = g_ready = false;
    g_readySince = 0;
    g_markBase = DM::Count(DM::Tag::kEnds);
    g_read = 0;
    g_session = nullptr;
}

}  // namespace coop::dev::end_drill

// coop/dev/sleep_events_drill.cpp -- see coop/dev/sleep_events_drill.h. The arm, the words, the verdict, the host's step
// and its bound, the shared reads and one rest; the arms and the guest are in this file's siblings.
//
// Every step waits on an event: a word the other peer sent behind the lane's own messages (one ordered stream), a count
// the lane raises once it has decided, a walk ending, or a state the engine reads. A bound only says INVALID, and a FAIL
// is said where it is known.

#include "coop/dev/sleep_events_drill.h"

#include "sleep_events_drill_detail.h"  // co-located private header (src tree, not include/)

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/director/director.h"
#include "coop/dev/drill_marker.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/sleep_sync.h"
#include "coop/props/prop_drive_host.h"  // SetEndListener
#include "coop/props/prop_snapshot.h"
#include "coop/save/join_window_baseline.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/actors/sleep.h"
#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/world/world_instances.h"
#include "ue_wrap/world/world_singleton.h"

#include <windows.h>

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <string>
#include <vector>

namespace coop::dev::sleep_events_drill {
namespace {

namespace DM = coop::dev::drill_marker;
namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace RV = coop::rig_verdict;
using detail::Arm;
using detail::Word;

constexpr const char* kTag = "sleepev";

coop::net::Session* g_session = nullptr;
bool     g_started = false, g_ended = false, g_host = false;
uint32_t g_markBase = 0, g_read = 0;
int      g_step = 0;
uint64_t g_since = 0, g_boundMs = 0;
const char* g_what = "";

struct Got {
    Word     word;
    int      slot;
    uint32_t value;
};
std::vector<Got> g_inbox;  // the host: the guests' words not yet taken

void Line(const char* fmt, va_list ap) {
    char buf[400];
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    if (g_host) UE_LOGI("[SLEEPEV-DRILL] [H] %s", buf);
    else UE_LOGI("[SLEEPEV-DRILL] [C%u] %s", static_cast<unsigned>(coop::players::Registry::Get().LocalPeerId()), buf);
}

// Said once; the other peers are told and nothing runs after it.
void Verdict(RV::Outcome outcome, const char* fmt, va_list ap) {
    if (g_ended) return;
    g_ended = true;
    char buf[400];
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    RV::Say(kTag, outcome, "%s", buf);
    detail::Stop();
    if (!g_session) return;
    if (!g_host) {
        detail::Say(Word::kEnded);
        return;
    }
    for (int slot = 1; slot < coop::players::kMaxPeers; ++slot)
        if (g_session->IsSlotConnected(slot)) detail::Tell(slot, Word::kEnded);
}

// Every word received, sorted by the reader's role: the host keeps the guests' for the arm to take; a guest reads its own
// queue in order (NextWord).
void ReadHostWords() {
    while (!g_ended && DM::Count(DM::Tag::kSleepEvents) - g_markBase > g_read) {
        const uint32_t token = DM::TokenAt(DM::Tag::kSleepEvents, g_markBase + g_read);
        ++g_read;
        const Word word = static_cast<Word>(token & 0xFFu);
        const int slot = static_cast<int>((token >> 8) & 0xFFu);
        if (word != Word::kEnded) {
            g_inbox.push_back(Got{word, slot, token >> 16});
            continue;
        }
        UE_LOGI("[SLEEPEV-DRILL] [H] slot %d said the verdict -- this peer stops", slot);
        detail::Stop();
        for (int s = 1; s < coop::players::kMaxPeers; ++s)
            if (s != slot && g_session->IsSlotConnected(s)) detail::Tell(s, Word::kEnded);
    }
}

}  // namespace

namespace detail {

Arm CurrentArm() {
    static const Arm arm = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::sleep_events_drill);
        return v == "wake" ? Arm::Wake : v == "dream" ? Arm::Dream : v == "two" ? Arm::Two
             : v == "alone" ? Arm::Alone : Arm::Off;
    }();
    return arm;
}

coop::net::Session* Sess() { return g_session; }

void Say(Word w, uint32_t value) {
    const uint32_t slot = coop::players::Registry::Get().LocalPeerId();
    const uint32_t token = static_cast<uint32_t>(w) | (slot << 8) | (value << 16);
    if (g_session && !DM::Send(*g_session, DM::Tag::kSleepEvents, token))
        UE_LOGW("[SLEEPEV-DRILL] word %u refused by the send", static_cast<unsigned>(w));
}

void Tell(int slot, Word w, int32_t value) {
    const uint32_t token = static_cast<uint32_t>(w) | (static_cast<uint32_t>(value) << 8);
    if (g_session && !DM::SendToSlot(*g_session, slot, DM::Tag::kSleepEvents, token))
        UE_LOGW("[SLEEPEV-DRILL] word %u to slot %d refused by the send", static_cast<unsigned>(w), slot);
}

void TellPlace(int slot, const ue_wrap::FVector& at) {
    Tell(slot, Word::kAtX, static_cast<int32_t>(std::lround(at.X)));
    Tell(slot, Word::kAtY, static_cast<int32_t>(std::lround(at.Y)));
    Tell(slot, Word::kAtZ, static_cast<int32_t>(std::lround(at.Z)));
}

bool Took(Word w, int slot, uint32_t* value) {
    for (size_t i = 0; i < g_inbox.size(); ++i) {
        if (g_inbox[i].word != w || g_inbox[i].slot != slot) continue;
        if (value) *value = g_inbox[i].value;
        g_inbox.erase(g_inbox.begin() + static_cast<std::ptrdiff_t>(i));
        return true;
    }
    return false;
}

bool NextWord(Word& w, int32_t& value) {
    if (DM::Count(DM::Tag::kSleepEvents) - g_markBase <= g_read) return false;
    const uint32_t token = DM::TokenAt(DM::Tag::kSleepEvents, g_markBase + g_read);
    ++g_read;
    w = static_cast<Word>(token & 0xFFu);
    value = static_cast<int32_t>(token) >> 8;  // a coordinate keeps its sign
    return true;
}

void Fact(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    Line(fmt, ap);
    va_end(ap);
}

void Pass(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    Verdict(RV::Outcome::Pass, fmt, ap);
    va_end(ap);
}

void Fail(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    Verdict(RV::Outcome::Fail, fmt, ap);
    va_end(ap);
}

void Invalid(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    Verdict(RV::Outcome::Invalid, fmt, ap);
    va_end(ap);
}

bool Ended() { return g_ended; }

void Stop() {
    g_ended = true;
    coop::prop_drive_host::SetEndListener(nullptr);
    GuestReset();
    WakeReset();
}

int Step() { return g_step; }

void Go(int step, const char* what, uint64_t boundMs) {
    g_step = step;
    g_what = what;
    g_boundMs = boundMs;
    g_since = ::GetTickCount64();
}

void* Me() { return coop::players::Registry::Get().Local(); }

int CountOf(const wchar_t* cls) {
    void* found[4];
    return ue_wrap::world_instances::Find(cls, found, 4);
}

bool GmCall(const wchar_t* fn) {
    void* const gm = ue_wrap::world_singleton::Gamemode();
    ue_wrap::ParamFrame f(gm ? R::FindDispatchFunctionCached(R::ClassOf(gm), fn) : nullptr);
    return f.valid() && ue_wrap::Call(gm, f);
}

bool LocationOf(void* actor, ue_wrap::FVector& out) { return actor && E::TryGetActorLocation(actor, out); }

float DistanceCm(const ue_wrap::FVector& a, const ue_wrap::FVector& b) {
    const float x = a.X - b.X, y = a.Y - b.Y, z = a.Z - b.Z;
    return std::sqrt(x * x + y * y + z * z);
}

ue_wrap::FVector SentTo(const ue_wrap::FVector& eventAt) {
    return ue_wrap::FVector{eventAt.X, eventAt.Y - 100.f, eventAt.Z + 80.f};
}

bool StandsAt(void* actor, const ue_wrap::FVector& at) {
    ue_wrap::FVector now{};
    return LocationOf(actor, now) && DistanceCm(now, at) <= kLandedCm;
}

void* Spawn(const wchar_t* cls, const ue_wrap::FVector& at) {
    void* const c = R::FindClass(cls);
    return c ? E::SpawnActor(c, at) : nullptr;
}

bool StandBedEvent(const ue_wrap::FVector& at) {
    if (!Spawn(L"bedEvent_C", at)) {
        Invalid("a bedEvent_C did not spawn");
        return false;
    }
    Fact("a bed event stands at %.0f %.0f %.0f", at.X, at.Y, at.Z);
    return true;
}

bool NoGuestYet() {
    for (int slot = 1; slot < coop::players::kMaxPeers; ++slot) {
        if (!g_session->IsSlotConnected(slot)) continue;
        Invalid("slot %d was connected before the fixture stood", slot);
        return false;
    }
    return true;
}

void* PuppetBody(int slot) {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(slot));
    return rp && rp->valid() ? rp->GetActor() : nullptr;
}

bool MayStart(int slot) {
    return g_session->IsSlotWorldReady(slot) && coop::prop_snapshot::IsBracketClosed(slot) &&
           !coop::join_window_baseline::IsLateWindowOpen(slot) && PuppetBody(slot);
}

bool Resting(int slot) { return coop::sleep_sync::PeerState(slot) == coop::net::SleepPeerState::Resting; }

// The bed's own nightmare chance, and the player's setting that gates every roll: a rig copy with nightmares turned off
// never dreams.
void SetNightmareCertain(void* bed) {
    const int32_t off = bed ? R::FindPropertyOffset(R::ClassOf(bed), L"dreamProb") : -1;
    if (off >= 0) *reinterpret_cast<float*>(static_cast<char*>(bed) + off) = 1.f;
    void* const gm = ue_wrap::world_singleton::Gamemode();
    int32_t on = -1;
    uint8_t mask = 0;
    if (gm && R::FindBoolProperty(R::ClassOf(gm), L"nightmaresEnabled", on, mask) && on >= 0)
        static_cast<uint8_t*>(gm)[on] |= mask;
}

bool Rest::Start(void* me) {
    ue_wrap::FVector at{}, to{};
    LocationOf(me, at);
    void* const nearest = ue_wrap::sleep::NearestBed(at);
    if (!nearest || !LocationOf(nearest, to)) {
        Invalid("no bed stands near this player");
        return false;
    }
    bed.Set(nearest);
    walk = coop::director::StartBackgroundWalk(to, kBedWalkCm, kWalkDeadlineS);
    if (!walk) {
        Invalid("the walk to the bed did not start");
        return false;
    }
    Fact("walks to %ls", R::ClassNameOf(nearest).c_str());
    return true;
}

int Rest::Tick(bool certain) {
    if (!walk || walk->state.load() == 0) return 0;
    if (walk->state.load() == 2) {
        Invalid("the walk to the bed did not arrive");
        return -1;
    }
    walk.reset();
    void* const at = bed.Get();
    if (certain) SetNightmareCertain(at);
    ue_wrap::vitals::Write(ue_wrap::vitals::Field::Sleep, kNeed);  // a bed refuses a rested player
    if (!at || !ue_wrap::sleep::CallSleep(at)) {
        Invalid("the bed's sleep did not run");
        return -1;
    }
    Fact("sleeps in %ls", R::ClassNameOf(at).c_str());
    return 1;
}

void Rest::Cancel() {
    if (walk) coop::director::CancelBackgroundWalk(*walk);
    walk.reset();
}

}  // namespace detail

void Tick(coop::net::Session* session) {
    const Arm arm = detail::CurrentArm();
    if (arm == Arm::Off || !session || g_ended) return;
    g_session = session;
    if (!g_started) {
        g_started = true;
        g_host = session->role() == coop::net::Role::Host;
        DM::Enable();
        g_markBase = DM::Count(DM::Tag::kSleepEvents);
        detail::Go(0, "the fixture", detail::kJoinBoundMs);
    }
    if (!g_host) {
        if (arm != Arm::Alone) detail::GuestTick();
        return;
    }
    ReadHostWords();
    if (g_ended) return;
    switch (arm) {
    case Arm::Wake:  detail::WakeTick(); break;
    case Arm::Dream: detail::DreamTick(); break;
    case Arm::Two:   detail::TwoTick(); break;
    case Arm::Alone: detail::AloneTick(); break;
    default: break;
    }
    if (!g_ended && ::GetTickCount64() - g_since > g_boundMs)
        detail::Invalid("%s did not come within %llu s", g_what, static_cast<unsigned long long>(g_boundMs / 1000));
}

// A drill is one session: its end before the verdict measures nothing, and no second run starts.
void OnDisconnect() {
    detail::GuestReset();
    detail::WakeReset();
    coop::prop_drive_host::SetEndListener(nullptr);
    g_session = nullptr;
    if (detail::CurrentArm() == Arm::Off || !g_started || g_ended) return;
    g_ended = true;
    if (g_host) RV::Say(kTag, RV::Outcome::Invalid, "the session ended before the verdict");
}

}  // namespace coop::dev::sleep_events_drill

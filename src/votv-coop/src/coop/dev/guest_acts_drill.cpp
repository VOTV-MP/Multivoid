// coop/dev/guest_acts_drill.cpp -- see coop/dev/guest_acts_drill.h.

#include "coop/dev/guest_acts_drill.h"

#include "guest_acts_drill_detail.h"  // co-located private header (src tree, not include/)

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_hold.h"
#include "coop/dev/drill_marker.h"
#include "coop/dev/drill_props.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_element_tracker.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/rig_verdict.h"

#include "harness/autotest/peer_signal.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/world/world_instances.h"

#include <windows.h>

#include <cmath>
#include <iterator>
#include <string>

namespace coop::dev::guest_acts_drill {
namespace {

namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace DM = coop::dev::drill_marker;
namespace PS = harness::autotest::peer_signal;
namespace RV = coop::rig_verdict;
using detail::Word;

constexpr const char* kVerdict = "guest-acts";
constexpr DM::Tag kMark = DM::Tag::kGuestActs;
constexpr int kGuest = 1;
constexpr uint64_t kJoinMs = 480000;
constexpr uint64_t kStepBoundMs = 330000;   // a host step that waits on a walk or the other peer; past it, INVALID
constexpr uint32_t kValue = 0x00FFFFFFu;

using PartFn = bool (*)(coop::net::Session&, const detail::Heard*);
constexpr PartFn kParts[] = {&detail::sack::Host, &detail::breaks::Host, &detail::hole::Host, &detail::drive::Host};
constexpr int kPartCount = static_cast<int>(std::size(kParts));

bool g_joined = false, g_over = false;
int g_part = 0, g_step = 0, g_invinc = -1;
uint64_t g_stepMs = 0;
uint32_t g_markBase = 0, g_read = 0;
const char* g_phase = "join";

bool On() {
    static const bool on = coop::config::ResolveEnum(::coop::config_registry::rows::guest_acts_drill) == "ways";
    return on;
}

bool Hear(detail::Heard& h) {
    if (DM::Count(kMark) - g_markBase <= g_read) return false;
    const uint32_t t = DM::TokenAt(kMark, g_markBase + g_read++);
    h = {static_cast<Word>(t >> 24), t & kValue};
    return true;
}

void End(coop::net::Session& s, RV::Outcome o, const char* why) {
    if (g_over) return;
    RV::Say(kVerdict, o, "%s: %s", g_phase, why);
    detail::Send(s, Word::Over);
    g_over = true;
}

void HostTick(coop::net::Session& s) {
    if (!g_joined) {
        coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(kGuest);
        if (coop::host_world_settle::Settled() && s.IsSlotWorldReady(kGuest) && rp && rp->valid() && rp->HasPose()) {
            g_joined = true;
            detail::Next(0);
        } else if (detail::In() > kJoinMs) {
            End(s, RV::Outcome::Invalid, "the guest never came in");
        }
        return;
    }
    if (!s.IsSlotWorldReady(kGuest)) return End(s, RV::Outcome::Invalid, "the guest left");
    if (detail::In() > kStepBoundMs) {
        UE_LOGW("%s %s: host step %d did not end within its bound", detail::kTag, g_phase, g_step);
        return End(s, RV::Outcome::Invalid, "a step did not end within its bound");
    }
    detail::Heard h{};
    const bool heard = Hear(h);
    if (heard && h.word == Word::Failed) return End(s, RV::Outcome::Fail, detail::WhyText(h.value));
    if (heard && h.word == Word::Missed) return End(s, RV::Outcome::Invalid, detail::WhyText(h.value));
    if (!kParts[g_part](s, heard ? &h : nullptr) || g_over) return;
    UE_LOGI("%s %s passed", detail::kTag, g_phase);
    if (++g_part == kPartCount) return End(s, RV::Outcome::Pass, "what the guest takes, breaks, plants and unhooks is the host's");
    detail::Next(0);
}

void GuestTick(coop::net::Session& s) {
    detail::Heard h{};
    while (!g_over && Hear(h)) {
        if (h.word == Word::Over) {
            g_over = true;
            return;
        }
        detail::sack::GuestWord(s, h.word, h.value);
        detail::breaks::GuestWord(s, h.word, h.value);
        detail::hole::GuestWord(s, h.word, h.value);
        detail::drive::GuestWord(s, h.word, h.value);
    }
    if (g_over) return;
    detail::sack::GuestTick(s);
    detail::breaks::GuestTick(s);
    detail::hole::GuestTick(s);
    detail::drive::GuestTick(s);
}

}  // namespace

namespace detail {

const char* WhyText(uint32_t why) {
    static constexpr const char* kText[] = {
        "the guest's press on the drone's menu sent the host nothing",
        "the host refused the guest's break",
        "the guest's world holds two sacks",
        "the guest's world holds a sack after the drone took it",
        "the guest's world holds more shards than the host's",
        "the guest's hit on an unbreakable thing asked the host to break it",
        "the seed is still in the guest's hand",
        "the guest's world holds more plants than the host's",
        "the guest's box holds more drives than the host's",
        "the box in the guest's hand refused the drive that fell on it",
        "the guest found no drone",
        "the guest's look never took the drone",
        "a walk of the guest's failed",
        "the guest never had the host's prop",
        "the guest could not take the prop",
        "the guest's lethal call did not run",
        "the gate never judged the guest's hit on the unbreakable thing",
        "the seed did not come into the guest's hand",
        "the guest held no mound to stand beside",
        "the guest never saw the host's hole",
        "the guest's use of the hole did not run",
        "the guest never read the host's result",
        "what the guest carried never met the place it was taken to",
        "the guest's throw did not run",
    };
    return why < std::size(kText) ? kText[why] : "an unnamed reason";
}

uint64_t Now() { return ::GetTickCount64(); }
void* Me() { return coop::players::Registry::Get().Local(); }

void Send(coop::net::Session& s, Word w, uint32_t value) {
    if (!DM::Send(s, kMark, (static_cast<uint32_t>(w) << 24) | (value & kValue)))
        UE_LOGW("%s word %u refused by the send", kTag, static_cast<unsigned>(w));
}
void GuestFail(coop::net::Session& s, Why why) { Send(s, Word::Failed, static_cast<uint32_t>(why)); }
void GuestMiss(coop::net::Session& s, Why why) { Send(s, Word::Missed, static_cast<uint32_t>(why)); }

int Step() { return g_step; }
uint64_t In() { return Now() - g_stepMs; }
void Next(int step) {
    g_step = step;
    g_stepMs = Now();
}
void Phase(const char* name) {
    g_phase = name;
    UE_LOGI("%s %s begins", kTag, name);
}
void Fail(coop::net::Session& s, const char* why) { End(s, RV::Outcome::Fail, why); }
void Miss(coop::net::Session& s, const char* why) { End(s, RV::Outcome::Invalid, why); }

void* Copy(uint32_t eid) {
    void* const copy = coop::element::LivePropActor(static_cast<coop::element::ElementId>(eid));
    const std::wstring key = copy ? ue_wrap::prop::GetInteractableKeyString(copy) : std::wstring();
    return !key.empty() && key != L"None" ? copy : nullptr;
}

void* GuestBody() {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(kGuest);
    return rp && rp->valid() ? rp->GetActor() : nullptr;
}

int Instances(const wchar_t* cls, void** out, int cap) {
    const int found = static_cast<int>(ue_wrap::world_instances::Find(cls, out, cap));
    int live = 0;
    for (int i = 0; i < found && i < cap; ++i)
        if (out[i] && R::IsLive(out[i])) out[live++] = out[i];
    return live;
}

uint32_t CountOf(const wchar_t* cls) {
    void* all[128];
    return static_cast<uint32_t>(Instances(cls, all, 128));
}

float Dist(const ue_wrap::FVector& a, const ue_wrap::FVector& b) {
    const float dx = a.X - b.X, dy = a.Y - b.Y, dz = a.Z - b.Z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

uint32_t EidOf(void* actor) {
    if (!actor) return 0;
    const auto eid = coop::prop_element_tracker::GetPropElementIdForActor(actor);
    return eid == coop::element::kInvalidId ? 0u : static_cast<uint32_t>(eid);
}

void* LayByGuest(const wchar_t* path, float aheadCm, float sideCm) {
    void* const body = GuestBody();
    void* const cls = ue_wrap::asset_load::LoadObjectByPath(path);
    ue_wrap::FVector at{};
    if (!body || !cls || !E::TryGetActorLocation(body, at)) return nullptr;
    const ue_wrap::FVector f = E::GetActorForwardVector(body);
    const float x = at.X + f.X * aheadCm - f.Y * sideCm;
    const float y = at.Y + f.Y * aheadCm + f.X * sideCm;
    void* out = nullptr;
    namespace DP = coop::dev::drill_props;
    if (DP::DropOnFloor(Me(), cls, nullptr, x, y, at.Z, 400.f, 50.f, 30.f, &out) != DP::Drop::Spawned) return nullptr;
    return out;
}

void Look(const ue_wrap::FVector& at) {
    void* const me = Me();
    if (me) E::SetControlRotation(E::GetController(me), coop::director::LookAt(E::GetCameraLocation(), at));
}

void Walk::Start(const ue_wrap::FVector& to, float reachCm, bool carry, void* through) {
    walk_ = coop::director::StartBackgroundWalk(to, reachCm, 300, carry, through);
}
int Walk::State() const { return walk_ ? walk_->state.load() : 2; }
void Walk::Stop() {
    if (walk_ && walk_->state.load() == 0) coop::director::CancelBackgroundWalk(*walk_);
    walk_.reset();
}

}  // namespace detail

void Tick(coop::net::Session* s) {
    if (!On() || !s || !s->running() || !detail::Me()) return;
    if (!g_stepMs) {
        detail::Next(0);
        DM::Enable();
        // The guest's stand for the hole part crosses as a mark in the run's signal folder.
        if (!PS::Begin(kVerdict)) g_over = true;
    }
    if (!s->connected()) {
        if (!g_joined) detail::Next(0);
        return;
    }
    coop::dev::drill_hold::Hold(detail::Me(), L"startInvinc", g_invinc, 0, detail::kTag);
    if (g_over) return;
    if (s->role() == coop::net::Role::Host) HostTick(*s);
    else GuestTick(*s);
}

void OnDisconnect() {
    if (!On()) return;
    coop::dev::drill_hold::Put(detail::Me(), L"startInvinc", g_invinc, detail::kTag);
    detail::sack::Reset();
    detail::breaks::Reset();
    detail::hole::Reset();
    detail::drive::Reset();
    g_joined = g_over = false;
    g_part = g_step = 0;
    g_stepMs = 0;
    g_phase = "join";
    g_markBase = DM::Count(kMark);
    g_read = 0;
}

}  // namespace coop::dev::guest_acts_drill

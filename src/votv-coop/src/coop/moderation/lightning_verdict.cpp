// coop/moderation/lightning_verdict.cpp -- see coop/moderation/lightning_verdict.h.

#include "coop/moderation/lightning_verdict.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"  // the drill's red arm
#include "coop/moderation/lightning_list.h"
#include "coop/net/net_clock.h"
#include "coop/net/session.h"
#include "coop/player/level_visit.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/roster_ledger.h"
#include "coop/session/player_handshake.h"
#include "coop/voice/voice_walls.h"
#include "coop/world/weather_lightning.h"
#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"

#include <cmath>
#include <string>

namespace coop::lightning_verdict {
namespace {

namespace E  = ue_wrap::engine;
namespace LL = coop::lightning_list;
namespace N  = coop::net;
namespace PL = coop::players;
using ue_wrap::FVector;

constexpr uint64_t kLookMs = 250;
constexpr uint64_t kMinuteMs = 60'000;   // under the open sky before the first strike
constexpr uint64_t kOpenMs = 2'000;      // and before what is left goes on: a doorway is not outdoors
constexpr uint64_t kRoofMs = 2'000;      // something overhead for so long is a roof, for less a branch or a wire
constexpr uint64_t kPaceMs = 1'500;      // between two strikes at one player
constexpr uint64_t kTurnMs = 700;        // between two strikes at all, so two owed players are struck in turn
constexpr float kOverHeadCm = 40.f;      // above the head bone, clear of the body
constexpr float kHeadCm = 150.f;          // a head is no further from its body's centre
constexpr float kSkyCm = 60'000.f;
constexpr float kGroundCm = 1'000.f;

struct Watched {
    uint64_t openSince = 0;     // 0: under a roof, dead, or not in the world
    uint64_t coveredSince = 0;  // 0: nothing is overhead
    uint64_t nextAt = 0;
    bool     minuteOver = false;  // of what they are owed now
};

N::Session* g_session = nullptr;
coop::roster_ledger::PerSlotState<Watched> g_watched;
uint64_t g_nextLook = 0;
uint64_t g_nextAny = 0;

// The drill's red arm: a roof is no shelter.
bool RoofOff() {
    static const bool on = coop::config::ResolveEnum(::coop::config_registry::rows::lightning_verdict_red) == "roof_off";
    return on;
}

bool Hosting() { return g_session && g_session->running() && g_session->role() == N::Role::Host; }

const std::wstring& NickOf(int slot) {
    return slot ? coop::player_handshake::NicknameForSlot(slot) : coop::player_handshake::LocalNickname();
}

// A player who stands in the host's world, dead or alive: the host's own body for slot 0, a guest's puppet for the others.
struct Body {
    bool                in = false;
    void*               me = nullptr;
    coop::RemotePlayer* puppet = nullptr;

    explicit operator bool() const { return in; }
    bool Feet(FVector& out) const { return me ? E::TryGetActorLocation(me, out) : puppet->TryGetLocation(out); }
    // Of a player a blast knocked down the body shown here may fly off by itself for a moment, the head with it: then the place above
    // where they are.
    bool Head(FVector& out) const {
        FVector at{};
        if (!Feet(at)) return false;
        if (!(me ? E::ReadMainPlayerCameraLocation(me, out) : puppet->TryGetHeadPosition(out)) ||
            std::hypot(out.X - at.X, out.Y - at.Y, out.Z - at.Z) > kHeadCm)
            out = {at.X, at.Y, at.Z + 65.f};
        return true;
    }
};

Body InWorld(int slot) {
    Body b;
    if (!Hosting() || slot < 0 || slot >= PL::kMaxPeers || coop::level_visit::Visiting()) return b;
    if (slot == 0) {
        b.me = PL::Registry::Get().Local();
        b.in = b.me != nullptr;
        return b;
    }
    if (!g_session->IsSlotWorldReady(slot) || coop::level_visit::SlotBelow(slot)) return b;
    b.puppet = PL::Registry::Get().Puppet(static_cast<uint8_t>(slot));
    b.in = b.puppet && b.puppet->valid() && b.puppet->HasPose();
    return b;
}

bool Alive(int slot) {
    if (slot) return PL::Registry::Get().LifeOf(static_cast<uint8_t>(slot)) == PL::PuppetLife::Alive;
    bool ragdoll = false, dead = true;
    float health = 0.f;
    return E::ReadMainPlayerRagdollState(PL::Registry::Get().Local(), ragdoll, dead) && !dead &&
           ue_wrap::vitals::Read(ue_wrap::vitals::Field::Health, &health) && health > 0.f;
}

// Nothing on the line from above the head to the sky. A line that cannot be asked reads as clear, so the ground under them has to
// answer the same question first.
bool OpenSky(const Body& body) {
    void* const me = PL::Registry::Get().Local();
    FVector head{};
    if (!me || !body.Head(head)) return false;
    void* bodies[PL::kMaxPeers + 1];
    const int n = PL::Registry::Get().LiveBodies(bodies, PL::kMaxPeers + 1);
    FVector met{};
    if (!coop::voice::walls::Blocked(me, head, {head.X, head.Y, head.Z - kGroundCm}, bodies, n, met)) return false;
    return !coop::voice::walls::Blocked(me, {head.X, head.Y, head.Z + kOverHeadCm}, {head.X, head.Y, head.Z + kSkyCm}, bodies, n, met);
}

bool Strike(const Body& body) {
    FVector at{};
    return body.Feet(at) && coop::weather_lightning::StrikeAt(at);
}

void Look(int slot, uint64_t now) {
    Watched& w = g_watched[slot];
    const std::wstring& nick = NickOf(slot);
    const int left = LL::LeftFor(nick);
    if (!left) {
        w = Watched{};
        return;
    }
    const Body body = InWorld(slot);
    if (!body || !Alive(slot)) {
        w.openSince = w.coveredSince = 0;
        return;
    }
    if (!RoofOff() && !OpenSky(body)) {
        if (!w.coveredSince) w.coveredSince = now;
        if (now - w.coveredSince >= kRoofMs) w.openSince = 0;
        return;
    }
    w.coveredSince = 0;
    if (!w.openSince) w.openSince = now;
    if (now - w.openSince < (w.minuteOver ? kOpenMs : kMinuteMs)) return;
    w.minuteOver = true;
    if (now < w.nextAt || now < g_nextAny) return;
    w.nextAt = now + kPaceMs;
    g_nextAny = now + kTurnMs;
    LL::Set(nick, left - 1);
    if (!Strike(body)) {
        LL::Set(nick, left);
        UE_LOGW("lightning_verdict: HOST no strike could be made at slot %d", slot);
        return;
    }
    UE_LOGI("lightning_verdict: HOST struck slot %d (%s), %d left", slot, ue_wrap::log::Name(nick).c_str(), left - 1);
}

}  // namespace

void Install(N::Session* session) { g_session = session; }

void Tick() {
    if (!Hosting()) return;
    const uint64_t now = N::NowMs();
    if (now < g_nextLook) return;
    g_nextLook = now + kLookMs;
    for (int slot = 0; slot < PL::kMaxPeers; ++slot) Look(slot, now);
}

Answer StrikeNow(int slot) {
    const Body body = InWorld(slot);
    if (!body) return Answer::NotHere;
    if (!Alive(slot)) return Answer::Dead;
    if (!Strike(body)) return Answer::NoStrike;
    UE_LOGI("lightning_verdict: HOST struck slot %d (%s) at a press", slot,
            ue_wrap::log::Name(NickOf(slot)).c_str());
    return Answer::Struck;
}

int OwedTo(int slot) {
    return Hosting() && slot >= 0 && slot < PL::kMaxPeers ? LL::LeftFor(NickOf(slot)) : 0;
}

void Owe(int slot, int strikes) {
    if (!Hosting() || slot < 0 || slot >= PL::kMaxPeers) return;
    LL::Set(NickOf(slot), strikes);
    UE_LOGI("lightning_verdict: HOST slot %d is owed %d strike(s)", slot, OwedTo(slot));
}

// The session is kept: this runs when the last guest leaves too, and the host goes on hosting.
void OnDisconnect() { g_nextLook = g_nextAny = 0; }

namespace dev {
bool UnderOpenSky(int slot) {
    const Body body = InWorld(slot);
    return body && OpenSky(body);
}
}  // namespace dev

}  // namespace coop::lightning_verdict

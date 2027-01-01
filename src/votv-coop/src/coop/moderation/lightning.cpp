// coop/moderation/lightning.cpp -- see coop/moderation/lightning.h.

#include "coop/moderation/lightning.h"

#include "coop/cheats/world_cheats.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/net_clock.h"
#include "coop/net/session.h"
#include "coop/player/level_visit.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/roster_ledger.h"
#include "coop/world/weather_lightning.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/types.h"

#include <array>

namespace coop::moderation::lightning {
namespace {

namespace PL = coop::players;

// One player's run; a count of 0 is none.
struct Run {
    PlayerToken target;
    int         count = 0;
    int         struck = 0;
    uint64_t    nextMs = 0;
};

std::array<Run, PL::kMaxPeers> g_runs;
int g_running = 0;
dev::Ended g_ended;

// [dev] the drill's red (lightning_red=once): a run ends after its first strike.
bool RedOnce() {
    static const bool once = coop::config::ResolveEnum(::coop::config_registry::rows::lightning_red) == "once";
    return once;
}

// Whether the token's player still holds the seat.
bool Seated(const coop::net::Session& s, const PlayerToken& t) {
    return s.peerGenerationForSlot(t.slot) == t.generation && coop::roster_ledger::Get(t.slot).playerNo == t.playerNo;
}

// The guest's body while they stand in the host's world, dead or alive, else null.
coop::RemotePlayer* InWorld(const coop::net::Session& s, int slot) {
    if (coop::level_visit::Visiting() || !s.IsSlotWorldReady(slot) || coop::level_visit::SlotBelow(slot)) return nullptr;
    coop::RemotePlayer* const body = PL::Registry::Get().Puppet(static_cast<uint8_t>(slot));
    return body && body->valid() && body->HasPose() ? body : nullptr;
}

PL::PuppetLife LifeOf(int slot) { return PL::Registry::Get().LifeOf(static_cast<uint8_t>(slot)); }

bool Strike(const coop::RemotePlayer& body) {
    ue_wrap::FVector at{};
    // A strike of the host's own world, shown to every client.
    return body.TryGetLocation(at) && coop::weather_lightning::StrikeFor(at, -1);
}

// Why a run can no longer go on, or null while it can.
const char* Broken(const Run& r) {
    coop::net::Session* const s = HostedSession();
    if (!s) return "the session ended";
    if (!Seated(*s, r.target)) return "the player left";
    if (!coop::cheats::world_cheats::On()) return "the cheats are off";
    if (!InWorld(*s, r.target.slot)) return "the player is not in this world";
    if (LifeOf(r.target.slot) != PL::PuppetLife::Alive) return "the player died";
    return nullptr;
}

void End(Run& r, const char* why) {
    UE_LOGI("lightning: #%u (slot %d) ended after %d of %d strike(s): %s", static_cast<unsigned>(r.target.playerNo),
            r.target.slot, r.struck, r.count, why);
    ++g_ended.runs;
    g_ended.struck = r.struck;
    r = Run{};
    --g_running;
}

void SayStrike(const Run& r) {
    UE_LOGI("lightning: #%u (slot %d) struck, %d of %d", static_cast<unsigned>(r.target.playerNo), r.target.slot,
            r.struck, r.count);
}

}  // namespace

Result Start(const PlayerToken& target, int count) {
    UE_ASSERT_GAME_THREAD("moderation::lightning::Start");
    coop::net::Session* const s = HostedSession();
    if (!s) return Result::NoSession;
    if (!target.valid() || target.slot >= PL::kMaxPeers || !Seated(*s, target)) return Result::Gone;
    Run& r = g_runs[target.slot];
    if (r.count) {
        // A run Tick has not yet ended, whose player may be gone, does not hold the seat against this order.
        const char* const why = Broken(r);
        if (!why) return Result::Busy;
        End(r, why);
    }
    if (!s->IsSlotWorldReady(target.slot) || LifeOf(target.slot) == PL::PuppetLife::None) return Result::Joining;
    const coop::RemotePlayer* const body = InWorld(*s, target.slot);
    if (!body) return Result::NotHere;
    if (LifeOf(target.slot) != PL::PuppetLife::Alive) return Result::NotAlive;
    if (!Strike(*body)) {
        UE_LOGW("lightning: #%u (slot %d) -- no strike could be made", static_cast<unsigned>(target.playerNo),
                target.slot);
        return Result::NoStrike;
    }
    r = Run{target, count, 1, coop::net::NowMs() + kPaceMs};
    ++g_running;
    UE_LOGI("lightning: #%u (slot %d) is to be struck %d time(s)", static_cast<unsigned>(target.playerNo), target.slot,
            count);
    SayStrike(r);
    if (RedOnce()) End(r, "the red arm's one strike");
    return Result::Started;
}

void Tick() {
    if (g_running == 0) return;
    UE_ASSERT_GAME_THREAD("moderation::lightning::Tick");
    const uint64_t now = coop::net::NowMs();
    for (Run& r : g_runs) {
        if (!r.count) continue;
        if (const char* const why = Broken(r)) {
            End(r, why);
            continue;
        }
        if (now < r.nextMs) continue;
        if (r.struck >= r.count) {
            End(r, "all were made");
            continue;
        }
        const coop::RemotePlayer* const body = InWorld(*HostedSession(), r.target.slot);
        if (!body || !Strike(*body)) {
            End(r, "a strike could not be made");
            continue;
        }
        ++r.struck;
        r.nextMs = now + kPaceMs;
        SayStrike(r);
    }
}

void OnDisconnect() {
    UE_ASSERT_GAME_THREAD("moderation::lightning::OnDisconnect");
    for (Run& r : g_runs) {
        if (!r.count) continue;
        const char* const why = Broken(r);
        End(r, why ? why : "the session ended");
    }
}

namespace dev {
Ended LastEnded() { return g_ended; }
}  // namespace dev

}  // namespace coop::moderation::lightning

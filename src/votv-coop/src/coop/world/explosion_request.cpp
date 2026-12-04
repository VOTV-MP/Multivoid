// coop/world/explosion_request.cpp -- see coop/world/explosion_request.h.

#include "coop/world/explosion_request.h"

#include "explosion_request_internal.h"  // co-located private header (src tree, not include/)

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/world/explosion_recipe.h"
#include "coop/world/spawn_authority.h"

#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/refusal_tally.h"
#include "coop/net/session.h"
#include "coop/player/roster_ledger.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/world/explosion_source.h"

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace coop::explosion_request {
namespace {

namespace RC = coop::explosion_recipe;
namespace XS = ue_wrap::explosion_source;

std::atomic<coop::net::Session*> g_session{nullptr};

Counters g_counters{};
coop::roster_ledger::PerSlotState<detail::Slot> g_slots;

// The first refusal after a quiet spell is said at once and a burst is summed into one line per window
// (coop/net/refusal_tally.h), so a sender at the edge's rate cannot make the log the cost.
coop::net::RefusalTally g_refusals{"explosion_request"};

// Developer red arm (config_registry_rows_dev_shots.inc): a fireball's blast is no projectile's, as before its row.
bool FireballBlastOff() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::shots_fireball_blast_off);
    return s;
}

bool Finite3(const float v[3]) { return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]); }

bool Zero3(const float v[3]) { return v[0] == 0.0f && v[1] == 0.0f && v[2] == 0.0f; }

// A kind with the source classes that cause it, the ids it carries, and the fields it leaves zero. A projectile's shotId
// is its ShotReport's number, a u16 that is never 0; the shot's row must have this srcClass as its blast, which the judge
// reads from the row once it has found the shot.
bool RequestWellFormed(const coop::net::ExplosionRequestPayload& p) {
    if (!std::isfinite(p.pillLevel) || !Finite3(p.loc)) return false;
    const XS::Kind src = RC::KindOfSrcClass(p.srcClass);
    switch (static_cast<RC::RequestKind>(p.kind)) {
        case RC::RequestKind::Projectile:
            return (src == XS::Kind::Rocket || src == XS::Kind::Sticky || (src == XS::Kind::Fireball && !FireballBlastOff())) &&
                   p.shotId != 0 &&
                   p.shotId <= detail::kMaxShotId && p.pillLevel == 0.0f;
        case RC::RequestKind::Hand:
            return (src == XS::Kind::Grenade || src == XS::Kind::Pipebomb || src == XS::Kind::PoopGrenade ||
                    src == XS::Kind::SoapGrenade) && p.shotId == 0 && p.pillLevel == 0.0f;
        case RC::RequestKind::Self:
            return src == XS::Kind::Player && p.shotId == 0 && Zero3(p.loc);
        case RC::RequestKind::Atv:  // its own wire kind (AtvExplodeRequest), never this one
            return false;
    }
    return false;
}

}  // namespace

const char* RefusalName(Refusal r) {
    switch (r) {
        case Refusal::Malformed:     return "malformed";
        case Refusal::QueueFull:     return "queue_full";
        case Refusal::NotWorldReady: return "not_world_ready";
        case Refusal::UnknownShot:   return "unknown_shot";
        case Refusal::Reach:         return "reach";
        case Refusal::NoExplosive:   return "no_explosive";
        case Refusal::HandBound:     return "hand_bound";
        case Refusal::NoPuppet:      return "no_puppet";
        case Refusal::PuppetDead:    return "puppet_dead";
        case Refusal::Unresolved:    return "unresolved";
        case Refusal::SpawnFailed:   return "spawn_failed";
        case Refusal::NotSyncer:     return "not_syncer";
        case Refusal::Blown:         return "blown";
        case Refusal::UnknownAtv:    return "unknown_atv";
        case Refusal::NoTp:          return "no_tp";
        case Refusal::Count:         break;
    }
    return "unknown";
}

Counters GetCounters() { return g_counters; }

namespace detail {

void Refuse(uint8_t slot, Refusal r) {
    ++g_counters.refused[static_cast<int>(r)];
    g_refusals.Note(slot, RefusalName(r), coop::net::RefusalTally::Clock::now());
}

coop::net::Session* SessionPtr() { return g_session.load(std::memory_order_acquire); }

bool ValidSenderSlot(int senderSlot) { return senderSlot >= 1 && senderSlot < coop::net::kMaxPeers; }

bool SenderWorldReady(uint8_t slot) {
    const coop::net::Session* s = SessionPtr();
    return s && s->IsSlotWorldReady(slot);
}

Slot& SlotOf(uint8_t slot) { return g_slots[slot]; }

Counters& MutCounters() { return g_counters; }

}  // namespace detail

void Install(coop::net::Session* s) {
    g_session.store(s, std::memory_order_release);
    detail::InstallClient();
}

void Tick() {
    if (coop::spawn_authority::IsActiveClientSession()) XS::Resolve();  // only a client reads a source class
    g_refusals.Flush(coop::net::RefusalTally::Clock::now());
    coop::net::Session* s = detail::SessionPtr();
    if (!s || !s->running() || s->role() != coop::net::Role::Host) return;
    // Per slot, in order: the blasts of its shots (the shots lane served the shots before this tick), then the blasts of its
    // body, then its ATV's.
    for (uint8_t slot = 1; slot < coop::net::kMaxPeers; ++slot) {
        detail::Slot& sl = g_slots[slot];
        sl.shotBlast.Serve(detail::kShotBlast, coop::net::NowMs, [&](const detail::RequestItem& it) {
            return detail::JudgeShotBlast(slot, sl, it);
        });
        sl.bodyBlast.Serve(detail::kBodyBlast, coop::net::NowMs, [&](const detail::RequestItem& it) {
            return detail::JudgeBody(slot, sl, it);
        });
        sl.atvBlast.Serve(detail::kAtvBlast, coop::net::NowMs, [&](const detail::AtvItem& it) {
            return detail::JudgeAtvBlast(slot, it);
        });
    }
}

void OnWorldChange() {
    for (int i = 0; i < g_slots.size(); ++i) g_slots[i] = detail::Slot{};
}

void OnDisconnect() {
    char line[512];
    size_t n = 0;
    line[0] = '\0';
    for (int r = 0; r < static_cast<int>(Refusal::Count); ++r) {
        if (g_counters.refused[r] == 0 || n >= sizeof(line)) continue;
        const int w = std::snprintf(line + n, sizeof(line) - n, " %s=%llu",
                                    RefusalName(static_cast<Refusal>(r)),
                                    static_cast<unsigned long long>(g_counters.refused[r]));
        if (w > 0) n += static_cast<size_t>(w);
    }
    const Counters& c = g_counters;
    const auto u = [](uint64_t v) { return static_cast<unsigned long long>(v); };
    const bool hostSaw = n > 0 || c.waited || c.lateAccepted || c.requestsAccepted[0] || c.requestsAccepted[1] ||
                         c.requestsAccepted[2] || c.requestsAccepted[3];
    if (hostSaw)
        UE_LOGI("[EXPLOSION] request lane at disconnect: requests=%llu/%llu/%llu/%llu waited=%llu lateAccepted=%llu "
                "refused%s", u(c.requestsAccepted[0]), u(c.requestsAccepted[1]), u(c.requestsAccepted[2]),
                u(c.requestsAccepted[3]), u(c.waited), u(c.lateAccepted), line);
    if (c.requestsSent[0] || c.requestsSent[1] || c.requestsSent[2] || c.requestsSent[3] || c.clientDropped ||
        c.unmappedProjectile || c.atvBirthUnowned)
        UE_LOGI("[EXPLOSION] request lane at disconnect (client): requestsSent=%llu/%llu/%llu/%llu clientDropped=%llu "
                "unmappedProjectile=%llu atvBirthUnowned=%llu", u(c.requestsSent[0]), u(c.requestsSent[1]),
                u(c.requestsSent[2]), u(c.requestsSent[3]), u(c.clientDropped), u(c.unmappedProjectile),
                u(c.atvBirthUnowned));
    for (int i = 0; i < g_slots.size(); ++i) g_slots[i] = detail::Slot{};
    detail::ClearClient();
    detail::ClearAtvClient();
    g_counters = Counters{};
    g_refusals.Clear();
}

void OnRequestReceived(int senderSlot, const uint8_t* bytes, uint16_t len) {
    if (!detail::ValidSenderSlot(senderSlot)) return;  // the dispatch's own guard, kept at this lane's edge
    const auto slot = static_cast<uint8_t>(senderSlot);
    coop::net::ExplosionRequestPayload p{};
    if (!detail::SenderWorldReady(slot)) return detail::Refuse(slot, Refusal::NotWorldReady);
    if (!bytes || len != sizeof(p)) return detail::Refuse(slot, Refusal::Malformed);
    std::memcpy(&p, bytes, sizeof(p));
    if (!RequestWellFormed(p)) return detail::Refuse(slot, Refusal::Malformed);
    detail::Slot& sl = detail::SlotOf(slot);
    const bool projectile = p.kind == static_cast<uint8_t>(RC::RequestKind::Projectile);
    auto& queue = projectile ? sl.shotBlast : sl.bodyBlast;
    const size_t cap = projectile ? detail::kShotBlastCap : detail::kBodyBlastCap;
    if (!queue.Push(detail::RequestItem{p, coop::net::NowMs()}, cap)) detail::Refuse(slot, Refusal::QueueFull);
}

}  // namespace coop::explosion_request

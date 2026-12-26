// coop/creatures/walker_gaze.cpp -- see coop/creatures/walker_gaze.h.

#include "coop/creatures/walker_gaze.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/creatures/walker_state_client.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/net/wire_key_util.h"

#include "ue_wrap/actors/ambient_creature.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"

#include <cstdint>
#include <cstring>

namespace coop::walker_gaze {
namespace {

namespace AC = ue_wrap::ambient_creature;
namespace R = ue_wrap::reflection;

constexpr size_t   kRows = 8;
constexpr uint64_t kUnseenHoldMs = 100;    // how long an "unseen" holds before it is sent
constexpr uint64_t kSendLogEveryMs = 1000;

// A copy: the walker's key (the word names it so), the copy, and the level the host holds from this client (-1 none yet, so the
// first judgement is sent whatever it is).
struct Watched {
    bool               used = false;
    coop::net::WireKey key{};
    void*              actor = nullptr;
    int32_t            index = -1;
    int32_t            serial = 0;
    int8_t             told = -1;
    uint64_t           unseenSinceMs = 0;  // when the copy left the view while the host holds "seen"; 0 while it is in it
};
Watched               g_rows[kRows];
size_t                g_count = 0;
bool                  g_fullSaid = false;
bool                  g_installAsked = false;  // the subscription is asked for once: a full table stays full, said once
bool                  g_noLevelArmed = false;  // [dev] ArmNoLevelRed
coop::net::Session*   g_session = nullptr;
ue_wrap::CachedObjRef g_controller;  // player 0's controller, held across frames

// The send line, at most one a second, with the count of words sent since the last one.
uint64_t g_loggedMs = 0;
uint32_t g_unlogged = 0;

bool SameKey(const coop::net::WireKey& a, const coop::net::WireKey& b) {
    return a.len == b.len && std::memcmp(a.data, b.data, a.len) == 0;
}

Watched* Find(const coop::net::WireKey& key) {
    for (Watched& r : g_rows)
        if (r.used && SameKey(r.key, key)) return &r;
    return nullptr;
}

bool StillThere(const Watched& r) {
    return R::SlotSerial(r.index) == r.serial && R::InternalIndexOf(r.actor) == r.index && R::IsLive(r.actor);
}

void LogSent(const coop::net::WireKey& key, bool seen) {
    const uint64_t now = coop::net::NowMs();
    if (now - g_loggedMs < kSendLogEveryMs) {
        ++g_unlogged;
        return;
    }
    g_loggedMs = now;
    if (g_unlogged > 0)
        UE_LOGI("walker_gaze: this player %s walker '%ls' (%u more word(s) sent since the last line)",
                seen ? "sees" : "no longer sees", coop::net::StringFromWireKey(key).c_str(), g_unlogged);
    else
        UE_LOGI("walker_gaze: this player %s walker '%ls'", seen ? "sees" : "no longer sees",
                coop::net::StringFromWireKey(key).c_str());
    g_unlogged = 0;
}

bool Send(const coop::net::WireKey& key, bool seen) {
    if (!g_session) return false;
    coop::net::WalkerSeenPayload p{};
    p.key = key;
    p.seen = seen ? 1 : 0;
    if (!g_session->SendReliable(coop::net::ReliableKind::WalkerSeen, &p, sizeof(p))) return false;
    LogSent(key, seen);
    return true;
}

// The mannequin drill's red: once armed, a "seen" is never taken back, so the host keeps it and the drill's release step must
// FAIL.
bool RedNoLevel() {
    static const bool s_red = coop::config::ResolveEnum(::coop::config_registry::rows::mannequin_drill) == "no_level";
    return s_red && g_noLevelArmed;
}

// A row's end: a "seen" the host holds is taken back first.
void Retire(Watched& r) {
    if (r.told == 1 && !RedNoLevel()) Send(r.key, false);
    r = Watched{};
    if (g_count > 0) --g_count;
}

// The state client's word: a copy was applied, or ended. Every copy gets a row, whatever its walker hunts.
void OnCopy(const coop::net::WireKey& key, void* copy, bool ended) {
    Watched* r = Find(key);
    if (ended) {
        if (r) Retire(*r);
        return;
    }
    if (!r) {
        for (Watched& slot : g_rows)
            if (!slot.used) {
                r = &slot;
                break;
            }
        if (!r) {
            if (!g_fullSaid) {
                g_fullSaid = true;
                UE_LOGW("walker_gaze: %zu copies are judged here -- another is not judged (said once)", kRows);
            }
            return;
        }
        r->used = true;
        r->key = key;
        ++g_count;
    }
    if (r->actor != copy) {
        r->actor = copy;
        r->index = R::InternalIndexOf(copy);
        r->serial = R::SlotSerial(r->index);
        r->told = -1;
        r->unseenSinceMs = 0;
    }
}

// Send what this frame's reading changes: a "seen" at once, an "unseen" once it has held.
void Judge(Watched& r, bool seen) {
    if (seen) {
        r.unseenSinceMs = 0;
        if (r.told != 1 && Send(r.key, true)) r.told = 1;
        return;
    }
    if (r.told == 0) return;
    if (r.told == 1) {
        if (RedNoLevel()) return;
        const uint64_t now = coop::net::NowMs();
        if (r.unseenSinceMs == 0) r.unseenSinceMs = now;
        if (now - r.unseenSinceMs < kUnseenHoldMs) return;
    }
    if (Send(r.key, false)) r.told = 0;
}

}  // namespace

void Install(coop::net::Session& session) {
    UE_ASSERT_GAME_THREAD("walker_gaze::Install");
    if (session.role() != coop::net::Role::Client) return;
    g_session = &session;
    if (g_installAsked) return;
    g_installAsked = true;
    coop::walker_state_client::SubscribeCopies(&OnCopy);
}

void Tick() {
    if (g_count == 0) return;
    // The walker's own read: the controller of player 0 and the mesh's bounds, as its tick reads them. The Blueprint's test has
    // no range term, so a copy is judged at any distance (the host counts the reach). The controller is held across frames and
    // read again only when it is gone or the world changed.
    void* controller = g_controller.Get();
    for (Watched& r : g_rows) {
        if (!r.used) continue;
        if (!StillThere(r)) {
            Retire(r);
            continue;
        }
        if (!controller) {
            controller = AC::WalkerGazeController(r.actor);
            g_controller.Set(controller);
        }
        Judge(r, controller && AC::WalkerInView(r.actor, controller));
    }
}

void ArmNoLevelRed() { g_noLevelArmed = true; }

void OnDisconnect() {
    g_noLevelArmed = false;
    for (Watched& r : g_rows) r = Watched{};
    g_count = 0;
    g_fullSaid = false;
    g_session = nullptr;
    g_controller.Reset();
    g_loggedMs = 0;
    g_unlogged = 0;
}

}  // namespace coop::walker_gaze

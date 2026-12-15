// coop/creatures/walker_gaze.cpp -- see coop/creatures/walker_gaze.h.

#include "coop/creatures/walker_gaze.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/registry.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/net/wire_key_util.h"
#include "coop/player/players_registry.h"
#include "coop/session/net_pump.h"

#include "ue_wrap/actors/ambient_creature.h"
#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

#include <cstdint>
#include <cstring>
#include <vector>

namespace coop::walker_gaze {
namespace {

namespace AC = ue_wrap::ambient_creature;
namespace E = ue_wrap::engine;
namespace PL = coop::players;
namespace R = ue_wrap::reflection;
namespace V = ue_wrap::vitals;

// A sight is sent once it holds 100 ms, so a walker on the edge of the view does not send a word each frame.
constexpr uint64_t kAcquireMs = 100;

struct Copy {
    coop::net::WireKey key{};
    void*              actor = nullptr;
    int32_t            index = -1;
    int32_t            serial = 0;
    bool               reported = false;
    uint64_t           firstSeenMs = 0;
};
std::vector<Copy>    g_rows;
coop::net::Session*   g_session = nullptr;
bool                  g_noLevelArmed = false;  // [dev] ArmNoLevelRed
ue_wrap::CachedObjRef g_controller;  // player 0's controller, held across frames

bool SameKey(const coop::net::WireKey& a, const coop::net::WireKey& b) {
    return a.len == b.len && std::memcmp(a.data, b.data, a.len) == 0;
}

Copy* Find(const coop::net::WireKey& key) {
    for (Copy& r : g_rows)
        if (SameKey(r.key, key)) return &r;
    return nullptr;
}

bool StillThere(const Copy& r) {
    return R::SlotSerial(r.index) == r.serial && R::InternalIndexOf(r.actor) == r.index && R::IsLive(r.actor) &&
           coop::element::Registry::Get().EidForActor(r.actor) != coop::element::kInvalidId;
}

bool Send(const coop::net::WireKey& key, bool seen) {
    if (!g_session) return false;
    coop::net::WalkerSeenPayload p{};
    p.key = key;
    p.seen = seen ? 1 : 0;
    if (!g_session->SendReliable(coop::net::ReliableKind::WalkerSeen, &p, sizeof(p))) return false;
    UE_LOGI("walker_gaze: this player %s walker '%.*s'", seen ? "sees" : "no longer sees",
            static_cast<int>(key.len), key.data);
    return true;
}

bool OutsideReach(void* copy, const ue_wrap::FVector& from) {
    ue_wrap::FVector to{};
    if (!E::TryGetRootLocationRaw(copy, to)) return false;
    const float dx = from.X - to.X, dy = from.Y - to.Y, dz = from.Z - to.Z;
    return dx * dx + dy * dy + dz * dz > kWalkerGazeReachCm * kWalkerGazeReachCm;
}

}  // namespace

void OnBound(void* copy, const std::wstring& name) {
    if (!g_session || name.empty()) return;
    coop::net::WireKey key{};
    coop::net::WireKeyFromString(name, key);
    if (!key.len) return;
    for (Copy& r : g_rows)
        if (r.actor == copy && !SameKey(r.key, key)) r.actor = nullptr;
    Copy* r = Find(key);
    if (!r) {
        r = &g_rows.emplace_back();
        r->key = key;
    }
    if (r->actor != copy || !StillThere(*r)) {
        r->actor = copy;
        r->index = R::InternalIndexOf(copy);
        r->serial = R::SlotSerial(r->index);
        r->firstSeenMs = 0;
    }
}

void OnCopyEnd(void* copy) {
    for (Copy& r : g_rows) {
        if (r.actor != copy) continue;
        r.actor = nullptr;
        return;
    }
}

void Install(coop::net::Session& session) {
    UE_ASSERT_GAME_THREAD("walker_gaze::Install");
    if (session.role() != coop::net::Role::Client) return;
    g_session = &session;
}

void Tick() {
    if (g_rows.empty()) return;
    void* const local = PL::Registry::Get().Local();
    float health = 0.f;
    ue_wrap::FVector from{};
    const bool canSee = local && coop::net_pump::IsWorldSettled() && V::Read(V::Field::Health, &health) && health > 0.f;
    // Use raw positions for the client-side reach edge. The host verifies distance when admitting a report.
    const bool havePosition = canSee && E::TryGetRootLocationRaw(local, from);
    const uint64_t now = coop::net::NowMs();
    void* controller = g_controller.Get();
    for (size_t i = 0; i < g_rows.size();) {
        Copy& r = g_rows[i];
        const bool bound = r.actor && StillThere(r);
        if (bound && canSee && !controller) {
            controller = AC::WalkerGazeController(r.actor);
            g_controller.Set(controller);
        }
        const bool seen = bound && canSee && controller && !(havePosition && OutsideReach(r.actor, from)) &&
                          AC::WalkerInView(r.actor, controller);
        // Require a stable acquisition to limit frustum chatter. Release immediately when the view is lost.
        if (!seen) r.firstSeenMs = 0;
        else if (r.firstSeenMs == 0) r.firstSeenMs = now;
        const bool level = seen && now - r.firstSeenMs >= kAcquireMs;
        static const bool s_redNoLevel = coop::config::ResolveEnum(::coop::config_registry::rows::mannequin_drill) == "no_level";
        if (r.reported != level && !(s_redNoLevel && g_noLevelArmed && bound && canSee && !level) && Send(r.key, level))
            r.reported = level;
        if (!bound && !r.reported) {
            r = g_rows.back();
            g_rows.pop_back();
        } else {
            ++i;
        }
    }
}

void ArmNoLevelRed() { g_noLevelArmed = true; }

void OnDisconnect() {
    g_rows.clear();
    g_session = nullptr;
    g_controller.Reset();
}

}  // namespace coop::walker_gaze

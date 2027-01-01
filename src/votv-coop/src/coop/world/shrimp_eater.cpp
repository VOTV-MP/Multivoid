// coop/world/shrimp_eater.cpp -- see coop/world/shrimp_eater.h.
//
// shrimpEaterMaster_C.eat (0.9.0n): the shrimp is lib.closestActor(gamemode.shrimps, lastloc); a prop_food_C at or
// above 60 C, at or below 0 C, or under water is skipped, and so is one with player 0 within 10000 of lastloc, one
// wasRecentlyRendered(5), or a day too early. The host's check here reads the same spot and the same nearest shrimp
// for every client's player, as the eat is about to run.

#include "coop/world/shrimp_eater.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"  // shrimp_keep_off, shrimp_client_eats: the shrimp eater drill's reds
#include "coop/net/session.h"
#include "coop/player/puppet_drive.h"
#include "coop/player/remote_player.h"
#include "coop/player/slot_count.h"
#include "coop/world/spawn_authority.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/world_singleton.h"

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace coop::shrimp_eater {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowEat, "shrimp_eater", L"shrimpEaterMaster_C", L"eat", Declared);
constexpr int kTag = 0x53484500;   // 'SHE'

constexpr float kNearCm = 10000.f;   // the game's own 100 m round the last spot
constexpr float kViewCm = 30000.f;   // how far a client's player is taken to see a shrimp pack
constexpr float kViewCos = 0.5f;     // within 60 degrees of its aim

std::atomic<N::Session*> g_session{nullptr};
uint64_t g_refusals[static_cast<int>(Refusal::kCount)] = {};   // game thread, as the gate's callbacks are

sg::Verdict Refuse(Refusal why) {
    ++g_refusals[static_cast<int>(why)];
    return sg::Verdict::Cancel;
}

bool IsHost() {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->running() && s->role() == N::Role::Host;
}

float Dist(const ue_wrap::FVector& a, const ue_wrap::FVector& b) {
    return std::sqrt((a.X - b.X) * (a.X - b.X) + (a.Y - b.Y) * (a.Y - b.Y) + (a.Z - b.Z) * (a.Z - b.Z));
}

// The gamemode's `shrimps`, the shrimp packs the eater picks from.
struct Arr { void** data; int32_t num; int32_t max; };
const Arr* Shrimps() {
    void* const gm = ue_wrap::world_singleton::Gamemode();
    const int32_t off = gm ? R::FindPropertyOffset(R::ClassOf(gm), L"shrimps") : -1;
    return off < 0 ? nullptr : reinterpret_cast<const Arr*>(static_cast<const uint8_t*>(gm) + off);
}

bool ReadVec(void* obj, const wchar_t* field, ue_wrap::FVector& out) {
    const int32_t off = obj ? R::FindPropertyOffset(R::ClassOf(obj), field) : -1;
    if (off < 0) return false;
    std::memcpy(&out, static_cast<const uint8_t*>(obj) + off, sizeof(out));
    return true;
}

// HOST: the shrimp this eat would take, and why a client's player keeps it (`which`), or null.
const char* KeptByClient(void* master, void*& shrimp, Refusal& which) {
    ue_wrap::FVector last{}, at{};
    shrimp = ReadVec(master, L"lastloc", last) ? NearestShrimp(last) : nullptr;
    if (!shrimp || !ue_wrap::engine::TryGetActorLocation(shrimp, at)) return nullptr;
    bool inView = false;
    for (int slot = 1; slot < coop::players::kMaxPeers; ++slot) {
        coop::RemotePlayer& rp = coop::puppet_drive::Puppet(slot);
        ue_wrap::FVector eye{};
        if (!rp.valid() || !rp.TryGetEyePosition(eye)) continue;
        if (Dist(eye, last) < kNearCm) {
            which = Refusal::Near;
            return "a client's player is near";
        }
        const float d = Dist(at, eye);
        if (d > kViewCm || d < 1.f) continue;
        const ue_wrap::FVector aim = rp.GetLatestAimDirection();
        const float dot = (aim.X * (at.X - eye.X) + aim.Y * (at.Y - eye.Y) + aim.Z * (at.Z - eye.Z)) / d;
        inView = inView || dot > kViewCos;
    }
    if (!inView) return nullptr;
    which = Refusal::InView;
    return "a client's player has it in view";
}

sg::Verdict OnEatPre(const sg::Call& call) {
    if (call.tag != kTag) return sg::Verdict::Run;
    if (coop::spawn_authority::IsActiveClientSession()) {   // the host's Arirals eat
        // [dev] shrimp_client_eats, the drill's guest red: this client's eat runs as the game makes it.
        static const bool eats = coop::config::ResolveFlag(::coop::config_registry::rows::shrimp_client_eats);
        return eats ? sg::Verdict::Run : Refuse(Refusal::ClientsOwn);
    }
    if (!IsHost()) return sg::Verdict::Run;
    // [dev] shrimp_keep_off, the drill's host red: the host's eat is never refused.
    static const bool keepOff = coop::config::ResolveFlag(::coop::config_registry::rows::shrimp_keep_off);
    if (keepOff) return sg::Verdict::Run;
    void* shrimp = nullptr;
    Refusal which = Refusal::Near;
    const char* why = KeptByClient(call.object, shrimp, which);
    if (!why) return sg::Verdict::Run;
    static R::SlotId s_lastShrimp;
    static const char* s_lastWhy = nullptr;
    const R::SlotId id = R::SlotOf(shrimp);
    if (!(id == s_lastShrimp) || why != s_lastWhy)   // said once a shrimp and reason, not at every 15 s eat
        UE_LOGI("shrimp_eater: the Arirals leave shrimp %d.%d -- %s", id.index, id.serial, why);
    s_lastShrimp = id;
    s_lastWhy = why;
    return Refuse(which);
}

}  // namespace

void* NearestShrimp(const ue_wrap::FVector& spot) {
    const Arr* a = Shrimps();
    if (!a || !a->data) return nullptr;
    void* nearest = nullptr;
    float best = 1e30f;
    for (int32_t i = 0; i < a->num; ++i) {
        ue_wrap::FVector at{};
        void* const o = a->data[i];
        if (!o || !R::IsLive(o) || !ue_wrap::engine::TryGetActorLocation(o, at)) continue;
        const float d = Dist(at, spot);
        if (d < best) { best = d; nearest = o; }
    }
    return nearest;
}

uint64_t Refusals(Refusal why) { return g_refusals[static_cast<int>(why)]; }

void Install(N::Session* session) {
    g_session.store(session, std::memory_order_release);
    static bool s_asked = false;
    if (s_asked) return;
    s_asked = true;
    // A refusal is final for this game build: one attempt, the outcome said once.
    if (sg::WatchName(kRowEat, kTag, &OnEatPre, nullptr))
        UE_LOGI("shrimp_eater: the Arirals' eat is watched");
    else
        UE_LOGE("shrimp_eater: the watch on the eat was refused -- every game's Arirals eat by its own player");
}

}  // namespace coop::shrimp_eater

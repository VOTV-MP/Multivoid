// coop/world/shrimp_eater.cpp -- see coop/world/shrimp_eater.h.
//
// shrimpEaterMaster_C.eat (0.9.0n): the shrimp is lib.closestActor(gamemode.shrimps, lastloc); a prop_food_C at or
// above 60 C, at or below 0 C, or under water is skipped. Every attempt that goes on asks the shrimp's
// WasRecentlyRendered(5) once, with no short circuit before it, and keeps the shrimp when that is true, player 0 is
// within 10000 of lastloc, or the day is 10 or less. One eat makes up to two attempts (calcRep 0 and 1), the second
// from the new lastloc. So the host answers that native for its clients' players, inside the eater's eat alone.

#include "coop/world/shrimp_eater.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"  // shrimp_keep_off, shrimp_client_eats: the shrimp eater drill's reds
#include "coop/net/session.h"
#include "coop/player/puppet_drive.h"
#include "coop/player/remote_player.h"
#include "coop/player/slot_count.h"
#include "coop/world/spawn_authority.h"

#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/core/ufunction_hook.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>

namespace coop::shrimp_eater {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;
namespace UH = ue_wrap::ufunction_hook;

UE_FACT_FN(kRowEat, "shrimp_eater", L"shrimpEaterMaster_C", L"eat", Declared);
UE_FACT_FN(kRowRendered, "shrimp_eater", L"Actor", L"WasRecentlyRendered", Declared);
constexpr int kTag = 0x53484500;   // 'SHE'

constexpr float kNearCm = 10000.f;   // the game's own 100 m round the last spot
constexpr float kViewCm = 30000.f;   // how far a client's player is taken to see a shrimp pack
constexpr float kViewCos = 0.5f;     // within 60 degrees of its aim

std::atomic<N::Session*> g_session{nullptr};
uint64_t g_refusals[static_cast<int>(Refusal::kCount)] = {};   // game thread, as the callbacks below are
void* g_renderedFn = nullptr;   // the hooked native; null when the hook did not install
void* g_eater = nullptr;        // the host's eater and its eat function, while an eat runs
void* g_eatFn = nullptr;
int   g_attempts = 0;           // the attempts of that eat asked so far

bool IsHost() {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->running() && s->role() == N::Role::Host;
}

float Dist(const ue_wrap::FVector& a, const ue_wrap::FVector& b) {
    return std::sqrt((a.X - b.X) * (a.X - b.X) + (a.Y - b.Y) * (a.Y - b.Y) + (a.Z - b.Z) * (a.Z - b.Z));
}

bool ReadVec(void* obj, const wchar_t* field, ue_wrap::FVector& out) {
    const int32_t off = obj ? R::FindPropertyOffset(R::ClassOf(obj), field) : -1;
    if (off < 0) return false;
    std::memcpy(&out, static_cast<const uint8_t*>(obj) + off, sizeof(out));
    return true;
}

// [dev] shrimp_keep_off, the drill's host reds: "near" and "view" leave that reason out, "second" answers only the
// first attempt of an eat.
const std::string& Red() {
    static const std::string red = coop::config::ResolveEnum(::coop::config_registry::rows::shrimp_keep_off);
    return red;
}

// HOST: whether a client's player keeps the shrimp at `at` from an attempt whose last spot is `last`, and why.
bool ClientKeeps(const ue_wrap::FVector& at, const ue_wrap::FVector& last, Refusal& why) {
    bool inView = false;
    for (int slot = 1; slot < coop::players::kMaxPeers; ++slot) {
        coop::RemotePlayer& rp = coop::puppet_drive::Puppet(slot);
        ue_wrap::FVector eye{};
        if (!rp.valid() || !rp.TryGetEyePosition(eye)) continue;
        if (Red() != "near" && Dist(eye, last) < kNearCm) {
            why = Refusal::Near;
            return true;
        }
        const float d = Dist(at, eye);
        if (Red() == "view" || d > kViewCm || d < 1.f) continue;
        const ue_wrap::FVector aim = rp.GetLatestAimDirection();
        const float dot = (aim.X * (at.X - eye.X) + aim.Y * (at.Y - eye.Y) + aim.Z * (at.Z - eye.Z)) / d;
        inView = inView || dot > kViewCos;
    }
    why = Refusal::InView;
    return inView;
}

void OnRenderedPost(void* shrimp, void* source, void* result);

void Disarm() {
    g_eater = nullptr;
    if (g_renderedFn) UH::SetArmed(g_renderedFn, &OnRenderedPost, false);
}

// The post of the shrimp's WasRecentlyRendered, armed by the eat's PRE and disarmed by its POST. A true answer keeps
// the shrimp by the game's own branch.
void OnRenderedPost(void* shrimp, void* source, void* /*result*/) {
    // A fault the firewall absorbs inside an eat skips the POST; no eat body runs then, and the hook takes itself off.
    if (!sg::IsBodyActive(g_eatFn)) return Disarm();
    if (source != g_eater) return;
    const bool first = ++g_attempts == 1;
    auto* const answer = static_cast<uint8_t*>(UH::CurrentResult());
    if (!answer || *answer) return;   // the game's own true stays
    if (Red() == "second" && !first) return;
    ue_wrap::FVector last{}, at{};
    Refusal why = Refusal::Near;
    if (!ReadVec(g_eater, L"lastloc", last) || !ue_wrap::engine::TryGetActorLocation(shrimp, at) ||
        !ClientKeeps(at, last, why))
        return;
    ++g_refusals[static_cast<int>(why)];
    *answer = 1;
    static R::SlotId s_lastShrimp;
    static Refusal s_lastWhy = Refusal::kCount;
    const R::SlotId id = R::SlotOf(shrimp);
    if (!(id == s_lastShrimp) || why != s_lastWhy)   // said once a shrimp and reason, not at every 15 s eat
        UE_LOGI("shrimp_eater: the Arirals leave shrimp %d.%d -- a client's player %s", id.index, id.serial,
                why == Refusal::Near ? "is near" : "has it in view");
    s_lastShrimp = id;
    s_lastWhy = why;
}

sg::Verdict OnEatPre(const sg::Call& call) {
    if (call.tag != kTag) return sg::Verdict::Run;
    if (coop::spawn_authority::IsActiveClientSession()) {   // the host's Arirals eat
        // [dev] shrimp_client_eats, the drill's guest red: this client's eat runs as the game makes it.
        static const bool eats = coop::config::ResolveFlag(::coop::config_registry::rows::shrimp_client_eats);
        if (eats) return sg::Verdict::Run;
        ++g_refusals[static_cast<int>(Refusal::ClientsOwn)];
        return sg::Verdict::Cancel;
    }
    if (!IsHost() || !g_renderedFn) return sg::Verdict::Run;
    g_eater = call.object;
    g_eatFn = call.function;
    g_attempts = 0;
    UH::SetArmed(g_renderedFn, &OnRenderedPost, true);
    return sg::Verdict::Run;
}

void OnEatPost(const sg::Call& call) {
    if (call.tag == kTag) Disarm();
}

}  // namespace

uint64_t Refusals(Refusal why) { return g_refusals[static_cast<int>(why)]; }

void Install(N::Session* session) {
    UE_ASSERT_GAME_THREAD("shrimp_eater::Install");
    g_session.store(session, std::memory_order_release);
    static bool s_asked = false;
    if (s_asked) return;
    s_asked = true;
    // A refusal is final for this game build: one attempt each, the outcome said once.
    const ue_wrap::facts::Resolved rendered = ue_wrap::facts::Resolve(kRowRendered);
    if (rendered && UH::InstallPostHook(rendered, &OnRenderedPost, /*armed=*/false)) g_renderedFn = rendered.Fn();
    else UE_LOGE("shrimp_eater: the rendered check did not hook -- the host's Arirals eat by the host's player alone");
    if (sg::WatchName(kRowEat, kTag, &OnEatPre, &OnEatPost))
        UE_LOGI("shrimp_eater: the Arirals' eat is watched");
    else
        UE_LOGE("shrimp_eater: the watch on the eat was refused -- every game's Arirals eat by its own player");
}

}  // namespace coop::shrimp_eater

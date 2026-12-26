// coop/creatures/murderfur_hunt.cpp -- see coop/creatures/murderfur_hunt.h.

#include "coop/creatures/murderfur_hunt.h"

#include "coop/creatures/murderfur_target.h"
#include "coop/creatures/served_player.h"
#include "coop/creatures/walker_target.h"
#include "coop/dev/murderfur_red.h"
#include "coop/net/session.h"
#include "coop/player/level_visit.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"

#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace coop::murderfur_hunt {
namespace {

namespace E   = ue_wrap::engine;
namespace PL  = coop::players;
namespace R   = ue_wrap::reflection;
namespace sg  = ue_wrap::script_gate;
namespace T   = coop::murderfur_target;
namespace RED = coop::dev::murderfur_red;

UE_FACT_FN(kRowTimerDetect, "murderfur_hunt", L"murderKerfur_C", L"timer_detect", Declared);
UE_FACT_FN(kRowAttack, "murderfur_hunt", L"murderKerfur_C", L"attack", Declared);

constexpr int kTagDetect = 0x4D464801;  // 'MFH' 1
constexpr int kTagAttack = 0x4D464802;  // 'MFH' 2

// The object types the Blueprint's own stage 0 sight trace asks (lib_obj's obj_static): WorldStatic alone.
constexpr uint8_t kSightTypes[] = {0};

// The reads its Blueprint makes of "the player", all answered with the one it hunts.
constexpr uint8_t kSeams = coop::served_player::kPlayerPawn | coop::served_player::kPlayerCharacter |
                           coop::served_player::kMainPlayer | coop::served_player::kPlayerCamera;

R::InstanceOffset g_stage{L"stage"};
R::InstanceOffset g_arrow{L"Arrow"};
R::InstanceOffset g_overlapped{L"overlapped"};
R::ParamOffset    g_newRotation{L"NewRotation"};

// One kerfur's hunt, its actor named by its slot index and serial, so a hunt that outlived its actor is never taken for
// a kerfur born at the same address. Game thread only.
struct Hunter {
    void*   kerfur;
    int32_t index;
    int32_t serial;
    T::Hunt hunt;
};
std::vector<Hunter> g_hunters;

std::atomic<coop::net::Session*> g_session{nullptr};
bool g_watchTried = false;  // game thread
uint32_t g_looks = 0;       // [dev] Looks(); game thread

// The host's session with a guest connected; null otherwise, and the kerfur is then the game's own.
coop::net::Session* HostWithGuest() {
    auto* s = g_session.load(std::memory_order_acquire);
    return s && s->running() && s->role() == coop::net::Role::Host && s->connected() ? s : nullptr;
}

bool Alive(const Hunter& h) {
    return R::IsLiveByIndex(h.kerfur, h.index) && R::SlotSerial(h.index) == h.serial;
}

Hunter& HunterOf(void* kerfur) {
    const int32_t index = R::InternalIndexOf(kerfur);
    const int32_t serial = R::AllocateSlotSerial(index);
    for (Hunter& h : g_hunters) {
        if (h.kerfur != kerfur) continue;
        if (h.index != index || h.serial != serial) h = Hunter{kerfur, index, serial, T::Hunt{}};
        return h;
    }
    g_hunters.push_back(Hunter{kerfur, index, serial, T::Hunt{}});
    return g_hunters.back();
}

void* ObjectAt(void* object, R::InstanceOffset& at) {
    const int32_t off = at.Of(object);
    return off < 0 ? nullptr : *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(object) + off);
}

int StageOf(void* kerfur) {
    const int32_t off = g_stage.Of(kerfur);
    return off < 0 ? -1 : *reinterpret_cast<const int32_t*>(static_cast<const uint8_t*>(kerfur) + off);
}

float Distance(const ue_wrap::FVector& a, const ue_wrap::FVector& b) {
    const float dx = a.X - b.X, dy = a.Y - b.Y, dz = a.Z - b.Z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// The stage 0 sight line from the kerfur's arrow to the player's head. A trace or a head that did not read is no sight.
bool SightClear(void* kerfur, uint8_t slot, void* body) {
    ue_wrap::FVector from{}, head{};
    void* const arrow = ObjectAt(kerfur, g_arrow);
    if (!arrow || !E::TryGetComponentLocation(arrow, from)) return false;
    if (slot == PL::kPeerIdHost) {
        if (!E::ReadMainPlayerCameraLocation(body, head)) return false;
    } else {
        coop::RemotePlayer* const rp = PL::Registry::Get().Puppet(slot);
        if (!rp || !rp->TryGetEyePosition(head)) return false;
    }
    ue_wrap::trace::Hit hit{};
    return ue_wrap::trace::LineHitForObjects(kerfur, from, head, kSightTypes, 1, nullptr, 0, &hit) && !hit.blocked;
}

// Each player with a body as this look finds it, for the rule. The host is always alive; a client while its puppet
// lives, its body read as the walking mannequin reads it (walker_target::ClientBody). The line is traced at stage 0
// only, and only for a player in range: one trace a player a look. A player in a visited map is not in this world: left
// out, so the look says it is gone and chooses another, as a storm's strike does (coop/world/storm_target).
size_t ViewPlayers(void* kerfur, const ue_wrap::FVector& at, int stage, T::PlayerView (&out)[PL::kMaxPeers]) {
    size_t n = 0;
    for (uint8_t slot = 0; slot < PL::kMaxPeers; ++slot) {
        const bool host = slot == PL::kPeerIdHost;
        if (host ? coop::level_visit::CurrentLevel() != nullptr : coop::level_visit::SlotBelow(slot)) continue;
        void* const body = host ? PL::Registry::Get().Local() : coop::walker_target::ClientBody(slot);
        if (!body) continue;
        const bool alive = host || PL::Registry::Get().LifeOf(slot) == PL::PuppetLife::Alive;
        ue_wrap::FVector p{};
        const float distance = E::TryGetActorLocation(body, p) ? Distance(at, p) : -1.f;
        const bool clear = stage == 0 && alive && distance >= 0.f && distance <= T::kSightCm &&
                           SightClear(kerfur, slot, body);
        out[n++] = T::PlayerView{slot, alive, distance, clear};
    }
    return n;
}

const char* Name(T::Reason why) {
    switch (why) {
        case T::Reason::Seen: return "seen";
        case T::Reason::Lost: return "lost";
        case T::Reason::Gone: return "gone";
        case T::Reason::Nearest: return "nearest";
        case T::Reason::Touched: return "touched";
        default: return "kept";
    }
}

// The kerfur's hunt becomes `next`: said when the target changes, and served to the kerfur at every choice, so a seam
// that was not ready at the last one is taken now.
void Apply(Hunter& h, const T::Hunt& next, T::Reason why, int stage) {
    const bool changed = next.target != h.hunt.target;
    h.hunt = next;
    if (changed)
        UE_LOGI("murderfur_hunt: kerfur %p hunts slot %d (stage %d, %s)", h.kerfur,
                next.target == T::kNoTarget ? -1 : static_cast<int>(next.target), stage, Name(why));
    if (RED::Is(RED::Red::Serve)) return;  // [dev] red serve: the choice stands and nothing is served
    coop::served_player::Serve(h.kerfur, T::SlotOf(next), kSeams);  // the host's slot withdraws the record
}

sg::Verdict OnDetectPre(const sg::Call& c) {
    ++g_looks;
    if (!HostWithGuest() || !c.object) return sg::Verdict::Run;
    const int stage = StageOf(c.object);
    ue_wrap::FVector at{};
    if (stage < 0 || !E::TryGetActorLocation(c.object, at)) return sg::Verdict::Run;
    T::PlayerView views[PL::kMaxPeers];
    const size_t n = ViewPlayers(c.object, at, stage, views);
    Hunter& h = HunterOf(c.object);
    const T::Choice choice = T::Decide(h.hunt, stage, views, n);
    Apply(h, choice.hunt, choice.reason, stage);
    return sg::Verdict::Run;
}

// The attack aims at `overlapped` when it is given no rotation; with one it aims at what its caller chose (a door its
// spike opens), and `overlapped` then names whatever was touched last.
sg::Verdict OnAttackPre(const sg::Call& c) {
    if (!HostWithGuest() || !c.object || !c.locals) return sg::Verdict::Run;
    if (RED::Is(RED::Red::Retarget)) return sg::Verdict::Run;  // [dev] red retarget
    const int32_t rotationOff = g_newRotation.Of(c.function);
    if (rotationOff < 0) return sg::Verdict::Run;
    const auto& rotation = *reinterpret_cast<const ue_wrap::FRotator*>(c.locals + rotationOff);
    if (rotation.Pitch != 0.f || rotation.Yaw != 0.f || rotation.Roll != 0.f) return sg::Verdict::Run;
    void* const overlapped = ObjectAt(c.object, g_overlapped);
    if (!overlapped) return sg::Verdict::Run;
    const uint8_t slot = PL::Registry::Get().PeerIdOfActor(overlapped);
    if (slot >= PL::kMaxPeers) return sg::Verdict::Run;  // not a player's body
    // The one already hunted is no news, and not always a touch: a path cut short makes the kerfur name its own target
    // here each second, which would start the count of looks without a sight over.
    Hunter& h = HunterOf(c.object);
    if (slot == h.hunt.target) return sg::Verdict::Run;
    Apply(h, T::Hunt{slot, 0}, T::Reason::Touched, StageOf(c.object));
    return sg::Verdict::Run;
}

}  // namespace

void Install(coop::net::Session* session) {
    UE_ASSERT_GAME_THREAD("murderfur_hunt::Install");
    g_session.store(session, std::memory_order_release);
    if (g_watchTried) return;
    g_watchTried = true;
    if (sg::WatchName(kRowTimerDetect, kTagDetect, &OnDetectPre, nullptr) &&
        sg::WatchName(kRowAttack, kTagAttack, &OnAttackPre, nullptr))
        UE_LOGI("murderfur_hunt: the watches on the murder kerfur's look and attack are registered");
    else
        UE_LOGE("murderfur_hunt: a watch on the murder kerfur's look or attack was refused -- it may hunt the host "
                "alone");
}

void Tick() {
    for (auto it = g_hunters.begin(); it != g_hunters.end();) {
        if (!Alive(*it)) it = g_hunters.erase(it);
        else ++it;
    }
}

void OnPeerLeft(uint8_t slot) {
    for (Hunter& h : g_hunters)
        if (h.hunt.target == slot && Alive(h)) Apply(h, T::Hunt{}, T::Reason::Gone, StageOf(h.kerfur));
}

void OnDisconnect() { g_hunters.clear(); }

uint32_t Looks() { return g_looks; }

int HuntedSlot(const void* kerfur) {
    for (const Hunter& h : g_hunters)
        if (h.kerfur == kerfur && Alive(h)) return h.hunt.target == T::kNoTarget ? -1 : static_cast<int>(h.hunt.target);
    return -1;
}

}  // namespace coop::murderfur_hunt

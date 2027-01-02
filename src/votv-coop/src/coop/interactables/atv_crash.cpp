// coop/interactables/atv_crash.cpp -- see coop/interactables/atv_crash.h.

#include "coop/interactables/atv_crash.h"

#include "coop/dev/atv_seat_arm.h"
#include "coop/interactables/atv_passenger.h"
#include "coop/interactables/atv_seat_table.h"
#include "coop/interactables/atv_sync.h"
#include "coop/interactables/atv_sync_internal.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/net/throw_bounds.h"
#include "coop/net/wire_key_util.h"
#include "coop/player/players_registry.h"

#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/devices/atv.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <cstring>
#include <string>

namespace coop::atv_crash {
namespace {

namespace A = ue_wrap::atv;
namespace N = coop::net;
namespace R = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowPunch, "atv_crash", L"mainPlayer_C", L"punch", Declared);
UE_FACT_FN(kRowExplode, "atv_crash", L"ATV_C", L"explode", Declared);
constexpr int kTagPunch = 0x41544350;    // 'ATCP'
constexpr int kTagExplode = 0x41544358;  // 'ATCX'

std::atomic<N::Session*> g_session{nullptr};
// The ATV that punched its driver inside the `explode` now running: that call has thrown the passengers already.
void* g_threwIn = nullptr;

// HOST: the throw handed to every passenger the table seats on `e`. A client is told; the host's own player is thrown here.
void ThrowRiders(N::Session& s, const coop::atv_sync::AtvEntry& e, const N::AtvThrowPayload& p) {
    // The seat drill's red `throw_off`: no passenger is told.
    static const bool s_red = coop::dev::atv_seat_arm::Is("throw_off");
    if (s_red) return;
    const std::wstring key = e.key;
    uint8_t riders[coop::atv_seat_table::kPassengerSeats];   // a copy: the host's own throw frees its row inside the loop
    if (!coop::atv_seat_table::PassengerRows(key, riders)) return;
    for (const uint8_t slot : riders) {
        if (slot >= N::kMaxPeers) continue;
        UE_LOGI("atv_crash: '%ls' throws its passenger in slot %u", key.c_str(), static_cast<unsigned>(slot));
        if (slot == 0) coop::atv_passenger::Throw(key, ue_wrap::FVector{p.vel[0], p.vel[1], p.vel[2]});
        else s.SendReliableToSlot(slot, N::ReliableKind::AtvThrow, &p, sizeof(p));
    }
}

// This machine's ATV threw its driver, or exploded: said to the host, or judged here when this is the host.
void Say(void* atv, const ue_wrap::FVector& vel) {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s || !s->connected()) return;
    const coop::atv_sync::AtvEntry* const e = coop::atv_sync::FindEntryByActor(atv);
    if (!e || !coop::atv_seat_table::HasRider(*e)) return;
    N::AtvThrowPayload p{};
    N::WireKeyFromString(e->key, p.key);
    p.vel[0] = vel.X;
    p.vel[1] = vel.Y;
    p.vel[2] = vel.Z;
    if (N::throw_bounds::ClampVec3(p.vel, N::throw_bounds::kMaxLaunchSpeedCmS) == N::throw_bounds::Clamp::NonFinite)
        std::memset(p.vel, 0, sizeof(p.vel));
    if (s->role() == N::Role::Host) ThrowRiders(*s, *e, p);
    else if (!s->SendReliable(N::ReliableKind::AtvThrow, &p, sizeof(p)))
        UE_LOGW("atv_crash: the crash of '%ls' was not sent", e->key.c_str());
}

// The game's throw of the driver. The bone tells it from the punch of the ATV's own `atv_fall` key, which names none.
sg::Verdict OnPunchPre(const sg::Call& c) {
    if (!c.callerObject || !A::IsAtv(c.callerObject) || !coop::players::Registry::Get().IsLocal(c.object))
        return sg::Verdict::Run;
    static R::ParamOffset s_body{L"fullBody"}, s_bone{L"bn1"};
    const int32_t body = s_body.Of(c.function), at = s_bone.Of(c.function);
    if (body < 0 || at < 0) return sg::Verdict::Run;
    R::FName bone{};
    std::memcpy(&bone, c.locals + at, sizeof(bone));
    if (!R::NameEquals(bone, L"head")) return sg::Verdict::Run;
    ue_wrap::FVector vel{};
    std::memcpy(&vel, c.locals + body, sizeof(vel));
    g_threwIn = c.callerObject;
    Say(c.callerObject, vel);
    return sg::Verdict::Run;
}

sg::Verdict OnExplodePre(const sg::Call&) {
    g_threwIn = nullptr;
    return sg::Verdict::Run;
}

// An explosion with nobody driving punches no one, and the passengers go all the same. A copy whose explosion the damage gate
// cancelled never comes here.
void OnExplodePost(const sg::Call& c) {
    const bool thrown = g_threwIn == c.object;
    g_threwIn = nullptr;
    ue_wrap::FVector vel{};
    if (thrown || !A::GetCrashVelocity(c.object, vel)) return;
    Say(c.object, ue_wrap::FVector{vel.X * 0.5f, vel.Y * 0.5f, vel.Z * 0.5f});
}

}  // namespace

void Install(N::Session* session) {
    g_session.store(session, std::memory_order_release);
    // Asked once: a refusal is final for this build of the game.
    static bool s_tried = false;
    if (s_tried) return;
    s_tried = true;
    if (!sg::WatchName(kRowPunch, kTagPunch, &OnPunchPre, nullptr))
        UE_LOGW("atv_crash: the punch watch was refused -- a crash throws the driver alone");
    if (!sg::WatchName(kRowExplode, kTagExplode, &OnExplodePre, &OnExplodePost))
        UE_LOGW("atv_crash: the explode watch was refused -- an ATV exploding with no driver throws nobody");
}

void OnThrow(N::Session& session, const N::AtvThrowPayload& p, uint8_t slot) {
    UE_ASSERT_GAME_THREAD("atv_crash::OnThrow");
    N::AtvThrowPayload q = p;
    if (N::throw_bounds::ClampVec3(q.vel, N::throw_bounds::kMaxLaunchSpeedCmS) == N::throw_bounds::Clamp::NonFinite) {
        UE_LOGW("atv_crash: a throw from slot %u with a velocity that is no number -- dropped", static_cast<unsigned>(slot));
        return;
    }
    const std::wstring key = N::StringFromWireKey(q.key);
    if (session.role() != N::Role::Host) {
        coop::atv_passenger::Throw(key, ue_wrap::FVector{q.vel[0], q.vel[1], q.vel[2]});
        return;
    }
    const coop::atv_sync::AtvEntry* const e =
        coop::atv_sync::IndexCurrent() ? coop::atv_sync::FindEntry(key) : nullptr;
    if (!e || (e->seatOccupant != slot && e->seatSyncer != slot)) {
        UE_LOGI("atv_crash: slot %u neither drives nor runs '%ls' -- dropped", static_cast<unsigned>(slot), key.c_str());
        return;
    }
    ThrowRiders(session, *e, q);
}

}  // namespace coop::atv_crash

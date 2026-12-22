// coop/dev/atv_seat_drill_reads.cpp -- the reads of the ATV seat drill: the rows a peer holds, every body against them, and the
// numbers the game's own sit compares; see atv_seat_drill_detail.h. Each read hops to the game thread.

#include "atv_seat_drill_detail.h"

#include "coop/interactables/atv_passenger_places.h"
#include "coop/interactables/atv_seat_table.h"
#include "coop/interactables/atv_sync.h"
#include "coop/player/players_registry.h"
#include "coop/player/puppet_seat.h"
#include "coop/player/remote_player.h"

#include "ue_wrap/actors/puppet.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/root_frame.h"
#include "ue_wrap/devices/atv.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_bones.h"
#include "ue_wrap/engine/engine_mainplayer.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>

namespace coop::dev::atv_seat_drill::detail {
namespace {

namespace E = ue_wrap::engine;
namespace A = ue_wrap::atv;
using ue_wrap::FRotator;
using ue_wrap::FVector;

float Length(const FVector& v) { return std::sqrt(v.X * v.X + v.Y * v.Y + v.Z * v.Z); }

// The row `slot` holds, 1..3, or 0 when it holds none.
int SeatOf(const Rows& rows, uint8_t slot) {
    for (int i = 0; i < 3; ++i)
        if (rows.seat[i] == slot) return i + 1;
    return 0;
}

// Where a seated body is drawn, whatever place its actor was given: the pelvis of both its meshes on the rear deck at its seat,
// within kDrawnCm. NotYet until each mesh's AnimBP has blended into the seat pose and the pelvis has come to rest (kStillCm since
// the poll before): a body that sits down after a fall still moves then. Game thread.
Bodies DrawnOnDeck(uint8_t slot, void* body, int seat, const FVector& root, const FRotator& rot, std::string& why) {
    constexpr float kDrawnCm = 15.f, kStillCm = 0.5f;
    static FVector s_last[coop::players::kMaxPeers][2];
    const FVector& want = coop::atv_passenger_places::kBodyPelvis[seat - 1];
    void* const meshes[2] = {ue_wrap::puppet::GetNativeBodyMeshComponent(body), ue_wrap::puppet::GetMeshPlayerVisibleComponent(body)};
    why.clear();
    bool still = true, off = false;
    for (int i = 0; i < 2; ++i) {
        void* const mesh = meshes[i];
        ue_wrap::puppet::SeatPoseState pose;
        FVector w{};
        if (!mesh || !ue_wrap::puppet::ReadSeatPoseState(mesh, pose) || !pose.inAtvState || pose.inStateSec <= 0.f ||
            pose.inStateSec < pose.crossfadeSec || !E::GetBoneWorldLocationByName(mesh, L"pelvis", w))
            return Bodies::NotYet;
        const FVector p = ue_wrap::root_frame::InRootFrame(w, root, rot);
        still = still && Between(p, s_last[slot][i]) <= kStillCm;
        s_last[slot][i] = p;
        off = off || Between(p, want) > kDrawnCm;
        FVector comp{}, at{};
        E::TryGetComponentLocation(mesh, comp);
        E::TryGetActorLocation(body, at);
        const FVector c = ue_wrap::root_frame::InRootFrame(comp, root, rot), a = ue_wrap::root_frame::InRootFrame(at, root, rot);
        char buf[200];
        std::snprintf(buf, sizeof(buf), "%s pelvis (%.0f,%.0f,%.0f), component (%.0f,%.0f,%.0f), actor (%.0f,%.0f,%.0f); ", i ? "mesh_playerVisible" : "Mesh",
                      static_cast<double>(p.X), static_cast<double>(p.Y), static_cast<double>(p.Z), static_cast<double>(c.X),
                      static_cast<double>(c.Y), static_cast<double>(c.Z), static_cast<double>(a.X), static_cast<double>(a.Y),
                      static_cast<double>(a.Z));
        why += buf;
    }
    if (!still) return Bodies::NotYet;
    char tail[110];
    std::snprintf(tail, sizeof(tail), "in the ATV's axes; seat %d's pelvis is (%.0f,%.0f,%.0f), at most %.0f cm off", seat,
                  static_cast<double>(want.X), static_cast<double>(want.Y), static_cast<double>(want.Z), static_cast<double>(kDrawnCm));
    why += tail;
    if (off) return Bodies::Wrong;
    UE_LOGI("atv-seat: a rider's body: %s", why.c_str());
    return Bodies::Ok;
}

}  // namespace

float Between(const FVector& a, const FVector& b) { return Length(FVector{a.X - b.X, a.Y - b.Y, a.Z - b.Z}); }

bool ReadRows(Rows& out) {
    bool ok = false;
    OnGt([&] {
        uint8_t rows[coop::atv_seat_table::kPassengerSeats];
        ok = coop::atv_seat_table::PassengerRows(g_key, rows);
        if (ok)
            for (int i = 0; i < 3; ++i) out.seat[i] = rows[i];
    });
    return ok;
}

Bodies CheckBodies(const Rows& rows, std::string& why) {
    Bodies out = Bodies::Ok;
    OnGt([&] {
        const uint8_t self = coop::players::Registry::Get().LocalPeerId();
        void* atv = AD::Atv(g_key);
        FVector root{};
        FRotator rot{};
        if (!atv || !A::GetRootTransform(atv, root, rot)) {
            out = Bodies::NotYet;
            return;
        }
        coop::atv_sync::TableView table;
        const uint8_t driver = coop::atv_sync::ReadTable(g_key, table) ? table.occupantSlot : kFree;
        for (uint8_t slot = kHost; slot < Peers() && out != Bodies::Wrong; ++slot) {
            const int seat = SeatOf(rows, slot);
            if (slot == driver && seat == 0) continue;
            FVector want{}, at{};
            FRotator wantRot{};
            const bool placed = seat != 0 && (slot == self ? coop::atv_passenger_places::PlaceOf(seat, root, rot, want, wantRot)
                                                           : coop::atv_passenger_places::BodyPlaceOf(seat, root, rot, want, wantRot));
            char buf[160];
            if (slot == self) {
                void* me = coop::players::Registry::Get().Local();
                void* on = nullptr;
                const bool seated = me && E::ReadMainPlayerSittingOn(me, on) && on;
                if (seat == 0 && seated) {
                    out = Bodies::Wrong;
                    why = "this peer's player still sits though no row names it";
                } else if (seat != 0 && !seated) {
                    out = Bodies::Wrong;
                    why = "this peer's player holds seat " + std::to_string(seat) + " and does not sit";
                } else if (seat != 0 && (!E::TryGetActorLocation(me, at) || !placed || Between(at, want) > kRigidCm)) {
                    std::snprintf(buf, sizeof(buf), "this peer's player sits %.1f cm from seat %d's place", static_cast<double>(Between(at, want)), seat);
                    out = Bodies::Wrong;
                    why = buf;
                }
                continue;
            }
            coop::RemotePlayer* p = coop::players::Registry::Get().Puppet(slot);
            if (!p || !p->valid() || !p->actor()) {
                if (seat != 0) out = Bodies::NotYet;
                continue;
            }
            if (p->IsRagdollDisplayed()) {
                out = Bodies::NotYet;
                continue;
            }
            const bool held = coop::puppet_seat::HoldsBody(slot);
            if (seat == 0 && held) {
                out = Bodies::Wrong;
                why = std::string("the body of ") + RoleName(static_cast<Role>(slot)) + " is still seated on the ATV though no row names it";
            } else if (seat != 0 && !held) {
                out = Bodies::Wrong;
                why = std::string("the body of ") + RoleName(static_cast<Role>(slot)) + " is not seated at seat " + std::to_string(seat);
            } else if (seat != 0) {
                Bodies drawn = DrawnOnDeck(slot, p->actor(), seat, root, rot, why);
                if (drawn == Bodies::Ok && (!E::TryGetActorLocation(p->actor(), at) || !placed || Between(at, want) > kRigidCm)) {
                    std::snprintf(buf, sizeof(buf), "it is %.1f cm from seat %d's place", static_cast<double>(Between(at, want)), seat);
                    drawn = Bodies::Wrong;
                    why = buf;
                }
                if (drawn != Bodies::Ok) out = drawn;   // an earlier body that is NotYet stays so
                if (drawn == Bodies::Wrong) why = std::string("the body of ") + RoleName(static_cast<Role>(slot)) + ": " + why;
            }
        }
    });
    return out;
}

bool CheckRetired(std::string& why) {
    bool clean = true;
    OnGt([&] {
        uint8_t rows[coop::atv_seat_table::kPassengerSeats];
        if (coop::atv_seat_table::PassengerRows(g_key, rows)) {
            clean = false;
            why = "the ATV's entry is still held";
            return;
        }
        const uint8_t self = coop::players::Registry::Get().LocalPeerId();
        for (uint8_t slot = kHost; slot < Peers() && clean; ++slot) {
            if (slot == self) {
                void* on = nullptr;
                void* me = coop::players::Registry::Get().Local();
                if (me && E::ReadMainPlayerSittingOn(me, on) && on) {
                    clean = false;
                    why = "this peer's player still sits after the ATV's end";
                }
            } else if (coop::puppet_seat::HasTarget(slot)) {
                clean = false;
                why = std::string("the body of ") + RoleName(static_cast<Role>(slot)) + " is still seated after the ATV's end";
            }
        }
    });
    return clean;
}

SitReads ReadSitReads() {
    SitReads r;
    void* atv = AD::Atv(g_key);
    void* me = AD::Me();
    if (atv) {
        r.atvVelocity = Length(E::GetActorVelocity(atv));
        FVector lin{}, ang{};
        if (E::GetActorRootPhysicsVelocity(atv, lin, ang)) r.atvRoot = Length(lin);
        const FVector up = E::GetActorUpVector(atv);
        if (up.X != 0.f || up.Y != 0.f || up.Z != 0.f) r.atvUpDot = up.Z;
    }
    if (me) r.playerSpeed = Length(E::GetActorVelocity(me));
    return r;
}

std::string SitReadsText(const SitReads& r) {
    char buf[200];
    std::snprintf(buf, sizeof(buf),
                  "atvGetVelocity=%.0f atvRootPhysics=%.0f atvUpDot=%.2f playerSpeed=%.0f (the sit refuses atvGetVelocity > 200 or atvUpDot <= 0.5)",
                  static_cast<double>(r.atvVelocity), static_cast<double>(r.atvRoot), static_cast<double>(r.atvUpDot),
                  static_cast<double>(r.playerSpeed));
    return buf;
}

bool ReadRooted(FVector& rooted) {
    void* atv = AD::Atv(g_key);
    void* me = AD::Me();
    FVector root{}, at{};
    FRotator rot{};
    if (!atv || !me || !A::GetRootTransform(atv, root, rot) || !E::TryGetActorLocation(me, at)) return false;
    rooted = ue_wrap::root_frame::InRootFrame(at, root, rot);
    return true;
}

bool LocalSeated() {
    void* on = nullptr;
    void* me = AD::Me();
    return me && E::ReadMainPlayerSittingOn(me, on) && on;
}

bool ReadRoot(FVector& at, FRotator& rot, float& speed) {
    void* atv = AD::Atv(g_key);
    if (!atv || !A::GetRootTransform(atv, at, rot)) return false;
    FVector lin{}, ang{};
    speed = E::GetActorRootPhysicsVelocity(atv, lin, ang) ? Length(lin) : -1.f;
    return true;
}

}  // namespace coop::dev::atv_seat_drill::detail

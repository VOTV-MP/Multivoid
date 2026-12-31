// coop/dev/atv_seat_drill_host.cpp -- the driver's acts of the ATV seat drill, on whichever peer drives (the driver's seat, the
// brake and the drive legs), and the host's own: the ATV born in open ground with a lane ahead, the driver's leave, the in-process
// judgement of the first client's sit, the /tp refusal, the kerfur beside the rider and the ATV's end; see atv_seat_drill_detail.h.
// The drill's thread; every game-thread act hops in through atv_drive's OnGt. A reading is the sampling cadence of a measurement,
// not a wait.

#include "atv_seat_drill_detail.h"

#include "atv_gate_drill_detail.h"   // co-located private header of the gate drill: ChooseAtv
#include "atv_seat.h"                // co-located private header: the game's own seat verb
#include "atv_spawn_near.h"          // co-located private header

#include "coop/dev/spawn_npc.h"
#include "coop/element/registry.h"
#include "coop/interactables/atv_passenger_judge.h"
#include "coop/interactables/atv_passenger_places.h"
#include "coop/interactables/atv_seat_table.h"
#include "coop/interactables/atv_sync_internal.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/net/wire_key_util.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/session/teleport_client.h"

#include "ue_wrap/actors/kerfur.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/devices/atv.h"
#include "ue_wrap/devices/atv_rig.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>

namespace coop::dev::atv_seat_drill::detail {
namespace {

namespace E = ue_wrap::engine;
namespace SN = coop::dev::atv_spawn_near;
namespace PSG = harness::autotest::peer_signal;
using ue_wrap::FRotator;
using ue_wrap::FVector;

constexpr float kLaneCm = 2400.f;          // the open ground ahead of the spawned ATV: a straight and the way it takes to stop
constexpr float kStraightCm = 1800.f;      // a straight ends when the root has moved this far
constexpr double kStraightBoundS = 8.0;    // or after this many seconds
constexpr double kBlockedS = 3.0;          // a leg whose root has moved under kBlockedCm by this many seconds is blocked
constexpr float kBlockedCm = 20.f;
constexpr float kPlateau = 1.02f;          // the top speed is reached when a second's gain is under this ratio
constexpr float kStillCms = 20.f;          // the ATV at rest: the root's speed under this
constexpr float kMinTopCms = 300.f;        // under this top speed a drive at 90% of it tests nothing
constexpr float kTestSpawnCm = 450.f;      // the judged test ATV is born this far from the drill's
constexpr int kTestPlaces = 8;             // the bearings tried for it
constexpr int kKeyS = 20;                  // the host's table holds a spawned ATV within this of its spawn
constexpr auto kCadence = std::chrono::milliseconds(250);

// Synthetic peers for the judge's test: never a live player's slot (the roster has at most kMaxPeers - 3 live here).
constexpr uint8_t kTestDriver = coop::players::kMaxPeers - 4;   // none of the riders: a client refuses a driver in a passenger seat
constexpr uint8_t kTestRider[3] = {coop::players::kMaxPeers - 3, coop::players::kMaxPeers - 2, coop::players::kMaxPeers - 1};

ue_wrap::CachedObjRef g_kerfur;

// The key a spawned ATV is filed under, once the lane's table holds it.
bool KeyOfSpawned(const ue_wrap::CachedObjRef& atv, std::wstring& key) {
    const char* bad = nullptr;
    SN::Key state = SN::Key::Wait;
    if (!PollFn("the spawned ATV in the host's table", kKeyS, [&]() -> int {
            OnGt([&] {
                void* a = atv.Get();
                state = a ? SN::KeyOf(a, &key, &bad) : SN::Key::Bad;
                if (!a) bad = "the spawned ATV is gone before it had a key";
            });
            return state != SN::Key::Wait ? 1 : 0;
        }))
        return false;
    if (state == SN::Key::Bad) {
        Invalid(bad ? bad : "the spawned ATV's key cannot be said");
        return false;
    }
    return true;
}

// The ATV's own brake on, by the seated driver's key.
bool EnsureBrake() {
    bool braked = false;
    OnGt([&] {
        void* atv = AD::Atv(g_key);
        braked = atv && ue_wrap::atv::GetBrake(atv);
    });
    if (braked) return true;
    if (!AD::ReadVitals(g_key).seated) {
        Invalid("this peer is out of the driver's seat: the ATV cannot be braked");
        return false;
    }
    std::string why;
    if (AD::Brake(g_key, why)) return true;
    Invalid(why);
    return false;
}

bool WaitRest() {
    return PollFn("the ATV at rest", kRestS, [] {
        FVector at{};
        FRotator rot{};
        float speed = -1.f;
        OnGt([&] { ReadRoot(at, rot, speed); });
        return speed >= 0.f && speed <= kStillCms ? 1 : 0;
    });
}

// A drive leg: the throttle down and the root read every 0.25 s until `stop` says why it ends. Returns that
// reason, or null when the run ended or the driver was thrown out (INVALID said). `peak` is the highest root speed read.
template <class Stop>
const char* RunLeg(float& peak, float& moved, Stop stop) {
    std::string why;
    if (!AD::ThrottleDown(g_key, true, why)) {
        AD::DriveOff(g_key);
        Invalid(why);
        return nullptr;
    }
    FVector first{};
    FRotator rot{};
    float speed = -1.f;
    OnGt([&] { ReadRoot(first, rot, speed); });
    const auto start = std::chrono::steady_clock::now();
    auto last = start - kCadence;
    peak = -1.f;
    moved = 0.f;
    const char* reason = nullptr;
    while (!reason) {
        if (Aborted()) break;
        const auto now = std::chrono::steady_clock::now();
        if (now - last >= kCadence) {
            last = now;
            FVector at{};
            OnGt([&] { ReadRoot(at, rot, speed); });
            moved = Between(at, first);
            if (speed > peak) peak = speed;
            const double s = std::chrono::duration<double>(now - start).count();
            if (!AD::ReadVitals(g_key).seated) {
                Invalid("the ATV threw its driver out of the seat during a drive leg");
                break;
            }
            if (s >= kBlockedS && moved < kBlockedCm) {
                Invalid("the ATV is blocked: its root moved under 20 cm in 3 s of throttle");
                break;
            }
            reason = stop(s, speed, moved);
        }
        PS::detail::SleepStep();
    }
    AD::DriveOff(g_key);
    return reason;
}

// One straight forward: it ends by its length or its bound, and with `endAtPlateau` also when a second's gain in speed is under
// kPlateau.
const char* Straight(bool endAtPlateau, float& peak, float& moved) {
    float oneSecondAgo = -1.f;
    double lastSecond = 0.0;
    return RunLeg(peak, moved, [&](double s, float v, float m) -> const char* {
        if (m >= kStraightCm) return "distance";
        if (s >= kStraightBoundS) return "8s";
        if (endAtPlateau && s - lastSecond >= 1.0) {
            lastSecond = s;
            const bool plateau = oneSecondAgo > 0.f && v < oneSecondAgo * kPlateau && s >= 2.0;
            oneSecondAgo = v;
            if (plateau) return "plateau";
        }
        return nullptr;
    });
}

// The test ATV beside the drill's, on the NavMesh: the bearings are tried nearest to `near` first, so the asker is within reach.
bool SpawnTestAtv(const FVector& near, ue_wrap::CachedObjRef& out) {
    bool spawned = false;
    OnGt([&] {
        void* me = AD::Me();
        void* atv = AD::Atv(g_key);
        FVector at{};
        if (!me || !atv || !E::TryGetActorLocation(atv, at)) return;
        FVector places[kTestPlaces];
        for (int d = 0; d < kTestPlaces; ++d) {
            const float a = static_cast<float>(d) * 6.2831853f / static_cast<float>(kTestPlaces);
            places[d] = FVector{at.X + kTestSpawnCm * std::cos(a), at.Y + kTestSpawnCm * std::sin(a), at.Z};
        }
        std::sort(places, places + kTestPlaces, [&](const FVector& l, const FVector& r) { return Between(l, near) < Between(r, near); });
        for (int d = 0; d < kTestPlaces && !spawned; ++d) {
            SN::Spawned sp;
            if (SN::SpawnAtNav(me, places[d], sp)) {
                out.Set(sp.actor);
                spawned = true;
            }
        }
    });
    if (!spawned) Invalid("no NavMesh point beside the drill's ATV for the judge's test ATV");
    return spawned;
}

// One judgement on the test ATV: a synthetic driver, the first `held` passenger rows taken by synthetic riders, and the first
// client's sit at seat 1. The request's seq is 0, which no leave of the asker carries, so the asker takes a grant for one it never
// asked and gives it back. `answer` is the judge's record, `answers` the cursor past it.
bool JudgeTest(const std::wstring& testKey, int held, uint32_t& answers, DE::Rec& answer) {
    bool judged = false;
    answers = DE::Count(DE::kSeatAnswered);
    OnGt([&] {
        coop::atv_sync::AtvEntry* e = coop::atv_sync::FindEntryMutable(testKey);
        if (!e || !coop::atv_sync::LaneSession()) return;
        coop::atv_seat_table::SetSeat(*e, kTestDriver, 0, "the seat drill", false);
        for (uint8_t seat = 1; seat <= coop::atv_seat_table::kPassengerSeats; ++seat)
            coop::atv_seat_table::SetPassenger(*e, seat, seat <= held ? kTestRider[seat - 1] : kFree, "the seat drill");
        coop::net::AtvSeatPayload p{};
        coop::net::WireKeyFromString(testKey, p.key);
        p.seat = 1;
        p.action = 1;
        p.seq = 0;
        coop::atv_passenger_judge::OnSeat(p, kC1);   // as the request arrives: judged, and the answer sent
        judged = true;
    });
    if (!judged) {
        Invalid("the judge's test entry or the lane's session does not read");
        return false;
    }
    const int32_t tag = DE::KeyTag(testKey);
    if (!NextRec(DE::kSeatAnswered, answers, [tag](const DE::Rec& x) { return x.i0 == kC1 && x.i3 == tag; }, answer)) {
        Invalid("the judge answered nobody for its test");
        return false;
    }
    return true;
}

}  // namespace

bool SitDriver() {
    coop::dev::atv_seat::SitTry t;
    PSG::WaitFor("the seat verb finishes", 60, [&] {
        bool done = false;
        OnGt([&] {
            void* atv = AD::Atv(g_key);
            void* me = AD::Me();
            done = atv && me && coop::dev::atv_seat::TrySit(me, atv, t);
        });
        return done;
    }, false);
    return AD::ReadVitals(g_key).seated;
}

bool Park() { return EnsureBrake() && WaitRest(); }

bool DriveTo(float cmPerS) {
    float peak = 0.f, moved = 0.f;
    const char* reason = RunLeg(peak, moved, [&](double s, float v, float m) -> const char* {
        if (v >= cmPerS) return "speed";
        if (m >= kStraightCm) return "distance";
        return s >= kStraightBoundS ? "8s" : nullptr;
    });
    if (!reason) return false;
    UE_LOGI("atv-seat: the held drive ended by %s at %.0f cm/s (the target %.0f) over %.0f cm", reason, static_cast<double>(peak),
            static_cast<double>(cmPerS), static_cast<double>(moved));
    if (std::string(reason) != "speed") {
        Invalid(std::string("the drive to ") + std::to_string(static_cast<int>(cmPerS)) + " cm/s ended by " + reason + " at " +
                std::to_string(static_cast<int>(peak)) + " cm/s");
        return false;
    }
    return Park();
}

bool DriveStraight() {
    float peak = 0.f, moved = 0.f;
    const char* reason = Straight(false, peak, moved);
    if (!reason) return false;
    UE_LOGI("atv-seat: the straight ended by %s at a peak of %.0f cm/s over %.0f cm", reason, static_cast<double>(peak),
            static_cast<double>(moved));
    return Park();
}

bool ReturnTo(const FVector& start, const FRotator& rot) {
    bool put = false;
    OnGt([&] {
        void* atv = AD::Atv(g_key);
        put = atv && ue_wrap::atv_rig::TeleportRig(atv, start, rot) && ue_wrap::atv_rig::SetRigVelocity(atv, FVector{}, FVector{});
    });
    if (put) return Park();
    Invalid("the ATV was not put back at the start of its straight");
    return false;
}

bool HostSpawnAtv() {
    const std::wstring base = coop::dev::atv_gate_drill::detail::ChooseAtv();
    if (base.empty()) {
        Invalid("the world holds no ATV a route from the host reaches");
        return false;
    }
    ue_wrap::CachedObjRef atv;
    std::string why;
    bool spawned = false;
    OnGt([&] { spawned = SN::SpawnFacingLane(base, kLaneCm, atv, why); });
    if (!spawned) {
        Invalid(why);
        return false;
    }
    if (!KeyOfSpawned(atv, g_key)) return false;
    UE_LOGI("atv-seat: the host's ATV key='%ls'", g_key.c_str());
    return true;
}

bool HostSeatAndRun() {
    std::string why;
    if (!AD::WalkToAtv(g_key, why)) {
        Invalid(why);
        return false;
    }
    if (!SitDriver()) {
        Invalid("the host's seat verb did not seat the host");
        return false;
    }
    FVector start{};
    FRotator rot{};
    float speed = -1.f;
    OnGt([&] { ReadRoot(start, rot, speed); });
    // The first straight: the throttle until the speed stops rising, said as the ATV's top speed.
    float peak = 0.f, moved = 0.f;
    const char* reason = Straight(true, peak, moved);
    if (!reason) return false;
    g_topCmPerS = peak;
    UE_LOGI("atv-seat: the ATV's top speed on the first straight: %.0f cm/s over %.0f cm (ended by %s)", static_cast<double>(peak),
            static_cast<double>(moved), reason);
    if (!Park()) return false;
    if (peak < kMinTopCms) {
        Invalid("the ATV's top speed on a clear straight is " + std::to_string(static_cast<int>(peak)) +
                " cm/s: a drive at 90% of it would test nothing");
        return false;
    }
    // Back to the start, so the next drive has the lane ahead again.
    return ReturnTo(start, rot);
}

bool HostLeaveSeat() {
    std::string why;
    if (AD::Leave(g_key, why)) return true;
    Invalid(why);
    return false;
}

bool HostSitAgain() {
    if (SitDriver()) return true;
    Invalid("the host's seat verb did not seat the host again");
    return false;
}

bool HostJudgeRows() {
    FVector near{};
    bool read = false;
    OnGt([&] {
        coop::RemotePlayer* p = coop::players::Registry::Get().Puppet(kC1);
        read = p && p->valid() && p->TryGetLocation(near);
    });
    if (!read) {
        Invalid("the first client's body does not read for the judge's test");
        return false;
    }
    ue_wrap::CachedObjRef test;
    if (!SpawnTestAtv(near, test)) return false;
    std::wstring testKey;
    if (!KeyOfSpawned(test, testKey)) return false;
    const int32_t testTag = DE::KeyTag(testKey);
    const int occupied = static_cast<int>(coop::net::AtvRefusal::Occupied);

    // Row 1 is held: the judge must grant 2. Anything but a grant of 2 or Occupied is a refusal before the row was picked.
    uint32_t answers = 0;
    DE::Rec r;
    if (!JudgeTest(testKey, 1, answers, r)) return false;
    if (r.i1 != 0 && r.i1 != occupied) {
        Invalid("the judge refused the sit at a held row with reason " + std::to_string(r.i1) + " before it picked a row");
        return false;
    }
    if (r.i1 != 0 || r.i2 != 2) {
        Fail("3", "reassign_off", "the judge answered a sit at a held row with reason " + std::to_string(r.i1) + " for seat " +
                                      std::to_string(r.i2) + ", expected a grant of seat 2");
        return false;
    }
    // The client gives the grant back: the answer to its leave, then row 2 free on the host's table.
    if (!PollFn("the answer to the client's leave of the granted seat", kEventS, [&] {
            return NextRec(DE::kSeatAnswered, answers, [testTag](const DE::Rec& x) { return x.i0 == kC1 && x.i3 == testTag; }, r) ? 1 : 0;
        }))
        return false;
    uint8_t row = kFree;
    bool held = false;
    OnGt([&] {
        const coop::atv_sync::AtvEntry* e = coop::atv_sync::FindEntry(testKey);
        held = e != nullptr;
        if (e) row = e->seatPassenger[1];
    });
    if (!held) {
        Invalid("the judge's test entry is gone before its row was read");
        return false;
    }
    if (row != kFree) {
        Fail("3", "", "row 2 is still held by slot " + std::to_string(row) + " after the answer to its leave");
        return false;
    }
    StepPass("3", "the judge granted seat 2 for a held seat 1, and the client's leave freed it");

    // Every row is held: Occupied.
    if (!JudgeTest(testKey, 3, answers, r)) return false;
    if (r.i1 == 0) {
        Fail("3", "full_off", "the judge granted seat " + std::to_string(r.i2) + " on an ATV whose three rows are all held");
        return false;
    }
    if (r.i1 != occupied) {
        Invalid("the judge refused the sit on a full ATV with reason " + std::to_string(r.i1) + " before its full test (Occupied is " +
                std::to_string(occupied) + ")");
        return false;
    }
    StepPass("3", "the judge refused a sit on a full ATV as Occupied");
    OnGt([&] { E::DestroyActor(test.Get()); });
    uint32_t retired = 0;
    return PollFn("the judge's test ATV retired", kEventS, [&] {
        return NextRec(DE::kRetired, retired, [testTag](const DE::Rec& x) { return x.i0 == testTag; }, r) ? 1 : 0;
    });
}

bool HostRefusesTp() {
    using coop::teleport_client::MoveResult;
    bool asked = false;
    MoveResult result = MoveResult::Refused;
    OnGt([&] {
        coop::net::Session* s = coop::atv_sync::LaneSession();
        coop::net::TeleportClientPayload p{};
        if (!s || !coop::teleport_client::PoseOfSlot(kHost, p)) return;
        result = coop::teleport_client::MoveSlotTo(kC1, s->peerGenerationForSlot(kC1), p);
        asked = true;
    });
    if (!asked) {
        Invalid("the host's pose or session does not read for the /tp order");
        return false;
    }
    if (result != MoveResult::Seated) {
        Fail("5", "", "the /tp order on the seated first client answered MoveResult " + std::to_string(static_cast<int>(result)) +
                          ", expected Seated");
        return false;
    }
    return true;
}

bool HostKerfurRides() {
    if (!Park() || !HostLeaveSeat()) return false;
    bool placed = false;
    OnGt([&] {
        void* atv = AD::Atv(g_key);
        FVector at{};
        FRotator rot{};
        placed = atv && ue_wrap::atv::GetRootTransform(atv, at, rot);
        if (placed) g_kerfur.Set(coop::dev::spawn_npc::SpawnAt(L"kerfurOmega_C", FVector{at.X + 200.f, at.Y, at.Z + 60.f}));
    });
    if (!placed || !g_kerfur.Alive()) {
        Invalid("the kerfur was not spawned beside the ATV");
        return false;
    }
    if (!PollFn("the kerfur's element id", kEventS, [&] {
            uint32_t eid = coop::element::kInvalidId;
            OnGt([&] { eid = coop::element::Registry::Get().EidForActor(g_kerfur.Get()); });
            return eid != coop::element::kInvalidId ? 1 : 0;
        }))
        return false;
    if (!HostSitAgain()) return false;
    // The seat verb invites every kerfur that follows; it walks to the ATV and sits at its `sitarrow`.
    return PollFn("the host's kerfur sits on the ATV", kRideS, [&] {
        bool on = false;
        OnGt([&] {
            void* k = g_kerfur.Get();
            void* parent = nullptr;
            on = k && E::GetAttachParentActor(k, parent) && parent && parent == AD::Atv(g_key);
        });
        return on ? 1 : 0;
    });
}

bool HostStandsKerfur(int seat) {
    bool stood = false;
    OnGt([&] {
        void* const atv = AD::Atv(g_key);
        coop::RemotePlayer* const rider = coop::players::Registry::Get().Puppet(kC1);
        FVector root{}, place{}, at{};
        FRotator rot{}, seatRot{};
        if (!atv || !rider || !rider->valid() || !ue_wrap::atv::GetRootTransform(atv, root, rot) ||
            !coop::atv_passenger_places::PlaceOf(seat, root, rot, place, seatRot) || !E::TryGetActorLocation(rider->GetActor(), at))
            return;
        const FVector mid{(place.X + at.X) * 0.5f, (place.Y + at.Y) * 0.5f, at.Z + 10.f};
        if (!g_kerfur.Alive()) g_kerfur.Set(coop::dev::spawn_npc::SpawnAt(L"kerfurOmega_C", mid));
        stood = g_kerfur.Alive() && E::SetActorLocation(g_kerfur.Get(), mid);
    });
    if (!stood) Invalid("no kerfur could be stood between the rider and the seat");
    return stood;
}

bool HostDestroys() {
    bool ok = false;
    OnGt([&] {
        void* atv = AD::Atv(g_key);
        ok = atv && E::DestroyActor(atv);
    });
    if (!ok) Invalid("the drill's ATV was not destroyed");
    return ok;
}

}  // namespace coop::dev::atv_seat_drill::detail

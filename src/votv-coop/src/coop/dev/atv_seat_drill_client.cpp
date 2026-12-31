// coop/dev/atv_seat_drill_client.cpp -- the riders' acts of the ATV seat drill, on whichever peer rides: the walk to the ATV, the
// boarding by the use key, and each way off a seat (the game's get-off key, a ragdoll, a death, the mod's teleport and the game's own
// teleport call); see atv_seat_drill_detail.h. The drill's thread; every game-thread act hops in through atv_drive's OnGt.

#include "atv_seat_drill_detail.h"

#include "coop/dev/director/input_stub.h"
#include "coop/interactables/atv_passenger.h"
#include "coop/interactables/atv_passenger_places.h"
#include "coop/player/death_revive.h"
#include "coop/player/death_screen.h"
#include "coop/player/nameplate.h"
#include "coop/session/net_pump.h"
#include "coop/session/teleport_client.h"

#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/devices/atv.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_nav.h"

#include <cmath>
#include <cstdint>
#include <string>

namespace coop::dev::atv_seat_drill::detail {
namespace {

namespace D = coop::director;
namespace E = ue_wrap::engine;
namespace R = ue_wrap::reflection;
using ue_wrap::FRotator;
using ue_wrap::FVector;

constexpr float kAwayCm = 2000.f;   // the teleport's destination: 20 m from the ATV
constexpr float kLiftCm = 100.f;    // the capsule's centre above the NavMesh point it is sent to
constexpr float kRestCms = 10.f;    // a player at rest: under this
constexpr const wchar_t* kDismountKey = L"InpActEvt_dismount_K2Node_InputActionEvent_11";

// The use key's press, the one the boarding rides on (device_occupancy's PRE reads the aimed actor).
D::InputStub g_use{L"InpActEvt_use_K2Node_InputActionEvent_41"};

// The revive counter when the lethal hit landed: the revive has ended when it has risen.
uint32_t g_cleanupsAtKill = 0;

bool PlayerAtRest() {
    float v = -1.f;
    OnGt([&] { v = ReadSitReads().playerSpeed; });
    return v >= 0.f && v < kRestCms;
}

// A NavMesh point about 20 m from the ATV, in the first of the four world directions that has one, and the ATV's yaw. Game thread.
bool PickDestination(FVector& dest, float& yaw) {
    void* atv = AD::Atv(g_key);
    void* me = AD::Me();
    FVector root{};
    FRotator rot{};
    if (!atv || !me || !ue_wrap::atv::GetRootTransform(atv, root, rot)) return false;
    constexpr float kDirs[4][2] = {{1.f, 0.f}, {0.f, 1.f}, {-1.f, 0.f}, {0.f, -1.f}};
    for (const auto& d : kDirs) {
        FVector on{};
        if (!E::ProjectToNav(me, FVector{root.X + d[0] * kAwayCm, root.Y + d[1] * kAwayCm, root.Z}, FVector{400.f, 400.f, 800.f}, &on))
            continue;
        const float dist = std::sqrt((on.X - root.X) * (on.X - root.X) + (on.Y - root.Y) * (on.Y - root.Y));
        if (dist < 0.75f * kAwayCm || dist > 1.3f * kAwayCm) continue;
        dest = on;
        yaw = rot.Yaw;
        return true;
    }
    return false;
}

int LeavesSince(uint32_t cursor) {
    int n = 0;
    DE::Rec r;
    const int32_t tag = Tag();
    while (NextRec(DE::kPassengerLeft, cursor, [tag](const DE::Rec& x) { return x.i1 == tag; }, r)) ++n;
    return n;
}

bool WaitStanding(const char* what) {
    return PollFn(what, kEventS, [] { return Standing() ? 1 : 0; });
}

}  // namespace

// The player's place in the ATV root's axes is within kRigidCm of one of the three seats' places: the sit has settled.
bool AtASeat() {
    FVector rooted{};
    bool ok = false;
    OnGt([&] {
        if (!ReadRooted(rooted)) return;
        for (const FVector& place : coop::atv_passenger_places::kPlaces)
            if (Between(rooted, place) <= kRigidCm) ok = true;
    });
    return ok;
}

bool Standing() {
    bool seated = true;
    OnGt([&] { seated = LocalSeated(); });
    return !seated;
}

bool Stage() {
    float d = -1.f;
    OnGt([&] {
        void* atv = AD::Atv(g_key);
        void* me = AD::Me();
        FVector root{}, at{};
        FRotator rot{};
        if (atv && me && ue_wrap::atv::GetRootTransform(atv, root, rot) && E::TryGetActorLocation(me, at)) d = Between(root, at);
    });
    if (d < 0.f) {
        Invalid("the player's or the ATV's place does not read while staging");
        return false;
    }
    if (d > AD::kReachCm + 100.f) {
        std::string why;
        UE_LOGI("atv-seat: staging: the player stands %.0f cm from the ATV; the director walks it back", static_cast<double>(d));
        if (!AD::WalkToAtv(g_key, why)) {
            Invalid(why);
            return false;
        }
    }
    return PollFn("the player at rest", kRestS, [] { return PlayerAtRest() ? 1 : 0; });
}

bool PressSeat(const std::string& step, uint8_t ask) {
    coop::atv_passenger::SetAskForDrill(ask);
    if (!Stage()) return false;
    SitReads reads;
    OnGt([&] { reads = ReadSitReads(); });
    UE_LOGI("atv-seat: step %s: the use key at the ATV, asking seat %u; sit reads: %s", step.c_str(), static_cast<unsigned>(ask),
            SitReadsText(reads).c_str());
    bool pressed = false;
    OnGt([&] {
        void* atv = AD::Atv(g_key);
        void* me = AD::Me();
        pressed = atv && me && E::WriteMainPlayerLookAtActor(me, atv) && D::PressInputEvent(me, g_use);
    });
    if (!pressed) {
        Invalid("the use key's handler did not dispatch on the player, aimed at the ATV");
        return false;
    }
    return true;
}

// A passenger's body keeps its own controller (the driver's has none while it drives), so its plates are projected as on foot. They are
// made anew every tick and the seat took several to settle: these are the seat's. The driver at least is in the session.
bool SeesOthers(const std::string& step) {
    static coop::nameplate::Snapshot snap;
    int inView = 0;
    bool own = false;
    OnGt([&] {
        coop::nameplate::GetSnapshot(snap);
        for (int i = 0; i < snap.count; ++i) inView += snap.plates[i].onScreen ? 1 : 0;
        own = E::GetController(AD::Me()) != nullptr;
    });
    UE_LOGI("atv-seat: step %s: from the seat %d nameplate(s) are made, %d in view; the body's own controller %s", step.c_str(), snap.count,
            inView, own ? "reads" : "is none");
    if (snap.count > 0) return true;
    Fail(step, "", "the seated rider is shown no other player's nameplate");
    return false;
}

bool KerfurInTheWay(int seat) {
    std::string met;
    const bool stands = PollFn("a kerfur's copy between the rider and the seat", kRestS, [&] {
        bool in = false;
        OnGt([&] {
            void* atv = AD::Atv(g_key);
            void* const me = AD::Me();
            FVector root{}, place{}, at{};
            FRotator rot{}, seatRot{};
            if (!atv || !me || !ue_wrap::atv::GetRootTransform(atv, root, rot) ||
                !coop::atv_passenger_places::PlaceOf(seat, root, rot, place, seatRot) || !E::TryGetActorLocation(me, at))
                return;
            const uint8_t types[] = {0, 1};  // what the game's sit asks of: WorldStatic and WorldDynamic
            ue_wrap::trace::Hit hit;
            if (!ue_wrap::trace::LineHitForObjects(me, at, place, types, 2, &atv, 1, &hit) || !hit.blocked || !hit.actor) return;
            const std::wstring cls = R::ClassNameOf(hit.actor);
            if (Narrow(cls) != met) UE_LOGI("atv-seat: the line to the seat meets a '%ls'", cls.c_str());
            met = Narrow(cls);
            in = met.rfind("kerfurOmega", 0) == 0;
        });
        return in ? 1 : 0;
    });
    return stands;
}

bool Board(const std::string& step, uint8_t ask) {
    // The cursors are taken before the press: the host's own request is judged and answered inside it.
    uint32_t left = DE::Count(DE::kPassengerLeft);
    uint32_t answers = DE::Count(DE::kSeatAnswered);
    if (!PressSeat(step, ask)) return false;
    const int32_t tag = Tag();
    bool refused = false;
    // Seated, or told to give the seat back: a leave sent before the player sits is the game's sit refusing after the host's accept.
    if (!PollFn("the rider seated", kEventS, [&]() -> int {
            DE::Rec r;
            if (MyRole() == kHost &&
                NextRec(DE::kSeatAnswered, answers, [tag](const DE::Rec& x) { return x.i0 == kHost && x.i3 == tag && x.i1 != 0; }, r)) {
                Fail(step, "", "the judge refused the host's own request with reason " + std::to_string(r.i1));
                return -1;
            }
            if (NextRec(DE::kPassengerLeft, left, [tag](const DE::Rec& x) { return x.i1 == tag; }, r)) {
                refused = true;
                return 1;
            }
            bool on = false;
            OnGt([&] { on = LocalSeated(); });
            return on ? 1 : 0;
        }))
        return false;
    if (refused) {
        SitReads after;
        OnGt([&] { after = ReadSitReads(); });
        Fail(step, "", "the host accepted the seat and the game's sit did not take; reads now: " + SitReadsText(after));
        return false;
    }
    return PollFn("the seat to settle", kEventS, [] { return AtASeat() ? 1 : 0; }) && SeesOthers(step);
}

bool LeaveBy(Leave how, int& leavesSent) {
    const uint32_t cursor = DE::Count(DE::kPassengerLeft);
    leavesSent = 0;
    bool ran = false;
    switch (how) {
    case Leave::Key:
        OnGt([&] { ran = AD::CallByName(AD::Me(), kDismountKey); });
        if (!ran) {
            Invalid("the get-off key's handler did not dispatch on the player");
            return false;
        }
        if (!WaitStanding("the get-off key's unsit")) return false;
        break;
    case Leave::Ragdoll:
        OnGt([&] { ran = E::SetMainPlayerRagdollMode(AD::Me(), true, false, false); });
        if (!ran) {
            Invalid("the game's ragdollMode did not run");
            return false;
        }
        if (!WaitStanding("the ragdoll's unsit")) return false;
        OnGt([&] { E::ForceMainPlayerGetUp(AD::Me()); });
        if (!PollFn("the player out of the ragdoll", kEventS, [] {
                bool up = false;
                OnGt([&] {
                    bool ragdoll = false, dead = false;
                    up = E::ReadMainPlayerRagdollState(AD::Me(), ragdoll, dead) && !ragdoll;
                });
                return up ? 1 : 0;
            }))
            return false;
        break;
    case Leave::Death: {
        // The game's own lethal hit, as the burn drill delivers it: the armed revive answers it, and the seat must be given up.
        if (!PollFn("the death arm ready", kEventS, [] {
                bool armed = false;
                OnGt([&] {
                    bool invinc = true;
                    armed = coop::net_pump::IsWorldSettled() && coop::death_revive::ArmReadyAfterPawnMs() >= 0 &&
                            E::ReadMainPlayerStartInvinc(AD::Me(), invinc) && !invinc;
                });
                return armed ? 1 : 0;
            }))
            return false;
        OnGt([&] {
            float maxHealth = 0.f;
            g_cleanupsAtKill = coop::death_screen::CleanupsEnded();
            if (ue_wrap::vitals::Read(ue_wrap::vitals::Field::MaxHealth, &maxHealth) && maxHealth > 0.f)
                ran = E::InvokeAddPlayerDamage(AD::Me(), 2.f * maxHealth, true);
        });
        if (!ran) {
            Invalid("the lethal hit did not run");
            return false;
        }
        if (!PollFn("the player's death", kEventS, [] {
                bool dead = false;
                OnGt([&] {
                    bool ragdoll = false;
                    dead = E::ReadMainPlayerRagdollState(AD::Me(), ragdoll, dead) && dead;
                });
                return dead ? 1 : 0;
            }))
            return false;
        break;
    }
    case Leave::Teleport: {
        FVector dest{};
        float yaw = 0.f;
        bool picked = false;
        OnGt([&] { picked = PickDestination(dest, yaw); });
        if (!picked) {
            Invalid("no NavMesh point about 20 m from the ATV for the teleport");
            return false;
        }
        OnGt([&] { ran = coop::teleport_client::ApplyLocally({dest.X, dest.Y, dest.Z + kLiftCm, 0.f, yaw, 0.f}); });
        if (!ran) {
            Invalid("the teleport did not run");
            return false;
        }
        if (!WaitStanding("the teleport's seat given up")) return false;
        break;
    }
    }
    leavesSent = LeavesSince(cursor);
    return true;
}

bool AwaitRevived() {
    return PollFn("the revive after the death", kRejoinS, [] {
        bool revived = false;
        OnGt([&] {
            bool ragdoll = false, dead = true;
            revived = coop::death_screen::CleanupsEnded() > g_cleanupsAtKill && E::ReadMainPlayerRagdollState(AD::Me(), ragdoll, dead) &&
                      !dead;
        });
        return revived ? 1 : 0;
    });
}

bool RawTeleport() {
    FVector dest{};
    float yaw = 0.f;
    bool picked = false;
    OnGt([&] { picked = PickDestination(dest, yaw); });
    if (!picked) {
        Invalid("no NavMesh point about 20 m from the ATV for the game's own teleport");
        return false;
    }
    bool ran = false;
    OnGt([&] {
        void* me = AD::Me();
        void* fn = me ? R::FindFunction(R::ClassOf(me), L"teleportWObackrooms") : nullptr;
        if (!fn) return;
        const ue_wrap::FTransform xform = ue_wrap::MakeTransform(FVector{dest.X, dest.Y, dest.Z + kLiftCm});
        ue_wrap::ParamFrame f(fn);
        f.SetRaw(L"NewTransform", &xform, sizeof(xform));
        f.Set<bool>(L"useRotation", false);
        f.Set<bool>(L"trueRotation", false);
        ran = ue_wrap::Call(me, f);
    });
    if (!ran) {
        Invalid("the game's teleportWObackrooms did not run");
        return false;
    }
    // What the game's own teleport left, measured and judged by nothing: whether the player still sits and where it stands.
    OnGt([&] {
        FVector rooted{}, at{};
        void* me = AD::Me();
        const bool placed = ReadRooted(rooted) && E::TryGetActorLocation(me, at);
        void* parent = nullptr;
        const bool attached = me && E::GetAttachParentActor(me, parent) && parent;
        UE_LOGI("atv-seat: the game's own teleportWObackrooms from a seat: seated=%d attached=%d rooted=(%.0f,%.0f,%.0f) toDestination=%.0f cm",
                LocalSeated() ? 1 : 0, attached ? 1 : 0, placed ? static_cast<double>(rooted.X) : 0.0, placed ? static_cast<double>(rooted.Y) : 0.0,
                placed ? static_cast<double>(rooted.Z) : 0.0, placed ? static_cast<double>(Between(at, dest)) : -1.0);
    });
    return true;
}

void StandDown() {
    OnGt([] { coop::atv_passenger::Leave("the seat drill"); });
}

}  // namespace coop::dev::atv_seat_drill::detail

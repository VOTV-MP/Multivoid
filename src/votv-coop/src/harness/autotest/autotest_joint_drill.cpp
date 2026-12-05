// harness/autotest/autotest_joint_drill.cpp -- TEST-ONLY: a weld, a strut and a glue point are the host's
// (coop/props/joint_sync). Armed by joint_drill on the host and client 1 (VOTVCOOP_CAN_DIR), three players; client 2 also
// for the join arm. The host drops cinder blocks (and a glue bottle) in front of itself by the game's own spawn; client 1
// walks to it with the director and runs each verb as the player's own on its copies. One arm per mechanism, each with
// its red (the rows' help names them):
//   weld    client 1 welds block A to block B: its weld is taken down and asked; it holds the host's weld after.
//   strut   client 1 sets a strut from A to B with a strut maker: refused and asked; its copy is tied as the host's.
//   glue    the host's bottle glues block A; client 1's bottle copy, set the same way, glues nothing: one point there.
//   bottle  client 1's own bottle in its hand glues block A: the point is taken away and asked; one point on each peer.
//   join    client 2 joins after the host welded, strutted and glued: it shows all three.
//   forged  client 1 forges asks the judge must refuse, each counted by its reason; nothing is made.
// Helpers, the prelude and the thread here; the host's half in autotest_joint_drill_host.cpp, the clients' in _client.cpp.

#include "harness/autotest.h"
#include "harness/autotest/drill_threads.h"
#include "disc_drills.h"      // co-located private headers (src tree, not include/)
#include "gt_wait.h"
#include "autotest_switch_detail.h"   // the switch drill's drop, puppet wait, verdict and signal helpers, shared
#include "autotest_joint_drill_detail.h"
#include "harness/autotest/meet.h"
#include "harness/autotest/peer_signal.h"
#include "harness/session_runtime.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/element/registry.h"
#include "coop/player/players_registry.h"
#include "coop/props/joint_sync.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_component.h"

#include <windows.h>

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <string>

namespace harness::autotest::joint_drill {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace PS = harness::autotest::peer_signal;
namespace RV = coop::rig_verdict;
namespace DM = coop::dev::drill_marker;
namespace JS = coop::joint_sync;
using disc_drill::OnGameThread;

Arm CurrentArm() {
    static const Arm arm = [] {
        const std::string v = coop::config::ResolveEnum(coop::config_registry::rows::joint_drill);
        return v == "weld" ? Arm::Weld : v == "strut" ? Arm::Strut : v == "glue" ? Arm::Glue : v == "bottle" ? Arm::Bottle : v == "join" ? Arm::Join
             : v == "forged" ? Arm::Forged : Arm::Off;
    }();
    return arm;
}

const char* TagOf(Arm a) {
    switch (a) {
    case Arm::Weld:   return "joint-weld";
    case Arm::Strut:  return "joint-strut";
    case Arm::Glue:   return "joint-glue";
    case Arm::Bottle: return "joint-bottle";
    case Arm::Join:   return "joint-join";
    case Arm::Forged: return "joint-forged";
    case Arm::Off:    break;
    }
    return "joint";
}

std::string FixtureText(const Fixture& f) {
    char t[96];
    std::snprintf(t, sizeof(t), "%u %u %u %u %u", f.a, f.b, f.c, f.d, f.bottle);
    return t;
}

bool ParseFixture(const std::string& t, Fixture& f) {
    return sscanf_s(t.c_str(), "%u %u %u %u %u", &f.a, &f.b, &f.c, &f.d, &f.bottle) == 5;
}

void* PropOf(uint32_t eid) {
    return eid ? EL::LiveActorOfType(static_cast<EL::ElementId>(eid), EL::ElementType::Prop) : nullptr;
}

float Dist3(const ue_wrap::FVector& a, const ue_wrap::FVector& b) {
    const float dx = a.X - b.X, dy = a.Y - b.Y, dz = a.Z - b.Z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

namespace {
template <class T>
T* FieldOf(void* o, const wchar_t* name) {
    const int32_t off = o ? R::FindPropertyOffset(R::ClassOf(o), name) : -1;
    return off >= 0 ? reinterpret_cast<T*>(static_cast<char*>(o) + off) : nullptr;
}
bool Live(void* o) { return o && R::IsLive(o) && !R::NameStartsWith(R::NameOf(o), L"Default__"); }
}  // namespace

void* WeldBy(void* a, void* b) {
    void* const cls = R::FindClass(L"weld_C");
    ue_wrap::FVector la{}, lb{};
    if (!cls || !a || !b || !E::TryGetActorLocation(a, la) || !E::TryGetActorLocation(b, lb)) return nullptr;
    void* const w = E::SpawnActor(cls, la);
    if (!w) return nullptr;
    E::AttachActorToActorKeepWorld(w, a, false);   // the welder's press attaches its weld to A
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(w), L"weld"));
    if (f.valid() && f.Set<void*>(L"weld_a", a) && f.Set<void*>(L"weld_b", b) && f.Set<ue_wrap::FVector>(L"weldb", lb))
        ue_wrap::Call(w, f);
    return R::IsLive(w) ? w : nullptr;
}

void* WeldBetween(void* a, void* b) {
    void* parent = nullptr;
    if (!a || !b || !E::GetAttachParentActor(a, parent) || parent != b) return nullptr;
    for (void* w : R::FindObjectsByClass(L"weld_C")) {
        if (!Live(w)) continue;
        void** wa = FieldOf<void*>(w, L"weld_a");
        void** wb = FieldOf<void*>(w, L"weld_b");
        if (wa && wb && *wa == a && *wb == b) return w;
    }
    return nullptr;
}

bool StrutTied(void* gst, void* a, void* b) {
    void** ca = FieldOf<void*>(gst, L"component_a");
    void** cb = FieldOf<void*>(gst, L"component_b");
    return gst && a && b && ca && cb && *ca && *ca == E::RootComponentOf(a) && *cb && *cb == E::RootComponentOf(b);
}

int PointsOn(void* prop) {
    int n = 0;
    if (!prop) return 0;
    for (void* o : R::FindObjectsByClass(L"gluePoint_C")) {
        void** on = Live(o) ? FieldOf<void*>(o, L"glueda") : nullptr;
        if (on && *on == prop) ++n;
    }
    return n;
}

bool PlaceBottle(void* bottle, void* block) {
    void** nozzle = FieldOf<void*>(bottle, L"glue");
    ue_wrap::FVector at{}, g{}, origin{}, extent{};
    if (!nozzle || !*nozzle || !E::TryGetActorLocation(bottle, at) || !E::TryGetComponentLocation(*nozzle, g) ||
        !E::GetActorBounds(block, true, origin, extent))
        return false;
    E::SetActorSimulatePhysics(bottle, false);
    E::SetActorRootCollisionEnabled(bottle, 0);
    return E::SetActorLocation(bottle, {at.X + origin.X - g.X, at.Y + origin.Y - g.Y, at.Z + origin.Z - g.Z});
}

bool BlockOnNozzle(void* block, void* bottle) {
    void** nozzle = FieldOf<void*>(bottle, L"glue");
    ue_wrap::FVector at{}, g{}, origin{}, extent{};
    if (!nozzle || !*nozzle || !E::TryGetActorLocation(block, at) || !E::TryGetComponentLocation(*nozzle, g) ||
        !E::GetActorBounds(block, true, origin, extent))
        return false;
    E::SetActorSimulatePhysics(block, false);
    E::SetActorRootCollisionEnabled(block, 1);   // query only: traces still meet it, nothing is pushed
    return E::SetActorLocation(block, {at.X + g.X - origin.X, at.Y + g.Y - origin.Y, at.Z + g.Z - origin.Z});
}

void* StrutBy(void* a, void* b) {
    void* const cls = R::FindClass(L"prop_gst_C");
    ue_wrap::FVector la{}, lb{};
    if (!cls || !a || !b || !E::TryGetActorLocation(a, la) || !E::TryGetActorLocation(b, lb)) return nullptr;
    const ue_wrap::FVector mid{(la.X + lb.X) * 0.5f, (la.Y + lb.Y) * 0.5f, (la.Z + lb.Z) * 0.5f};
    void* const gst = E::BeginDeferredSpawn(cls, mid, ue_wrap::FRotator{});
    if (!gst) return nullptr;
    if (void** p = FieldOf<void*>(gst, L"actor_a")) *p = a;
    if (void** p = FieldOf<void*>(gst, L"actor_b")) *p = b;
    if (bool* p = FieldOf<bool>(gst, L"fix_a")) *p = true;
    if (bool* p = FieldOf<bool>(gst, L"fix_b")) *p = true;
    if (ue_wrap::FVector* p = FieldOf<ue_wrap::FVector>(gst, L"loc_b")) *p = lb;
    if (!E::FinishDeferredSpawn(gst, mid, ue_wrap::FRotator{})) return nullptr;
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(gst), L"attach"));
    if (f.valid()) ue_wrap::Call(gst, f);
    return R::IsLive(gst) ? gst : nullptr;
}

bool SendMark(uint32_t token, int slot) {
    bool ok = false;
    OnGameThread([&] {
        coop::net::Session& s = harness::session_runtime::Session();
        ok = slot >= 0 ? DM::SendToSlot(s, slot, DM::Tag::kJoint, token) : DM::Send(s, DM::Tag::kJoint, token);
    });
    return ok;
}

uint32_t MarksNow() {
    uint32_t n = 0;
    OnGameThread([&] { n = DM::Count(DM::Tag::kJoint); });
    return n;
}

bool AwaitMark(const char* tag, uint32_t token, uint32_t since, int seconds) {
    bool have = false, ended = false;
    std::string end;
    PS::WaitFor("the other side's marker", seconds, [&] {
        OnGameThread([&] { have = DM::Count(DM::Tag::kJoint) > since && DM::Last(DM::Tag::kJoint) == token; });
        ended = !have && PS::Peek("end", end);
        return have || ended;
    }, false);
    if (!have && !ended) Decide(tag, RV::Outcome::Invalid, "the marker %u never came", token);
    return have;
}

bool AwaitDrained(const char* tag) {
    if (WaitGT("the host's judgement of the client's asks", kStepSec, [] { return JS::Read().queued == 0; }, false)) return true;
    Decide(tag, RV::Outcome::Invalid, "the client's asks were still queued on the host after %d s", kStepSec);
    return false;
}

void Decide(const char* tag, RV::Outcome o, const char* fmt, ...) {
    char text[352] = {};
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(text, sizeof(text), fmt, args);
    va_end(args);
    switch_drill::Decide(tag, o, "%s", text);
}

bool Await(const char* tag, const char* name, int seconds, std::string& text) {
    return switch_drill::Await(tag, name, seconds, text);
}

bool HostStart(const char* tag, Fixture& f, int blocks, bool bottle) {
    if (!disc_drill::HostWorldUp()) return false;
    if (!PS::Await("client_ready", 480)) return false;
    if (!WaitGT("the client's slot world-ready", 120, [] { return harness::session_runtime::Session().IsSlotWorldReady(1); })) return false;
    if (!PS::Await("client_near", kWalkSec)) return false;
    if (!switch_drill::ClientPuppetUp()) return false;
    uint32_t* const slots[] = {&f.a, &f.b, &f.c, &f.d};
    for (int i = 0; i < blocks && i < 4; ++i)
        if (!switch_drill::DropClass(kBlock, kAheadCm, (static_cast<float>(i) - 1.5f) * kApartCm, *slots[i])) {
            Decide(tag, RV::Outcome::Invalid, "a cinder block could not be dropped on the floor");
            return false;
        }
    if (bottle && !switch_drill::DropClass(kBottle, kAheadCm + kApartCm, 0.f, f.bottle)) {
        Decide(tag, RV::Outcome::Invalid, "a glue bottle could not be dropped on the floor");
        return false;
    }
    UE_LOGI("joint-drill: HOST dropped the fixture, eids %s", FixtureText(f).c_str());
    PS::Mark("placed", FixtureText(f));
    std::string text;
    return Await(tag, "copies", kStepSec, text);
}

bool ClientStart(const char* tag, Fixture& f) {
    if (!disc_drill::HostPuppetUp() || !disc_drill::ClientJoined()) return false;
    PS::Mark("client_ready");
    if (!meet::WalkToHost(tag, 200.f)) return false;
    PS::Mark("client_near");
    std::string text;
    if (!Await(tag, "placed", kStepSec, text)) return false;
    if (!ParseFixture(text, f)) {
        Decide(tag, RV::Outcome::Invalid, "the host's placed text '%s' does not parse", text.c_str());
        return false;
    }
    if (!WaitGT("the copies of the fixture", 60, [&] {
            for (const uint32_t e : {f.a, f.b, f.c, f.d, f.bottle})
                if (e && !PropOf(e)) return false;
            return true;
        }, false)) {
        Decide(tag, RV::Outcome::Invalid, "the copies of the fixture did not come");
        return false;
    }
    PS::Mark("copies");
    return true;
}

}  // namespace harness::autotest::joint_drill

namespace harness::autotest {

DWORD WINAPI JointDrillThread(LPVOID /*arg*/) {
    namespace D = joint_drill;
    const D::Arm arm = D::CurrentArm();
    if (arm == D::Arm::Off) return 0;
    coop::dev::drill_marker::Enable();
    if (!peer_signal::Begin(D::TagOf(arm))) return 0;
    if (!IsClientRole()) {
        D::RunHost(arm);
        return 0;
    }
    // Client 2 is the join arm's joiner; client 1 every arm's player.
    if (!disc_drill::ClientJoined()) return 0;
    uint8_t slot = 0;
    if (!WaitGT("this client's slot", 60, [&] {
            slot = coop::players::Registry::Get().LocalPeerId();
            return slot != 0 && slot != 0xFF;
        }, false))
        return 0;
    if (slot == 2) {
        if (arm == D::Arm::Join) D::RunJoiner();
        return 0;
    }
    D::RunClient(arm);
    return 0;
}

}  // namespace harness::autotest

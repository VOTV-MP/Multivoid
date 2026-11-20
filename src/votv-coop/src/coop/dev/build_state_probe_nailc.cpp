// coop/dev/build_state_probe_nailc.cpp -- the building-state probe's third nail round: a nailed pair of props, one box
// carried by the host's hand (the director walks to it, grabs it through the use key's chain, carries it and lets go), and
// what the prop lane does with the other box, which only the nail's constraint pulls. The client holds no nail copy: it
// reads both mirrors' places. Measures and judges nothing. See coop/dev/build_state_probe.h.

#include "build_state_probe_detail.h"

#include "coop/dev/director/aimed_grab.h"
#include "coop/dev/director/director.h"
#include "coop/dev/drill_ground.h"
#include "coop/net/net_clock.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_drive_host.h"
#include "coop/props/prop_element_tracker.h"
#include "coop/props/prop_key_index.h"
#include "coop/props/remote_prop.h"

#include "harness/autotest/peer_signal.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_pawn.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <sstream>
#include <string>

namespace coop::dev::build_state_probe::detail {
namespace {

namespace PS = harness::autotest::peer_signal;
namespace PK = coop::prop_key_index;
namespace PD = coop::prop_drive_host;
namespace DG = coop::dev::drill_ground;
namespace DR = coop::director;
namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;

constexpr const wchar_t* kNailPath = L"/Game/objects/nail.nail_C";
constexpr const wchar_t* kBoxPath = L"/Game/objects/prop_box.prop_box_C";
constexpr const wchar_t* kBoxClass = L"prop_box_C";

constexpr const char* kPairSig = "nc_pair";               // host to client: "<A key> <B key> <A eid> <B eid>", or "none"
constexpr const char* kPairSeen = "nc_pair_seen";         // client to host: "both", or "unresolved"
constexpr const char* kCarriedSig = "nc_carried";         // host to client: both boxes' final places, or "none"
constexpr const char* kClientDone = "nc_client_done";     // client to host: every sample is taken

constexpr uint64_t kPollMs = 250;
constexpr uint64_t kFirstBoundMs = 900000;   // the client: the host reaches this round within this
constexpr uint64_t kPeerBoundMs = 300000;    // either peer: the other's next word comes within this
constexpr uint64_t kMirrorBoundMs = 90000;   // the client: both props are mirrors within this of the host's word
constexpr uint64_t kStepBoundMs = 360000;    // the host: a step that waits on the game ends within this
constexpr uint32_t kSetupBoundTicks = 3000;
constexpr uint32_t kSampleEvery = 30;        // a line every this many ticks while the box is carried
constexpr uint32_t kTailTicks[] = {60, 300};
constexpr int      kRestTicks = 60;          // the pair still this many ticks before it is nailed
constexpr int      kDriveEndTicks = 180;     // and this many after, with no drive open: the nail's own settling is over
constexpr int      kLiftBoundTicks = 180;
constexpr int      kWalkDeadlineS = 300;
constexpr float    kHalfCm = 250.f;          // the footprint kept clear round the pair
constexpr float    kCrowdCm = 300.f;
constexpr float    kLiftCm = 60.f;           // a spawn's lift above the measured floor
constexpr float    kStandReachCm = 30.f;     // the walk to the box stops this near its standpoint
constexpr float    kStandGapCm = 80.f;       // the standpoint is this far from the box's face, on the side away from the other box
constexpr float    kCarryCm = 300.f;
constexpr float    kCarryReachCm = 30.f;
constexpr float    kLiftViewPitchDeg = 15.f;
constexpr float    kHeldOffCm = 30.f;        // the held box has left the floor when it stands this far from where it rested

enum class HS : uint8_t {
    Setup, Spawn, Settle, Drain, WaitSeen, Walk, Grab, Lift, Carry, Tail, WaitClient, End
};
enum class CS : uint8_t { WaitPair, WaitMirrors, Sample, End };

HS       g_host = HS::Setup;
CS       g_client = CS::WaitPair;
uint32_t g_setupTick = 0;
uint32_t g_t0 = 0, g_lastLine = 0;
uint32_t g_nextMark = 0;
uint64_t g_nextPollMs = 0, g_waitStartMs = 0, g_stepMs = 0;
std::string g_text;

// The host's acts.
void*    g_boxCls = nullptr;
void*    g_nailCls = nullptr;
Pair     g_pair;
ue_wrap::CachedObjRef g_a, g_b, g_nail;
uint32_t g_eidA = 0, g_eidB = 0;
ue_wrap::FVector g_spot{}, g_aRest{};
DG::Settle g_restA, g_restB;
int      g_driveFree = 0;
bool     g_pairSent = false, g_carriedSent = false;
std::shared_ptr<DR::BackgroundWalk> g_walk;
std::unique_ptr<DR::AimedGrab> g_grab;

// The client's acts.
ue_wrap::CachedObjRef g_mA, g_mB;
std::wstring g_wKeyA, g_wKeyB;
uint32_t g_hostEidA = 0, g_hostEidB = 0;
ue_wrap::FVector g_hostA{}, g_hostB{};
bool     g_carried = false;
uint32_t g_carriedTick = 0;

bool Due(uint64_t now) {
    if (now < g_nextPollMs) return false;
    g_nextPollMs = now + kPollMs;
    return true;
}

// 1 when `signal` is there (its text in g_text), 0 while waiting, -1 when the wait gave up (said).
int Await(const char* signal, const char* what, uint64_t boundMs) {
    const uint64_t now = coop::net::NowMs();
    if (g_waitStartMs == 0) g_waitStartMs = now;
    if (Due(now) && PS::Peek(signal, g_text)) {
        g_waitStartMs = 0;
        return 1;
    }
    if (now - g_waitStartMs >= boundMs) {
        g_waitStartMs = 0;
        Unmeasured("m12", "%s never came", what);
        return -1;
    }
    return 0;
}

std::string Loc(void* actor) {
    ue_wrap::FVector v{};
    if (!actor || !R::IsLive(actor) || !E::TryGetActorLocation(actor, v)) return "gone";
    char b[96];
    std::snprintf(b, sizeof(b), "(%.1f,%.1f,%.1f)", static_cast<double>(v.X), static_cast<double>(v.Y),
                  static_cast<double>(v.Z));
    return b;
}

bool LocOf(void* actor, ue_wrap::FVector& v) { return actor && R::IsLive(actor) && E::TryGetActorLocation(actor, v); }

// The prop lane's view of one box: whether a drive is open on it and its cause, whether a hand holds it, and the engine's own
// answer on its body (awake, and how fast).
std::string BodyOf(void* actor, uint32_t eid) {
    if (!actor || !R::IsLive(actor)) return "gone";
    const PD::DriveContext ctx = PD::ContextOf(actor, eid);
    PD::CoastCause cause{};
    const bool hasCause = eid && PD::OpenCoastCause(eid, cause);
    ue_wrap::FVector lin{}, ang{};
    char speed[24] = "unread";
    if (E::GetActorRootPhysicsVelocity(actor, lin, ang))
        std::snprintf(speed, sizeof(speed), "%.1f",
                      static_cast<double>(std::sqrt(lin.X * lin.X + lin.Y * lin.Y + lin.Z * lin.Z)));
    char b[220];
    std::snprintf(b, sizeof(b), "drive=%s gen=%u driven=%d cause=%s inHand=%d awake=%d speed=%s cm/s",
                  ctx.open ? "open" : "closed", static_cast<unsigned>(ctx.gen), PD::IsDriven(actor) ? 1 : 0,
                  hasCause ? (cause == PD::CoastCause::Verb ? "Verb" : cause == PD::CoastCause::LetGo ? "LetGo" : "BodyPush")
                           : "none",
                  PD::InAHand(actor) ? 1 : 0, E::ReadActorRootBodyAwake(actor), speed);
    return b;
}

void BeginTail() {
    g_t0 = PumpTick();
    g_nextMark = 0;
}

// ---- the host ----

void To(HS s) {
    g_host = s;
    g_stepMs = coop::net::NowMs();
}

bool Expired() { return coop::net::NowMs() - g_stepMs >= kStepBoundMs; }

// One host sample line: the nail, both boxes, and how far B stands from A.
void HostLine(const char* when, uint32_t dt) {
    void* a = g_a.Get();
    void* b = g_b.Get();
    ue_wrap::FVector la{}, lb{};
    char gap[40] = "unread";
    if (LocOf(a, la) && LocOf(b, lb))
        std::snprintf(gap, sizeof(gap), "%.1f cm", static_cast<double>(DG::Dist(la, lb)));
    void* nail = g_nail.Get();
    Event("sample m12 %s +%u: nail %s at %s | A %s at %s %s | B %s at %s %s | B to A %s", when, dt, NailState(nail).c_str(),
          Loc(nail).c_str(), LabelOf(a).c_str(), Loc(a).c_str(), BodyOf(a, g_eidA).c_str(), LabelOf(b).c_str(),
          Loc(b).c_str(), BodyOf(b, g_eidB).c_str(), gap);
}

void MarkCarried() {
    ue_wrap::FVector a{}, b{};
    LocOf(g_a.Get(), a);
    LocOf(g_b.Get(), b);
    char text[160];
    std::snprintf(text, sizeof(text), "%.1f %.1f %.1f %.1f %.1f %.1f", static_cast<double>(a.X), static_cast<double>(a.Y),
                  static_cast<double>(a.Z), static_cast<double>(b.X), static_cast<double>(b.Y), static_cast<double>(b.Z));
    PS::Mark(kCarriedSig, text);
    g_carriedSent = true;
}

// The host's acts end here, said: a box still in the hand is let go, and the client is told so it does not wait for words that
// will not come.
void Abort(const char* why) {
    Unmeasured("m12", "%s", why);
    if (g_walk) {
        DR::CancelBackgroundWalk(*g_walk);
        g_walk.reset();
    }
    g_grab.reset();
    void* player = coop::players::Registry::Get().Local();
    if (player && DR::Grabbing(player)) DR::CallOnPlayer(player, L"dropGrabObject");
    if (!g_pairSent) {
        PS::Mark(kPairSig, "none");
        g_pairSent = true;
    }
    if (!g_carriedSent) {
        PS::Mark(kCarriedSig, "none");
        g_carriedSent = true;
    }
    To(HS::WaitClient);
}

// The prop lane's element id of a box this host made, once it holds one.
uint32_t EidOf(void* actor) {
    const auto id = coop::prop_element_tracker::GetPropElementIdForActor(actor);
    return id == coop::element::kInvalidId ? 0u : static_cast<uint32_t>(id);
}

// The held box is drawn up off the floor by raising the view, as a player lifts what it holds.
void RaiseView(void* player) {
    if (void* ctrl = player ? E::GetController(player) : nullptr) {
        ue_wrap::FRotator view = E::GetControlRotation(ctrl);
        view.Pitch = kLiftViewPitchDeg;
        E::SetControlRotation(ctrl, view);
    }
}

// A line every kSampleEvery ticks while the box is carried.
void CarryLine(const char* when) {
    if (PumpTick() - g_lastLine < kSampleEvery) return;
    g_lastLine = PumpTick();
    HostLine(when, PumpTick() - g_t0);
}

Res HostStep() {
    void* player = coop::players::Registry::Get().Local();
    switch (g_host) {
    case HS::Setup: {
        if (g_setupTick == 0) g_setupTick = PumpTick();
        ue_wrap::FVector at{}, forward{};
        if (!Anchor(at, forward) || !player || !R::IsLive(player)) {
            if (PumpTick() - g_setupTick < kSetupBoundTicks) return Res::Working;
            Abort("the client's puppet or the host's pawn was never there");
            return Res::Working;
        }
        g_nailCls = ue_wrap::asset_load::LoadObjectByPath(kNailPath);
        g_boxCls = ue_wrap::asset_load::LoadObjectByPath(kBoxPath);
        if (!g_nailCls || !g_boxCls) {
            Abort("a class did not load");
            return Res::Working;
        }
        if (!DG::FindSpot(player, at, kHalfCm, kBoxClass, kCrowdCm, kTag, g_spot)) {
            Abort("no level open ground near the client's puppet with a clear footprint");
            return Res::Working;
        }
        To(HS::Spawn);
        return Res::Working;
    }
    case HS::Spawn: {
        if (!MakePair(g_boxCls, {g_spot.X, g_spot.Y, g_spot.Z + kLiftCm}, "Q", g_pair)) {
            Abort("the pair did not stand");
            return Res::Working;
        }
        g_a.Set(g_pair.a);
        g_b.Set(g_pair.b);
        DG::Restart(g_restA);
        DG::Restart(g_restB);
        To(HS::Settle);
        return Res::Working;
    }
    case HS::Settle: {   // the boxes are bound on the prop lane, no drive open on either, still
        ue_wrap::FVector la{}, lb{};
        if (!LocOf(g_a.Get(), la) || !LocOf(g_b.Get(), lb)) {
            Abort("a box died before it rested");
            return Res::Working;
        }
        g_eidA = EidOf(g_pair.a);
        g_eidB = EidOf(g_pair.b);
        const bool sa = DG::Stable(g_restA, la, DG::Quiet(g_pair.a), kRestTicks);
        const bool sb = DG::Stable(g_restB, lb, DG::Quiet(g_pair.b), kRestTicks);
        const bool bound = g_eidA && g_eidB;
        const bool closed = bound && !PD::ContextOf(g_pair.a, g_eidA).open && !PD::ContextOf(g_pair.b, g_eidB).open;
        if (!(sa && sb && closed)) {
            if (Expired()) Abort("the pair's element ids, rest and the end of its spawn fall's drives never came");
            return Res::Working;
        }
        void* nail = nullptr;
        if (!NailThePair("m12", "M12", g_nailCls, g_pair, nail)) {
            Abort("the nail did not stand");
            return Res::Working;
        }
        g_nail.Set(nail);
        DG::Restart(g_restA);
        DG::Restart(g_restB);
        g_driveFree = 0;
        To(HS::Drain);
        return Res::Working;
    }
    case HS::Drain: {   // the birth coasts ended: no drive open on either box for kDriveEndTicks in a row, both still
        ue_wrap::FVector la{}, lb{};
        if (!LocOf(g_a.Get(), la) || !LocOf(g_b.Get(), lb)) {
            Abort("a box died after the nail");
            return Res::Working;
        }
        const bool sa = DG::Stable(g_restA, la, DG::Quiet(g_pair.a), kDriveEndTicks);
        const bool sb = DG::Stable(g_restB, lb, DG::Quiet(g_pair.b), kDriveEndTicks);
        const bool closed = !PD::ContextOf(g_pair.a, g_eidA).open && !PD::ContextOf(g_pair.b, g_eidB).open;
        g_driveFree = closed ? g_driveFree + 1 : 0;
        if (!(sa && sb && g_driveFree >= kDriveEndTicks)) {
            if (Expired()) Abort("the drives on the nailed pair never closed");
            return Res::Working;
        }
        g_t0 = PumpTick();
        HostLine("pair-ready", 0);
        std::string text = Narrow(ue_wrap::prop::GetInteractableKeyString(g_pair.a)) + " " +
                           Narrow(ue_wrap::prop::GetInteractableKeyString(g_pair.b)) + " " + std::to_string(g_eidA) + " " +
                           std::to_string(g_eidB);
        if (!WireableKey(ue_wrap::prop::GetInteractableKeyString(g_pair.a)) ||
            !WireableKey(ue_wrap::prop::GetInteractableKeyString(g_pair.b))) {
            Abort("a box has no key a signal can carry");
            return Res::Working;
        }
        PS::Mark(kPairSig, text);
        g_pairSent = true;
        Info("nailsC: the host's nailed pair stands, A eid %u and B eid %u; told the client", g_eidA, g_eidB);
        To(HS::WaitSeen);
        return Res::Working;
    }
    case HS::WaitSeen: {
        const int w = Await(kPairSeen, "the client's read of the pair", kPeerBoundMs);
        if (w == 0) return Res::Working;
        if (w < 0 || g_text.rfind("both", 0) != 0) {
            Abort(w < 0 ? "the client's read of the pair never came" : "the client did not find both mirrors");
            return Res::Working;
        }
        ue_wrap::FVector la{};
        if (!LocOf(g_a.Get(), la) || !player) {
            Abort("box A or the host's pawn is gone before the walk");
            return Res::Working;
        }
        g_aRest = la;
        // The standpoint is on A's side away from B (B stands along +X from A), so the walk that follows pulls A from B.
        const ue_wrap::FVector stand{la.X - g_pair.halfX - kStandGapCm, la.Y, la.Z};
        g_walk = DR::StartBackgroundWalk(stand, kStandReachCm, kWalkDeadlineS, /*carry=*/false, g_a.Get());
        Event("act m12: the host walks to (%.0f,%.0f,%.0f), beside box A at %s", static_cast<double>(stand.X),
              static_cast<double>(stand.Y), static_cast<double>(stand.Z), Loc(g_a.Get()).c_str());
        To(HS::Walk);
        return Res::Working;
    }
    case HS::Walk: {
        const int st = g_walk ? g_walk->state.load() : 2;
        if (st == 0) {
            if (Expired()) Abort("the director's walk to box A never ended");
            return Res::Working;
        }
        g_walk.reset();
        if (st != 1 || !player || !g_a.Get()) {
            Abort("the director could not reach box A");
            return Res::Working;
        }
        g_grab = std::make_unique<DR::AimedGrab>(player, g_a.Get());
        To(HS::Grab);
        return Res::Working;
    }
    case HS::Grab:
        if (!player || !g_a.Get()) {
            Abort("the player or box A died before the grab");
            return Res::Working;
        }
        switch (g_grab->Tick()) {
        case DR::GrabState::Working:
            if (Expired()) Abort("the grab never took");
            return Res::Working;
        case DR::GrabState::Failed: {
            char why[200];
            std::snprintf(why, sizeof(why), "the grab did not take: %s (noAim=%d, chain pre/use/post %d/%d/%d)",
                          g_grab->Why(), g_grab->NoAim() ? 1 : 0, g_grab->ChainPre() ? 1 : 0, g_grab->ChainUse() ? 1 : 0,
                          g_grab->ChainPost() ? 1 : 0);
            Abort(why);
            return Res::Working;
        }
        case DR::GrabState::Grabbed:
            Event("act m12: box A is in the hand after %d aim pose(s)", g_grab->AimPoses());
            g_grab.reset();
            g_t0 = g_lastLine = PumpTick();
            HostLine("grab", 0);
            To(HS::Lift);
            return Res::Working;
        }
        return Res::Working;
    case HS::Lift: {
        if (!player || !g_a.Get()) {
            Abort("the player or box A died in the hand");
            return Res::Working;
        }
        RaiseView(player);
        CarryLine("lift");
        ue_wrap::FVector la{};
        const bool off = LocOf(g_a.Get(), la) && DG::Dist(la, g_aRest) >= kHeldOffCm;
        const bool late = PumpTick() - g_t0 >= static_cast<uint32_t>(kLiftBoundTicks);
        if (!off && !late) return Res::Working;
        if (!off) Event("act m12: box A stands %.1f cm from where it rested after %d ticks of the raised view: carried as it is",
                        static_cast<double>(DG::Dist(la, g_aRest)), kLiftBoundTicks);
        ue_wrap::FVector p{};
        if (!LocOf(player, p)) {
            Abort("the host's pawn is unreadable");
            return Res::Working;
        }
        const ue_wrap::FVector goal{p.X - kCarryCm, p.Y, p.Z};   // along the pair's line, away from B
        g_walk = DR::StartBackgroundWalk(goal, kCarryReachCm, kWalkDeadlineS, /*carry=*/true);
        Event("act m12: the host carries box A %.0f cm to (%.0f,%.0f,%.0f)", static_cast<double>(kCarryCm),
              static_cast<double>(goal.X), static_cast<double>(goal.Y), static_cast<double>(goal.Z));
        To(HS::Carry);
        return Res::Working;
    }
    case HS::Carry: {
        const int st = g_walk ? g_walk->state.load() : 2;
        if (st == 0) {
            CarryLine("carry");
            if (Expired()) Abort("the carry walk never ended");
            return Res::Working;
        }
        g_walk.reset();
        if (st != 1) {
            Abort("the carry walk did not arrive");
            return Res::Working;
        }
        if (!player || !DR::CallOnPlayer(player, L"dropGrabObject")) {
            Abort("dropGrabObject did not run");
            return Res::Working;
        }
        BeginTail();
        HostLine("letgo", 0);
        To(HS::Tail);
        return Res::Working;
    }
    case HS::Tail: {
        const uint32_t dt = PumpTick() - g_t0;
        if (g_nextMark < 2 && dt >= kTailTicks[g_nextMark]) {
            HostLine("after-letgo", dt);
            ++g_nextMark;
        }
        if (g_nextMark < 2) return Res::Working;
        MarkCarried();
        To(HS::WaitClient);
        return Res::Working;
    }
    case HS::WaitClient: {
        const int w = Await(kClientDone, "the client's samples", kPeerBoundMs);
        if (w == 0) return Res::Working;
        g_host = HS::End;
        return Res::Done;
    }
    default:
        return Res::Done;
    }
}

// ---- the client ----

// One client sample line: both mirrors' places and how far B stands from A.
void ClientLine(const char* when, uint32_t dt) {
    void* a = g_mA.Get();
    void* b = g_mB.Get();
    ue_wrap::FVector la{}, lb{};
    char gap[40] = "unread";
    if (LocOf(a, la) && LocOf(b, lb))
        std::snprintf(gap, sizeof(gap), "%.1f cm", static_cast<double>(DG::Dist(la, lb)));
    Event("sample m12c %s +%u: mirror A at %s | mirror B at %s | B to A %s", when, dt, Loc(a).c_str(), Loc(b).c_str(), gap);
}

Res ClientEnd() {
    PS::Mark(kClientDone, "done");
    g_client = CS::End;
    return Res::Done;
}

// How far each mirror stands from the host's final place of the box, once the host said it.
void FinalLine(uint32_t dt) {
    ue_wrap::FVector la{}, lb{};
    char buf[160] = "unread";
    if (LocOf(g_mA.Get(), la) && LocOf(g_mB.Get(), lb))
        std::snprintf(buf, sizeof(buf), "mirror A %.1f cm and mirror B %.1f cm from the host's finals",
                      static_cast<double>(DG::Dist(la, g_hostA)), static_cast<double>(DG::Dist(lb, g_hostB)));
    Event("sample m12c final +%u: %s", dt, buf);
}

Res ClientStep() {
    switch (g_client) {
    case CS::WaitPair: {
        const int w = Await(kPairSig, "the host's nailed pair", kFirstBoundMs);
        if (w == 0) return Res::Working;
        std::istringstream words(g_text);
        std::string keyA, keyB;
        uint32_t eidA = 0, eidB = 0;
        words >> keyA >> keyB >> eidA >> eidB;
        if (w < 0 || words.fail()) {
            if (w > 0) Unmeasured("m12c", "the host made no pair (%s)", g_text.c_str());
            return ClientEnd();
        }
        g_wKeyA = Widen(keyA);
        g_wKeyB = Widen(keyB);
        g_hostEidA = eidA;
        g_hostEidB = eidB;
        g_waitStartMs = coop::net::NowMs();
        g_client = CS::WaitMirrors;
        return Res::Working;
    }
    case CS::WaitMirrors: {
        const uint64_t now = coop::net::NowMs();
        if (!Due(now)) return Res::Working;
        void* a = PK::Find(g_wKeyA);
        void* b = PK::Find(g_wKeyB);
        if (!a || !b) {
            if (now - g_waitStartMs < kMirrorBoundMs) return Res::Working;
            Unmeasured("m12c", "a box was never on the client (A %s, B %s)", a ? "yes" : "no", b ? "yes" : "no");
            PS::Mark(kPairSeen, "unresolved");
            return ClientEnd();
        }
        g_mA.Set(a);
        g_mB.Set(b);
        Info("nailsC: mirror A '%s' is eid %u (host %u), mirror B '%s' is eid %u (host %u)", Narrow(g_wKeyA).c_str(),
             static_cast<unsigned>(coop::remote_prop::ResolveMirrorEidByActor(a)), g_hostEidA, Narrow(g_wKeyB).c_str(),
             static_cast<unsigned>(coop::remote_prop::ResolveMirrorEidByActor(b)), g_hostEidB);
        PS::Mark(kPairSeen, "both");
        g_t0 = g_lastLine = PumpTick();
        ClientLine("seen", 0);
        g_carried = false;
        g_waitStartMs = coop::net::NowMs();
        g_client = CS::Sample;
        return Res::Working;
    }
    case CS::Sample: {
        const uint32_t dt = PumpTick() - g_t0;
        if (PumpTick() - g_lastLine >= kSampleEvery) {
            g_lastLine = PumpTick();
            ClientLine(g_carried ? "tail" : "wait", dt);
        }
        if (!g_carried) {
            const uint64_t now = coop::net::NowMs();
            if (Due(now) && PS::Peek(kCarriedSig, g_text)) {
                float v[6] = {};
                std::istringstream nums(g_text);
                nums >> v[0] >> v[1] >> v[2] >> v[3] >> v[4] >> v[5];
                if (nums.fail()) {
                    if (g_text != "none") Unmeasured("m12c", "the host's final places did not parse: %s", g_text.c_str());
                    return ClientEnd();
                }
                g_hostA = {v[0], v[1], v[2]};
                g_hostB = {v[3], v[4], v[5]};
                g_carried = true;
                g_carriedTick = PumpTick();
                return Res::Working;
            }
            if (now - g_waitStartMs >= kFirstBoundMs) {
                Unmeasured("m12c", "the host's carry never ended");
                return ClientEnd();
            }
            return Res::Working;
        }
        if (PumpTick() - g_carriedTick < kTailTicks[1]) return Res::Working;
        FinalLine(PumpTick() - g_carriedTick);
        return ClientEnd();
    }
    default:
        return Res::Done;
    }
}

}  // namespace

Res TickNailsCHost() { return HostStep(); }

Res TickNailsCClient() { return ClientStep(); }

void ResetNailsC() {
    g_host = HS::Setup;
    g_client = CS::WaitPair;
    g_setupTick = g_t0 = g_lastLine = g_nextMark = 0;
    g_nextPollMs = g_waitStartMs = g_stepMs = 0;
    g_text.clear();
    g_boxCls = g_nailCls = nullptr;
    g_pair = Pair{};
    g_a.Reset();
    g_b.Reset();
    g_nail.Reset();
    g_eidA = g_eidB = 0;
    g_spot = g_aRest = {};
    DG::Restart(g_restA);
    DG::Restart(g_restB);
    g_driveFree = 0;
    g_pairSent = g_carriedSent = false;
    if (g_walk) DR::CancelBackgroundWalk(*g_walk);
    g_walk.reset();
    g_grab.reset();
    g_mA.Reset();
    g_mB.Reset();
    g_hostA = g_hostB = {};
    g_carried = false;
    g_carriedTick = 0;
    g_wKeyA.clear();
    g_wKeyB.clear();
    g_hostEidA = g_hostEidB = 0;
}

}  // namespace coop::dev::build_state_probe::detail

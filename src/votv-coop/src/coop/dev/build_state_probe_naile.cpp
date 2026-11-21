// coop/dev/build_state_probe_naile.cpp -- the building-state probe's fifth nail round: what a nail's joint does when it is
// broken, and what a nail put in straight down into the ground holds. Four acts, each logging `<act> <what> +<ticks>` lines:
//   m15c -- a nailed pair the client holds as mirrors; the client builds the nail's copy from the host's record, waits for the
//           copy's own aea, breaks its constraint, pushes mirror A and says whether mirror B follows.
//   m15  -- a fresh pair nailed the projectile way, then the constraint component's BreakConstraint, a push of A (does B follow),
//           A's physics switched off and on, and a second push.
//   m16  -- a fresh pair; the nail's constraint-broken body run by reflection; its attach parent and relative pose before and after.
//   m17  -- one box on the ground, a nail straight down through it into the ground; the nail's record, then a sideways push of the box.
// The pairs fall from the air above their lanes and are nailed once they rest; the m17 box falls onto a lane whose first
// downward hit is the Landscape. Measures and judges nothing. See coop/dev/build_state_probe.h.

#include "build_state_probe_detail.h"

#include "coop/dev/drill_ground.h"
#include "coop/items/save_record_wire.h"
#include "coop/net/net_clock.h"
#include "coop/player/players_registry.h"
#include "coop/props/constraint_ties.h"
#include "coop/props/prop_drive_host.h"
#include "coop/props/prop_key_index.h"

#include "harness/autotest/peer_signal.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

namespace coop::dev::build_state_probe::detail {
namespace {

namespace PS = harness::autotest::peer_signal;
namespace PK = coop::prop_key_index;
namespace PD = coop::prop_drive_host;
namespace DG = coop::dev::drill_ground;
namespace E  = ue_wrap::engine;
namespace SR = ue_wrap::save_record;
namespace R  = ue_wrap::reflection;

constexpr const wchar_t* kNailPath = L"/Game/objects/nail.nail_C";
constexpr const wchar_t* kBoxPath = L"/Game/objects/prop_box.prop_box_C";
constexpr const wchar_t* kBrokenBody =
    L"BndEvt__PhysicsConstraint_K2Node_ComponentBoundEvent_0_ConstraintBrokenSignature__DelegateSignature";

constexpr const char* kPairSig = "ne_pair";             // host to client: "<A key> <B key>", or "none"
constexpr const char* kPairReady = "ne_pair_ready";     // client to host: "both", or "unresolved"
constexpr const char* kNailSig = "ne_nail";             // host to client: "<record file> <nail key> <A key> <B key>", or "none"
constexpr const char* kCopyDone = "ne_copy_done";       // client to host: the copy's samples are taken
constexpr const char* kRecordFile = "ne_nail_record.bin";

constexpr uint64_t kFirstBoundMs = 900000;   // the client: the host reaches this round within this
constexpr uint64_t kPeerBoundMs = 300000;    // either peer: the other's next word comes within this
constexpr uint64_t kMirrorBoundMs = 90000;   // the client: both props are mirrors within this of the host's word
constexpr uint64_t kStepBoundMs = 360000;    // the host: a step that waits on the game ends within this
constexpr uint32_t kSetupBoundTicks = 3000;
constexpr uint32_t kAeaBoundTicks = 600;     // the client: the copy's aea runs within this of its birth
constexpr uint32_t kWindowTicks = 60;        // an act's window: a line at +1 and at this many ticks
constexpr int      kRestTicks = 60;          // the pair still this many ticks before it is nailed
constexpr int      kDriveEndTicks = 180;     // and this many after, with no drive open: the nail's own settling is over
constexpr int      kPairLanes[] = {-2, -3, -4};   // m15c, m15, m16: lanes to the side the earlier rounds' lanes do not use
constexpr int      kGroundLane0 = -5;        // m17 tries this lane and the ones beyond it, to the same side
constexpr int      kGroundLanes = 8;
constexpr float    kReachDownCm = 2500.f;    // the trace for the Landscape under a lane
constexpr float    kDropCm = 60.f;           // the box starts this far above the Landscape point
constexpr float    kPushCmPerS = 400.f;      // a velocity change along +Y
constexpr float    kTipGapCm = 1.f;
constexpr float    kDownTailCm = 30.f;       // the straight-down nail reaches this far past the box's foot

enum class Act : uint8_t { C15, M15, M16, M17, Over };
enum class HS : uint8_t {
    Setup, Spot, Spawn, WaitReady, Rest, Nail, Drain, WaitCopy, M15Push, M15Toggle, M16Body, M17Push, Win, End
};
enum class CS : uint8_t { WaitPair, WaitMirrors, WaitNail, WaitAea, Window, Finished };
enum Miss : uint32_t { kMissParent = 1, kMissRel = 2 };

struct Refs {
    ue_wrap::FVector a{}, b{}, n{};
};
struct Win {
    uint32_t t0 = 0;
    bool     sampled = false;
    Refs     ref;
};

Act      g_act = Act::C15;
HS       g_host = HS::Setup;
HS       g_next = HS::End;
CS       g_client = CS::WaitPair;
uint32_t g_setupTick = 0;
uint32_t g_missed = 0;
uint64_t g_stepMs = 0;
PeerWait g_wait;

// The host's acts.
void*    g_boxCls = nullptr;
void*    g_nailCls = nullptr;
Pair     g_pair;
ue_wrap::CachedObjRef g_a, g_b, g_nail;
ue_wrap::FVector g_spot{}, g_nailSpawn{};
int      g_laneTry = 0;
DG::Settle g_restA, g_restB;
int      g_driveFree = 0;
bool     g_pairSent = false, g_nailSent = false;
Win      g_hw;
const char* g_what = "";

// The client's acts.
ue_wrap::CachedObjRef g_mA, g_mB, g_copy;
std::wstring g_keyA, g_keyB;
SR::SaveRecord g_rec;
uint32_t g_aeaBase = 0, g_copyTick = 0;
Win      g_cw;

const char* Name() {
    return g_act == Act::C15 ? "m15c-host" : g_act == Act::M15 ? "m15" : g_act == Act::M16 ? "m16" : "m17";
}

void Missed(uint32_t bit, const char* act, const char* what) {
    if (g_missed & bit) return;
    g_missed |= bit;
    Unmeasured(act, "%s could not be read", what);
}

bool Impulse(void* actor) {
    void* root = E::RootComponentOf(actor);
    void* fn = FnOf(root, L"AddImpulse");
    ue_wrap::ParamFrame f(fn);
    return fn && f.valid() && f.Set<ue_wrap::FVector>(L"Impulse", ue_wrap::FVector{0.f, kPushCmPerS, 0.f}) &&
           f.Set<bool>(L"bVelChange", true) && ue_wrap::Call(root, f);
}

// The constraint component's own BreakConstraint, called directly.
bool BreakConstraintOf(void* nail) {
    void* c = ReadObjectField(nail, L"PhysicsConstraint");
    void* fn = FnOf(c, L"BreakConstraint");
    ue_wrap::ParamFrame f(fn);
    return fn && f.valid() && ue_wrap::Call(c, f);
}

std::string ParentText(void* nail, void* a, void* b, const char* act) {
    void* parent = nullptr;
    if (!nail || !R::IsLive(nail)) return "gone";
    if (!E::GetAttachParentActor(nail, parent)) {
        Missed(kMissParent, act, "the nail's attach parent");
        return "unread";
    }
    if (!parent) return "none";
    return std::string(parent == a ? "A" : parent == b ? "B" : "other") + "(" + ClassOrNull(parent) + " key " +
           Narrow(ue_wrap::prop::GetInteractableKeyString(parent)) + ")";
}

// The nail's root pose relative to what it is attached to (its own pose when it is attached to nothing).
std::string RelText(void* nail, const char* act) {
    if (!nail || !R::IsLive(nail)) return "gone";
    void* root = E::RootComponentOf(nail);
    const int32_t offL = root ? R::FindPropertyOffset(R::ClassOf(root), L"RelativeLocation") : -1;
    const int32_t offR = root ? R::FindPropertyOffset(R::ClassOf(root), L"RelativeRotation") : -1;
    if (offL < 0 || offR < 0) {
        Missed(kMissRel, act, "the nail root's relative pose");
        return "unread";
    }
    float l[3] = {}, r[3] = {};
    std::memcpy(l, static_cast<const uint8_t*>(root) + offL, sizeof(l));
    std::memcpy(r, static_cast<const uint8_t*>(root) + offR, sizeof(r));
    char buf[120];
    std::snprintf(buf, sizeof(buf), "loc=(%.1f,%.1f,%.1f) rot=(%.2f,%.2f,%.2f)", static_cast<double>(l[0]),
                  static_cast<double>(l[1]), static_cast<double>(l[2]), static_cast<double>(r[0]), static_cast<double>(r[1]),
                  static_cast<double>(r[2]));
    return buf;
}

// The tie index's partners of `actor`, by label.
std::string TiesText(void* actor) {
    if (!actor) return "none";
    void* tied[8];
    const size_t n = coop::constraint_ties::TiesOf(actor, tied, 8);
    std::string out = "[";
    for (size_t i = 0; i < n; ++i) out += (i ? "," : "") + LabelOf(tied[i]);
    return out + "]";
}

void NailLine(const char* act, const char* what, uint32_t dt, void* nail, void* a, void* b) {
    Event("%s %s +%u nail: %s | attachParent=%s rel=%s | ties A=%s B=%s", act, what, dt, NailState(nail).c_str(),
          ParentText(nail, a, b, act).c_str(), RelText(nail, act).c_str(), TiesText(a).c_str(), TiesText(b).c_str());
}

std::string Moved(void* actor, const ue_wrap::FVector& ref) {
    ue_wrap::FVector v{};
    if (!actor) return "none";
    if (!LocOf(actor, v)) return "gone";
    char buf[24];
    std::snprintf(buf, sizeof(buf), " moved %.1f cm", static_cast<double>(DG::Dist(v, ref)));
    return Loc(actor) + buf;
}

void PoseLine(const char* act, const char* what, uint32_t dt, void* nail, void* a, void* b, const Refs& r) {
    Event("%s %s +%u poses: A %s | B %s | nail %s", act, what, dt, Moved(a, r.a).c_str(), Moved(b, r.b).c_str(),
          Moved(nail, r.n).c_str());
}

void StartWin(Win& w, void* nail, void* a, void* b) {
    w.t0 = PumpTick();
    w.sampled = false;
    LocOf(a, w.ref.a);
    LocOf(b, w.ref.b);
    LocOf(nail, w.ref.n);
}

// A line pair at +1 and at kWindowTicks; true once the last is out.
bool WinStep(Win& w, const char* act, const char* what, void* nail, void* a, void* b) {
    const uint32_t dt = PumpTick() - w.t0;
    if (!w.sampled && dt >= 1) {
        w.sampled = true;
        NailLine(act, what, dt, nail, a, b);
        PoseLine(act, what, dt, nail, a, b, w.ref);
    }
    if (dt < kWindowTicks) return false;
    NailLine(act, what, dt, nail, a, b);
    PoseLine(act, what, dt, nail, a, b, w.ref);
    return true;
}

// ---- the host ----

void To(HS s) {
    g_host = s;
    g_stepMs = coop::net::NowMs();
}

bool Expired(uint64_t boundMs = kStepBoundMs) { return coop::net::NowMs() - g_stepMs >= boundMs; }

void Next() {
    g_act = static_cast<Act>(static_cast<uint8_t>(g_act) + 1);
    g_pair = Pair{};
    g_a.Reset();
    g_b.Reset();
    g_nail.Reset();
    DG::Restart(g_restA);
    DG::Restart(g_restB);
    g_driveFree = 0;
    To(g_act == Act::Over ? HS::End : HS::Spot);
}

// The act ends here, said; the client is told so it does not wait for words that will not come.
void Skip(const char* why) {
    Unmeasured(Name(), "%s", why);
    if (g_act == Act::C15) {
        if (!g_pairSent) {
            PS::Mark(kPairSig, "none");
            g_pairSent = true;
        }
        if (!g_nailSent) {
            PS::Mark(kNailSig, "none");
            g_nailSent = true;
        }
    }
    Next();
}

void StartHostWin(const char* what, HS next) {
    g_what = what;
    g_next = next;
    StartWin(g_hw, g_nail.Get(), g_a.Get(), g_b.Get());
    To(HS::Win);
}

// The nail's record, written for the client to read, and the word that says where it is.
bool SendNail(void* nail) {
    void* getFn = FnOf(nail, L"getData");
    SR::SaveRecord rec;
    if (!getFn || !SR::CaptureRecordVia(nail, getFn, rec)) {
        Skip("the nail's record could not be read");
        return false;
    }
    std::vector<uint8_t> bytes;
    coop::save_record_wire::SerSave(bytes, rec);
    const std::string path = PS::Dir() + "\\" + kRecordFile;
    {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        if (!out) {
            Skip("the record file could not be written");
            return false;
        }
    }
    if (!WireableKey(rec.key)) {
        Skip("the nail's key cannot ride a signal");
        return false;
    }
    PS::Mark(kNailSig, std::string(kRecordFile) + " " + Narrow(rec.key) + " " +
                           Narrow(ue_wrap::prop::GetInteractableKeyString(g_pair.a)) + " " +
                           Narrow(ue_wrap::prop::GetInteractableKeyString(g_pair.b)));
    g_nailSent = true;
    SayRecord("m15c as the host captured it", rec);
    return true;
}

// The nail straight down through the box into the ground, by the projectile verb.
bool NailDown() {
    void* box = g_pair.a;
    ue_wrap::FVector c{}, ext{};
    if (!E::GetActorBounds(box, true, c, ext) || !(ext.Z > 1.f)) {
        Skip("the box's bounds could not be read");
        return false;
    }
    g_nailSpawn = {c.X, c.Y, c.Z + ext.Z + kTipGapCm};
    void* nail = SpawnNail(g_nailCls, "EN4", g_nailSpawn, kTipGapCm + 2.f * ext.Z + kDownTailCm, ue_wrap::FRotator{-90.f, 0.f, 0.f});
    if (!nail) {
        Skip("the nail did not spawn");
        return false;
    }
    g_nail.Set(nail);
    Event("m17 spawned: %s, box centre %s half extent z=%.1f", TransformOf(nail).c_str(), Loc(box).c_str(),
          static_cast<double>(ext.Z));
    SaySegment(nail);
    bool fail = false;
    if (!CallVerb(nail, L"nailNail", fail)) {
        Skip("nailNail did not run");
        return false;
    }
    Event("m17 POST nailNail fail=%d: %s | attachParent=%s rel=%s", fail ? 1 : 0, NailState(nail).c_str(),
          ParentText(nail, box, nullptr, "m17").c_str(), RelText(nail, "m17").c_str());
    void* getFn = FnOf(nail, L"getData");
    SR::SaveRecord rec;
    if (!getFn || !SR::CaptureRecordVia(nail, getFn, rec)) Unmeasured("m17", "the nail's record could not be read");
    else SayRecord("m17 nail", rec);
    return true;
}

Res HostStep() {
    void* player = coop::players::Registry::Get().Local();
    switch (g_host) {
    case HS::Setup: {
        if (g_setupTick == 0) g_setupTick = PumpTick();
        ue_wrap::FVector at{}, forward{};
        if (!Anchor(at, forward) || !player || !R::IsLive(player)) {
            if (PumpTick() - g_setupTick < kSetupBoundTicks) return Res::Working;
            Unmeasured("nailsE", "the client's puppet or the host's pawn was never there");
            PS::Mark(kPairSig, "none");
            PS::Mark(kNailSig, "none");
            To(HS::End);
            return Res::Working;
        }
        g_nailCls = ue_wrap::asset_load::LoadObjectByPath(kNailPath);
        g_boxCls = ue_wrap::asset_load::LoadObjectByPath(kBoxPath);
        if (!g_nailCls || !g_boxCls) {
            Unmeasured("nailsE", "a class did not load (nail=%d box=%d)", g_nailCls ? 1 : 0, g_boxCls ? 1 : 0);
            PS::Mark(kPairSig, "none");
            PS::Mark(kNailSig, "none");
            To(HS::End);
            return Res::Working;
        }
        To(HS::Spot);
        return Res::Working;
    }
    case HS::Spot: {
        ue_wrap::FVector at{}, forward{};
        if (!Anchor(at, forward) || !player || !R::IsLive(player)) {
            Skip("the client's puppet or the host's pawn is gone");
            return Res::Working;
        }
        if (g_act != Act::M17) {   // a pair falls from the air above its lane, as NailsB's does
            g_spot = Spot(at, forward, kPairLanes[static_cast<int>(g_act)]);
            To(HS::Spawn);
            return Res::Working;
        }
        // The box over a lane whose first hit straight down is the Landscape: one lane tried a tick.
        if (g_laneTry >= kGroundLanes) {
            Skip("no lane near the client's puppet has the Landscape as its first hit straight down");
            return Res::Working;
        }
        const ue_wrap::FVector air = Spot(at, forward, kGroundLane0 - g_laneTry++);
        ue_wrap::trace::Hit h;
        if (!ue_wrap::trace::LineHitStatDyn(player, air, {air.X, air.Y, air.Z - kReachDownCm}, &h) || !h.blocked) return Res::Working;
        const std::string cls = h.actor ? ClassOrNull(h.actor) : std::string("null");
        Event("m17 ground check lane %d: first hit %s at z=%.1f", kGroundLane0 - (g_laneTry - 1), cls.c_str(),
              static_cast<double>(h.point.Z));
        if (cls.find("Landscape") == std::string::npos) return Res::Working;
        g_spot = {air.X, air.Y, h.point.Z + kDropCm};
        To(HS::Spawn);
        return Res::Working;
    }
    case HS::Spawn: {
        static const char* const kTags[] = {"E1", "E2", "E3", "E4"};
        const ue_wrap::FVector at = g_spot;
        const char* tag = kTags[static_cast<int>(g_act)];
        if (g_act == Act::M17) {
            g_pair.a = E::SpawnActor(g_boxCls, at);
            if (g_pair.a) Label(g_pair.a, "E4A");
        } else if (!MakePair(g_boxCls, at, tag, g_pair)) {
            g_pair.a = nullptr;
        }
        if (!g_pair.a || (g_act != Act::M17 && !g_pair.b)) {
            Skip("the box or the pair did not stand");
            return Res::Working;
        }
        g_a.Set(g_pair.a);
        if (g_act != Act::M17) g_b.Set(g_pair.b);
        DG::Restart(g_restA);
        DG::Restart(g_restB);
        if (g_act != Act::C15) {
            To(HS::Rest);
            return Res::Working;
        }
        const std::wstring ka = ue_wrap::prop::GetInteractableKeyString(g_pair.a);
        const std::wstring kb = ue_wrap::prop::GetInteractableKeyString(g_pair.b);
        if (!WireableKey(ka) || !WireableKey(kb)) {
            Skip("a box has no key a signal can carry");
            return Res::Working;
        }
        PS::Mark(kPairSig, Narrow(ka) + " " + Narrow(kb));
        g_pairSent = true;
        To(HS::WaitReady);
        return Res::Working;
    }
    case HS::WaitReady: {
        const int w = AwaitPeer(g_wait, "m15c", kPairReady, "the client's mirrors", kPeerBoundMs);
        if (w == 0) return Res::Working;
        if (w < 0 || g_wait.text.rfind("both", 0) != 0) {
            Skip(w < 0 ? "the client's read of the pair never came" : "the client did not find both mirrors");
            return Res::Working;
        }
        To(HS::Rest);
        return Res::Working;
    }
    case HS::Rest: {   // the boxes are bound on the prop lane, no drive open on either, still
        const bool two = g_act != Act::M17;
        ue_wrap::FVector la{}, lb{};
        if (!LocOf(g_a.Get(), la) || (two && !LocOf(g_b.Get(), lb))) {
            Skip("a box died before it rested");
            return Res::Working;
        }
        const uint32_t eidA = EidOf(g_pair.a), eidB = two ? EidOf(g_pair.b) : 1u;
        const bool sa = DG::Stable(g_restA, la, DG::Quiet(g_pair.a), kRestTicks);
        const bool sb = !two || DG::Stable(g_restB, lb, DG::Quiet(g_pair.b), kRestTicks);
        const bool closed = eidA && eidB && !PD::ContextOf(g_pair.a, eidA).open && (!two || !PD::ContextOf(g_pair.b, eidB).open);
        if (!(sa && sb && closed)) {
            if (Expired()) Skip("the boxes' element ids, rest and the end of their spawn fall's drives never came");
            return Res::Working;
        }
        To(HS::Nail);
        return Res::Working;
    }
    case HS::Nail: {
        if (g_act == Act::M17) {
            if (!NailDown()) return Res::Working;
        } else {
            static const char* const kLabels[] = {"EN1", "EN2", "EN3"};
            void* nail = nullptr;
            if (!NailThePair(Name(), kLabels[static_cast<int>(g_act)], g_nailCls, g_pair, nail)) {
                Skip("the nail did not stand");
                return Res::Working;
            }
            g_nail.Set(nail);
            NailLine(Name(), "after-nail", 0, nail, g_pair.a, g_pair.b);
        }
        DG::Restart(g_restA);
        DG::Restart(g_restB);
        g_driveFree = 0;
        To(HS::Drain);
        return Res::Working;
    }
    case HS::Drain: {   // the birth coasts ended: no drive open on either box for kDriveEndTicks in a row, both still
        const bool two = g_act != Act::M17;
        ue_wrap::FVector la{}, lb{};
        if (!LocOf(g_a.Get(), la) || (two && !LocOf(g_b.Get(), lb))) {
            Skip("a box died after the nail");
            return Res::Working;
        }
        const bool sa = DG::Stable(g_restA, la, DG::Quiet(g_pair.a), kDriveEndTicks);
        const bool sb = !two || DG::Stable(g_restB, lb, DG::Quiet(g_pair.b), kDriveEndTicks);
        const bool closed = !PD::ContextOf(g_pair.a, EidOf(g_pair.a)).open && (!two || !PD::ContextOf(g_pair.b, EidOf(g_pair.b)).open);
        g_driveFree = closed ? g_driveFree + 1 : 0;
        if (!(sa && sb && g_driveFree >= kDriveEndTicks)) {
            if (Expired()) Skip("the drives on the nailed boxes never closed");
            return Res::Working;
        }
        void* nail = g_nail.Get();
        NailLine(Name(), "settled", 0, nail, g_a.Get(), g_b.Get());
        if (g_act == Act::C15) {
            if (SendNail(nail)) To(HS::WaitCopy);
        } else if (g_act == Act::M15) {
            if (!BreakConstraintOf(nail)) {
                Skip("BreakConstraint did not run on the nail's constraint");
                return Res::Working;
            }
            NailLine("m15", "after-break", 0, nail, g_a.Get(), g_b.Get());
            StartHostWin("break", HS::M15Push);
        } else if (g_act == Act::M16) {
            To(HS::M16Body);
        } else {
            To(HS::M17Push);
        }
        return Res::Working;
    }
    case HS::WaitCopy: {
        const int w = AwaitPeer(g_wait, "m15c", kCopyDone, "the client's copy samples", kPeerBoundMs);
        if (w == 0) return Res::Working;
        Next();
        return Res::Working;
    }
    case HS::M15Push: {
        if (!Impulse(g_a.Get())) {
            Skip("AddImpulse did not run on box A's root");
            return Res::Working;
        }
        Event("m15 impulse: AddImpulse(0,%.0f,0) velocity change on A's root", static_cast<double>(kPushCmPerS));
        StartHostWin("impulse1", HS::M15Toggle);
        return Res::Working;
    }
    case HS::M15Toggle: {
        const bool off = E::SetActorSimulatePhysics(g_a.Get(), false);
        const bool on = E::SetActorSimulatePhysics(g_a.Get(), true);
        Event("m15 toggle: SetSimulatePhysics(false) ran=%d, (true) ran=%d", off ? 1 : 0, on ? 1 : 0);
        if (!off || !on) Unmeasured("m15", "SetSimulatePhysics did not run on box A's root");
        NailLine("m15", "after-toggle", 0, g_nail.Get(), g_a.Get(), g_b.Get());
        if (!Impulse(g_a.Get())) {
            Skip("the second AddImpulse did not run on box A's root");
            return Res::Working;
        }
        Event("m15 impulse: a second AddImpulse(0,%.0f,0) after the toggle", static_cast<double>(kPushCmPerS));
        StartHostWin("impulse2", HS::End);
        return Res::Working;
    }
    case HS::M16Body: {
        void* nail = g_nail.Get();
        void* fn = FnOf(nail, kBrokenBody);
        ue_wrap::ParamFrame f(fn);
        NailLine("m16", "before-body", 0, nail, g_a.Get(), g_b.Get());
        if (!fn || !f.valid() || !f.Set<int32_t>(L"ConstraintIndex", 0) || !ue_wrap::Call(nail, f)) {
            Skip("the constraint-broken body did not run");
            return Res::Working;
        }
        NailLine("m16", "after-body", 0, nail, g_a.Get(), g_b.Get());
        StartHostWin("body", HS::End);
        return Res::Working;
    }
    case HS::M17Push: {
        NailLine("m17", "before-push", 0, g_nail.Get(), g_a.Get(), nullptr);
        if (!Impulse(g_a.Get())) {
            Skip("AddImpulse did not run on the box's root");
            return Res::Working;
        }
        Event("m17 impulse: AddImpulse(0,%.0f,0) velocity change on the box's root; the nail spawned at (%.1f,%.1f,%.1f)",
              static_cast<double>(kPushCmPerS), static_cast<double>(g_nailSpawn.X), static_cast<double>(g_nailSpawn.Y),
              static_cast<double>(g_nailSpawn.Z));
        StartHostWin("push", HS::End);
        return Res::Working;
    }
    case HS::Win:
        if (WinStep(g_hw, Name(), g_what, g_nail.Get(), g_a.Get(), g_b.Get())) {
            if (g_next == HS::End) Next();
            else To(g_next);
        }
        return Res::Working;
    default:
        return Res::Done;
    }
}

// ---- the client ----

void AbortC(const char* why) {
    Unmeasured("m15c", "%s", why);
    PS::Mark(kPairReady, "unresolved");
    PS::Mark(kCopyDone, "aborted");
    g_client = CS::Finished;
}

// The copy: a nail spawned at the record's transform, the record loaded into it, and the game's own key resolve run.
bool BuildCopy(const std::string& fileName) {
    std::ifstream in(PS::Dir() + "\\" + fileName, std::ios::binary);
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    size_t off = 0;
    if (bytes.empty() || !coop::save_record_wire::DeSave(bytes, off, g_rec)) {
        AbortC("the host's record file did not read");
        return false;
    }
    SayRecord("m15c as the client read it", g_rec);
    void* cls = ue_wrap::asset_load::LoadObjectByPath(kNailPath);
    if (!cls) {
        AbortC("nail_C did not load");
        return false;
    }
    const auto& x = g_rec.xform;   // quat(x,y,z,w), location, scale
    const ue_wrap::FVector loc{x[4], x[5], x[6]};
    const ue_wrap::FRotator rot = E::QuatToRotator(x[0], x[1], x[2], x[3]);
    const ue_wrap::FVector scale{x[7], x[8], x[9]};
    g_aeaBase = NailAeaFires();
    void* nail = E::BeginDeferredSpawn(cls, loc, rot, 1, &scale);
    if (!nail) {
        AbortC("the copy did not begin to spawn");
        return false;
    }
    Label(nail, "EC");
    if (!E::FinishDeferredSpawn(nail, loc, rot, &scale) || !R::IsLive(nail)) {
        AbortC("the copy did not finish spawning");
        return false;
    }
    g_copy.Set(nail);
    g_copyTick = PumpTick();
    Event("m15c copy spawned at %s: %s", TransformOf(nail).c_str(), NailState(nail).c_str());
    void* loadFn = FnOf(nail, L"loadData");
    if (!loadFn || !SR::ApplyRecordVia(nail, loadFn, g_rec, SR::ClassLoad::Immediate)) {
        AbortC("loadData did not run on the copy");
        return false;
    }
    void* keysFn = FnOf(nail, L"processKeys");
    ue_wrap::ParamFrame f(keysFn);
    if (!keysFn || !f.valid() || !ue_wrap::Call(nail, f)) {
        AbortC("processKeys did not run on the copy");
        return false;
    }
    Event("m15c processKeys returned: %s", NailState(nail).c_str());
    return true;
}

Res ClientStep() {
    switch (g_client) {
    case CS::WaitPair: {
        const int w = AwaitPeer(g_wait, "m15c", kPairSig, "the host's pair", kFirstBoundMs);
        if (w == 0) return Res::Working;
        std::istringstream words(g_wait.text);
        std::string keyA, keyB;
        words >> keyA >> keyB;
        if (w < 0 || keyB.empty()) {
            if (w > 0) Unmeasured("m15c", "the host made no pair (%s)", g_wait.text.c_str());
            g_client = CS::Finished;
            return Res::Working;
        }
        g_stepMs = coop::net::NowMs();
        g_keyA = Widen(keyA);
        g_keyB = Widen(keyB);
        g_client = CS::WaitMirrors;
        return Res::Working;
    }
    case CS::WaitMirrors: {
        if (!PollDue(g_wait, coop::net::NowMs())) return Res::Working;
        void* a = PK::Find(g_keyA);
        void* b = PK::Find(g_keyB);
        if (!a || !b) {
            if (coop::net::NowMs() - g_stepMs < kMirrorBoundMs) return Res::Working;
            AbortC("a box was never on the client");
            return Res::Working;
        }
        g_mA.Set(a);
        g_mB.Set(b);
        Label(a, "mA");
        Label(b, "mB");
        PS::Mark(kPairReady, "both");
        g_client = CS::WaitNail;
        return Res::Working;
    }
    case CS::WaitNail: {
        const int w = AwaitPeer(g_wait, "m15c", kNailSig, "the host's nail", kPeerBoundMs);
        if (w == 0) return Res::Working;
        std::istringstream words(g_wait.text);
        std::string file, nailKey, keyA, keyB;
        words >> file >> nailKey >> keyA >> keyB;
        if (w < 0 || keyB.empty()) {
            if (w > 0) Unmeasured("m15c", "the host made no nail (%s)", g_wait.text.c_str());
            PS::Mark(kCopyDone, "aborted");
            g_client = CS::Finished;
            return Res::Working;
        }
        if (BuildCopy(file)) g_client = CS::WaitAea;
        return Res::Working;
    }
    case CS::WaitAea: {   // the copy's own aea sets its attach parent; its bodies run after processKeys returns
        const bool ran = NailAeaFires() > g_aeaBase;
        if (!ran && PumpTick() - g_copyTick < kAeaBoundTicks) return Res::Working;
        if (!ran) Unmeasured("m15c", "the copy's aea never ran within %u ticks: broken where it stands", kAeaBoundTicks);
        void* nail = g_copy.Get();
        NailLine("m15c", ran ? "aea-ran" : "aea-missing", PumpTick() - g_copyTick, nail, g_mA.Get(), g_mB.Get());
        if (!BreakConstraintOf(nail)) {
            AbortC("BreakConstraint did not run on the copy's constraint");
            return Res::Working;
        }
        NailLine("m15c", "after-break", 0, nail, g_mA.Get(), g_mB.Get());
        StartWin(g_cw, nail, g_mA.Get(), g_mB.Get());
        if (!Impulse(g_mA.Get())) {
            AbortC("AddImpulse did not run on mirror A's root");
            return Res::Working;
        }
        Event("m15c impulse: AddImpulse(0,%.0f,0) velocity change on mirror A's root", static_cast<double>(kPushCmPerS));
        g_client = CS::Window;
        return Res::Working;
    }
    case CS::Window:
        if (!WinStep(g_cw, "m15c", "impulse", g_copy.Get(), g_mA.Get(), g_mB.Get())) return Res::Working;
        PS::Mark(kCopyDone, "done");
        g_client = CS::Finished;
        return Res::Working;
    default:
        return Res::Done;
    }
}

}  // namespace

Res TickNailsEHost() { return HostStep(); }

Res TickNailsEClient() { return ClientStep(); }

void ResetNailsE() {
    g_act = Act::C15;
    g_host = HS::Setup;
    g_next = HS::End;
    g_client = CS::WaitPair;
    g_setupTick = g_missed = 0;
    g_stepMs = 0;
    g_wait = PeerWait{};
    g_boxCls = g_nailCls = nullptr;
    g_pair = Pair{};
    g_a.Reset();
    g_b.Reset();
    g_nail.Reset();
    g_spot = g_nailSpawn = {};
    g_laneTry = 0;
    DG::Restart(g_restA);
    DG::Restart(g_restB);
    g_driveFree = 0;
    g_pairSent = g_nailSent = false;
    g_hw = Win{};
    g_what = "";
    g_mA.Reset();
    g_mB.Reset();
    g_copy.Reset();
    g_keyA.clear();
    g_keyB.clear();
    g_rec = SR::SaveRecord{};
    g_aeaBase = g_copyTick = 0;
    g_cw = Win{};
}

}  // namespace coop::dev::build_state_probe::detail

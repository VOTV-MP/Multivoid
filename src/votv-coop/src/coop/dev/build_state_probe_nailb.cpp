// coop/dev/build_state_probe_nailb.cpp -- the building-state probe's second nail round, over the folder handshake: the host
// nails a pair of props the client holds as mirrors, the client builds the nail's copy from the host's record, the host
// moves the pair and then destroys an end, and both say what each nail did; then the other ways a nail is born (a
// subclass, a nail with nothing behind it or nothing but the ground, the held way) and what an end's destroy does to
// them. Measures and judges nothing. See coop/dev/build_state_probe.h.

#include "build_state_probe_detail.h"

#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/items/save_record_wire.h"
#include "coop/net/net_clock.h"
#include "coop/props/prop_key_index.h"

#include "harness/autotest/peer_signal.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/world/keyed_objects.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

namespace coop::dev::build_state_probe::detail {
namespace {

namespace PS = harness::autotest::peer_signal;
namespace PK = coop::prop_key_index;
namespace E  = ue_wrap::engine;
namespace SR = ue_wrap::save_record;
namespace OI = ue_wrap::object_index;
namespace R  = ue_wrap::reflection;

constexpr const wchar_t* kNailPath = L"/Game/objects/nail.nail_C";
constexpr const wchar_t* kLongPath = L"/Game/objects/nail_long.nail_long_C";
constexpr const wchar_t* kBoxPath = L"/Game/objects/prop_box.prop_box_C";

constexpr const char* kPairSig = "nb_pair";             // host to client: "<A key> <B key>"
constexpr const char* kPairReady = "nb_pair_ready";     // client to host: both are its mirrors
constexpr const char* kNailSig = "nb_nail";             // host to client: "<record file> <nail key> <A key> <B key>"
constexpr const char* kCopyReady = "nb_copy_ready";     // client to host: its copy stands and has been read
constexpr const char* kMovedSig = "nb_moved";           // host to client: "<A x y z> <nail x y z>"
constexpr const char* kMovedSeen = "nb_moved_seen";     // client to host: it has read the move
constexpr const char* kEndGone = "nb_end_gone";         // host to client: the end is destroyed
constexpr const char* kClientDone = "nb_client_done";   // client to host: every sample is taken
constexpr const char* kRecordFile = "nb_nail_record.bin";

constexpr uint64_t kPollMs = 250;
constexpr uint64_t kFirstBoundMs = 900000;   // the client: the host reaches this round within this
constexpr uint64_t kPeerBoundMs = 300000;    // either peer: the other's next word comes within this
constexpr uint64_t kMirrorBoundMs = 90000;   // the client: both props are mirrors within this of the host's word
constexpr uint32_t kRestTicks = 900;         // the host: the pair comes to rest within this
constexpr uint32_t kSettleTicks = 60;
constexpr uint32_t kSetupBoundTicks = 3000;
constexpr float    kTipGapCm = 1.f;
constexpr float    kTailCm = 10.f;
constexpr float    kDamage = 100.f;
constexpr float    kPushCmPerS = 400.f;      // a velocity change along +Y: the pair slides about a metre
constexpr float    kMovedMinCm = 20.f;       // less than this and the push did not move it
constexpr float    kFallbackCm = 100.f;
constexpr float    kDownCm = 600.f;          // the nail straight down is this long
constexpr int      kPairLane = 5, kSubLane = 6, kBareLane = 7, kDownLane = 8, kHeldLane = 9;

enum class HS : uint8_t {
    Setup, PairSpawn, PairWaitReady, PairWaitRest, PairNail, PairWindow, WaitCopy, Push, MoveWait, MoveWaitB, WaitSeen,
    EndDestroy, EndWindow, Sub, SubWindow, Bare, BareWindow, Down, DownWindow, Held, HeldWindow, HeldDestroyWindow,
    WaitClient, End
};
enum class CS : uint8_t { WaitPair, WaitMirrors, WaitNail, CopyWait, WaitMoved, MovedWait, WaitEnd, EndWait, End };

HS       g_host = HS::Setup;
CS       g_client = CS::WaitPair;
uint32_t g_setupTick = 0;
uint32_t g_t0 = 0;
bool     g_sampled = false;
uint32_t g_f0[3] = {};
uint64_t g_nextPollMs = 0, g_waitStartMs = 0;
std::string g_text;

void*    g_nailCls = nullptr;
void*    g_longCls = nullptr;
void*    g_boxCls = nullptr;
void*    g_dropCls = nullptr;
ue_wrap::FVector g_at{}, g_forward{};

// The host's acts.
Pair     g_pair;
std::string g_keyA, g_keyB;
ue_wrap::CachedObjRef g_nail, g_a, g_b;
ue_wrap::FVector g_aBefore{};

// The client's acts.
std::wstring g_wKeyA, g_wKeyB;
SR::SaveRecord g_rec;
ue_wrap::CachedObjRef g_mA, g_mB, g_copy;
ue_wrap::FVector g_off6{}, g_hostA{}, g_hostNail{};
uint32_t g_next = 0, g_dropBase = 0;

bool Due(uint64_t now) {
    if (now < g_nextPollMs) return false;
    g_nextPollMs = now + kPollMs;
    return true;
}

// 1 when `signal` is there (its text in g_text), 0 while waiting, -1 when the wait gave up (said). A host's wait also
// gives up when the client ended its acts first.
int Await(const char* signal, const char* act, const char* what, uint64_t boundMs, bool hostSide) {
    const uint64_t now = coop::net::NowMs();
    if (g_waitStartMs == 0) g_waitStartMs = now;
    if (Due(now)) {
        if (PS::Peek(signal, g_text)) {
            g_waitStartMs = 0;
            return 1;
        }
        std::string ended;
        if (hostSide && PS::Peek(kClientDone, ended)) {
            g_waitStartMs = 0;
            Unmeasured(act, "%s: the client ended its acts first", what);
            return -1;
        }
    }
    if (now - g_waitStartMs >= boundMs) {
        g_waitStartMs = 0;
        Unmeasured(act, "%s never came", what);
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

float Dist(const ue_wrap::FVector& a, const ue_wrap::FVector& b) {
    return std::sqrt((a.X - b.X) * (a.X - b.X) + (a.Y - b.Y) * (a.Y - b.Y) + (a.Z - b.Z) * (a.Z - b.Z));
}

std::string ParentOf(void* actor) {
    void* parent = nullptr;
    if (!actor || !R::IsLive(actor) || !E::GetAttachParentActor(actor, parent)) return "unread";
    return parent ? ClassOrNull(parent) + "(" + LabelOf(parent) + ")" : std::string("none");
}

int SimOf(void* actor) { return actor && R::IsLive(actor) ? (E::IsActorRootSimulatingPhysics(actor) ? 1 : 0) : -1; }

std::string FiresSince() {
    char b[96];
    std::snprintf(b, sizeof(b), "d1=+%u d2=+%u ReceiveDestroyed=+%u", NailEndFires(NailEnd::D1) - g_f0[0],
                  NailEndFires(NailEnd::D2) - g_f0[1], NailEndFires(NailEnd::Destroyed) - g_f0[2]);
    return b;
}

void BeginAct() {
    g_t0 = PumpTick();
    g_sampled = false;
    g_next = 0;
    g_f0[0] = NailEndFires(NailEnd::D1);
    g_f0[1] = NailEndFires(NailEnd::D2);
    g_f0[2] = NailEndFires(NailEnd::Destroyed);
}

void CollectActor(void* ctx, void* obj, int32_t) { static_cast<std::vector<void*>*>(ctx)->push_back(obj); }

// The nailDrop class a nail names, else the game's own prop_nail_C; the drops are what a nail's destroy leaves.
void LearnDropClass(void* nail) {
    if (g_dropCls) return;
    g_dropCls = ReadObjectField(nail, L"nailDrop");
    if (!g_dropCls) g_dropCls = OI::ClassByName(L"prop_nail_C");
}

// The live drops, each with its element id or "no eid" (a drop the prop lane carries holds one, a local one none).
uint32_t SayDrops(const char* when) {
    std::vector<void*> all;
    if (g_dropCls) OI::ForEachInstance(g_dropCls, &CollectActor, &all);
    Event("drops %s: class=%s live=%zu", when, ClassOrNull(g_dropCls).c_str(), all.size());
    for (size_t i = 0; i < all.size(); ++i) {
        const coop::element::ElementId eid = coop::element::Registry::Get().EidForActor(all[i]);
        if (eid != coop::element::kInvalidId) Event("drop %s #%zu at %s eid=%u", when, i, Loc(all[i]).c_str(), eid);
        else Event("drop %s #%zu at %s no eid", when, i, Loc(all[i]).c_str());
    }
    return static_cast<uint32_t>(all.size());
}

// ---- the host ----

// One host sample line: the nail, the pair's ends, what each holds to what.
void HostLine(const char* act, uint32_t dt) {
    void* nail = g_nail.Get();
    void* a = g_a.Get();
    void* b = g_b.Get();
    Event("sample %s +%u: %s | nail at %s attachParent=%s | A %s at %s simulating=%d | B %s at %s simulating=%d | fires %s", act,
          dt, NailState(nail).c_str(), Loc(nail).c_str(), ParentOf(nail).c_str(), LabelOf(a).c_str(), Loc(a).c_str(),
          SimOf(a), LabelOf(b).c_str(), Loc(b).c_str(), SimOf(b), FiresSince().c_str());
}

// An act's window: a line at +1 and one at the last tick. True when the window is over.
bool HostWindow(const char* act) {
    const uint32_t dt = PumpTick() - g_t0;
    if (!g_sampled && dt >= 1) {
        HostLine(act, dt);
        g_sampled = true;
    }
    if (dt < kSettleTicks) return false;
    HostLine(act, dt);
    return true;
}

bool AddDamage(void* nail) {
    void* fn = FnOf(nail, L"addDamage");
    ue_wrap::ParamFrame f(fn);
    return fn && f.valid() && f.Set<float>(L"damage", kDamage) && ue_wrap::Call(nail, f);
}

// The nail's record, written for the client to read, and the word that says where it is.
void SendNail(void* nail) {
    void* getFn = FnOf(nail, L"getData");
    SR::SaveRecord rec;
    if (!getFn || !SR::CaptureRecordVia(nail, getFn, rec)) {
        Unmeasured("m6", "the nail's record could not be read");
        return;
    }
    SayRecord("NB1 captured", rec);
    std::vector<uint8_t> bytes;
    coop::save_record_wire::SerSave(bytes, rec);
    const std::string path = PS::Dir() + "\\" + kRecordFile;
    {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        if (!out) {
            Unmeasured("m6", "the record file could not be written (%s)", path.c_str());
            return;
        }
    }
    if (!WireableKey(rec.key)) {
        Unmeasured("m6", "the nail's key '%s' cannot ride a signal", Narrow(rec.key).c_str());
        return;
    }
    PS::Mark(kNailSig, std::string(kRecordFile) + " " + Narrow(rec.key) + " " + g_keyA + " " + g_keyB);
    Info("nailsB: the host wrote the nail's record (%zu bytes) and told the client its key '%s'", bytes.size(),
         Narrow(rec.key).c_str());
}

void MarkMoved() {
    ue_wrap::FVector a{}, n{};
    LocOf(g_a.Get(), a);
    LocOf(g_nail.Get(), n);
    char text[160];
    std::snprintf(text, sizeof(text), "%.1f %.1f %.1f %.1f %.1f %.1f", static_cast<double>(a.X), static_cast<double>(a.Y),
                  static_cast<double>(a.Z), static_cast<double>(n.X), static_cast<double>(n.Y), static_cast<double>(n.Z));
    PS::Mark(kMovedSig, text);
}

// m7: A pushed by a velocity change on its root, else moved by SetActorLocation (said which).
void PushPair() {
    void* a = g_a.Get();
    ue_wrap::FVector before{};
    if (!LocOf(a, before)) {
        Unmeasured("m7", "box A is gone before the push");
        return;
    }
    g_aBefore = before;
    void* root = E::RootComponentOf(a);
    void* fn = FnOf(root, L"AddImpulse");
    ue_wrap::ParamFrame f(fn);
    const bool pushed = fn && f.valid() && f.Set<ue_wrap::FVector>(L"Impulse", ue_wrap::FVector{0.f, kPushCmPerS, 0.f}) &&
                        f.Set<bool>(L"bVelChange", true) && ue_wrap::Call(root, f);
    Event("act m7: A at %s; %s", Loc(a).c_str(),
          pushed ? "AddImpulse(0,400,0) as a velocity change on its root" : "AddImpulse did not run: SetActorLocation instead");
    if (!pushed) E::SetActorLocation(a, {before.X, before.Y + kFallbackCm, before.Z});
}

Res HostStep() {
    switch (g_host) {
    case HS::Setup:
        if (g_setupTick == 0) g_setupTick = PumpTick();
        if (!Anchor(g_at, g_forward)) {
            if (PumpTick() - g_setupTick < kSetupBoundTicks) return Res::Working;
            Unmeasured("nailsB", "the client's puppet was never placed");
            g_host = HS::End;
            return Res::Done;
        }
        g_nailCls = ue_wrap::asset_load::LoadObjectByPath(kNailPath);
        g_boxCls = ue_wrap::asset_load::LoadObjectByPath(kBoxPath);
        g_longCls = ue_wrap::asset_load::LoadObjectByPath(kLongPath);
        if (!g_nailCls || !g_boxCls) {
            Unmeasured("nailsB", "a class did not load (nail=%d box=%d)", g_nailCls ? 1 : 0, g_boxCls ? 1 : 0);
            g_host = HS::End;
            return Res::Done;
        }
        g_host = HS::PairSpawn;
        return Res::Working;
    case HS::PairSpawn: {
        g_host = HS::Sub;
        if (!MakePair(g_boxCls, Spot(g_at, g_forward, kPairLane), "P", g_pair)) {
            Unmeasured("m6", "the pair did not stand");
            return Res::Working;
        }
        const std::wstring ka = ue_wrap::prop::GetInteractableKeyString(g_pair.a);
        const std::wstring kb = ue_wrap::prop::GetInteractableKeyString(g_pair.b);
        if (!WireableKey(ka) || !WireableKey(kb)) {
            Unmeasured("m6", "no keys to name (A '%s', B '%s')", Narrow(ka).c_str(), Narrow(kb).c_str());
            return Res::Working;
        }
        g_keyA = Narrow(ka);
        g_keyB = Narrow(kb);
        PS::Mark(kPairSig, g_keyA + " " + g_keyB);
        Info("nailsB: the host spawned a pair of boxes, A '%s' and B '%s', and told the client", g_keyA.c_str(), g_keyB.c_str());
        g_host = HS::PairWaitReady;
        return Res::Working;
    }
    case HS::PairWaitReady: {
        const int w = Await(kPairReady, "m6", "the client's mirrors", kPeerBoundMs, true);
        if (w == 0) return Res::Working;
        g_t0 = PumpTick();
        g_host = w > 0 ? HS::PairWaitRest : HS::Sub;
        return Res::Working;
    }
    case HS::PairWaitRest:
        if (E::IsActorRootBodyAtRest(g_pair.a) && E::IsActorRootBodyAtRest(g_pair.b)) {
            g_host = HS::PairNail;
        } else if (PumpTick() - g_t0 >= kRestTicks) {
            Unmeasured("m6", "the pair did not come to rest within %u ticks: nailed where it is", kRestTicks);
            g_host = HS::PairNail;
        }
        return Res::Working;
    case HS::PairNail: {
        BeginAct();
        void* nail = nullptr;
        if (!NailThePair("m6", "NB1", g_nailCls, g_pair, nail)) {
            g_host = HS::Sub;
            return Res::Working;
        }
        g_nail.Set(nail);
        g_a.Set(g_pair.a);
        g_b.Set(g_pair.b);
        LearnDropClass(nail);
        SendNail(nail);
        g_host = HS::PairWindow;
        return Res::Working;
    }
    case HS::PairWindow:
        if (HostWindow("m6")) g_host = HS::WaitCopy;
        return Res::Working;
    case HS::WaitCopy: {
        const int w = Await(kCopyReady, "m7", "the client's nail copy", kPeerBoundMs, true);
        if (w == 0) return Res::Working;
        g_host = w > 0 ? HS::Push : HS::Sub;
        return Res::Working;
    }
    case HS::Push:
        BeginAct();
        PushPair();
        g_host = HS::MoveWait;
        return Res::Working;
    case HS::MoveWait:
        if (!HostWindow("m7")) return Res::Working;
        {
            ue_wrap::FVector now{};
            if (LocOf(g_a.Get(), now) && Dist(now, g_aBefore) < kMovedMinCm) {
                Event("act m7: A moved %.1f cm, under %.0f: SetActorLocation by %.0f cm instead",
                      static_cast<double>(Dist(now, g_aBefore)), static_cast<double>(kMovedMinCm),
                      static_cast<double>(kFallbackCm));
                E::SetActorLocation(g_a.Get(), {now.X, now.Y + kFallbackCm, now.Z});
                BeginAct();
                g_host = HS::MoveWaitB;
                return Res::Working;
            }
        }
        MarkMoved();
        g_host = HS::WaitSeen;
        return Res::Working;
    case HS::MoveWaitB:
        if (!HostWindow("m7-set")) return Res::Working;
        MarkMoved();
        g_host = HS::WaitSeen;
        return Res::Working;
    case HS::WaitSeen: {
        const int w = Await(kMovedSeen, "m8", "the client's read of the move", kPeerBoundMs, true);
        if (w == 0) return Res::Working;
        g_host = w > 0 ? HS::EndDestroy : HS::Sub;
        return Res::Working;
    }
    case HS::EndDestroy: {
        BeginAct();
        SayDrops("m8 before");
        void* b = g_b.Get();
        Event("act m8: destroying B (%s): %s", Loc(b).c_str(), NailState(g_nail.Get()).c_str());
        const bool ok = b && E::DestroyActor(b);
        Event("act m8: K2_DestroyActor(B) returned %d: %s fires %s", ok ? 1 : 0, NailState(g_nail.Get()).c_str(),
              FiresSince().c_str());
        PS::Mark(kEndGone, "done");
        g_host = HS::EndWindow;
        return Res::Working;
    }
    case HS::EndWindow:
        if (HostWindow("m8")) {
            SayDrops("m8 +60");
            g_host = HS::Sub;
        }
        return Res::Working;
    case HS::Sub: {   // m9: a subclass, into a fresh pair, then its damage
        g_host = HS::Bare;
        if (!g_longCls) {
            Unmeasured("m9", "nail_long_C did not load");
            return Res::Working;
        }
        BeginAct();
        Pair p;
        void* nail = nullptr;
        if (!MakePair(g_boxCls, Spot(g_at, g_forward, kSubLane), "S", p)) {
            Unmeasured("m9", "the pair did not stand");
            return Res::Working;
        }
        if (!NailThePair("m9", "NL1", g_longCls, p, nail)) return Res::Working;
        g_nail.Set(nail);
        g_a.Set(p.a);
        g_b.Set(p.b);
        LearnDropClass(nail);
        const bool ran = AddDamage(nail);
        Event("act m9: %s addDamage ran=%d, nail alive=%d: %s fires %s", ClassOrNull(nail).c_str(), ran ? 1 : 0,
              g_nail.Alive() ? 1 : 0, NailState(g_nail.Get()).c_str(), FiresSince().c_str());
        if (!ran) Unmeasured("m9", "addDamage did not run");
        g_host = HS::SubWindow;
        return Res::Working;
    }
    case HS::SubWindow:
        if (HostWindow("m9")) g_host = HS::Bare;
        return Res::Working;
    case HS::Bare: {   // m10a: a nail at one box with nothing behind it
        g_host = HS::Down;
        BeginAct();
        void* box = E::SpawnActor(g_boxCls, Spot(g_at, g_forward, kBareLane));
        ue_wrap::FVector c{}, ext{};
        if (!box || !E::GetActorBounds(box, true, c, ext) || !(ext.X > 1.f)) {
            Unmeasured("m10a", "the prop did not stand");
            return Res::Working;
        }
        Label(box, "FA");
        void* nail = SpawnNail(g_nailCls, "F1", {c.X - ext.X - kTipGapCm, c.Y, c.Z}, kTipGapCm + 2.f * ext.X + kTailCm);
        bool fail = false;
        if (!nail) {
            Unmeasured("m10a", "the nail did not spawn");
            return Res::Working;
        }
        g_nail.Set(nail);
        g_a.Set(box);
        g_b.Reset();
        SaySegment(nail);
        if (!CallVerb(nail, L"nailNail", fail)) {
            Unmeasured("m10a", "nailNail did not run");
            return Res::Working;
        }
        Event("act m10a: nailNail returned fail=%d: %s attachParent=%s", fail ? 1 : 0, NailState(nail).c_str(),
              ParentOf(nail).c_str());
        g_host = HS::BareWindow;
        return Res::Working;
    }
    case HS::BareWindow:
        if (HostWindow("m10a")) g_host = HS::Down;
        return Res::Working;
    case HS::Down: {   // m10b: a nail straight down into whatever is below
        g_host = HS::Held;
        BeginAct();
        void* nail = SpawnNail(g_nailCls, "F2", Spot(g_at, g_forward, kDownLane), kDownCm, ue_wrap::FRotator{-90.f, 0.f, 0.f});
        bool fail = false;
        if (!nail) {
            Unmeasured("m10b", "the nail did not spawn");
            return Res::Working;
        }
        g_nail.Set(nail);
        g_a.Reset();
        g_b.Reset();
        SaySegment(nail);
        if (!CallVerb(nail, L"nailNail", fail)) {
            Unmeasured("m10b", "nailNail did not run");
            return Res::Working;
        }
        Event("act m10b: nailNail returned fail=%d: %s attachParent=%s", fail ? 1 : 0, NailState(nail).c_str(),
              ParentOf(nail).c_str());
        g_host = HS::DownWindow;
        return Res::Working;
    }
    case HS::DownWindow:
        if (HostWindow("m10b")) g_host = HS::Held;
        return Res::Working;
    case HS::Held: {   // m11: the held way, then its prop destroyed
        g_host = HS::WaitClient;
        BeginAct();
        void* nail = nullptr;
        void* box = nullptr;
        const bool ok = PutHeldNail("m11", "H", g_nailCls, g_boxCls, Spot(g_at, g_forward, kHeldLane), nail, box);
        if (nail) g_nail.Set(nail);
        if (box) g_a.Set(box);
        g_b.Reset();
        if (!ok) return Res::Working;
        g_host = HS::HeldWindow;
        return Res::Working;
    }
    case HS::HeldWindow:
        if (!HostWindow("m11a")) return Res::Working;
        BeginAct();
        Event("act m11: destroying the nail's prop at %s", Loc(g_a.Get()).c_str());
        if (!g_a.Get() || !E::DestroyActor(g_a.Get())) Unmeasured("m11", "the prop did not destroy");
        Event("act m11: after the destroy: %s fires %s", NailState(g_nail.Get()).c_str(), FiresSince().c_str());
        g_host = HS::HeldDestroyWindow;
        return Res::Working;
    case HS::HeldDestroyWindow:
        if (HostWindow("m11b")) g_host = HS::WaitClient;
        return Res::Working;
    case HS::WaitClient: {
        const int w = Await(kClientDone, "m8c", "the client's samples", kPeerBoundMs, false);
        if (w == 0) return Res::Working;
        g_host = HS::End;
        return Res::Done;
    }
    default:
        return Res::Done;
    }
}

// ---- the client ----

// "game registry / key index" answers for one key, as a mirror finder reads them.
void* SayKey(const char* what, const std::wstring& key) {
    void* viaGame = ue_wrap::keyed_objects::Resolve(key.c_str());
    void* viaIndex = nullptr;
    const PK::Read r = PK::Resolve(key, &viaIndex);
    Info("%s key '%s': the game's registry answers %s; the key index answers %s %s (same actor=%d)", what,
         Narrow(key).c_str(), ClassOrNull(viaGame).c_str(),
         r == PK::Read::Hit ? "a hit" : r == PK::Read::Miss ? "a miss" : "pending", ClassOrNull(viaIndex).c_str(),
         viaGame && viaGame == viaIndex ? 1 : 0);
    return viaIndex ? viaIndex : viaGame;
}

// One client sample line of the copy and the mirrors it should be nailed between.
void CopyLine(const char* act, uint32_t dt) {
    void* c = g_copy.Get();
    void* a = g_mA.Get();
    void* b = g_mB.Get();
    ue_wrap::FVector lc{}, la{};
    char off[96] = "unread";
    if (LocOf(c, lc) && LocOf(a, la)) {
        g_off6 = {lc.X - la.X, lc.Y - la.Y, lc.Z - la.Z};
        std::snprintf(off, sizeof(off), "(%.1f,%.1f,%.1f)", static_cast<double>(g_off6.X), static_cast<double>(g_off6.Y),
                      static_cast<double>(g_off6.Z));
    }
    void* ea = c ? ReadObjectField(c, L"actor_A") : nullptr;
    void* eb = c ? ReadObjectField(c, L"actor_B") : nullptr;
    Event("sample %s +%u: %s | actor_A is mirror A=%d actor_B is mirror B=%d | copy at %s attachParent=%s | mirror A at %s "
          "simulating=%d | mirror B at %s simulating=%d | copy minus A=%s | fires %s",
          act, dt, NailState(c).c_str(), ea && ea == a ? 1 : 0, eb && eb == b ? 1 : 0, Loc(c).c_str(), ParentOf(c).c_str(),
          Loc(a).c_str(), SimOf(a), Loc(b).c_str(), SimOf(b), off, FiresSince().c_str());
}

void MovedLine(const char* act, uint32_t dt) {
    void* c = g_copy.Get();
    void* a = g_mA.Get();
    ue_wrap::FVector lc{}, la{};
    const bool okA = LocOf(a, la), okC = LocOf(c, lc);
    char buf[240] = "unread";
    if (okA && okC) {
        std::snprintf(buf, sizeof(buf),
                      "mirror A is %.1f cm from the host's A, the copy %.1f cm from the host's nail, copy minus A now "
                      "(%.1f,%.1f,%.1f) against (%.1f,%.1f,%.1f) before the move",
                      static_cast<double>(Dist(la, g_hostA)), static_cast<double>(Dist(lc, g_hostNail)),
                      static_cast<double>(lc.X - la.X), static_cast<double>(lc.Y - la.Y), static_cast<double>(lc.Z - la.Z),
                      static_cast<double>(g_off6.X), static_cast<double>(g_off6.Y), static_cast<double>(g_off6.Z));
    }
    Event("sample %s +%u: %s | copy at %s, mirror A at %s", act, dt, buf, Loc(c).c_str(), Loc(a).c_str());
}

void EndLine(const char* act, uint32_t dt) {
    void* c = g_copy.Get();
    Event("sample %s +%u: mirror B %s (at %s) | copy alive=%d: %s | fires %s", act, dt, g_mB.Alive() ? "alive" : "gone",
          Loc(g_mB.Get()).c_str(), g_copy.Alive() ? 1 : 0, NailState(c).c_str(), FiresSince().c_str());
    char when[48];
    std::snprintf(when, sizeof(when), "%s +%u (a local drop shows beyond %u)", act, dt, g_dropBase);
    SayDrops(when);
}

// The lines of `act` due at each tick offset in `marks`; true once the last is out.
bool ClientSamples(const char* act, const uint32_t* marks, uint32_t n, void (*line)(const char*, uint32_t)) {
    const uint32_t dt = PumpTick() - g_t0;
    while (g_next < n && dt >= marks[g_next]) {
        line(act, dt);
        ++g_next;
    }
    return g_next >= n;
}

constexpr uint32_t kMarksCopy[] = {1, 60, 300};
constexpr uint32_t kMarksMoved[] = {60, 300};
constexpr uint32_t kMarksEnd[] = {0, 60, 300};

Res ClientEnd() {
    PS::Mark(kClientDone, "done");
    g_client = CS::End;
    return Res::Done;
}

// The copy: a nail spawned at the record's transform, the record loaded into it, and the game's own key resolve run.
bool BuildCopy(const std::string& fileName) {
    std::ifstream in(PS::Dir() + "\\" + fileName, std::ios::binary);
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    size_t off = 0;
    if (bytes.empty() || !coop::save_record_wire::DeSave(bytes, off, g_rec)) {
        Unmeasured("m6c", "the host's record file did not read (%zu bytes)", bytes.size());
        return false;
    }
    SayRecord("NB1 as the client read it", g_rec);
    Event("act m6c: mirrors before anything: A %s simulating=%d, B %s simulating=%d", Loc(g_mA.Get()).c_str(),
          SimOf(g_mA.Get()), Loc(g_mB.Get()).c_str(), SimOf(g_mB.Get()));
    void* cls = ue_wrap::asset_load::LoadObjectByPath(kNailPath);
    if (!cls) {
        Unmeasured("m6c", "nail_C did not load");
        return false;
    }
    const auto& x = g_rec.xform;   // quat(x,y,z,w), location, scale
    const ue_wrap::FVector loc{x[4], x[5], x[6]};
    const ue_wrap::FRotator rot = E::QuatToRotator(x[0], x[1], x[2], x[3]);
    const ue_wrap::FVector scale{x[7], x[8], x[9]};
    void* nail = E::BeginDeferredSpawn(cls, loc, rot, 1, &scale);
    if (!nail) {
        Unmeasured("m6c", "the copy did not begin to spawn");
        return false;
    }
    Label(nail, "NC");
    if (!E::FinishDeferredSpawn(nail, loc, rot, &scale) || !R::IsLive(nail)) {
        Unmeasured("m6c", "the copy did not finish spawning");
        return false;
    }
    g_copy.Set(nail);
    LearnDropClass(nail);
    BeginAct();   // the fires and the drops are counted from the copy's birth
    g_dropBase = SayDrops("m6c copy spawned");
    Event("act m6c: copy spawned at %s: %s", TransformOf(nail).c_str(), NailState(nail).c_str());
    void* loadFn = FnOf(nail, L"loadData");
    if (!loadFn || !SR::ApplyRecordVia(nail, loadFn, g_rec, SR::ClassLoad::Immediate)) {
        Unmeasured("m6c", "loadData did not run on the copy");
        return false;
    }
    Event("act m6c: after loadData: %s", NailState(nail).c_str());
    void* keysFn = FnOf(nail, L"processKeys");
    ue_wrap::ParamFrame f(keysFn);
    if (!keysFn || !f.valid() || !ue_wrap::Call(nail, f)) {
        Unmeasured("m6c", "processKeys did not run on the copy");
        return false;
    }
    Event("act m6c: processKeys returned, the copy's own tail follows: %s", NailState(nail).c_str());
    return true;
}

Res ClientStep() {
    switch (g_client) {
    case CS::WaitPair: {
        const int w = Await(kPairSig, "m6c", "the host's pair", kFirstBoundMs, false);
        if (w == 0) return Res::Working;
        const size_t sp = g_text.find(' ');
        if (w < 0 || sp == std::string::npos) {
            if (w > 0) Unmeasured("m6c", "the host's pair did not parse: %s", g_text.c_str());
            return ClientEnd();
        }
        g_wKeyA = Widen(g_text.substr(0, sp));
        g_wKeyB = Widen(g_text.substr(sp + 1));
        g_waitStartMs = 0;
        g_client = CS::WaitMirrors;
        return Res::Working;
    }
    case CS::WaitMirrors: {
        const uint64_t now = coop::net::NowMs();
        if (g_waitStartMs == 0) g_waitStartMs = now;
        if (!Due(now)) return Res::Working;
        void* a = PK::Find(g_wKeyA);
        void* b = PK::Find(g_wKeyB);
        if (!a || !b) {
            if (now - g_waitStartMs < kMirrorBoundMs) return Res::Working;
            Unmeasured("m6c", "a prop was never on the client (A %s, B %s)", a ? "yes" : "no", b ? "yes" : "no");
            return ClientEnd();
        }
        g_waitStartMs = 0;
        g_mA.Set(SayKey("mirror A", g_wKeyA));
        g_mB.Set(SayKey("mirror B", g_wKeyB));
        PS::Mark(kPairReady, "both");
        g_client = CS::WaitNail;
        return Res::Working;
    }
    case CS::WaitNail: {
        const int w = Await(kNailSig, "m6c", "the host's nail", kPeerBoundMs, false);
        if (w == 0) return Res::Working;
        std::istringstream words(g_text);
        std::string file, nailKey, keyA, keyB;
        words >> file >> nailKey >> keyA >> keyB;
        if (w < 0 || keyB.empty()) {
            if (w > 0) Unmeasured("m6c", "the host's nail word did not parse: %s", g_text.c_str());
            return ClientEnd();
        }
        SayKey("mirror A at the nail", Widen(keyA));
        SayKey("mirror B at the nail", Widen(keyB));
        if (!BuildCopy(file)) return ClientEnd();
        g_client = CS::CopyWait;
        return Res::Working;
    }
    case CS::CopyWait:
        if (!ClientSamples("m6c", kMarksCopy, 3, &CopyLine)) return Res::Working;
        PS::Mark(kCopyReady, "ready");
        g_client = CS::WaitMoved;
        return Res::Working;
    case CS::WaitMoved: {
        const int w = Await(kMovedSig, "m7c", "the host's move", kPeerBoundMs, false);
        if (w == 0) return Res::Working;
        float v[6] = {};
        std::istringstream nums(g_text);
        nums >> v[0] >> v[1] >> v[2] >> v[3] >> v[4] >> v[5];
        if (w < 0 || nums.fail()) {
            if (w > 0) Unmeasured("m7c", "the host's move did not parse: %s", g_text.c_str());
            return ClientEnd();
        }
        g_hostA = {v[0], v[1], v[2]};
        g_hostNail = {v[3], v[4], v[5]};
        g_t0 = PumpTick();
        g_next = 0;
        g_client = CS::MovedWait;
        return Res::Working;
    }
    case CS::MovedWait:
        if (!ClientSamples("m7c", kMarksMoved, 2, &MovedLine)) return Res::Working;
        PS::Mark(kMovedSeen, "seen");
        g_client = CS::WaitEnd;
        return Res::Working;
    case CS::WaitEnd: {
        const int w = Await(kEndGone, "m8c", "the host's destroy", kPeerBoundMs, false);
        if (w == 0) return Res::Working;
        if (w < 0) return ClientEnd();
        g_t0 = PumpTick();
        g_next = 0;
        g_client = CS::EndWait;
        return Res::Working;
    }
    case CS::EndWait:
        if (!ClientSamples("m8c", kMarksEnd, 3, &EndLine)) return Res::Working;
        return ClientEnd();
    default:
        return Res::Done;
    }
}

}  // namespace

Res TickNailsBHost() { return HostStep(); }

Res TickNailsBClient() { return ClientStep(); }

void ResetNailsB() {
    g_host = HS::Setup;
    g_client = CS::WaitPair;
    g_setupTick = g_t0 = 0;
    g_sampled = false;
    g_f0[0] = g_f0[1] = g_f0[2] = 0;
    g_nextPollMs = g_waitStartMs = 0;
    g_text.clear();
    g_nailCls = g_longCls = g_boxCls = g_dropCls = nullptr;
    g_pair = Pair{};
    g_keyA.clear();
    g_keyB.clear();
    g_nail.Reset();
    g_a.Reset();
    g_b.Reset();
    g_wKeyA.clear();
    g_wKeyB.clear();
    g_rec = SR::SaveRecord{};
    g_mA.Reset();
    g_mB.Reset();
    g_copy.Reset();
    g_off6 = g_hostA = g_hostNail = {};
    g_next = g_dropBase = 0;
}

}  // namespace coop::dev::build_state_probe::detail

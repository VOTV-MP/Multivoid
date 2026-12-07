// coop/dev/build_state_probe_naild.cpp -- the building-state probe's fourth nail round: the constraint census at the round's
// start and end, and a nailed pair of props carried by the CLIENT. The host makes the pair near the client's puppet and waits
// until both boxes' drives are closed; the client's director walks to box A, grabs it through the use key's chain, raises the
// view, carries it away from box B and lets go. Both peers sample both boxes every 30 ticks from the grab to 300 ticks after the
// let-go, and each says how far its boxes stand from the other's finals. The client says every exit on its signals, so the
// host never waits out a bound for nothing. Measures and judges nothing. See coop/dev/build_state_probe.h.

#include "build_state_probe_detail.h"

#include "coop/dev/director/aimed_grab.h"
#include "coop/dev/director/director.h"
#include "coop/dev/drill_ground.h"
#include "coop/net/net_clock.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_drive_host.h"
#include "coop/props/prop_drive_stream.h"
#include "coop/props/prop_key_index.h"
#include "coop/props/prop_syncer.h"
#include "coop/props/remote_prop.h"

#include "harness/autotest/peer_signal.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/reflection.h"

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
namespace R  = ue_wrap::reflection;

constexpr const wchar_t* kNailPath = L"/Game/objects/nail.nail_C";
constexpr const wchar_t* kBoxPath = L"/Game/objects/prop_box.prop_box_C";
constexpr const wchar_t* kBoxClass = L"prop_box_C";

constexpr const char* kPairSig = "nd_pair";               // host to client: "<A key> <B key> <A eid> <B eid>", or "none"
constexpr const char* kPairSeen = "nd_pair_seen";         // client to host: "both", or "unresolved"
constexpr const char* kGrabSig = "nd_grab";               // client to host: box A is in the client's hand
constexpr const char* kCarriedSig = "nd_carried";         // client to host: its boxes' final places, or "none" for an act that ended
constexpr const char* kFinalSig = "nd_final";             // host to client: its boxes' final places, or "none" for an act that ended
constexpr const char* kClientDone = "nd_client_done";     // client to host: every sample and the census are taken

constexpr uint64_t kFirstBoundMs = 900000;   // the client: the host reaches this round within this
constexpr uint64_t kPeerBoundMs = 300000;    // either peer: the other's next word comes within this
constexpr uint64_t kActsBoundMs = 900000;    // the host: the client's walk, grab, carry and tail end within this
constexpr uint64_t kMirrorBoundMs = 90000;   // the client: both props are mirrors within this of the host's word
constexpr uint64_t kStepBoundMs = 360000;    // the client and the host: a step that waits on the game ends within this
constexpr uint32_t kSetupBoundTicks = 3000;
constexpr uint32_t kSampleEvery = 30;        // a line every this many ticks from the grab
constexpr uint32_t kTailTicks = 300;         // the client's samples run this many ticks past the let-go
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
constexpr float    kHeldOffCm = 30.f;        // the held box has left the floor when it stands this far from where it rested

enum class HS : uint8_t { Setup, Spawn, Settle, Drain, WaitSeen, Watch, WaitClient, End };
enum class CS : uint8_t { WaitPair, WaitMirrors, Walk, Grab, Lift, Carry, Tail, WaitFinal, End, Finished };

HS       g_host = HS::Setup;
CS       g_client = CS::WaitPair;
uint32_t g_setupTick = 0;
uint32_t g_t0 = 0, g_lastLine = 0;
uint64_t g_stepMs = 0;
PeerWait g_wait;
bool     g_startCensus = false, g_endCensus = false;

// The host's acts.
void*    g_boxCls = nullptr;
void*    g_nailCls = nullptr;
Pair     g_pair;
ue_wrap::CachedObjRef g_a, g_b, g_nail;
uint32_t g_eidA = 0, g_eidB = 0;
ue_wrap::FVector g_spot{};
DG::Settle g_restA, g_restB;
int      g_driveFree = 0;
bool     g_pairSent = false, g_finalSent = false, g_grabbed = false;
ue_wrap::FVector g_clientA{}, g_clientB{};

// The client's acts.
ue_wrap::CachedObjRef g_mA, g_mB;
std::wstring g_wKeyA, g_wKeyB;
uint32_t g_hostEidA = 0, g_hostEidB = 0, g_mirrorEidA = 0, g_mirrorEidB = 0;
ue_wrap::FVector g_hostA{}, g_hostB{};
ue_wrap::FVector g_aRest{}, g_awayDir{}, g_stand{};
bool     g_seenSent = false, g_carriedSent = false;
std::shared_ptr<DR::BackgroundWalk> g_walk;
std::unique_ptr<DR::AimedGrab> g_grab;

// The waits here speak under the act's name.
bool Due(uint64_t now) { return PollDue(g_wait, now); }

int Await(const char* signal, const char* what, uint64_t boundMs) { return AwaitPeer(g_wait, "m14", signal, what, boundMs); }

// Five or six numbers a signal carried: two places.
bool ParseFinals(const std::string& text, ue_wrap::FVector& a, ue_wrap::FVector& b) {
    float v[6] = {};
    std::istringstream nums(text);
    nums >> v[0] >> v[1] >> v[2] >> v[3] >> v[4] >> v[5];
    if (nums.fail()) return false;
    a = {v[0], v[1], v[2]};
    b = {v[3], v[4], v[5]};
    return true;
}

std::string FinalsText(void* a, void* b) {
    ue_wrap::FVector la{}, lb{};
    LocOf(a, la);
    LocOf(b, lb);
    char text[160];
    std::snprintf(text, sizeof(text), "%.1f %.1f %.1f %.1f %.1f %.1f", static_cast<double>(la.X), static_cast<double>(la.Y),
                  static_cast<double>(la.Z), static_cast<double>(lb.X), static_cast<double>(lb.Y), static_cast<double>(lb.Z));
    return text;
}

// How far each box stands from the other peer's final place of it, or why that cannot be said.
std::string FromFinals(void* a, void* b, const ue_wrap::FVector& fa, const ue_wrap::FVector& fb) {
    ue_wrap::FVector la{}, lb{};
    if (!LocOf(a, la) || !LocOf(b, lb)) return "a box is gone";
    char buf[120];
    std::snprintf(buf, sizeof(buf), "box A %.1f cm and box B %.1f cm", static_cast<double>(DG::Dist(la, fa)),
                  static_cast<double>(DG::Dist(lb, fb)));
    return buf;
}

std::string GapText(void* a, void* b) {
    ue_wrap::FVector la{}, lb{};
    if (!LocOf(a, la) || !LocOf(b, lb)) return "unread";
    char gap[40];
    std::snprintf(gap, sizeof(gap), "%.1f cm", static_cast<double>(DG::Dist(la, lb)));
    return gap;
}

// ---- the host ----

void To(HS s) {
    g_host = s;
    g_stepMs = coop::net::NowMs();
}

bool Expired(uint64_t boundMs = kStepBoundMs) { return coop::net::NowMs() - g_stepMs >= boundMs; }

// The host's view of one box: the prop lane's, and which client slot syncs it.
std::string HostBox(void* actor, uint32_t eid) {
    char s[40];
    std::snprintf(s, sizeof(s), " clientSyncer=%u", static_cast<unsigned>(PD::ClientSyncerOf(eid)));
    return BodyOf(actor, eid) + s;
}

// One host sample line: the nail, both boxes, and how far B stands from A.
void HostLine(const char* when, uint32_t dt) {
    void* a = g_a.Get();
    void* b = g_b.Get();
    void* nail = g_nail.Get();
    Event("sample m14 %s +%u: nail %s at %s | A %s at %s %s | B %s at %s %s | B to A %s", when, dt, NailState(nail).c_str(),
          Loc(nail).c_str(), LabelOf(a).c_str(), Loc(a).c_str(), HostBox(a, g_eidA).c_str(), LabelOf(b).c_str(),
          Loc(b).c_str(), HostBox(b, g_eidB).c_str(), GapText(a, b).c_str());
}

// The host's acts end here, said, and the client is told so it does not wait for words that will not come.
void Abort(const char* why) {
    Unmeasured("m14", "%s", why);
    if (!g_pairSent) {
        PS::Mark(kPairSig, "none");
        g_pairSent = true;
    }
    if (!g_finalSent) {
        PS::Mark(kFinalSig, "none");
        g_finalSent = true;
    }
    To(HS::WaitClient);
}

Res HostStep() {
    if (!g_startCensus) {
        g_startCensus = true;
        SayConstraintCensus("start");
    }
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
        if (!MakePair(g_boxCls, {g_spot.X, g_spot.Y, g_spot.Z + kLiftCm}, "T", g_pair)) {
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
        if (!NailThePair("m14", "M14", g_nailCls, g_pair, nail)) {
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
        if (!WireableKey(ue_wrap::prop::GetInteractableKeyString(g_pair.a)) ||
            !WireableKey(ue_wrap::prop::GetInteractableKeyString(g_pair.b))) {
            Abort("a box has no key a signal can carry");
            return Res::Working;
        }
        g_t0 = PumpTick();
        HostLine("pair-ready", 0);
        const std::string text = Narrow(ue_wrap::prop::GetInteractableKeyString(g_pair.a)) + " " +
                                 Narrow(ue_wrap::prop::GetInteractableKeyString(g_pair.b)) + " " + std::to_string(g_eidA) + " " +
                                 std::to_string(g_eidB);
        PS::Mark(kPairSig, text);
        g_pairSent = true;
        Info("nailsD: the host's nailed pair stands, A eid %u and B eid %u; told the client", g_eidA, g_eidB);
        To(HS::WaitSeen);
        return Res::Working;
    }
    case HS::WaitSeen: {
        const int w = Await(kPairSeen, "the client's read of the pair", kPeerBoundMs);
        if (w == 0) return Res::Working;
        if (w < 0 || g_wait.text.rfind("both", 0) != 0) {
            Abort(w < 0 ? "the client's read of the pair never came" : "the client did not find both mirrors");
            return Res::Working;
        }
        g_grabbed = false;
        g_wait.nextPollMs = 0;
        Event("act m14: the client walks to box A, grabs it, carries it %.0f cm away from box B and lets go", static_cast<double>(kCarryCm));
        To(HS::Watch);
        return Res::Working;
    }
    case HS::Watch: {   // the client's acts: sampled from its grab, ended by its word
        if (Due(coop::net::NowMs())) {
            if (!g_grabbed && PS::Peek(kGrabSig, g_wait.text)) {
                g_grabbed = true;
                g_t0 = g_lastLine = PumpTick();
                HostLine("grab", 0);
            }
            if (PS::Peek(kCarriedSig, g_wait.text)) {
                if (!ParseFinals(g_wait.text, g_clientA, g_clientB)) {
                    Abort(g_wait.text == "none" ? "the client's acts ended without a carry (it said why)"
                                                : "the client's final places did not parse");
                    return Res::Working;
                }
                HostLine("client-final", g_grabbed ? PumpTick() - g_t0 : 0);
                Event("sample m14 final: the host's %s from the client's finals", FromFinals(g_a.Get(), g_b.Get(), g_clientA, g_clientB).c_str());
                PS::Mark(kFinalSig, FinalsText(g_a.Get(), g_b.Get()));
                g_finalSent = true;
                To(HS::WaitClient);
                return Res::Working;
            }
        }
        if (g_grabbed && PumpTick() - g_lastLine >= kSampleEvery) {
            g_lastLine = PumpTick();
            HostLine("carry", PumpTick() - g_t0);
        }
        if (Expired(kActsBoundMs)) Abort("the client's carry never ended");
        return Res::Working;
    }
    case HS::WaitClient: {
        const int w = Await(kClientDone, "the client's samples", kPeerBoundMs);
        if (w == 0) return Res::Working;
        g_host = HS::End;
        return Res::Working;
    }
    default:
        break;
    }
    if (!g_endCensus) {
        g_endCensus = true;
        SayConstraintCensus("end");
    }
    return Res::Done;
}

// ---- the client ----

void ToC(CS s) {
    g_client = s;
    g_stepMs = coop::net::NowMs();
}

bool ExpiredC() { return coop::net::NowMs() - g_stepMs >= kStepBoundMs; }

// The client's view of one mirror: whether the host's stream parks it or a peer's drive moves it, whether this player's hand
// holds it, whether this client's own claim syncs it, and the engine's own answer on its body.
std::string ClientBox(void* actor, uint32_t eid) {
    if (!actor || !R::IsLive(actor)) return "gone";
    const coop::prop_syncer::dev::EntryView e = coop::prop_syncer::dev::EntryOf(eid);
    const char* state = e.state == coop::prop_syncer::dev::EntryState::Syncing   ? "Syncing"
                        : e.state == coop::prop_syncer::dev::EntryState::Pending ? "Pending"
                                                                                 : "None";
    char b[240];
    std::snprintf(b, sizeof(b), "parked=%d peerDrive=%d inHand=%d authors=%d claim=%s gen=%u rows=%u %s",
                  coop::prop_drive_stream::IsParked(actor) ? 1 : 0, coop::remote_prop::IsActorUnderAnyDrive(actor) ? 1 : 0,
                  PD::InAHand(actor) ? 1 : 0, coop::prop_syncer::AuthorsActorHere(actor) ? 1 : 0, state,
                  static_cast<unsigned>(e.gen), static_cast<unsigned>(e.rowsSent), MotionOf(actor).c_str());
    return b;
}

// One client sample line: both mirrors' places and states and how far B stands from A.
void ClientLine(const char* when, uint32_t dt) {
    void* a = g_mA.Get();
    void* b = g_mB.Get();
    Event("sample m14c %s +%u: mirror A at %s %s | mirror B at %s %s | B to A %s", when, dt, Loc(a).c_str(),
          ClientBox(a, g_mirrorEidA).c_str(), Loc(b).c_str(), ClientBox(b, g_mirrorEidB).c_str(), GapText(a, b).c_str());
}

void CarryLine(const char* when) {
    if (PumpTick() - g_lastLine < kSampleEvery) return;
    g_lastLine = PumpTick();
    ClientLine(when, PumpTick() - g_t0);
}

// The client's acts end here, said: a box still in its hand is let go and every signal the host may be waiting on is given, so
// the host does not wait out a bound.
void AbortC(const char* why) {
    Unmeasured("m14c", "%s", why);
    if (g_walk) {
        DR::CancelBackgroundWalk(*g_walk);
        g_walk.reset();
    }
    g_grab.reset();
    void* player = coop::players::Registry::Get().Local();
    if (player && DR::Grabbing(player)) DR::CallOnPlayer(player, L"dropGrabObject");
    if (!g_seenSent) {
        PS::Mark(kPairSeen, "unresolved");
        g_seenSent = true;
    }
    if (!g_carriedSent) {
        PS::Mark(kCarriedSig, "none");
        g_carriedSent = true;
    }
    ToC(CS::End);
}

// The host ended its acts while the client's still ran: any word on its final signal before the client's own is that.
bool HostEnded() {
    if (!Due(coop::net::NowMs()) || !PS::Peek(kFinalSig, g_wait.text)) return false;
    AbortC(("the host ended its acts (" + g_wait.text + ")").c_str());
    return true;
}

Res ClientStep() {
    if (!g_startCensus) {
        g_startCensus = true;
        SayConstraintCensus("start");
    }
    void* player = coop::players::Registry::Get().Local();
    switch (g_client) {
    case CS::WaitPair: {
        const int w = Await(kPairSig, "the host's nailed pair", kFirstBoundMs);
        if (w == 0) return Res::Working;
        std::istringstream words(g_wait.text);
        std::string keyA, keyB;
        uint32_t eidA = 0, eidB = 0;
        words >> keyA >> keyB >> eidA >> eidB;
        if (w < 0 || words.fail()) {
            if (w > 0) Unmeasured("m14c", "the host made no pair (%s)", g_wait.text.c_str());
            g_seenSent = g_carriedSent = true;
            ToC(CS::End);
            return Res::Working;
        }
        g_wKeyA = Widen(keyA);
        g_wKeyB = Widen(keyB);
        g_hostEidA = eidA;
        g_hostEidB = eidB;
        ToC(CS::WaitMirrors);
        return Res::Working;
    }
    case CS::WaitMirrors: {
        const uint64_t now = coop::net::NowMs();
        if (!Due(now)) return Res::Working;
        void* a = PK::Find(g_wKeyA);
        void* b = PK::Find(g_wKeyB);
        if (!a || !b) {
            if (now - g_stepMs < kMirrorBoundMs) return Res::Working;
            char why[120];
            std::snprintf(why, sizeof(why), "a box was never on the client (A %s, B %s)", a ? "yes" : "no", b ? "yes" : "no");
            AbortC(why);
            return Res::Working;
        }
        g_mA.Set(a);
        g_mB.Set(b);
        g_mirrorEidA = static_cast<uint32_t>(coop::remote_prop::ResolveMirrorEidByActor(a));
        g_mirrorEidB = static_cast<uint32_t>(coop::remote_prop::ResolveMirrorEidByActor(b));
        Info("nailsD: mirror A '%s' is eid %u (host %u), mirror B '%s' is eid %u (host %u)", Narrow(g_wKeyA).c_str(),
             g_mirrorEidA, g_hostEidA, Narrow(g_wKeyB).c_str(), g_mirrorEidB, g_hostEidB);
        ue_wrap::FVector la{}, lb{};
        if (!LocOf(a, la) || !LocOf(b, lb) || !player) {
            AbortC("a mirror's place or the client's pawn could not be read");
            return Res::Working;
        }
        // The standpoint is on A's side away from B, along the line from B to A (the pair stands along one axis, touching), so
        // the carry that follows pulls A from B.
        const float dx = la.X - lb.X, dy = la.Y - lb.Y;
        const float len = std::sqrt(dx * dx + dy * dy);
        if (len < 1.f) {
            AbortC("the mirrors stand on one spot");
            return Res::Working;
        }
        g_awayDir = {dx / len, dy / len, 0.f};
        const float reach = len * 0.5f + kStandGapCm;
        g_stand = {la.X + g_awayDir.X * reach, la.Y + g_awayDir.Y * reach, la.Z};
        PS::Mark(kPairSeen, "both");
        g_seenSent = true;
        g_walk = DR::StartBackgroundWalk(g_stand, kStandReachCm, kWalkDeadlineS, /*carry=*/false, a);
        Event("act m14c: the client walks to (%.0f,%.0f,%.0f), beside mirror A at %s", static_cast<double>(g_stand.X),
              static_cast<double>(g_stand.Y), static_cast<double>(g_stand.Z), Loc(a).c_str());
        ToC(CS::Walk);
        return Res::Working;
    }
    case CS::Walk: {
        if (HostEnded()) return Res::Working;
        const int st = g_walk ? g_walk->state.load() : 2;
        if (st == 0) {
            if (ExpiredC()) AbortC("the director's walk to box A never ended");
            return Res::Working;
        }
        g_walk.reset();
        if (st != 1 || !player || !g_mA.Get()) {
            AbortC("the director could not reach box A");
            return Res::Working;
        }
        g_grab = std::make_unique<DR::AimedGrab>(player, g_mA.Get());
        ToC(CS::Grab);
        return Res::Working;
    }
    case CS::Grab:
        if (HostEnded()) return Res::Working;
        if (!player || !g_mA.Get()) {
            AbortC("the player or mirror A died before the grab");
            return Res::Working;
        }
        switch (g_grab->Tick()) {
        case DR::GrabState::Working:
            if (ExpiredC()) AbortC("the grab never took");
            return Res::Working;
        case DR::GrabState::Failed: {
            char why[200];
            std::snprintf(why, sizeof(why), "the grab did not take: %s (noAim=%d, chain pre/use/post %d/%d/%d)",
                          g_grab->Why(), g_grab->NoAim() ? 1 : 0, g_grab->ChainPre() ? 1 : 0, g_grab->ChainUse() ? 1 : 0,
                          g_grab->ChainPost() ? 1 : 0);
            AbortC(why);
            return Res::Working;
        }
        case DR::GrabState::Grabbed:
            Event("act m14c: mirror A is in the hand after %d aim pose(s)", g_grab->AimPoses());
            g_grab.reset();
            LocOf(g_mA.Get(), g_aRest);
            g_t0 = g_lastLine = PumpTick();
            ClientLine("grab", 0);
            PS::Mark(kGrabSig, "grabbed");
            ToC(CS::Lift);
            return Res::Working;
        }
        return Res::Working;
    case CS::Lift: {
        if (HostEnded()) return Res::Working;
        if (!player || !g_mA.Get()) {
            AbortC("the player or mirror A died in the hand");
            return Res::Working;
        }
        RaiseView(player);
        CarryLine("lift");
        ue_wrap::FVector la{};
        const bool off = LocOf(g_mA.Get(), la) && DG::Dist(la, g_aRest) >= kHeldOffCm;
        const bool late = PumpTick() - g_t0 >= static_cast<uint32_t>(kLiftBoundTicks);
        if (!off && !late) return Res::Working;
        if (!off)
            Event("act m14c: mirror A stands %.1f cm from where it rested after %d ticks of the raised view: carried as it is",
                  static_cast<double>(DG::Dist(la, g_aRest)), kLiftBoundTicks);
        ue_wrap::FVector p{};
        if (!LocOf(player, p)) {
            AbortC("the client's pawn is unreadable");
            return Res::Working;
        }
        const ue_wrap::FVector goal{p.X + g_awayDir.X * kCarryCm, p.Y + g_awayDir.Y * kCarryCm, p.Z};   // away from B
        g_walk = DR::StartBackgroundWalk(goal, kCarryReachCm, kWalkDeadlineS, /*carry=*/true);
        Event("act m14c: the client carries mirror A %.0f cm to (%.0f,%.0f,%.0f)", static_cast<double>(kCarryCm),
              static_cast<double>(goal.X), static_cast<double>(goal.Y), static_cast<double>(goal.Z));
        ToC(CS::Carry);
        return Res::Working;
    }
    case CS::Carry: {
        if (HostEnded()) return Res::Working;
        const int st = g_walk ? g_walk->state.load() : 2;
        if (st == 0) {
            CarryLine("carry");
            if (ExpiredC()) AbortC("the carry walk never ended");
            return Res::Working;
        }
        g_walk.reset();
        if (st != 1) {
            AbortC("the carry walk did not arrive");
            return Res::Working;
        }
        if (!player || !DR::CallOnPlayer(player, L"dropGrabObject")) {
            AbortC("dropGrabObject did not run");
            return Res::Working;
        }
        g_t0 = g_lastLine = PumpTick();
        ClientLine("letgo", 0);
        ToC(CS::Tail);
        return Res::Working;
    }
    case CS::Tail: {
        if (HostEnded()) return Res::Working;
        CarryLine("tail");
        const uint32_t dt = PumpTick() - g_t0;
        if (dt < kTailTicks) return Res::Working;
        ClientLine("end", dt);
        PS::Mark(kCarriedSig, FinalsText(g_mA.Get(), g_mB.Get()));
        g_carriedSent = true;
        ToC(CS::WaitFinal);
        return Res::Working;
    }
    case CS::WaitFinal: {
        const int w = Await(kFinalSig, "the host's final places", kPeerBoundMs);
        if (w == 0) return Res::Working;
        if (w > 0) {
            if (ParseFinals(g_wait.text, g_hostA, g_hostB))
                Event("sample m14c final: the client's %s from the host's finals",
                      FromFinals(g_mA.Get(), g_mB.Get(), g_hostA, g_hostB).c_str());
            else Unmeasured("m14c", "the host's final places were not given (%s)", g_wait.text.c_str());
        }
        ToC(CS::End);
        return Res::Working;
    }
    case CS::End:
        if (!g_endCensus) {
            g_endCensus = true;
            SayConstraintCensus("end");
        }
        PS::Mark(kClientDone, "done");
        g_client = CS::Finished;
        return Res::Done;
    default:
        return Res::Done;
    }
}

}  // namespace

Res TickNailsDHost() { return HostStep(); }

Res TickNailsDClient() { return ClientStep(); }

void ResetNailsD() {
    g_host = HS::Setup;
    g_client = CS::WaitPair;
    g_setupTick = g_t0 = g_lastLine = 0;
    g_stepMs = 0;
    g_wait = PeerWait{};
    g_startCensus = g_endCensus = false;
    g_boxCls = g_nailCls = nullptr;
    g_pair = Pair{};
    g_a.Reset();
    g_b.Reset();
    g_nail.Reset();
    g_eidA = g_eidB = 0;
    g_spot = {};
    DG::Restart(g_restA);
    DG::Restart(g_restB);
    g_driveFree = 0;
    g_pairSent = g_finalSent = g_grabbed = false;
    g_clientA = g_clientB = {};
    g_mA.Reset();
    g_mB.Reset();
    g_wKeyA.clear();
    g_wKeyB.clear();
    g_hostEidA = g_hostEidB = g_mirrorEidA = g_mirrorEidB = 0;
    g_hostA = g_hostB = {};
    g_aRest = g_awayDir = g_stand = {};
    g_seenSent = g_carriedSent = false;
    if (g_walk) DR::CancelBackgroundWalk(*g_walk);
    g_walk.reset();
    g_grab.reset();
}

}  // namespace coop::dev::build_state_probe::detail

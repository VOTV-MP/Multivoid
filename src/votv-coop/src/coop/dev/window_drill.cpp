// coop/dev/window_drill.cpp -- see coop/dev/window_drill.h. One state machine per role: the host acts or waits for the client's word, says
// where its stream stands in a marker, and compares the client's picture of the window with its own; the client says it is up, acts, and
// answers the host's marker once its own stream has caught up.
//
// The words ride the drill marker (ReliableKind::DevDrillMarker, tag kWindow), which the ordered stream puts BEHIND every WindowDraw the host
// sent before it: when the client reads the host's marker, the draws are in its queue. The client reads its window once its queue is empty,
// no picture is awaited and no session is open; a position below the marker's is the host's FAIL, a picture below a drawn draw the client's.
//
// The two windows can never match to the bit: a client's starts as the host's window through the game's JPEG. So a window is read as a
// SIGNATURE, the mean of each colour channel over every 32x32 block, and the verdict is the growth of each block's difference past the
// difference it had at the start (the client's first quiet point, against the host's window at that stream position). A missed draw
// moves its blocks far past the JPEG's own noise; the margin is kMargin of 255 and the verdict says the growth it saw.
// The join arm is judged on the difference itself: its start is taken after the picture and the held draws landed, so it holds them all.
// Its host acts when its picture of the window is handed to the joiner's connection (the lane's StreamOut event), so the draws are
// the stream's alone, and its client says INVALID unless draws reached it while the picture was awaited.

#include "coop/dev/window_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/director/director.h"
#include "coop/dev/director/routes.h"
#include "coop/dev/drill_marker.h"
#include "coop/dev/window_drill_signature.h"
#include "coop/interactables/window_draw_stream.h"
#include "coop/net/session.h"
#include "coop/object_content/content_dev.h"
#include "coop/object_content/kinds/window_grime.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/devices/window_canvas.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/world/world_instances.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace coop::dev::window_drill {
namespace {

namespace DM = coop::dev::drill_marker;
namespace RV = coop::rig_verdict;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace WC = ue_wrap::window_canvas;
namespace WS = coop::window_draw_stream;
namespace OI = ue_wrap::object_index;
namespace OCD = coop::object_content::dev;

constexpr const char* kTag = "window-drill";
constexpr const wchar_t* kSpongePath = L"/Game/objects/prop_sponge.prop_sponge_C";
// A phase that ends on no event says INVALID after this: a time bound never decides a pass or a fail.
constexpr uint64_t kBoundMs = 300000;

// The words. A client's signature is a word (kSigBase at its start, kReport at its end), its stream position, the grid's size and then one
// marker per block; the host's mark carries the stream position in its low bits.
constexpr uint32_t kUp = 0xA0000001, kActed = 0xA0000002, kReorderedWord = 0xA0000003, kReport = 0xA0000004, kEnded = 0xA0000005,
                   kSigBase = 0xA0000006;
constexpr int kMargin = 8;          // how far a block's difference may grow past its start, of 255
constexpr size_t kTxPerTick = 128;  // markers a client sends in one tick: the receiver's ring holds a signature, and the pacing keeps the backlog calm
constexpr uint32_t kMarkBase = 0xB0000000, kMarkMask = 0x00FFFFFF;

enum class Arm { Off, Splotch, DabHeld, ClientCancel, Gap, Join };
enum class St { WaitWorld, WaitUp, Act, WaitActed, Settle, WaitMark, WaitReport, Done };

Arm CurrentArm() {
    static const Arm arm = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::window_drill);
        return v == "splotch" ? Arm::Splotch : v == "dab_held" ? Arm::DabHeld : v == "client_cancel" ? Arm::ClientCancel
             : v == "gap" ? Arm::Gap : v == "join" ? Arm::Join : Arm::Off;
    }();
    return arm;
}

const char* ArmName() {
    switch (CurrentArm()) {
    case Arm::Splotch:      return "splotch";
    case Arm::DabHeld:      return "dab_held";
    case Arm::ClientCancel: return "client_cancel";
    case Arm::Gap:          return "gap";
    case Arm::Join:         return "join";
    default:                return "off";
    }
}

coop::net::Session* g_session = nullptr;
bool g_isHost = false, g_started = false, g_ended = false;
St g_st = St::WaitWorld;
uint32_t g_markBase = 0, g_read = 0;   // the markers of this life start here; the next one to read
uint64_t g_phaseAt = 0;
int g_acts = 0;                        // steps of the arm's action taken
uint32_t g_markedSeq = 0;
bool g_actedSeen = false;              // HOST: the client said its step is done
bool g_pictureOut = false;             // HOST, join arm: the joiner's picture of the window was captured and handed to its connection
bool g_observing = false;              // HOST, join arm: this drill holds the object-content observer
void* g_sponge = nullptr;               // CLIENT: the sponge in the hand, once the equip made it
bool g_pickedUp = false;               // CLIENT: the pickup call was made
std::shared_ptr<coop::director::BackgroundWalk> g_walk;   // CLIENT, dab_held: the walk to a stand about the window
std::vector<ue_wrap::FVector> g_ring;  // CLIENT: the stands a route reaches about the window, shortest route first
size_t g_stand = 0;                    // CLIENT: the stand being walked to
bool g_ringBuilt = false, g_atGlass = false;
// The stand ring: inside the host's reach of 800 cm to the window's bounds with the margin of a pose still on its way.
constexpr float kStandRingCm = 250.f, kWalkReachCm = 100.f;
constexpr int kStandpoints = 3, kWalkDeadlineS = 100;   // a walk placed at the base anchor needs about 80 s; three stands fit the host's bound

struct HostSig {
    uint32_t seq;
    Sig sig;
};
// What a receiving peer is in the middle of: a signature's header words, then its blocks.
struct Rx {
    uint32_t word = 0;        // 0 none, else kSigBase or kReport
    int stage = 0;            // 0 the position, 1 the grid's size, 2 the blocks
    uint32_t pos = 0;
    std::vector<uint32_t> blk;
};
std::vector<HostSig> g_hostSigs;     // HOST: its window as it stood at each stream position the drill drew to (and at the start)
Sig g_hostFinal;                     // HOST: its window at the mark
Rx g_rx;                             // HOST: the client's signature arriving
bool g_baseGot = false;              // HOST: the client's start signature is in
uint32_t g_basePos = 0;
std::vector<uint32_t> g_baseBlk;
std::vector<uint32_t> g_tx;          // CLIENT: the markers still to send, in order
size_t g_txPos = 0;
bool g_baseQueued = false;           // CLIENT: its start signature is queued

uint64_t Now() { return ::GetTickCount64(); }
char Who() { return g_isHost ? 'H' : 'C'; }

void Enter(St s) {
    g_st = s;
    g_phaseAt = Now();
}

void Fact(const char* fmt, ...) {
    char buf[400];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    UE_LOGI("window_drill: [%c] %s", Who(), buf);
}

void End(RV::Outcome o, const char* fmt, ...) {
    if (g_ended) return;
    char buf[400];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    RV::Say(kTag, o, "%s: %s", ArmName(), buf);
    if (g_session) DM::Send(*g_session, DM::Tag::kWindow, kEnded);
    g_ended = true;
    g_st = St::Done;
}

void Invalid(const char* fmt, ...) {
    char buf[400];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    End(RV::Outcome::Invalid, "%s", buf);
}

// The next marker of this life's stream, or false when none is waiting.
bool NextToken(uint32_t& token) {
    const uint32_t waiting = DM::Count(DM::Tag::kWindow) - g_markBase - g_read;
    if (waiting == 0 || waiting > 0x80000000u) return false;
    if (waiting > DM::kRing) {   // more arrived between two ticks than the ring keeps: the signature is not whole
        Invalid("the marker ring overflowed (%u waiting)", waiting);
        return false;
    }
    token = DM::TokenAt(DM::Tag::kWindow, g_markBase + g_read);
    ++g_read;
    return true;
}

bool Overdue(const char* what) {
    if (Now() - g_phaseAt <= kBoundMs) return false;
    Invalid("%s: no event within %llu s", what, static_cast<unsigned long long>(kBoundMs / 1000));
    return true;
}

bool WorldUp(coop::net::Session& s) {
    if (OI::Backlog() != 0 || !coop::players::Registry::Get().Local() || !WS::Window() || WS::WindowKey() == 0) return false;
    if (g_isHost) {
        for (int slot = 1; slot < coop::net::kMaxPeers; ++slot)
            if (s.IsSlotWorldReady(slot)) return true;
        return false;
    }
    return coop::net_pump::HasAnnouncedWorldReady() && coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle;
}

// The object-content lane's own event for a picture handed to a slot's connection: the capture is taken, so the window's draws from
// here on are not in the picture and the stream is what carries them.
void OnContentEvent(const OCD::Event& e) {
    if (e.what == OCD::Seen::StreamOut && e.kind == coop::object_content::window_grime::kKind && e.slot >= 1) g_pictureOut = true;
}

// HOST, join arm: the joiner's picture is out. The arm acts here and not at the world-up edge: the host's own world finishes its births
// after the picture has landed, and a draw made then is made against a picture that already holds it.
bool JoinPictureOut() { return g_pictureOut && WS::Window() && WS::WindowKey() != 0; }

// The window's own dirtify, called as its timer calls it.
bool CallDirtify() {
    void* const win = WS::Window();
    void* const fn = win ? R::FindFunction(R::ClassOf(win), L"dirtify") : nullptr;
    ue_wrap::ParamFrame f(fn);
    return f.valid() && ue_wrap::Call(win, f);
}

// A point on the glass, `dx` centimetres along the window's own right.
bool GlassPoint(float dx, ue_wrap::FVector& out) {
    void* const win = WS::Window();
    ue_wrap::FVector at{};
    ue_wrap::FRotator rot{};
    if (!win || !E::TryGetActorLocation(win, at) || !E::TryGetActorRotation(win, rot)) return false;
    const float yaw = rot.Yaw * 3.14159265f / 180.f;
    out = ue_wrap::FVector{at.X + dx * std::cos(yaw), at.Y + dx * std::sin(yaw), at.Z};
    return true;
}

// A sponge made and picked up as a player's own pickup does. The pickup DESTROYS the spawned actor and the hand slot's equip makes
// a new one (the hand item, `holding_actor`), so the spawned pointer is dead from here: HeldSponge finds the hand's.
const char* PickUpSponge() {
    void* const player = coop::players::Registry::Get().Local();
    void* const cls = ue_wrap::asset_load::LoadObjectByPath(kSpongePath);
    ue_wrap::FVector at{};
    if (!player || !cls || !E::TryGetActorLocation(player, at)) return "the sponge class did not load or the player's place is unread";
    void* const sponge = E::SpawnActor(cls, {at.X, at.Y, at.Z + 60.f});
    bool collected = false;
    if (!sponge || !E::CallMainPlayerHoldObject(player, sponge, collected) || !collected)
        return "this client's own sponge could not be spawned and held";
    return nullptr;
}

// The sponge in the local hand, with water in it (the window's own verb needs `power` above 0); null while the hand's item is not made.
void* HeldSponge() {
    void* const player = coop::players::Registry::Get().Local();
    void* found[8];
    const int32_t n = player ? ue_wrap::world_instances::Find(L"prop_sponge_C", found, 8) : 0;
    for (int32_t i = 0; i < n; ++i) {
        if (!WC::HoldsActor(player, found[i])) continue;
        const int32_t power = R::FindPropertyOffset(R::ClassOf(found[i]), L"power");
        if (power < 0) return nullptr;
        const float one = 1.f;
        std::memcpy(static_cast<uint8_t*>(found[i]) + power, &one, sizeof(one));
        return found[i];
    }
    return nullptr;
}

// The window's cleanAtPoint(sponge, point). No game code calls it: a held sponge's use runs cleanOnHit, whose cleanball flies from the
// camera and calls cleanPhys with a face-indexed physics hit, which needs the player placed and aimed at the glass. It is kept because
// the arm tests the draw (the sponge's own brush through K2_DrawMaterial from the window's frame, which the hook reads), not the aim.
bool CleanAt(const ue_wrap::FVector& at) {
    void* const win = WS::Window();
    void* const fn = win ? R::FindFunction(R::ClassOf(win), L"cleanAtPoint") : nullptr;
    ue_wrap::ParamFrame f(fn);
    return fn && f.valid() && f.Set<void*>(L"sponge", g_sponge) && f.SetRaw(L"Location", &at, sizeof(at)) && ue_wrap::Call(win, f);
}

// ---- the host ----

// The host's window at its current stream position, kept once: the client's start signature is judged against the position it stood at.
bool RecordHostSig() {
    const uint32_t seq = WS::StatsNow().hostSeq;
    for (const HostSig& h : g_hostSigs)
        if (h.seq == seq) return true;
    HostSig h;
    h.seq = seq;
    if (!ReadSig(h.sig)) return false;
    g_hostSigs.push_back(std::move(h));
    return true;
}

const Sig* HostSigAt(uint32_t seq) {
    for (const HostSig& h : g_hostSigs)
        if (h.seq == seq) return &h.sig;
    return nullptr;
}

// A signature of the client's is whole: the verdict is the growth of each block's difference past its start.
void JudgeSignature(uint32_t pos, const std::vector<uint32_t>& end) {
    // The join arm is judged on the difference itself: its client's start is taken after the picture and the parked draws have landed, so
    // a start difference would hold every draw and measure nothing. Every other arm is judged on the growth past its start.
    // A client whose queue is empty and whose position is below the mark is missing draws: no signature compare says it better.
    if (static_cast<int32_t>(pos - g_markedSeq) < 0) {
        End(RV::Outcome::Fail, "the client settled with an empty queue at stream position %u, below the host's mark %u: draws %u..%u never reached its window",
            pos, g_markedSeq, pos + 1, g_markedSeq);
        return;
    }
    const bool absolute = CurrentArm() == Arm::Join;
    const Sig* const start = absolute ? nullptr : HostSigAt(g_basePos);
    if (!absolute && (!g_baseGot || !start)) {
        Invalid("the host held no window at stream position %u, where the client's picture stood (a draw the drill did not make came in)",
                g_basePos);
        return;
    }
    const size_t blocks = g_hostFinal.blk.size();
    if (pos != g_markedSeq || end.size() != blocks || (!absolute && (g_baseBlk.size() != blocks || start->blk.size() != blocks))) {
        Invalid("the signatures do not line up (client position %u, mark %u, %zu/%zu blocks)", pos, g_markedSeq, end.size(), blocks);
        return;
    }
    const Compared c = Compare(g_hostFinal, absolute ? nullptr : &start->blk, absolute ? nullptr : &g_baseBlk, end, kMargin);
    const int cols = g_hostFinal.cols;
    if (c.overCount == 0 && absolute) {
        End(RV::Outcome::Pass,
            "the joiner's window equals the host's at stream position %u: no block of the %dx%d grid (%d px blocks) differs by more than %d "
            "of 255 (largest difference %d at block %d,%d)",
            g_markedSeq, cols, g_hostFinal.rows, kBlock, kMargin, c.endMax, c.worstAt % cols, c.worstAt / cols);
        return;
    }
    if (c.overCount == 0) {
        End(RV::Outcome::Pass,
            "the client's window follows the host's at stream position %u: no block of the %dx%d grid (%d px blocks) grew past its start by "
            "more than %d of 255 (largest growth %d at block %d,%d; difference start max %d, end max %d)",
            g_markedSeq, cols, g_hostFinal.rows, kBlock, kMargin, c.worstGrowth, c.worstAt % cols, c.worstAt / cols, c.startMax, c.endMax);
        return;
    }
    if (absolute) {
        End(RV::Outcome::Fail,
            "the joiner's window differs from the host's at stream position %u: %zu of %zu blocks differ by more than %d of 255; "
            "worst blocks (col,row) +difference [0->difference]:%s",
            g_markedSeq, c.overCount, blocks, kMargin, c.worst);
        return;
    }
    End(RV::Outcome::Fail,
        "the client's window differs from the host's at stream position %u: %zu of %zu blocks grew past their start by more than %d of 255; "
        "worst blocks (col,row) +growth [start->end]:%s",
        g_markedSeq, c.overCount, blocks, kMargin, c.worst);
}

// One marker of a client's signature.
void FeedSignature(uint32_t token) {
    if (g_rx.stage == 0) {
        g_rx.pos = token;
        g_rx.stage = 1;
        return;
    }
    if (g_rx.stage == 1) {
        const Sig* const first = g_hostSigs.empty() ? nullptr : &g_hostSigs.front().sig;
        if (!first || token != first->Dims()) {
            Invalid("the client's grid (%ux%u blocks) is not the host's", token >> 16, token & 0xFFFF);
            return;
        }
        g_rx.stage = 2;
        g_rx.blk.clear();
        g_rx.blk.reserve(first->blk.size());
        return;
    }
    g_rx.blk.push_back(token);
    if (g_rx.blk.size() < g_hostSigs.front().sig.blk.size()) return;
    const uint32_t word = g_rx.word;
    g_rx.word = 0;
    g_rx.stage = 0;
    if (word == kSigBase) {
        g_baseGot = true;
        g_basePos = g_rx.pos;
        g_baseBlk.swap(g_rx.blk);
        Fact("the client's start signature is in: stream position %u", g_basePos);
        return;
    }
    JudgeSignature(g_rx.pos, g_rx.blk);
}

// The arm's draws on the host's window; true once they are all made.
bool HostActs() {
    const uint32_t before = WS::StatsNow().hostSeq;
    int want = 0;
    switch (CurrentArm()) {
    case Arm::Splotch: want = 3; break;
    case Arm::Join: want = 4; break;   // a small splotch moves a block's mean little: four make a miss show
    case Arm::Gap: want = 2; break;
    default: return true;   // the client acts
    }
    if (g_acts >= want) return true;
    if (!CallDirtify() || WS::StatsNow().hostSeq == before) {
        Invalid("the host's dirtify drew nothing (a session open, a signal playing, or the call did not run)");
        return false;
    }
    ++g_acts;
    Fact("the host's dirtify #%d drew: hostSeq %u", g_acts, WS::StatsNow().hostSeq);
    if (!RecordHostSig()) {
        Invalid("the host's window did not read");
        return false;
    }
    return g_acts >= want;
}

void TickHost(coop::net::Session& s) {
    uint32_t token = 0;
    while (g_st != St::WaitWorld && NextToken(token)) {   // before the host is armed the client's words wait in the ring
        if (g_rx.word != 0) {   // inside a signature, a marker is a number, whatever it looks like
            FeedSignature(token);
            if (g_ended) return;
            continue;
        }
        if (token == kEnded) {
            Fact("the client said its verdict -- this one stops");
            g_ended = true;
            g_st = St::Done;
            return;
        }
        if (token == kUp) {
            if (g_st == St::WaitUp) {
                Fact("the client's picture is applied");
                Enter(St::Act);
            }   // in the join arm the host is past waiting for it
        } else if (token == kActed) {
            g_actedSeen = true;   // the word can come with the up word, before this peer has left its own step
            if (g_st == St::WaitActed) Enter(St::Settle);
        } else if (token == kSigBase || (g_st == St::WaitReport && token == kReport)) {
            g_rx.word = token;
            g_rx.stage = 0;
        } else if (g_st == St::WaitReport && token == kReorderedWord) {
            Invalid("the client skipped an echo after a foreign draw (a reorder): the two windows differ by one step where the draws overlap");
            return;
        } else {
            Invalid("the client sent a word the host does not know (%08x in state %d)", token, static_cast<int>(g_st));
            return;
        }
    }
    if (g_ended) return;
    switch (g_st) {
    case St::WaitWorld:
        // The join arm draws once the joiner's picture is captured and out, while it is still on its way to the client.
        if (CurrentArm() == Arm::Join ? JoinPictureOut() : WorldUp(s)) {
            Fact("armed: arm %s", ArmName());
            if (!RecordHostSig()) {   // the window at the stream's start, which the client's first picture is judged against
                Invalid("the host's window did not read");
                return;
            }
            Enter(CurrentArm() == Arm::Join ? St::Act : St::WaitUp);
        }
        break;
    case St::WaitUp:
        Overdue("the client's picture");
        break;
    case St::Act:
        if (HostActs()) {
            const bool clientActs = CurrentArm() == Arm::DabHeld || CurrentArm() == Arm::ClientCancel;
            Enter(clientActs && !g_actedSeen ? St::WaitActed : St::Settle);
        }
        break;
    case St::WaitActed:
        Overdue("the client's word that it acted");
        break;
    case St::Settle: {
        void* const win = WS::Window();
        if (!win || !WS::Settled() || WC::SessionOpen(win)) break;
        const WS::Stats st = WS::StatsNow();
        // The stream swallowed what the hook numbered: the clients never get it. The gap arm's own left-out draw (window_drop_one) is
        // counted apart, so it is not a swallowed one.
        if (st.sent + st.devDropped != st.hostSeq) {
            End(RV::Outcome::Fail, "the host numbered %u draws and sent %llu of them (%llu left out by the dev knob)", st.hostSeq,
                static_cast<unsigned long long>(st.sent), static_cast<unsigned long long>(st.devDropped));
            return;
        }
        if (!ReadSig(g_hostFinal)) {
            Invalid("the host's window did not read");
            return;
        }
        g_markedSeq = st.hostSeq;
        if (!DM::Send(s, DM::Tag::kWindow, kMarkBase | (g_markedSeq & kMarkMask))) {
            Invalid("the host's marker did not go");
            return;
        }
        Fact("stream position %u, window of %dx%d blocks -- marked", g_markedSeq, g_hostFinal.cols, g_hostFinal.rows);
        Enter(St::WaitReport);
        break;
    }
    case St::WaitReport:
        Overdue("the client's report");
        break;
    default:
        break;
    }
}

// ---- the client ----

// A word or a signature's number for the host: queued, and sent in order a few at a time.
void Queue(uint32_t token) { g_tx.push_back(token); }

void QueueSignature(uint32_t word, uint32_t pos, const Sig& sig) {
    Queue(word);
    Queue(pos);
    Queue(sig.Dims());
    for (uint32_t b : sig.blk) Queue(b);
}

void PumpTx(coop::net::Session& s) {
    for (size_t sent = 0; g_txPos < g_tx.size() && sent < kTxPerTick; ++sent, ++g_txPos)
        if (!DM::Send(s, DM::Tag::kWindow, g_tx[g_txPos])) break;   // refused: the same one goes again next tick
    if (g_txPos == g_tx.size()) {
        g_tx.clear();
        g_txPos = 0;
    }
}

// The client's window as it first stands quiet with a picture on it, and the stream position it is at: the host judges the end against it.
void QueueBaseIfQuiet(const WS::Stats& st) {
    void* const win = WS::Window();
    if (g_baseQueued || !win || WS::AwaitingPicture() || !WS::Settled() || WC::SessionOpen(win)) return;
    Sig sig;
    if (!ReadSig(sig)) {
        Invalid("the client's window did not read");
        return;
    }
    QueueSignature(kSigBase, st.lastSeq, sig);
    g_baseQueued = true;
    Fact("the picture is applied: stream position %u (%llu pictures), start signature %dx%d blocks", st.lastSeq,
         static_cast<unsigned long long>(st.pictures), sig.cols, sig.rows);
}

// A held-sponge clean touches the glass, and the host judges a dab by the sender's place against the window's bounds. A fresh game puts
// this client at the KPP gate, far from the base: the director walks it (staged at the base anchor) to a stand a route reaches about the
// window, and the sponge is made there, since the walk drops what the hand holds. True once it stands there; the walk's end is the event.
bool StandsAtGlass() {
    if (g_atGlass) return true;
    void* const player = coop::players::Registry::Get().Local();
    void* const win = WS::Window();
    ue_wrap::FVector glass{};
    if (!player || !win || !E::TryGetActorLocation(win, glass)) {
        Invalid("the window's or the player's place did not read");
        return false;
    }
    if (!g_walk) {
        if (!g_ringBuilt) {
            g_ring = coop::director::ReachableStandpoints(player, glass, kStandRingCm, kStandpoints, kWalkReachCm);
            g_ringBuilt = true;
            g_stand = 0;
            Fact("a route reaches %zu of the %d stands about the window at (%.0f,%.0f,%.0f)", g_ring.size(), kStandpoints, glass.X, glass.Y,
                 glass.Z);
        }
        if (g_stand >= g_ring.size()) {
            Invalid("no stand about the window could be walked to");
            return false;
        }
        g_walk = coop::director::StartBackgroundWalk(g_ring[g_stand], kWalkReachCm, kWalkDeadlineS);
        if (!g_walk) {
            Invalid("the walk to the window did not start");
            return false;
        }
        return false;
    }
    const int state = g_walk->state.load();
    if (state == 2) {   // this stand was not reached: the next
        ++g_stand;
        g_walk.reset();
        return false;
    }
    if (state != 1) return false;
    g_atGlass = true;
    g_phaseAt = Now();   // the echo bound counts from the arrival, not from the walk
    ue_wrap::FVector me{}, centre{}, extent{};
    E::TryGetActorLocation(player, me);
    const bool box = E::GetActorBounds(win, true, centre, extent);
    Fact("the client stands at (%.0f,%.0f,%.0f), window origin (%.0f,%.0f,%.0f), colliding bounds %s centre (%.0f,%.0f,%.0f) half-extent "
         "(%.0f,%.0f,%.0f)", me.X, me.Y, me.Z, glass.X, glass.Y, glass.Z, box ? "read" : "unread", centre.X, centre.Y, centre.Z, extent.X,
         extent.Y, extent.Z);
    return true;
}

void ClientActs() {
    const WS::Stats st = WS::StatsNow();
    switch (CurrentArm()) {
    case Arm::DabHeld: {
        if (!StandsAtGlass()) return;
        if (st.cancelled > 0) {
            End(RV::Outcome::Fail, "the client's own held sponge's dab was cancelled (%llu cancelled): the owned test missed it",
                static_cast<unsigned long long>(st.cancelled));
            return;
        }
        if (!g_sponge) {
            if (!g_pickedUp) {
                if (const char* why = PickUpSponge()) {
                    Invalid("%s", why);
                    return;
                }
                g_pickedUp = true;
                Fact("the client picked a sponge up");
                return;
            }
            g_sponge = HeldSponge();   // the hand item is made by the equip, on a later step than the pickup call
            if (g_sponge) Fact("the client holds a sponge");
            else Overdue("the hand's sponge");
            return;
        }
        if (g_acts < 3) {
            ue_wrap::FVector at{};
            if (!GlassPoint(static_cast<float>(g_acts - 1) * 120.f, at) || !CleanAt(at)) {
                Invalid("the window's cleanAtPoint did not run");
                return;
            }
            ++g_acts;
            Fact("cleanAtPoint #%d at (%.0f,%.0f,%.0f)", g_acts, at.X, at.Y, at.Z);
            return;
        }
        // Each dab is an intent, then the host's draw of it, and its echo skipped: the third echo is the event.
        if (st.echoSkipped >= 3) {
            Fact("three dabs echoed back and skipped (%llu intents sent)", static_cast<unsigned long long>(st.sent));
            Queue(kActed);
            Enter(St::WaitMark);
        } else if (Now() - g_phaseAt > kBoundMs) {
            Invalid("the client's three dabs were not echoed: %llu of 3 (sent %llu)", static_cast<unsigned long long>(st.echoSkipped),
                    static_cast<unsigned long long>(st.sent));
        }
        return;
    }
    case Arm::ClientCancel: {
        uint32_t before = 0, after = 0;
        if (!HashWindow(before)) {
            Invalid("the client's window did not read");
            return;
        }
        if (!CallDirtify()) {
            Invalid("the client's dirtify did not run");
            return;
        }
        const WS::Stats now = WS::StatsNow();
        if (now.dirtifyRefused == st.dirtifyRefused) {
            End(RV::Outcome::Fail, "the client's own dirtify was not refused (refused %llu)", static_cast<unsigned long long>(now.dirtifyRefused));
            return;
        }
        if (!HashWindow(after) || after != before) {
            End(RV::Outcome::Fail, "the client's window changed under its refused dirtify: %08x -> %08x", before, after);
            return;
        }
        Fact("the client's dirtify was refused (%llu) and its window is unchanged (%08x)", static_cast<unsigned long long>(now.dirtifyRefused),
             after);
        Queue(kActed);
        Enter(St::WaitMark);
        return;
    }
    default:
        Enter(St::WaitMark);   // the host acts
        return;
    }
}

void TickClient(coop::net::Session& s) {
    const WS::Stats st = WS::StatsNow();
    // The gap arm's red: the want is the repair, and a client that will not ask has decided it stays behind.
    if (CurrentArm() == Arm::Gap && st.wantsSuppressed > 0) {
        End(RV::Outcome::Fail, "the client saw a gap in the stream and sent no want (window_gap_want_off): it stays behind");
        return;
    }
    // A picture taken at a position below a draw already drawn overwrote that draw: the window is wrong from here, whatever the arm.
    if (st.pictureRegressions > 0) {
        End(RV::Outcome::Fail, "the picture at stream position %u overwrote draws %u..%u already drawn", st.regressedTo, st.regressedTo + 1,
            st.regressedFrom);
        return;
    }
    uint32_t token = 0;
    while (g_st != St::Done && NextToken(token)) {
        if (token == kEnded) {
            Fact("the host said its verdict -- this one stops");
            g_ended = true;
            g_st = St::Done;
            return;
        }
        if ((token & ~kMarkMask) == kMarkBase) {
            g_markedSeq = token & kMarkMask;
            Enter(St::Settle);
        }
    }
    if (g_ended) return;
    if (g_st != St::WaitWorld) {
        QueueBaseIfQuiet(st);
        if (g_ended) return;
    }
    PumpTx(s);
    switch (g_st) {
    case St::WaitWorld:
        if (WorldUp(s)) {
            Fact("armed: arm %s", ArmName());
            Enter(St::WaitUp);
        }
        break;
    case St::WaitUp:
        if (g_baseQueued) {   // the start signature goes first: the host's up word is behind it
            Queue(kUp);
            Enter(CurrentArm() == Arm::DabHeld || CurrentArm() == Arm::ClientCancel ? St::Act : St::WaitMark);
        } else {
            Overdue("the picture");
        }
        break;
    case St::Act:
        ClientActs();
        break;
    case St::WaitMark:
        Overdue("the host's marker");
        break;
    case St::Settle: {
        void* const win = WS::Window();
        // The marker rides behind every draw the host sent, so a client whose queue is empty and whose position is not the mark's has
        // lost draws: it reports where it stands and the host judges the difference.
        if (!win || !g_baseQueued || WS::AwaitingPicture() || !WS::Settled() || WC::SessionOpen(win)) break;
        Sig sig;
        if (!ReadSig(sig)) {
            Invalid("the client's window did not read");
            return;
        }
        if (CurrentArm() == Arm::Gap && (st.gaps == 0 || st.wantsSent == 0)) {
            Invalid("no gap was seen (gaps %llu, wants %llu): window_drop_one left nothing out", static_cast<unsigned long long>(st.gaps),
                    static_cast<unsigned long long>(st.wantsSent));
            return;
        }
        // The window the arm forces: draws the host made after its picture's capture reached this client before the picture landed.
        if (CurrentArm() == Arm::Join && st.heldDraws == 0) {
            Invalid("no draw of the stream arrived while the picture was awaited: the picture landed before the host's draws (hold the "
                    "client's copy with content_hold_copy_ms)");
            return;
        }
        Fact("stream position %u, end signature %dx%d blocks, reordered %llu, echoes skipped %llu, draws held for the picture %llu",
             st.lastSeq, sig.cols, sig.rows, static_cast<unsigned long long>(st.reordered),
             static_cast<unsigned long long>(st.echoSkipped), static_cast<unsigned long long>(st.heldDraws));
        if (st.reordered > 0) Queue(kReorderedWord);
        else QueueSignature(kReport, st.lastSeq, sig);
        Enter(St::WaitReport);
        break;
    }
    case St::WaitReport:
        Overdue("the host's verdict");
        break;
    default:
        break;
    }
}

}  // namespace

void Tick(coop::net::Session* session) {
    if (CurrentArm() == Arm::Off || !session || !session->running() || !session->connected() || g_ended) return;
    if (!g_started) {
        g_started = true;
        g_session = session;
        g_isHost = coop::roster::LocalIsHost();
        DM::Enable();
        if (g_isHost && CurrentArm() == Arm::Join) {   // before the joiner is world-ready: its picture's hand-off is the arm's cue
            OCD::SetObserver(&OnContentEvent);
            g_observing = true;
        }
        g_markBase = DM::Count(DM::Tag::kWindow);
        g_read = 0;
        g_phaseAt = Now();
    }
    if (g_isHost) TickHost(*session);
    else TickClient(*session);
}

void OnDisconnect() {
    if (g_observing) OCD::SetObserver(nullptr);
    g_observing = false;
    g_pictureOut = false;
    g_started = false;
    g_ended = false;
    g_st = St::WaitWorld;
    g_acts = 0;
    g_sponge = nullptr;
    g_pickedUp = false;
    if (g_walk) coop::director::CancelBackgroundWalk(*g_walk);
    g_walk.reset();
    g_ring.clear();
    g_stand = 0;
    g_ringBuilt = g_atGlass = false;
    g_actedSeen = false;
    g_hostSigs.clear();
    g_hostFinal = Sig{};
    g_rx = Rx{};
    g_baseGot = false;
    g_basePos = 0;
    g_baseBlk.clear();
    g_tx.clear();
    g_txPos = 0;
    g_baseQueued = false;
}

}  // namespace coop::dev::window_drill

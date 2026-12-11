// coop/dev/window_drill.cpp -- see coop/dev/window_drill.h. One state machine per role: the host acts or waits for the client's word, says
// where its stream stands in a marker, and compares the client's hash of the window with its own; the client says it is up, acts, and
// answers the host's marker once its own stream has caught up.
//
// The words ride the drill marker (ReliableKind::DevDrillMarker, tag kWindow), which the ordered stream puts BEHIND every WindowDraw the host
// sent before it: when the client reads the host's marker, the draws are in its queue. The client's hash of its target is read only
// when its stream position equals the marker's, its queue is empty, no picture is awaited and no session is open on the window.

#include "coop/dev/window_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/interactables/window_draw_stream.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/actors/whiteboard.h"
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

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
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
namespace WB = ue_wrap::whiteboard_draw;
namespace OI = ue_wrap::object_index;

constexpr const char* kTag = "window-drill";
constexpr const wchar_t* kSpongePath = L"/Game/objects/prop_sponge.prop_sponge_C";
// A phase that ends on no event says INVALID after this: a time bound never decides a pass or a fail.
constexpr uint64_t kBoundMs = 300000;

// The words. The client's report is two markers, kReport and then its hash; the host's mark carries the stream position in its low bits.
constexpr uint32_t kUp = 0xA0000001, kActed = 0xA0000002, kReorderedWord = 0xA0000003, kReport = 0xA0000004, kEnded = 0xA0000005;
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
uint32_t g_hostHash = 0, g_markedSeq = 0;
bool g_actedSeen = false;              // HOST: the client said its step is done
void* g_sponge = nullptr;               // CLIENT: the sponge in the hand, once the equip made it
bool g_pickedUp = false;               // CLIENT: the pickup call was made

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
    if (DM::Count(DM::Tag::kWindow) - g_markBase <= g_read) return false;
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

// The window's pixels folded to 32 bits: the exact read of the render target, FNV-1a over its bytes.
bool HashWindow(uint32_t& out) {
    void* const win = WS::Window();
    void* const rt = win ? WC::RenderTarget(win) : nullptr;
    if (!rt) return false;
    WB::FlushRenderThread();
    std::vector<uint8_t> px;
    int32_t w = 0, h = 0;
    if (!WB::ReadTargetPixels(rt, px, w, h) || px.empty()) return false;
    uint64_t hash = 0xcbf29ce484222325ull;
    for (uint8_t b : px) hash = (hash ^ b) * 0x100000001b3ull;
    out = static_cast<uint32_t>(hash ^ (hash >> 32));
    return true;
}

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

// The window's cleanAtPoint(sponge, point): the call a thrown sponge's cleanball makes, which is what a held sponge's use ends in.
bool CleanAt(const ue_wrap::FVector& at) {
    void* const win = WS::Window();
    void* const fn = win ? R::FindFunction(R::ClassOf(win), L"cleanAtPoint") : nullptr;
    ue_wrap::ParamFrame f(fn);
    return fn && f.valid() && f.Set<void*>(L"sponge", g_sponge) && f.SetRaw(L"Location", &at, sizeof(at)) && ue_wrap::Call(win, f);
}

// ---- the host ----

// The arm's draws on the host's window; true once they are all made.
bool HostActs() {
    const uint32_t before = WS::StatsNow().hostSeq;
    int want = 0;
    switch (CurrentArm()) {
    case Arm::Splotch: case Arm::Join: want = 3; break;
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
    return g_acts >= want;
}

void TickHost(coop::net::Session& s) {
    uint32_t token = 0;
    while (NextToken(token)) {
        if (token == kEnded) {
            Fact("the client said its verdict -- this one stops");
            g_ended = true;
            g_st = St::Done;
            return;
        }
        if (g_st == St::WaitUp && token == kUp) {
            Fact("the client's picture is applied");
            Enter(St::Act);
        } else if (token == kActed) {
            g_actedSeen = true;   // the word can come with the up word, before this peer has left its own step
            if (g_st == St::WaitActed) Enter(St::Settle);
        } else if (g_st == St::WaitReport && token == kReorderedWord) {
            Invalid("the client skipped an echo after a foreign draw (a reorder): the two windows differ by one step where the draws overlap");
            return;
        } else if (g_st == St::WaitReport && token == kReport) {
            // the hash is the next marker
        } else if (g_st == St::WaitReport) {
            if (token == g_hostHash) {
                End(RV::Outcome::Pass, "the client's window holds the host's pixels (%08x) at stream position %u", token, g_markedSeq);
            } else {
                End(RV::Outcome::Fail, "the client's window differs from the host's: client %08x, host %08x at stream position %u", token,
                    g_hostHash, g_markedSeq);
            }
            return;
        }
    }
    switch (g_st) {
    case St::WaitWorld:
        if (WorldUp(s)) {
            Fact("armed: arm %s", ArmName());
            // The join arm draws from the world-ready edge on, while the client's picture is still on its way.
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
        if (!HashWindow(g_hostHash)) {
            Invalid("the host's window did not read");
            return;
        }
        g_markedSeq = st.hostSeq;
        if (!DM::Send(s, DM::Tag::kWindow, kMarkBase | (g_markedSeq & kMarkMask))) {
            Invalid("the host's marker did not go");
            return;
        }
        Fact("stream position %u, window %08x -- marked", g_markedSeq, g_hostHash);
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

void ClientActs() {
    const WS::Stats st = WS::StatsNow();
    switch (CurrentArm()) {
    case Arm::DabHeld: {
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
            DM::Send(*g_session, DM::Tag::kWindow, kActed);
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
        DM::Send(*g_session, DM::Tag::kWindow, kActed);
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
    switch (g_st) {
    case St::WaitWorld:
        if (WorldUp(s)) {
            Fact("armed: arm %s", ArmName());
            Enter(St::WaitUp);
        }
        break;
    case St::WaitUp:
        if (!WS::AwaitingPicture()) {
            Fact("the picture is applied: stream position %u (%llu pictures)", st.lastSeq, static_cast<unsigned long long>(st.pictures));
            DM::Send(s, DM::Tag::kWindow, kUp);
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
        if (!win || WS::AwaitingPicture() || !WS::Settled() || WC::SessionOpen(win) || st.lastSeq != g_markedSeq) break;
        uint32_t hash = 0;
        if (!HashWindow(hash)) {
            Invalid("the client's window did not read");
            return;
        }
        if (CurrentArm() == Arm::Gap && (st.gaps == 0 || st.wantsSent == 0)) {
            Invalid("no gap was seen (gaps %llu, wants %llu): window_drop_one left nothing out", static_cast<unsigned long long>(st.gaps),
                    static_cast<unsigned long long>(st.wantsSent));
            return;
        }
        Fact("stream position %u, window %08x, reordered %llu, echoes skipped %llu", st.lastSeq, hash,
             static_cast<unsigned long long>(st.reordered), static_cast<unsigned long long>(st.echoSkipped));
        if (st.reordered > 0) DM::Send(s, DM::Tag::kWindow, kReorderedWord);
        else {
            DM::Send(s, DM::Tag::kWindow, kReport);
            DM::Send(s, DM::Tag::kWindow, hash);
        }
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
        g_markBase = DM::Count(DM::Tag::kWindow);
        g_read = 0;
        g_phaseAt = Now();
    }
    if (g_isHost) TickHost(*session);
    else TickClient(*session);
}

void OnDisconnect() {
    g_started = false;
    g_ended = false;
    g_st = St::WaitWorld;
    g_acts = 0;
    g_sponge = nullptr;
    g_pickedUp = false;
    g_actedSeen = false;
}

}  // namespace coop::dev::window_drill

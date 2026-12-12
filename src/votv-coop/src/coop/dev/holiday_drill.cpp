// coop/dev/holiday_drill.cpp -- see coop/dev/holiday_drill.h.
//
// Every verdict is decided by an event: the client's world-ready (join, atv) or the post of its broom mirror's own check (broom), after
// the host's marker said the set was forced. A bound only says INVALID; a verdict is said where it is decided, with nothing after it.

#include "coop/dev/holiday_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/dev/explosion_drill_internal.h"  // ResolveClass, ComputeB: the witch drill's own broom fixture
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/holiday_sync.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/devices/atv.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/game_mode.h"
#include "ue_wrap/world/world_singleton.h"

#include <windows.h>

#include <cstdarg>
#include <cstdio>
#include <string>
#include <vector>

namespace coop::dev::holiday_drill {
namespace {

namespace RV = coop::rig_verdict;
namespace DM = coop::dev::drill_marker;
namespace GM = ue_wrap::game_mode;
namespace WS = ue_wrap::world_singleton;
namespace R = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;
namespace E = ue_wrap::engine;
namespace CR = coop::config_registry;
namespace XD = coop::dev::explosion_drill::detail;
using coop::net::Session;

enum class Arm : uint8_t { Off, Join, Broom, Atv };

// The words of the DevDrillMarker lane (tag kHolidays).
// host to client: the set is forced, carried in the word (kForcedBase plus the four flags as bits), sent to each slot once its world is
// ready: the client judges against it, not against what its own row says.
constexpr uint32_t kForcedBase = 0x100;
constexpr uint32_t kForcedBitsMask = 0xF;
constexpr uint32_t kReady = 2;   // client to host: sandbox is in and the broom's check watch is live: spawn
constexpr uint32_t kEnded = 3;   // either: a verdict was said, the other stops

constexpr uint64_t kBoundMs = 900000;       // the host's wait for the client's ready word (the client joins at the rig's pace)
constexpr uint64_t kBroomBoundMs = 120000;  // the client's wait for the broom's check after its ready word
constexpr float kLift = 100.f;              // the broom is let fall this far above its fixture point
constexpr const wchar_t* kBroomCls = L"car1_witch_C";
constexpr const wchar_t* kBroomPath = L"/Game/objects/car1_witch.car1_witch_C";

UE_FACT_FN(kRowHolidayDrillBroomGraph, "dev.holiday_drill", L"car1_witch_C", L"ExecuteUbergraph_car1_witch", Declared);
// The broom's begin play runs the parent, sets its meshes and waits a Delay(0); its check (story mode, or no isHalloween, ends it with
// K2_DestroyActor) is the ubergraph's resume at this entry (the latent action's linkage, car1_witch.cpp Label_15).
constexpr int32_t kBroomCheckEntry = 15;
constexpr int kTagBroomGraph = 0x484F4C42;  // 'HOLB'

Arm g_arm = Arm::Off;
bool g_armRead = false;
Session* g_session = nullptr;
bool g_started = false, g_ended = false, g_host = false;
uint32_t g_markBase = 0;

// HOST
enum class HP : uint8_t { Force, WaitReady, Done };
HP g_hp = HP::Force;
uint64_t g_hostAt = 0;
uint32_t g_told = 0;  // the slots already sent the forced word, a bit each
GM::Holidays g_forced;

// CLIENT
enum class CP : uint8_t { WaitForced, WaitWorld, Arm, WaitBroom, Done };
CP g_cp = CP::WaitForced;
uint64_t g_clientAt = 0;
bool g_watching = false;

uint64_t Now() { return ::GetTickCount64(); }

Arm CurrentArm() {
    if (!g_armRead) {
        g_armRead = true;
        const std::string v = coop::config::ResolveEnum(CR::rows::holiday_drill);
        g_arm = v == "join" ? Arm::Join : v == "broom" ? Arm::Broom : v == "atv" ? Arm::Atv : Arm::Off;
    }
    return g_arm;
}

const char* Tag() { return CurrentArm() == Arm::Join ? "holiday-join" : CurrentArm() == Arm::Broom ? "holiday-broom" : "holiday-atv"; }

void Fact(const char* fmt, ...) {
    char buf[400];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    UE_LOGI("[HOLIDAY-DRILL] [%c] %s", g_host ? 'H' : 'C', buf);
}

void MarkBase() { g_markBase = DM::Count(DM::Tag::kHolidays); }
bool PeerSaid(uint32_t word) {
    const uint32_t n = DM::Count(DM::Tag::kHolidays) - g_markBase;
    for (uint32_t k = 0; k < n; ++k)
        if (DM::TokenAt(DM::Tag::kHolidays, g_markBase + k) == word) return true;
    return false;
}

// The host's forced set heard as a word: the first marker that carries one. False until it came.
bool ForcedSet(GM::Holidays& out) {
    const uint32_t n = DM::Count(DM::Tag::kHolidays) - g_markBase;
    for (uint32_t k = 0; k < n; ++k) {
        const uint32_t t = DM::TokenAt(DM::Tag::kHolidays, g_markBase + k);
        if ((t & ~kForcedBitsMask) != kForcedBase) continue;
        out = {(t & 1u) != 0, (t & 2u) != 0, (t & 4u) != 0, (t & 8u) != 0};
        return true;
    }
    return false;
}
uint32_t ForcedWord(const GM::Holidays& h) {
    return kForcedBase | (h.halloween ? 1u : 0u) | (h.christmas ? 2u : 0u) | (h.easter ? 4u : 0u) | (h.april1st ? 8u : 0u);
}

bool SendWord(Session& s, uint32_t word) { return DM::Send(s, DM::Tag::kHolidays, word); }

// What the drill put in force and must put back on every way out: the mode (the broom's sandbox, either peer) and the host's
// flags. The row keeps the forced set until the session ends, which ends it.
struct Held {
    bool mode = false, flags = false;
    int oldMode = 0;
    GM::Holidays oldFlags;
};
Held g_held;

void Restore();

// The verdict said, the other peer told, nothing after it.
void End(RV::Outcome outcome, const char* fmt, ...) {
    char buf[400];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    RV::Say(Tag(), outcome, "%s", buf);
    if (g_session) SendWord(*g_session, kEnded);
    g_ended = true;
    Restore();
}

void* LiveGamemode() {
    void* const gm = WS::Gamemode();
    return gm && R::IsLive(gm) && ue_wrap::world_identity::KindOfWorldOf(gm) == ue_wrap::world_identity::WorldKind::Gameplay ? gm : nullptr;
}

// The sandbox mode in force, the mode it replaced kept once.
bool HoldSandbox() {
    void* const gi = WS::GameInstance();
    if (!gi) return false;
    const int old = GM::WriteTo(gi, GM::kSandbox);
    if (old < 0) return false;
    if (!g_held.mode) {
        g_held.mode = true;
        g_held.oldMode = old;
    }
    return true;
}

void Restore() {
    if (g_held.mode) {
        if (void* const gi = WS::GameInstance()) GM::WriteTo(gi, g_held.oldMode);
        g_held.mode = false;
    }
    if (g_held.flags) {
        if (void* const gm = LiveGamemode()) GM::WriteHolidays(gm, g_held.oldFlags);
        g_held.flags = false;
    }
}

// ---- the host ----

// The opposite of the host's own date's flags, forced for the session through the row; the host's gamemode takes them at once.
void HostForce() {
    void* const gm = LiveGamemode();
    GM::Holidays natural;
    if (!gm || !GM::ReadHolidays(gm, natural)) return;  // the world is not up yet: the next frame
    g_forced = {!natural.halloween, !natural.christmas, !natural.easter, !natural.april1st};
    if (CurrentArm() == Arm::Broom && !g_forced.halloween)
        return End(RV::Outcome::Invalid, "the host's own date is inside Halloween, so the opposite set has no broom flag");
    if (CurrentArm() == Arm::Atv && !g_forced.april1st)
        return End(RV::Outcome::Invalid, "the host's own date is April 1st, so the opposite set has no april1st");
    const std::string text = coop::holiday_sync::FormatSet(g_forced);
    // Kept before anything is written, and put back on every way out (End, the other peer's verdict, a disconnect).
    g_held.flags = true;
    g_held.oldFlags = natural;
    if (coop::config::SetForSession(CR::rows::world_holidays, text.c_str()) == coop::config::SetResult::Refused)
        return End(RV::Outcome::Invalid, "the session layer refused the forced set '%s'", text.c_str());
    GM::WriteHolidays(gm, g_forced);
    if (CurrentArm() == Arm::Broom && !HoldSandbox())
        return End(RV::Outcome::Invalid, "the host's mode could not be put in sandbox");
    Fact("forced '%s' over the host's own '%s'", text.c_str(), coop::holiday_sync::FormatSet(natural).c_str());
    g_hostAt = Now();
    g_hp = CurrentArm() == Arm::Broom ? HP::WaitReady : HP::Done;
}

// Each slot whose world is ready hears once that the set is forced: a marker sent before the client's drill ticks is dropped at its door.
void HostTell(Session& s) {
    for (int slot = 1; slot < coop::net::kMaxPeers; ++slot) {
        if ((g_told & (1u << slot)) || !s.IsSlotWorldReady(slot)) continue;
        if (DM::SendToSlot(s, slot, DM::Tag::kHolidays, ForcedWord(g_forced))) g_told |= 1u << slot;
    }
}

void HostSpawnBroom() {
    void* const me = coop::players::Registry::Get().Local();
    XD::Vec at{};
    const XD::Fix fix = XD::ComputeB(me, me, at);
    if (fix == XD::Fix::Wait) return;  // the player's pose is not readable yet: the next frame
    void* const cls = XD::ResolveClass(kBroomCls, kBroomPath);
    if (fix != XD::Fix::Ok || !cls) return End(RV::Outcome::Invalid, "no clear spot for the broom, or car1_witch_C is unloadable");
    if (!E::SpawnActor(cls, {at.X, at.Y, at.Z + kLift})) return End(RV::Outcome::Invalid, "the broom could not be spawned");
    Fact("the broom spawned at (%.0f,%.0f,%.0f)", at.X, at.Y, at.Z + kLift);
    g_hp = HP::Done;
}

void HostTick(Session& s) {
    if (g_hp != HP::Force) HostTell(s);
    if (g_hp == HP::Force) return HostForce();
    if (g_hp != HP::WaitReady) return;
    if (PeerSaid(kReady)) return HostSpawnBroom();
    if (Now() - g_hostAt > kBoundMs) End(RV::Outcome::Invalid, "the client never said its broom watch was live");
}

// ---- the client ----

// The join leg's whole question: against the set the host said it forced, the row this client holds from the host and the flags its
// gamemode holds must both equal it. A row that is no set, flags that differ and flags that do not read are the failure under
// test, not an invalid run.
void CheckJoin(const GM::Holidays& want) {
    namespace HS = coop::holiday_sync;
    std::string text;
    GM::Holidays row, has;
    if (!coop::config::SessionLayerValue(CR::rows::world_holidays, text))
        return End(RV::Outcome::Fail, "this client holds no host row, the host's set is '%s'", HS::FormatSet(want).c_str());
    if (HS::ParseText(text, row) != HS::Parsed::Set)
        return End(RV::Outcome::Fail, "the client's world.holidays is '%s', not a set; the host's set is '%s'", text.c_str(),
                   HS::FormatSet(want).c_str());
    if (row != want)
        return End(RV::Outcome::Fail, "the client's row is '%s', the host's set is '%s'", HS::FormatSet(row).c_str(), HS::FormatSet(want).c_str());
    if (!GM::ReadHolidays(LiveGamemode(), has))
        return End(RV::Outcome::Fail, "the client's holiday flags do not read; the host's set is '%s'", HS::FormatSet(want).c_str());
    if (has == want) return End(RV::Outcome::Pass, "the client's row and gamemode hold the host's set '%s'", HS::FormatSet(want).c_str());
    End(RV::Outcome::Fail, "the client's gamemode holds '%s', the host's set is '%s'", HS::FormatSet(has).c_str(), HS::FormatSet(want).c_str());
}

struct AtvSeen {
    bool want = false;
    int count = 0, wrong = 0;
};

void OnAtv(void* ctx, void* actor, int32_t) {
    auto& seen = *static_cast<AtvSeen*>(ctx);
    bool has = false;
    if (!ue_wrap::atv::GetApril1st(actor, has)) return;
    ++seen.count;
    if (has != seen.want) ++seen.wrong;
}

void CheckAtv(const GM::Holidays& set) {
    AtvSeen seen;
    seen.want = set.april1st;
    ue_wrap::atv::ForEachAtv(&OnAtv, &seen);
    if (seen.count == 0) return End(RV::Outcome::Invalid, "the client's world holds no ATV to read");
    if (seen.wrong == 0) return End(RV::Outcome::Pass, "%d ATV(s) hold the set's april1st (%d)", seen.count, set.april1st ? 1 : 0);
    End(RV::Outcome::Fail, "%d of %d ATV(s) do not hold the set's april1st (%d)", seen.wrong, seen.count, set.april1st ? 1 : 0);
}

sg::EntryReader g_graphEntry;

// The post of the broom's ubergraph at its check's entry, on the game thread: the check ends the broom (story mode, or no
// isHalloween) with a K2_DestroyActor inside this very entry, so a broom pending kill at this post ended itself. The other entries
// (the begin play's, the tick's, the input events) are not the check and are passed over.
void OnBroomGraphPost(const sg::Call& call) {
    if (g_ended || g_cp != CP::WaitBroom || g_host || !call.object) return;
    if (g_graphEntry.Of(call) != kBroomCheckEntry) return;
    const bool alive = R::IsLive(call.object) && (R::InternalFlagsOf(call.object) & R::slot_flags::PendingKill) == 0;
    if (alive) return End(RV::Outcome::Pass, "the client's broom mirror is alive after its own check");
    End(RV::Outcome::Fail, "the broom ended itself on the client");
}

GM::Holidays g_want;  // CLIENT: the set the host's word said it forced

void ClientTick(Session& s) {
    if (g_cp == CP::Done) return;
    if (g_cp == CP::WaitForced) {
        if (!ForcedSet(g_want)) return;
        g_cp = CP::WaitWorld;
    }
    if (g_cp == CP::WaitWorld) {
        if (!coop::net_pump::HasAnnouncedWorldReady() || !LiveGamemode()) return;
        g_cp = CP::Arm;
    }
    if (g_cp == CP::Arm) {
        if (CurrentArm() == Arm::Join) return CheckJoin(g_want);
        if (CurrentArm() == Arm::Atv) return CheckAtv(g_want);
        // The broom: the mode is the save's, the same on every peer, and its check ends it in story mode or without isHalloween.
        if (!HoldSandbox()) return End(RV::Outcome::Invalid, "the client's mode could not be put in sandbox");
        if (!g_watching) g_watching = sg::WatchName(kRowHolidayDrillBroomGraph, kTagBroomGraph, nullptr, &OnBroomGraphPost);
        sg::ResolvePendingNames();
        if (!g_watching || !sg::NameWatchLive(kRowHolidayDrillBroomGraph, kTagBroomGraph)) {
            if (g_watching && sg::NameWatchSettled(kRowHolidayDrillBroomGraph, kTagBroomGraph))
                End(RV::Outcome::Invalid, "the watch on the broom's ubergraph is dead");
            return;
        }
        if (!SendWord(s, kReady)) return;
        Fact("sandbox in, the broom's check watch live: ready");
        g_clientAt = Now();
        g_cp = CP::WaitBroom;
        return;
    }
    if (g_cp == CP::WaitBroom && Now() - g_clientAt > kBroomBoundMs)
        End(RV::Outcome::Invalid, "the host's broom never reached its check on the client");
}

void NewLife() {
    g_ended = false;
    g_hp = HP::Force;
    g_cp = CP::WaitForced;
    g_told = 0;
    MarkBase();
}

}  // namespace

void Tick(Session* session) {
    if (!session || CurrentArm() == Arm::Off || !session->running()) return;
    g_session = session;
    g_host = coop::roster::LocalIsHost();
    if (!g_started) {
        g_started = true;
        DM::Enable();
        NewLife();
    }
    if (g_ended) return;
    if (PeerSaid(kEnded)) {
        Fact("the other peer said its verdict -- this one stops");
        Restore();
        g_ended = true;
        return;
    }
    if (g_host) HostTick(*session);
    else ClientTick(*session);
}

void OnDisconnect() {
    if (CurrentArm() == Arm::Off || !g_started) return;
    Restore();
    NewLife();
}

}  // namespace coop::dev::holiday_drill

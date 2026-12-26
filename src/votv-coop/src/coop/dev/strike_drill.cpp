// coop/dev/strike_drill.cpp -- see coop/dev/strike_drill.h.

#include "coop/dev/strike_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/creatures/served_player.h"
#include "coop/dev/drill_marker.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_snapshot.h"  // IsBracketClosed: a joiner's snapshot is over
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/explosion_sync.h"
#include "coop/world/sound_catalog.h"
#include "coop/world/sound_relay.h"
#include "coop/world/spawn_authority.h"
#include "coop/world/storm_target.h"
#include "coop/world/weather_rain.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/lightning_strike.h"
#include "ue_wrap/world/world_singleton.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <optional>
#include <string>

namespace coop::dev::strike_drill {
namespace {

namespace DM = coop::dev::drill_marker;
namespace E  = ue_wrap::engine;
namespace GT = ue_wrap::game_thread;
namespace OI = ue_wrap::object_index;
namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;
using ue_wrap::FVector;
using Clock = std::chrono::steady_clock;

UE_FACT_FN(kRowStrikeBeginPlay, "dev.strike_drill", L"lightningStrike_C", L"ReceiveBeginPlay", Declared);
UE_FACT_FN(kRowPlayerAddDamage, "dev.strike_drill", L"mainPlayer_C", L"addDamage", Declared);
constexpr int kWatchTag = 0x5344524c;  // 'SDRL'

constexpr DM::Tag kTag = DM::Tag::kStrike;
// A marker's token is a coordinate's float bits or a word: a word's top half is one no finite float has.
constexpr uint32_t kHostWord = 0xFFC00000u, kGuestWord = 0xFFC10000u;
enum Word : uint32_t { kNone, kReady, kStruck, kRefused, kGoRefuse, kPass, kFail, kInvalid, kFence };

constexpr int  kStrikes = 3, kNear = 1;  // the strikes, and the one beside the client's puppet
constexpr int  kSparksWanted = 5;        // checkAmount 6 samples five times before it strikes
constexpr int  kPicks = 200, kPicksEach = 60;
constexpr auto kStartBound = std::chrono::seconds(600);  // the client's launch and join
constexpr auto kStepBound = std::chrono::seconds(60);

enum class Step { Start, Strikes, Refuse, Verdict, Done };

struct Copy {
    FVector at{};
    ue_wrap::CachedObjRef actor;
    int dissolved = 0;  // the birth seam's, during the copy's begin play
    int crystals = 0;   // born during it
};

// Game thread, but for the session pointer.
std::atomic<coop::net::Session*> g_session{nullptr};
bool g_gateAsked = false;
uint32_t g_read = 0;  // markers consumed
Step g_step = Step::Start;
int g_strike = 0;     // the strike under way
Clock::time_point g_since{};
// The host's side.
int g_slot = -1;
bool g_guestReady = false, g_struck = false, g_sent = false, g_acked = false, g_refused = false;
bool g_rainForced = false;
FVector g_asked{}, g_mark{};
// The client's side.
float g_coord[3] = {};
int g_coords = 0;
FVector g_marks[kStrikes] = {};
int g_markCount = 0;
Copy g_copies[kStrikes];
int g_copyCount = 0;
int g_fences = 0;    // the host's fences whose copies have had their turn
uint32_t g_run = 0;  // the session a posted fence belongs to
bool g_goRefuse = false;
bool g_blastRead = false;  // g_health holds the health before the explosion's damage call under way
uint32_t g_preDissolved = 0, g_sparks0 = 0, g_applied0 = 0;
int g_preCrystals = 0;
int g_ownCrystals = 0;  // born by the host's strike of this step: on sand the game bears one, so none makes the guest's zero empty
float g_health = 0.f;
int g_drops = 0;

bool On() {
    static const bool on = coop::config::ResolveEnum(::coop::config_registry::rows::strike_drill) == "on";
    return on;
}

bool IsHost(const coop::net::Session& s) { return s.role() == coop::net::Role::Host; }
char RoleOf(const coop::net::Session& s) { return IsHost(s) ? 'H' : 'C'; }

void SendWord(coop::net::Session& s, Word w) {
    DM::Send(s, kTag, (IsHost(s) ? kHostWord : kGuestWord) | w);
}

// The verdict, once: said as the rig's line by the peer that reached it and, with `tell`, sent to the other, which only
// prints that it came.
void Finish(coop::net::Session& s, Word verdict, bool tell, const char* fmt, ...) {
    if (g_step == Step::Done) return;
    g_step = Step::Done;
    char why[256];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(why, sizeof(why), fmt, args);
    va_end(args);
    using coop::rig_verdict::Outcome;
    if (tell) {
        coop::rig_verdict::Say("strike", verdict == kPass ? Outcome::Pass : verdict == kFail ? Outcome::Fail : Outcome::Invalid,
                               "[%c] %s", RoleOf(s), why);
        SendWord(s, verdict);
    } else {
        UE_LOGI("strike_drill: [%c] ended: %s", RoleOf(s), why);
    }
    if (g_rainForced) {
        g_rainForced = false;
        coop::weather_rain::DebugForceRain(false, 0.f);
    }
}

void Enter(Step step) {
    g_step = step;
    g_since = Clock::now();
}

FVector Plus(const FVector& a, float x, float y, float z) { return {a.X + x, a.Y + y, a.Z + z}; }
float Flat(const FVector& a, const FVector& b) { return std::hypot(a.X - b.X, a.Y - b.Y); }

bool ReadFlag(void* obj, const wchar_t* name, bool& out) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!R::FindBoolProperty(R::ClassOf(obj), name, off, mask)) return false;
    out = (*(static_cast<uint8_t*>(obj) + off) & mask) != 0;
    return true;
}

bool WriteFlag(void* obj, const wchar_t* name, bool value) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!R::FindBoolProperty(R::ClassOf(obj), name, off, mask)) return false;
    uint8_t& byte = *(static_cast<uint8_t*>(obj) + off);
    byte = value ? static_cast<uint8_t>(byte | mask) : static_cast<uint8_t>(byte & ~mask);
    return true;
}

void* Church() { return ue_wrap::world_singleton::Find(L"outsideChurch_C"); }

// The church's own roll, as truckLightning calls it, with its storm flag up for this one call.
bool RollInStorm(void* church) {
    void* const fn = R::FindDispatchFunctionCached(R::ClassOf(church), L"fireLightningAtPlayer");
    bool was = false;
    if (!fn || !ReadFlag(church, L"superstorm", was) || !WriteFlag(church, L"superstorm", true)) return false;
    ue_wrap::ParamFrame f(fn);
    const bool called = ue_wrap::Call(church, f);
    WriteFlag(church, L"superstorm", was);
    return called;
}

// The crystals a strike bears on sand, all of them, one born this instant included.
int CountCrystals() {
    OI::DrainAll();
    void* const cls = OI::ClassByName(L"prop_C");
    int n = 0;
    if (cls)
        OI::ForEachInstanceOfKind(cls, [](void* ctx, void* obj, int32_t) {
            const std::wstring name = ue_wrap::prop::GetPropNameString(obj);
            if (name == L"quartzCrystal" || name == L"radCrystal") ++*static_cast<int*>(ctx);
        }, &n);
    return n;
}

uint32_t Applied() {
    const coop::explosion_sync::Counters c = coop::explosion_sync::GetCounters();
    return c.applied[0] + c.applied[1] + c.applied[2];
}

// --- the strike's begin play, on both peers ----------------------------------------------------------

sg::Verdict OnStrikePre(const sg::Call& /*call*/) {
    auto* s = g_session.load(std::memory_order_acquire);
    if (s && g_step == Step::Strikes) {
        g_preDissolved = coop::explosion_sync::GetCounters().dissolved;
        g_preCrystals = CountCrystals();
    }
    return sg::Verdict::Run;
}

void OnStrikePost(const sg::Call& call) {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || g_step != Step::Strikes) return;
    FVector at{};
    if (!ue_wrap::lightning_strike::ReadLocation(call.object, at)) return;
    if (IsHost(*s)) {
        if (g_struck) return;
        g_mark = at;
        g_struck = true;
        g_ownCrystals = CountCrystals() - g_preCrystals;
        UE_LOGI("strike_drill: [H] strike %d came down at (%.0f, %.0f, %.0f): crystals born %d", g_strike, at.X, at.Y,
                at.Z, g_ownCrystals);
        return;
    }
    if (g_copyCount >= kStrikes) return;
    Copy& c = g_copies[g_copyCount++];
    c.at = at;
    c.actor.Set(call.object);
    c.dissolved = static_cast<int>(coop::explosion_sync::GetCounters().dissolved - g_preDissolved);
    c.crystals = CountCrystals() - g_preCrystals;
    UE_LOGI("strike_drill: [C] copy %d at (%.0f, %.0f, %.0f): explosions dissolved %d, crystals born %d", g_copyCount,
            at.X, at.Y, at.Z, c.dissolved, c.crystals);
}

// --- the explosion's damage call on this peer's own player --------------------------------------------

// Only a drop inside the explosion graph's own call counts: a burn or a fall after it is no second hit.
bool IsBlastOnMe(const sg::Call& call) {
    return call.callerFunction && call.object == coop::players::Registry::Get().Local() &&
           R::NameEquals(R::NameOf(call.callerFunction), L"ExecuteUbergraph_explosion");
}

sg::Verdict OnDamagePre(const sg::Call& call) {
    if (IsBlastOnMe(call)) g_blastRead = ue_wrap::vitals::Read(ue_wrap::vitals::Field::Health, &g_health);
    return sg::Verdict::Run;
}

void OnDamagePost(const sg::Call& call) {
    float health = 0.f;
    if (!IsBlastOnMe(call) || !g_blastRead || !ue_wrap::vitals::Read(ue_wrap::vitals::Field::Health, &health)) return;
    g_blastRead = false;
    if (health >= g_health - 0.5f) return;
    ++g_drops;
    UE_LOGI("strike_drill: [%c] the explosion's damage call: health %.1f -> %.1f",
            coop::spawn_authority::IsActiveClientSession() ? 'C' : 'H', g_health, health);
}

// --- the host's side ----------------------------------------------------------------------------------

bool Ground(const FVector& at, float above, float below, ue_wrap::trace::Hit& hit) {
    void* const local = coop::players::Registry::Get().Local();
    return ue_wrap::trace::LineHitStatDyn(local, Plus(at, 0.f, 0.f, above), Plus(at, 0.f, 0.f, -below), &hit) &&
           hit.blocked;
}

// A spot 5 m from `centre` on ground near its height.
bool GroundNear(const FVector& centre, FVector& out) {
    for (int i = 0; i < 8; ++i) {
        const float a = 0.7854f * static_cast<float>(i);
        ue_wrap::trace::Hit hit;
        if (Ground(Plus(centre, 500.f * std::cos(a), 500.f * std::sin(a), 0.f), 500.f, 1000.f, hit) &&
            std::fabs(hit.point.Z - centre.Z) < 250.f) {
            out = hit.point;
            return true;
        }
    }
    return false;
}

// The sand spot nearest to `from`, at least 30 m from the client's puppet, on a grid of 40 m over the map; the ground's
// materials are counted into one line, so a map without sand is told from a trace that reads none.
bool SandSpot(const FVector& from, const FVector& guest, FVector& out) {
    constexpr float kStepCm = 4000.f;
    constexpr int kReach = 20;  // steps to each side: 800 m
    std::map<std::wstring, int> seen;
    float best = -1.f;
    for (int x = -kReach; x <= kReach; ++x) {
        for (int y = -kReach; y <= kReach; ++y) {
            ue_wrap::trace::Hit hit;
            if (!Ground({x * kStepCm, y * kStepCm, from.Z}, 50000.f, 50000.f, hit)) {
                ++seen[L"(no ground)"];
                continue;
            }
            const std::wstring name = hit.physMaterial ? R::ToString(R::NameOf(hit.physMaterial)) : L"(none)";
            ++seen[name];
            const float off = Flat(hit.point, from);
            if (name != L"sand" || Flat(hit.point, guest) < 3000.f || (best >= 0.f && off >= best)) continue;
            best = off;
            out = hit.point;
        }
    }
    std::wstring line;
    for (const auto& [name, n] : seen) line += L" " + name + L"=" + std::to_wstring(n);
    UE_LOGI("strike_drill: [H] the ground over the map:%ls; the nearest sand is %.0f cm away", line.c_str(), best);
    return best >= 0.f;
}

void* GuestBody() {
    coop::RemotePlayer* rp = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(g_slot));
    return (rp && rp->valid() && rp->HasPose()) ? rp->GetActor() : nullptr;
}

// An analyzer of the game's, with its samples straight under it, five of them, and a sure strike after.
bool BearAnalyzer(const FVector& at) {
    void* const cls = OI::ClassByName(L"lightningHeightAnalyzer_C");
    if (!cls) return false;
    const int32_t search = R::FindPropertyOffset(cls, L"search");
    const int32_t amount = R::FindPropertyOffset(cls, L"checkAmount");
    const int32_t chance = R::FindPropertyOffset(cls, L"chance");
    if (search < 0 || amount < 0 || chance < 0) return false;
    uint8_t* const actor = static_cast<uint8_t*>(E::BeginDeferredSpawn(cls, at, {}));
    if (!actor) return false;
    *reinterpret_cast<float*>(actor + search) = 0.f;
    *reinterpret_cast<int32_t*>(actor + amount) = kSparksWanted + 1;
    *reinterpret_cast<float*>(actor + chance) = 1.f;
    return E::FinishDeferredSpawn(actor, at, {});
}

void Bear(coop::net::Session& s) {
    g_struck = g_sent = g_acked = false;
    g_since = Clock::now();
    void* const local = coop::players::Registry::Get().Local();
    void* const guest = GuestBody();
    FVector me{}, them{}, at{};
    if (!local || !guest || !E::TryGetActorLocation(local, me) || !E::TryGetActorLocation(guest, them))
        return Finish(s, kInvalid, true, "strike %d: a player's place did not read", g_strike);
    const bool found = g_strike == 0      ? SandSpot(me, them, at)
                       : g_strike == kNear ? GroundNear(them, at)
                                           : GroundNear(me, at);
    if (!found) return Finish(s, kInvalid, true, "strike %d: no spot to strike was found", g_strike);
    g_asked = at;
    UE_LOGI("strike_drill: [H] strike %d asked at (%.0f, %.0f, %.0f)", g_strike, at.X, at.Y, at.Z);
    if (!BearAnalyzer(at)) Finish(s, kInvalid, true, "strike %d: the analyzer did not spawn", g_strike);
}

// Where the host's strike came down, to the client, behind the strike's own message.
void SendMark(coop::net::Session& s) {
    if (Flat(g_mark, g_asked) > 800.f)
        return Finish(s, kInvalid, true, "strike %d came down %.0f cm from the point asked: a rod or a scatter took it",
                      g_strike, Flat(g_mark, g_asked));
    for (const float v : {g_mark.X, g_mark.Y, g_mark.Z}) {
        uint32_t bits = 0;
        std::memcpy(&bits, &v, sizeof(bits));
        DM::Send(s, kTag, bits);
    }
    SendWord(s, kFence);
    g_sent = true;
}

// Steps 4 and 5: the pick asked without a roll, then one roll of the church's picked for the client.
void HostRoll(coop::net::Session& s) {
    int mine = 0, theirs = 0;
    for (int i = 0; i < kPicks; ++i) {
        const std::optional<uint8_t> slot = coop::storm_target::PickSlot(s);
        if (slot == coop::players::kPeerIdHost) ++mine;
        else if (slot == g_slot) ++theirs;
    }
    UE_LOGI("strike_drill: [H] %d picks: the host %d, slot %d %d", kPicks, mine, g_slot, theirs);
    if (mine < kPicksEach || theirs < kPicksEach)
        return Finish(s, kFail, true, "of %d picks the host got %d and the client %d, each wants %d", kPicks, mine,
                      theirs, kPicksEach);
    void* const church = Church();
    if (!church) return Finish(s, kInvalid, true, "no church for the host's roll");
    coop::storm_target::DevForceNextPick(static_cast<uint8_t>(g_slot));
    const unsigned long long before = coop::served_player::Answered();
    if (!RollInStorm(church)) return Finish(s, kInvalid, true, "the host's roll did not run");
    const unsigned long long answered = coop::served_player::Answered() - before;
    if (answered < 1)
        return Finish(s, kFail, true, "the roll picked for slot %d answered no player read with its puppet", g_slot);
    // No verdict from this: whether a box overlap of pawns, as a protection volume asks, finds a puppet.
    void* const guest = GuestBody();
    FVector them{};
    if (guest && E::TryGetActorLocation(guest, them)) {
        constexpr uint8_t kPawn[1] = {2};
        void* found[16] = {};
        int32_t count = 0;
        const bool asked = ue_wrap::trace::BoxOverlapActors(coop::players::Registry::Get().Local(), them,
                                                            {100.f, 100.f, 150.f}, kPawn, 1, nullptr, 0, found, 16,
                                                            &count);
        bool in = false;
        for (int32_t i = 0; i < count; ++i) in = in || found[i] == guest;
        UE_LOGI("strike_drill: [H] a box overlap of pawns at the client's puppet %s it (asked=%d, %d pawn(s))",
                in ? "finds" : "does not find", asked ? 1 : 0, count);
    }
    Finish(s, kPass, true, "three strikes crossed, the client's roll was refused and the host's answered %llu read(s)",
           answered);
}

void HostStart(coop::net::Session& s) {
    if (!g_guestReady) return;
    g_slot = -1;
    for (int slot = 1; slot < static_cast<int>(coop::players::kMaxPeers) && g_slot < 0; ++slot)
        if (s.IsSlotWorldReady(slot) && coop::prop_snapshot::IsBracketClosed(slot)) g_slot = slot;
    if (g_slot < 0 || !GuestBody() || !coop::sound_catalog::Ready()) return;
    void* const church = Church();
    if (!church) return;
    bool storm = false, angry = false;
    if (!ReadFlag(church, L"superstorm", storm) || !ReadFlag(church, L"angry", angry))
        return Finish(s, kInvalid, true, "the church's storm flags did not read");
    if (storm || angry) return Finish(s, kInvalid, true, "the church is in a superstorm or angry: it throws its own");
    if (!coop::weather_rain::DebugForceRain(true, 1.f)) return Finish(s, kInvalid, true, "the rain did not force");
    g_rainForced = true;
    g_strike = 0;
    Enter(Step::Strikes);
    Bear(s);
}

void TickHost(coop::net::Session& s) {
    switch (g_step) {
    case Step::Start: HostStart(s); return;
    case Step::Strikes:
        if (!g_struck) return;
        if (g_strike == 0 && g_ownCrystals < 1)
            return Finish(s, kInvalid, true, "the strike on sand bore the host no crystal, so the guest's none says nothing");
        if (!g_sent) return SendMark(s);
        if (!g_acked) return;
        if (++g_strike < kStrikes) return Bear(s);
        SendWord(s, kGoRefuse);
        Enter(Step::Refuse);
        return;
    case Step::Refuse:
        if (g_refused) HostRoll(s);
        return;
    default: return;
    }
}

// --- the client's side --------------------------------------------------------------------------------

void Baseline() {
    g_sparks0 = coop::sound_relay::GetCounts().playedSparks;
    g_applied0 = Applied();
    g_drops = 0;
    g_since = Clock::now();
}

// The strike under way, judged as soon as each of its facts is in: its copy, the host's mark, and for the near one the
// end of the copy's life, by when the host's blast has done what it does. A fence passed with no copy fails it.
void JudgeStrike(coop::net::Session& s) {
    if (g_strike >= g_copyCount) {
        if (g_fences > g_strike)
            Finish(s, kFail, true, "strike %d: the host's fence passed and no copy had run", g_strike);
        return;
    }
    Copy& c = g_copies[g_strike];
    if (c.dissolved != 0 || c.crystals != 0)
        return Finish(s, kFail, true, "strike %d: the copy dissolved %d explosion(s) of its own and bore %d crystal(s)",
                      g_strike, c.dissolved, c.crystals);
    const uint32_t blasts = Applied() - g_applied0;
    if (g_strike == kNear && (blasts > 1 || g_drops > 1))
        return Finish(s, kFail, true, "the near strike: %u host explosion(s), %d damaging call(s)", blasts, g_drops);
    if (g_strike >= g_markCount) return;
    const float off = Flat(c.at, g_marks[g_strike]);
    if (off > 100.f) return Finish(s, kFail, true, "strike %d: the copy stands %.0f cm from the mark", g_strike, off);
    const uint32_t sparks = coop::sound_relay::GetCounts().playedSparks - g_sparks0;
    if (sparks < static_cast<uint32_t>(kSparksWanted))
        return Finish(s, kFail, true, "strike %d: %u spark(s) heard, %d wanted", g_strike, sparks, kSparksWanted);
    if (g_strike == kNear) {
        if (c.actor.Get()) return;
        if (blasts != 1 || g_drops != 1)
            return Finish(s, kFail, true, "the near strike: %u host explosion(s), %d damaging call(s)", blasts, g_drops);
    }
    UE_LOGI("strike_drill: [C] strike %d holds: %.0f cm from the mark, %u spark(s), %u host explosion(s), %d damaging "
            "call(s)", g_strike, off, sparks, blasts, g_drops);
    ++g_strike;
    Baseline();
    SendWord(s, kStruck);
    if (g_strike == kStrikes) Enter(Step::Refuse);
}

// Step 3: this copy's own church rolls in a storm, and must be refused.
void GuestRoll(coop::net::Session& s) {
    void* const church = Church();
    if (!church) return Finish(s, kInvalid, true, "no church for the client's roll");
    const uint64_t before = coop::spawn_authority::RefusalCount("outsideChurch.fireLightningAtPlayer");
    if (!RollInStorm(church)) return Finish(s, kInvalid, true, "the client's roll did not run");
    const uint64_t refused = coop::spawn_authority::RefusalCount("outsideChurch.fireLightningAtPlayer") - before;
    if (refused != 1) return Finish(s, kFail, true, "the client's own roll was refused %llu time(s), not once",
                                    static_cast<unsigned long long>(refused));
    UE_LOGI("strike_drill: [C] this copy's own church roll was refused");
    SendWord(s, kRefused);
    Enter(Step::Verdict);
}

void TickClient(coop::net::Session& s) {
    const bool soundsReady = coop::sound_catalog::Ready();
    if (g_step == Step::Start) {
        if (!soundsReady || !coop::net_pump::HasAnnouncedWorldReady() ||
            coop::join_progress::CurrentPhase() != coop::join_progress::Phase::Idle ||
            !ue_wrap::vitals::Read(ue_wrap::vitals::Field::Health, &g_health))
            return;
        Enter(Step::Strikes);
        Baseline();
        SendWord(s, kReady);
        return;
    }
    if (g_step == Step::Strikes) JudgeStrike(s);
    else if (g_step == Step::Refuse && g_goRefuse) GuestRoll(s);
}

// --- both ---------------------------------------------------------------------------------------------

void OnWord(coop::net::Session& s, uint32_t w) {
    switch (w) {
    case kReady:    g_guestReady = true; break;
    case kStruck:   g_acked = true; break;
    case kRefused:  g_refused = true; break;
    case kGoRefuse: g_goRefuse = true; break;
    // The strike's own Apply was posted as its message arrived, ahead of this word: a task posted now runs behind it.
    case kFence:    GT::Post([run = g_run] { if (run == g_run) ++g_fences; }); break;
    case kPass:
    case kFail:
    case kInvalid:  Finish(s, static_cast<Word>(w), false, "the other peer's verdict"); break;
    default: break;
    }
}

void ReadMarkers(coop::net::Session& s) {
    const uint32_t wordBase = IsHost(s) ? kGuestWord : kHostWord;
    while (g_read < DM::Count(kTag)) {
        const uint32_t token = DM::TokenAt(kTag, g_read++);
        if ((token & 0xFFFF0000u) == wordBase) {
            OnWord(s, token & 0xFFFFu);
            continue;
        }
        if (IsHost(s)) continue;
        std::memcpy(&g_coord[g_coords], &token, sizeof(token));
        if (++g_coords < 3) continue;
        g_coords = 0;
        if (g_markCount < kStrikes) g_marks[g_markCount++] = {g_coord[0], g_coord[1], g_coord[2]};
    }
}

}  // namespace

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_gateAsked || !On()) return;
    g_gateAsked = true;
    DM::Enable();
    if (!sg::WatchName(kRowStrikeBeginPlay, kWatchTag, &OnStrikePre, &OnStrikePost) ||
        !sg::WatchName(kRowPlayerAddDamage, kWatchTag, &OnDamagePre, &OnDamagePost))
        UE_LOGE("strike_drill: the script gate refused a watch -- the drill cannot run");
}

void Tick() {
    if (!On()) return;
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running() || !s->connected() || g_step == Step::Done) return;
    if (g_since == Clock::time_point{}) g_since = Clock::now();
    ReadMarkers(*s);
    if (g_step == Step::Done) return;
    if (IsHost(*s)) TickHost(*s);
    else TickClient(*s);
    if (g_step == Step::Done) return;
    if (Clock::now() - g_since > (g_step == Step::Start ? kStartBound : kStepBound))
        Finish(*s, kInvalid, true, "step %d, strike %d: what it waits for did not come in time",
               static_cast<int>(g_step), g_strike);
}

void OnDisconnect() {
    g_read = On() ? DM::Count(kTag) : 0;
    g_step = Step::Start;
    g_since = {};
    g_strike = 0;
    g_slot = -1;
    g_guestReady = g_struck = g_sent = g_acked = g_refused = g_goRefuse = false;
    g_rainForced = g_blastRead = false;
    g_coords = g_markCount = g_copyCount = g_fences = 0;
    ++g_run;
    for (Copy& c : g_copies) c.actor.Reset();
}

}  // namespace coop::dev::strike_drill

// coop/creatures/served_player.cpp -- see coop/creatures/served_player.h.

#include "coop/creatures/served_player.h"

#include "coop/creatures/creature_class.h"  // IsRufus
#include "coop/creatures/family_prop.h"  // HostEidOf: the murder kerfur, a creature on the prop lanes
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"

#include "ue_wrap/actors/ambient_creature.h"
#include "ue_wrap/actors/kerfur.h"
#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/core/ufunction_hook.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"  // ReadMainPlayerRagdollState
#include "ue_wrap/facts/function_row.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <limits>
#include <optional>
#include <unordered_map>
#include <vector>

namespace coop::served_player {
namespace {

namespace E  = ue_wrap::engine;
namespace K  = ue_wrap::kerfur;
namespace P  = ue_wrap::profile;
namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;
namespace UH = ue_wrap::ufunction_hook;

UE_FACT_FN(kRowGetMainPlayer, "served_player", L"lib_C", L"getMainPlayer", Declared);
UE_FACT_FN(kRowGetPlayerCharacter, "served_player", L"GameplayStatics", L"GetPlayerCharacter", Declared);
UE_FACT_FN(kRowGetPlayerPawn, "served_player", L"GameplayStatics", L"GetPlayerPawn", Declared);
UE_FACT_FN(kRowGetPlayerCamera, "served_player", L"GameplayStatics", L"GetPlayerCameraManager", Declared);
constexpr int kTagMainPlayer = 0x53505001;  // 'SPP' 1

std::atomic<coop::net::Session*> g_session{nullptr};

struct Rec {
    R::SlotId idx;
    uint8_t slot;
    uint8_t seams;
    ue_wrap::FVector anchor{};  // a nearest record's point (slot kNearestSlot)
    bool fromRobot = false;     // a nearest record measured from where its robot is at each read, not from `anchor`
    Pick pick{};                // [dev] a nearest record's reads
};
std::unordered_map<void*, Rec> g_records;
// The acts that stand, innermost last, each with the record its robot had.
struct Act {
    void* robot;
    std::optional<Rec> before;
};
std::vector<Act> g_acts;
unsigned long long g_answered = 0;

// A look record: kept apart, so that nothing said of the records above says it of these.
struct LookRec {
    R::SlotId idx;
    uint8_t slot;
    uint8_t seams;
};
std::unordered_map<void*, LookRec> g_looks;
constexpr uint8_t kLookSeams = kPlayerPawn | kPlayerCamera;

// A native player-0 read, post-hooked: the result is rewritten when the calling object is a robot served
// through this seam.
struct NativeSeam {
    const ue_wrap::facts::Function* row;
    uint8_t                   bit;
    UH::PostNativeCallback    cb;
    void*                     fn = nullptr;
    bool                      installed = false;
    bool                      refused = false;   // this build lacks it, or the hook table is full: final
    bool                      armed = false;
};

// The getMainPlayer gate watch, registered and resolved once, at Install, and retired until a record needs
// it: a re-watch re-enables the resolved slot, so the verb that recorded the robot runs with it live. Refused
// for good when it cannot live.
bool g_mainPrimed = false;
bool g_mainWatched = false;
bool g_mainRefused = false;

bool Running() {
    auto* s = g_session.load(std::memory_order_acquire);
    return s && s->running();
}

bool OnHost() {
    auto* s = g_session.load(std::memory_order_acquire);
    return s && s->running() && s->role() == coop::net::Role::Host;
}

void* PawnOf(uint8_t slot) {
    coop::RemotePlayer* rp = coop::players::Registry::Get().Puppet(slot);
    return (rp && rp->valid() && rp->HasPose()) ? rp->GetActor() : nullptr;
}

float Dist2(void* a, const ue_wrap::FVector& p) {
    ue_wrap::FVector q{};
    if (!a || !E::TryGetActorLocation(a, q)) return std::numeric_limits<float>::max();
    return (p.X - q.X) * (p.X - q.X) + (p.Y - q.Y) * (p.Y - q.Y) + (p.Z - q.Z) * (p.Z - q.Z);
}

// A nearest record's answer, picked at the read: the posed client puppet nearer `at` than the host's own body, its
// slot in `chosen`, or null when the host's is the nearest or nobody lives (the read then stays as written; `chosen` is
// left).
void* NearestPawn(const ue_wrap::FVector& at, uint8_t& chosen) {
    const std::optional<uint8_t> slot = NearestSlot(at);
    if (!slot || *slot == coop::players::kPeerIdHost) return nullptr;
    chosen = *slot;
    return PawnOf(*slot);
}

// Whether `robot` is served through `seam`; `pawn` is its client's body, null while that body is absent (a
// puppet respawning, not yet posed). Drops a dead robot's record.
bool Served(void* robot, uint8_t seam, void*& pawn) {
    pawn = nullptr;
    auto it = g_records.find(robot);
    if (it == g_records.end() || !(it->second.seams & seam)) return false;
    if (!R::IsLiveAt(robot, it->second.idx)) {
        g_records.erase(it);
        return false;
    }
    Rec& rec = it->second;
    if (rec.slot != kNearestSlot) {
        pawn = PawnOf(rec.slot);
        return true;
    }
    ue_wrap::FVector at = rec.anchor;
    if (rec.fromRobot && !E::TryGetActorLocation(robot, at)) return true;  // the read stays as written
    uint8_t chosen = coop::players::kPeerIdHost;
    pawn = NearestPawn(at, chosen);
    rec.pick = Pick{chosen, rec.pick.count + 1};
    return true;
}

// The puppet a look record of `looker` answers `seam` with, or null: no record, no such seam in it, or no posed puppet
// here. Drops a dead object's record.
void* LookedAt(void* looker, uint8_t seam) {
    auto it = g_looks.find(looker);
    if (it == g_looks.end() || !(it->second.seams & seam)) return nullptr;
    if (!R::IsLiveAt(looker, it->second.idx)) {
        g_looks.erase(it);
        return nullptr;
    }
    return PawnOf(it->second.slot);
}

// An absent body leaves the read as written: the Blueprint reads through what these return, and a null
// would fault its next read.
void AnswerNative(void* source, uint8_t seam) {
    if (!source) return;
    void* pawn = nullptr;
    const bool served = Served(source, seam, pawn);
    if (!served) pawn = LookedAt(source, seam);
    if (!pawn) return;
    if (void* r = UH::CurrentResult()) {
        *static_cast<void**>(r) = pawn;
        if (served) ++g_answered;
    }
}

void OnCharacterPost(void* /*context*/, void* source, void* /*result*/) { AnswerNative(source, kPlayerCharacter); }
void OnPawnPost(void* /*context*/, void* source, void* /*result*/) { AnswerNative(source, kPlayerPawn); }
// The puppet stands for the camera manager: what is served only asks it for its location. The walking mannequin hooks
// this native too (coop/creatures/walker_target); each hook answers its own callers and passes the other's.
void OnCameraPost(void* /*context*/, void* source, void* /*result*/) { AnswerNative(source, kPlayerCamera); }

NativeSeam g_gpc{&kRowGetPlayerCharacter, kPlayerCharacter, &OnCharacterPost};
NativeSeam g_gpp{&kRowGetPlayerPawn, kPlayerPawn, &OnPawnPost};
NativeSeam g_gpcm{&kRowGetPlayerCamera, kPlayerCamera, &OnCameraPost};

// lib.getMainPlayer(__WorldContext, out AsMain Player): the library's default object runs the body, so the
// calling robot is the caller frame's object. Of a served Omega's calls only the disc insert reads the one it
// serves (ue_wrap::kerfur::IsInsertPlayerRead, by the variable its out argument writes); murder mode's, the
// petting's and loadHoldItem's (a function nothing calls) read player 0 as written. An insert read is answered in
// full, as the body would: the out parameter is the only thing it writes -- null while the client's body is
// absent, which takes the insert's own refusal rather than the host's hand. A walking mannequin and the murder
// kerfur read it for one flag with no test of their own, so every read of theirs is answered and keeps the host's
// while that body is absent. Every read of a Rufus's is answered too, with nobody while the body is absent.
sg::Verdict OnMainPlayerPre(const sg::Call& c) {
    if (g_records.empty() || !c.callerObject) return sg::Verdict::Run;
    void* pawn = nullptr;
    if (!Served(c.callerObject, kMainPlayer, pawn)) return sg::Verdict::Run;
    static void*   sFn = nullptr;
    static int32_t sOutOff = -1;
    if (c.function != sFn) {
        sFn = c.function;
        sOutOff = R::FindParamOffset(c.function, L"AsMain Player");
    }
    uint8_t* out = sOutOff >= 0 ? sg::OutParamPtr(c, sOutOff) : nullptr;
    if (!out) return sg::Verdict::Run;
    if (ue_wrap::ambient_creature::IsWalker(c.callerObject) ||
        coop::family_prop::HostEidOf(c.callerObject) != coop::element::kInvalidId) {
        if (!pawn) return sg::Verdict::Run;
    } else if (coop::creature_class::IsRufus(c.callerObject)) {
        // With nobody for a body that is absent: it may be holding the guest, and the host's player would be hurt in its place.
    } else if (!K::IsInsertPlayerRead(c.callerFunction, c.callerLocals, out)) {
        return sg::Verdict::Run;
    }
    *reinterpret_cast<void**>(out) = pawn;
    ++g_answered;
    return sg::Verdict::Cancel;
}

bool MainLive() { return sg::NameWatchLive(kRowGetMainPlayer, kTagMainPlayer); }

// Refused for good: the gate took no watch, or took it and a class judged later lacks the function. Read where
// it is used, never a copy taken at install.
bool MainDead() { return g_mainRefused || (g_mainWatched && !MainLive()); }

uint8_t RefusedSeams() {
    return static_cast<uint8_t>((g_gpc.refused ? kPlayerCharacter : 0) | (g_gpp.refused ? kPlayerPawn : 0) |
                                (g_gpcm.refused ? kPlayerCamera : 0) | (MainDead() ? kMainPlayer : 0));
}

// A robot one of whose seams will not answer serves no one: answered through some reads and not others, it
// would judge its approach by the client and walk to the host.
void DropRecordsNeeding(uint8_t seams) {
    for (auto it = g_records.begin(); it != g_records.end();) {
        if (it->second.seams & seams) it = g_records.erase(it);
        else ++it;
    }
    for (auto it = g_looks.begin(); it != g_looks.end();) {
        if (it->second.seams & seams) it = g_looks.erase(it);
        else ++it;
    }
}

void RefuseMain(const char* why) {
    g_mainRefused = true;
    UE_LOGE("served_player: the getMainPlayer seam is refused (%s) -- a robot reading through it serves no client "
            "for the rest of this process", why);
    DropRecordsNeeding(kMainPlayer);
}

// Register the watch, live at the call, asked again on the next call while the gate refuses it. UpdateArm retires
// it once no record needs it.
void PrimeMain() {
    if (g_mainPrimed || g_mainRefused) return;
    if (!g_mainWatched &&
        !(g_mainWatched = sg::WatchName(kRowGetMainPlayer, kTagMainPlayer, &OnMainPlayerPre, nullptr))) {
        RefuseMain("its watch was refused");
        return;
    }
    g_mainPrimed = true;
    UE_LOGI("served_player: the getMainPlayer watch is registered -- enabled while a served robot reads through it");
}

void InstallSeam(NativeSeam& seam) {
    if (seam.installed || seam.refused) return;
    const ue_wrap::facts::Resolved resolved = ue_wrap::facts::Resolve(*seam.row);
    seam.fn = resolved.Fn();
    if (!seam.fn || !UH::InstallPostHook(resolved, seam.cb, /*armed=*/false)) {
        seam.refused = true;
        UE_LOGE("served_player: the %ls seam did not install -- a robot reading through it serves no client for the "
                "rest of this process", seam.row->Name());
        DropRecordsNeeding(seam.bit);
        return;
    }
    seam.installed = true;
}

void ArmSeam(NativeSeam& seam, bool want) {
    if (!seam.installed || seam.armed == want) return;
    if (UH::SetArmed(seam.fn, seam.cb, want)) seam.armed = want;
}

uint8_t WantedSeams() {
    uint8_t want = 0;
    for (const auto& kv : g_records) want |= kv.second.seams;
    for (const auto& kv : g_looks) want |= kv.second.seams;
    return want;
}

// Each seam follows the records that need it: armed, or watched, while one lives.
void UpdateArm() {
    // A class judged to lack getMainPlayer after the registration kills the watch with no callback to us: read here, on
    // every serve and every tick while a watch stands, so the records it was for drop as a refused registration drops them.
    if (g_mainWatched && !g_mainRefused && !MainLive()) RefuseMain("judged dead after registration");
    if (g_mainPrimed) {
        const bool need = (WantedSeams() & kMainPlayer) != 0;
        if (need && !g_mainWatched) {
            g_mainWatched = sg::WatchName(kRowGetMainPlayer, kTagMainPlayer, &OnMainPlayerPre, nullptr);
            if (!g_mainWatched || !MainLive()) RefuseMain("its resolved watch did not come back live");
        } else if (!need && g_mainWatched) {
            sg::UnwatchName(kRowGetMainPlayer, kTagMainPlayer, &OnMainPlayerPre, nullptr);
            g_mainWatched = false;
        }
    }
    const uint8_t want = WantedSeams();
    ArmSeam(g_gpc, (want & kPlayerCharacter) != 0);
    ArmSeam(g_gpp, (want & kPlayerPawn) != 0);
    ArmSeam(g_gpcm, (want & kPlayerCamera) != 0);
}

}  // namespace

std::optional<uint8_t> NearestSlot(const ue_wrap::FVector& at, bool (*counts)(uint8_t slot)) {
    auto& reg = coop::players::Registry::Get();
    void* const host = reg.Local();
    std::optional<uint8_t> found;
    float best = std::numeric_limits<float>::max();
    if ((!counts || counts(coop::players::kPeerIdHost)) && HostAlive(host)) {
        found = coop::players::kPeerIdHost;
        best = Dist2(host, at);
    }
    for (int slot = 1; slot < static_cast<int>(coop::players::kMaxPeers); ++slot) {
        const uint8_t peer = static_cast<uint8_t>(slot);
        void* const p = PawnOf(peer);
        if (!p || reg.LifeOf(peer) != coop::players::PuppetLife::Alive || (counts && !counts(peer))) continue;
        if (const float d = Dist2(p, at); d < best) { best = d; found = peer; }
    }
    return found;
}

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (!Running()) return;
    const bool host = OnHost();  // a guest never records a served robot: its seams are the two a look record reads
    if (host) PrimeMain();
    if ((!host || g_gpc.installed || g_gpc.refused) && (g_gpp.installed || g_gpp.refused) &&
        (g_gpcm.installed || g_gpcm.refused))
        return;
    void* statics = R::FindClass(P::name::GameplayStaticsClass);
    if (!statics) return;  // the engine class resolves at boot; asked again next call
    if (host) InstallSeam(g_gpc);
    InstallSeam(g_gpp);
    InstallSeam(g_gpcm);
}

bool SeamsReady(uint8_t seams) {
    if ((seams & kPlayerCharacter) && !g_gpc.installed) return false;
    if ((seams & kPlayerPawn) && !g_gpp.installed) return false;
    if ((seams & kPlayerCamera) && !g_gpcm.installed) return false;
    if ((seams & kMainPlayer) && (!g_mainPrimed || MainDead())) return false;
    return true;
}

bool SeamsRefused(uint8_t seams) { return (seams & RefusedSeams()) != 0; }

bool HostAlive(void* body) {
    float health = 0.f;
    bool ragdoll = false, dead = false;
    return !(ue_wrap::vitals::Read(ue_wrap::vitals::Field::Health, &health) && health <= 0.f) &&
           !(E::ReadMainPlayerRagdollState(body, ragdoll, dead) && dead);
}

bool Serve(void* robot, uint8_t slot, uint8_t seams) {
    if (!robot || !OnHost() || slot == kNearestSlot) return false;  // a nearest record is ServeNearest's, with its point
    if (slot == coop::players::kPeerIdHost || !SeamsReady(seams)) {
        Unserve(robot);
        return false;
    }
    g_records[robot] = Rec{R::SlotOf(robot), slot, seams};
    UpdateArm();
    return g_records.count(robot) != 0;  // a watch refused here drops the record it was for
}

bool ServeNearest(void* robot, const ue_wrap::FVector& anchor, uint8_t seams) {
    if (!robot || !OnHost()) return false;
    if (!SeamsReady(seams)) {
        Unserve(robot);
        return false;
    }
    g_records[robot] = Rec{R::SlotOf(robot), kNearestSlot, seams, anchor};
    UpdateArm();
    return g_records.count(robot) != 0;
}

bool ServeNearest(void* robot, uint8_t seams) {
    if (!ServeNearest(robot, ue_wrap::FVector{}, seams)) return false;
    g_records[robot].fromRobot = true;
    return true;
}

Pick DevLastPick(void* robot) {
    const auto it = g_records.find(robot);
    if (it == g_records.end() || !R::IsLiveAt(robot, it->second.idx)) return {};
    return it->second.pick;
}

void Unserve(void* robot) {
    if (g_records.erase(robot)) UpdateArm();
}

ActScope::ActScope(void* robot, uint8_t slot, uint8_t seams) {
    const auto it = g_records.find(robot);
    g_acts.push_back(Act{robot, it == g_records.end() ? std::nullopt : std::optional<Rec>(it->second)});
    serves_ = Serve(robot, slot, seams);
}

ActScope::~ActScope() {
    const Act act = g_acts.back();
    g_acts.pop_back();
    if (act.before) g_records[act.robot] = *act.before;
    else g_records.erase(act.robot);
    UpdateArm();
}

bool ActScope::On(void* robot) {
    return std::any_of(g_acts.begin(), g_acts.end(), [robot](const Act& act) { return act.robot == robot; });
}

bool Look(void* looker, uint8_t slot, uint8_t seams) {
    if (!looker || !Running() || !seams || (seams & ~kLookSeams) || !SeamsReady(seams)) return false;
    auto it = g_looks.find(looker);
    if (it != g_looks.end() && it->second.slot == slot && it->second.seams == seams &&
        R::IsLiveAt(looker, it->second.idx))
        return true;
    g_looks[looker] = LookRec{R::SlotOf(looker), slot, seams};
    UpdateArm();
    return true;
}

void Unlook(void* looker) {
    if (g_looks.erase(looker)) UpdateArm();
}

unsigned long long Answered() { return g_answered; }

uint8_t ServedSlot(void* robot) {
    auto it = g_records.find(robot);
    if (it == g_records.end() || !R::IsLiveAt(robot, it->second.idx)) return coop::players::kPeerIdHost;
    return it->second.slot;
}

void Tick() {
    if (g_records.empty() && g_looks.empty() && !g_mainWatched && !g_gpc.armed && !g_gpp.armed && !g_gpcm.armed) return;
    for (auto it = g_records.begin(); it != g_records.end();) {
        if (!R::IsLiveAt(it->first, it->second.idx)) it = g_records.erase(it);
        else ++it;
    }
    for (auto it = g_looks.begin(); it != g_looks.end();) {
        if (!R::IsLiveAt(it->first, it->second.idx)) it = g_looks.erase(it);
        else ++it;
    }
    UpdateArm();
}

void OnPeerLeft(uint8_t slot) {
    bool any = false;
    for (auto it = g_records.begin(); it != g_records.end();) {
        if (it->second.slot == slot) { it = g_records.erase(it); any = true; }
        else ++it;
    }
    if (any) UpdateArm();
}

void OnDisconnect() {
    if (g_answered)
        UE_LOGI("served_player: session end -- %llu player-0 reads answered with a served client", g_answered);
    g_records.clear();
    g_looks.clear();
    UpdateArm();
    g_answered = 0;
}

}  // namespace coop::served_player

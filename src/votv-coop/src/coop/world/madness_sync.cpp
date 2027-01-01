// coop/world/madness_sync.cpp -- see coop/world/madness_sync.h.
//
// 0.9.0n. madnessCombatMaster_C's begin play waits 3 s, makes its ui_madnessCombat_C count (`killcount`) and, in the same
// run, spawns its five guns at GetPlayerPawn(0)'s transform. Its tick rolls spawnGrunt at a rate rising over ten minutes;
// spawnGrunt places the grunt within 50 m of GetPlayerPawn(0), and the grunt rolls at GetPlayerCameraManager(0). A grunt's
// ReceiveDestroyed runs its count's addcount (count + 1, "KILLS: n", then the master's `killed`, whose fourth kill rolls one
// more grunt). The track's OnAudioFinished shows the score, breaks every grunt and ends the master.

#include "coop/world/madness_sync.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/creatures/served_player.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/level_visit.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/world/event_cue_send.h"

#include "ue_wrap/actors/item_spawn.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_widget.h"  // RemoveWidgetFromViewport
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/world_instances.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace coop::madness_sync {
namespace {

namespace E  = ue_wrap::engine;
namespace N  = coop::net;
namespace PL = coop::players;
namespace R  = ue_wrap::reflection;
namespace SP = coop::served_player;
namespace sg = ue_wrap::script_gate;

constexpr const wchar_t* kMasterClass = L"madnessCombatMaster_C";
constexpr const wchar_t* kTrackEnd =
    L"BndEvt__madnessCombatMaster_MC_music_K2Node_ComponentBoundEvent_0_OnAudioFinished__DelegateSignature";
constexpr const wchar_t* kGuns[] = {L"prop_funGun_auto_mc_C", L"prop_funGun_mc_C", L"prop_funGun_minigun_mc_C",
                                    L"prop_funGun_pistol_mc_C", L"prop_funGun_shotgun_mc_C"};

UE_FACT_FN(kRowBeginPlay, "madness_sync", L"madnessCombatMaster_C", L"ReceiveBeginPlay", Declared);
UE_FACT_FN(kRowTick, "madness_sync", L"madnessCombatMaster_C", L"ReceiveTick", Declared);
UE_FACT_FN(kRowSpawnGrunt, "madness_sync", L"madnessCombatMaster_C", L"spawnGrunt", Declared);
UE_FACT_FN(kRowKilled, "madness_sync", L"madnessCombatMaster_C", L"killed", Declared);
UE_FACT_FN(kRowTrackEnd, "madness_sync", L"madnessCombatMaster_C",
           L"BndEvt__madnessCombatMaster_MC_music_K2Node_ComponentBoundEvent_0_OnAudioFinished__DelegateSignature",
           Declared);
UE_FACT_FN(kRowAddCount, "madness_sync", L"ui_madnessCombat_C", L"addcount", Declared);
UE_FACT_FN(kRowGruntBeginPlay, "madness_sync", L"prop_grunt_C", L"ReceiveBeginPlay", Declared);

constexpr int kTagBeginPlay = 0x4D444E42;   // 'MDNB'
constexpr int kTagRefuse = 0x4D444E54;      // 'MDNT'
constexpr int kTagSpawnGrunt = 0x4D444E47;  // 'MDNG'
constexpr int kTagTrackEnd = 0x4D444E45;    // 'MDNE'
constexpr int kTagAddCount = 0x4D444E43;    // 'MDNC'
constexpr int kTagGrunt = 0x4D444E52;       // 'MDNR'

// Two players' 50 m grunt circles overlap within 100 m: one zone.
constexpr float kZoneReach = 10000.f;
// No honest event runs or counts beyond these: a bound on what a cue makes this machine do.
constexpr float kMaxPlayedS = 3600.f;
constexpr float kMaxScore = 10000.f;

std::atomic<N::Session*> g_session{nullptr};
bool g_watched = false;

ue_wrap::CachedObjRef g_master;            // HOST: the running master
int32_t g_lastScore = 0;                   // HOST: its count's last, for an end it does not run itself
std::vector<std::string> g_given;          // HOST: the proved names that got this event's guns
uint32_t g_done[PL::kMaxPeers] = {};       // HOST: the slot's generation the guns were decided for
bool     g_inRoll = false;                 // HOST: the zones' own grunt rolls, run as they are
uint8_t  g_target = 0;                     // HOST: the slot the grunt being rolled chases, 0 the host
uint32_t g_turn = 0;                       // HOST: which player of a shared zone the next grunt goes to
uintptr_t  g_bonusBit = 0;                 // the scope mark of the master's `killed`, whose roll is the one bonus grunt
const char g_bonusOwner = 0;               // the address the mark's bit is taken for

// A read or a call of the game's that fails, said once a session.
enum : uint32_t { kSaidSeams = 1, kSaidAddCount = 2, kSaidSpawn = 4, kSaidAge = 8, kSaidGuns = 16 };
uint32_t g_said = 0;
bool Unsaid(uint32_t what) {
    if (g_said & what) return false;
    g_said |= what;
    return true;
}

ue_wrap::CachedObjRef g_copy;              // CLIENT: the copy of the host's master
bool    g_ending = false;                  // CLIENT: the copy's track end is the host's, being run
int32_t g_owedScore = 0;                   // CLIENT: the host's count, told before the copy's own stood

bool Red(const char* arm) {
    static const std::string s_red = coop::config::ResolveEnum(coop::config_registry::rows::madness_red);
    return s_red == arm;
}

N::Session* Running(N::Role role) {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->running() && s->role() == role ? s : nullptr;
}

bool IsClient() { return Running(N::Role::Client) != nullptr; }

// The host's session while a client is in it: alone, its event is the game's own.
N::Session* Hosting() {
    N::Session* const s = Running(N::Role::Host);
    return s && s->connected() ? s : nullptr;
}

// To every client, or to `slot` alone.
void Send(uint32_t cue, float x, int slot = -1) {
    N::EventCuePayload p{};
    p.cueId = cue;
    p.x = x;
    coop::event_cue_send::SendTo(p, slot);
}

void* ObjectOf(void* obj, R::InstanceOffset& prop) {
    const int32_t off = obj ? prop.Of(obj) : -1;
    void* v = nullptr;
    if (off >= 0) std::memcpy(&v, static_cast<const uint8_t*>(obj) + off, sizeof(v));
    return v && R::IsLive(v) ? v : nullptr;
}

void* CountWidget(void* master) {
    static R::InstanceOffset s_killcount(L"killcount");
    return ObjectOf(master, s_killcount);
}

int32_t CountOf(void* widget) {
    static R::InstanceOffset s_count(L"count");
    const int32_t off = widget ? s_count.Of(widget) : -1;
    int32_t n = 0;
    if (off >= 0) std::memcpy(&n, static_cast<const uint8_t*>(widget) + off, sizeof(n));
    return n;
}

bool RunFn(void* obj, const wchar_t* fn) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(obj), fn));
    return f.valid() && ue_wrap::Call(obj, f);
}

// ---- the client's copy ----

// The copy counted up to the host's by its own addcount (its number and its text). Its first 3 s it has no count: the
// number is owed until it has.
void ApplyScore() {
    void* const widget = CountWidget(g_copy.Get());
    if (!widget) return;
    const int32_t want = g_owedScore;
    g_owedScore = 0;
    for (int32_t had = CountOf(widget); had < want;) {
        if (!RunFn(widget, L"addcount")) {
            if (Unsaid(kSaidAddCount)) UE_LOGW("madness: the copy's addcount did not run -- its count lags the host's");
            return;
        }
        const int32_t now = CountOf(widget);
        if (now <= had) return;
        had = now;
    }
}

// The copy taken down without its end: no score is shown, and the grunts, the running master's, stand.
void DropCopy() {
    if (void* const copy = g_copy.Get()) {
        if (void* const widget = CountWidget(copy)) ue_wrap::engine::RemoveWidgetFromViewport(widget);
        E::DestroyActor(copy);
    }
    g_copy.Reset();
}

void StartCopy(float played) {
    // 0 s is a master's birth, so a standing copy is of one before it; more is a join's word of the master it is of.
    if (g_copy.Alive()) {
        if (played > 0.f) return;
        DropCopy();
    }
    void* const me = PL::Registry::Get().Local();
    ue_wrap::FVector at{};
    if (!me || !E::TryGetActorLocation(me, at)) {
        UE_LOGW("madness: the host's event began with no player here to hold its copy");
        return;
    }
    void* const copy = ue_wrap::item_spawn::Spawn(kMasterClass, at);
    g_copy.Set(copy);
    g_owedScore = 0;
    static R::InstanceOffset s_music(L"MC_music");
    const bool sought = copy && played > 0.f && E::PlayAudioComponent(ObjectOf(copy, s_music), played);
    if (!copy) UE_LOGW("madness: the copy of the host's event could not be made");
    else UE_LOGI("madness: the host's event plays here, %.0f s in (track sought=%d)", played, sought ? 1 : 0);
}

void EndCopy() {
    ApplyScore();
    if (void* const copy = g_copy.Get()) {
        g_ending = true;
        const bool ran = RunFn(copy, kTrackEnd);
        g_ending = false;
        UE_LOGI("madness: the host's event ended here (ran=%d)", ran ? 1 : 0);
    }
    g_copy.Reset();
    g_owedScore = 0;
}

// ---- the host's event ----

// Where a guest stands for the event; false while it stands nowhere: not ready in this world, not alive, without a pose, or
// on a visited map. The puppet's own height says the last too, since a copy of the level its pose named may lag it.
bool PlaceOf(const N::Session& s, int slot, ue_wrap::FVector& at) {
    PL::Registry& reg = PL::Registry::Get();
    if (!s.IsSlotWorldReady(slot) || reg.LifeOf(static_cast<uint8_t>(slot)) != PL::PuppetLife::Alive ||
        coop::level_visit::SlotBelow(slot))
        return false;
    coop::RemotePlayer* const rp = reg.Puppet(static_cast<uint8_t>(slot));
    void* const puppet = rp && rp->HasPose() ? rp->GetActor() : nullptr;
    return puppet && E::TryGetActorLocation(puppet, at) && at.Z >= coop::level_visit::kVisitFloorZ;
}

// The host's own, false while it is on a visit or dead.
bool PlaceOfHost(ue_wrap::FVector& at) {
    void* const me = PL::Registry::Get().Local();
    bool ragdoll = false, dead = false;
    if (!me || coop::level_visit::CurrentLevel() || (E::ReadMainPlayerRagdollState(me, ragdoll, dead) && dead))
        return false;
    return E::TryGetActorLocation(me, at);
}

// The five guns at the feet of each player that has had none in this event, by the name it proved at admission, so one who
// leaves and comes back gets no second set. The master makes its own in the run that makes its count, so the count's
// standing is the moment; a player that joins later or lay dead gets them once it stands.
void GiveGuns(N::Session& s) {
    if (!CountWidget(g_master.Get())) return;
    for (int slot = 1; slot < PL::kMaxPeers; ++slot) {
        const uint32_t generation = s.peerGenerationForSlot(slot);
        if (generation == 0 || g_done[slot] == generation) continue;
        ue_wrap::FVector at{};
        if (!PlaceOf(s, slot, at)) continue;
        g_done[slot] = generation;
        if (Red("guns")) continue;
        const std::string name = s.ProvedGuidForSlotWithToken(slot, generation);
        if (name.empty()) {
            UE_LOGW("madness: slot %d has no proved name -- the event's guns are not given to it", slot);
            continue;
        }
        if (std::find(g_given.begin(), g_given.end(), name) != g_given.end() && !Red("again")) {
            UE_LOGI("madness: slot %d had this event's guns before", slot);
            continue;
        }
        g_given.push_back(name);
        int made = 0;
        for (const wchar_t* gun : kGuns) made += ue_wrap::item_spawn::Spawn(gun, at) ? 1 : 0;
        constexpr int guns = static_cast<int>(sizeof(kGuns) / sizeof(kGuns[0]));
        if (made < guns && Unsaid(kSaidGuns)) UE_LOGW("madness: slot %d got %d of the event's %d guns", slot, made, guns);
        else UE_LOGI("madness: slot %d got %d of the event's guns", slot, made);
    }
}

// Where each player a grunt may be sent at stands, the host first.
struct Player { uint8_t slot; ue_wrap::FVector at; };
int Players(const N::Session& s, Player (&out)[PL::kMaxPeers]) {
    int n = 0;
    if (PlaceOfHost(out[n].at)) out[n++].slot = 0;
    for (int slot = 1; slot < PL::kMaxPeers; ++slot)
        if (!Red("served") && PlaceOf(s, slot, out[n].at)) out[n++].slot = static_cast<uint8_t>(slot);
    return n;
}

// One grunt about `who`, and chasing them: the master's pawn reads answer their puppet for this one roll, and the grunt's
// camera read from its begin play on (OnGruntBeginPlayPre).
void RollAt(void* master, uint8_t who) {
    const bool served = who != 0 && SP::Serve(master, who, SP::kPlayerPawn);
    g_target = served ? who : 0;
    g_inRoll = true;
    if (!RunFn(master, L"spawnGrunt") && Unsaid(kSaidSpawn))
        UE_LOGW("madness: spawnGrunt did not run -- the roll it stood for bears no grunt");
    g_inRoll = false;
    g_target = 0;
    if (served) SP::Unserve(master);
}

// One grunt for each zone, or with `one` a single grunt, for the zone whose turn it is.
void RollZones(const N::Session& s, void* master, bool one) {
    Player p[PL::kMaxPeers];
    int    zone[PL::kMaxPeers];
    const int n = Players(s, p);
    for (int i = 0; i < n; ++i) zone[i] = i;
    for (int i = 0; i < n; ++i)
        for (int j = i + 1; j < n; ++j) {
            const float dx = p[i].at.X - p[j].at.X, dy = p[i].at.Y - p[j].at.Y;
            if (dx * dx + dy * dy >= kZoneReach * kZoneReach) continue;
            const int from = zone[j], to = zone[i];
            for (int k = 0; k < n; ++k)
                if (zone[k] == from) zone[k] = to;
        }
    ++g_turn;
    uint8_t about[PL::kMaxPeers];  // who each zone's grunt would be about
    int zones = 0;
    for (int z = 0; z < n; ++z) {
        int members[PL::kMaxPeers], m = 0;
        for (int i = 0; i < n; ++i)
            if (zone[i] == z) members[m++] = i;
        if (m > 0) about[zones++] = p[members[g_turn % static_cast<uint32_t>(m)]].slot;
    }
    if (zones == 0) return;
    if (one) return RollAt(master, about[g_turn % static_cast<uint32_t>(zones)]);
    for (int z = 0; z < zones; ++z) RollAt(master, about[z]);
}

// ---- the watches ----

sg::Verdict OnBeginPlayPre(const sg::Call& c) {
    if (!c.object || IsClient()) return sg::Verdict::Run;
    g_master.Set(c.object);
    g_lastScore = 0;
    g_given.clear();
    std::memset(g_done, 0, sizeof(g_done));
    if (N::Session* const s = Hosting(); s && !Red("start")) {
        Send(kCueMadnessStart, 0.f);
        UE_LOGI("madness: the host's event began -- sent");
    }
    return sg::Verdict::Run;
}

// The copy's own rolls, its tick's and its kills'.
sg::Verdict OnRefusePre(const sg::Call&) { return IsClient() ? sg::Verdict::Cancel : sg::Verdict::Run; }

// The host's `killed` is marked: the roll its fourth kill makes under it is the shared count's bonus, one grunt and not
// one for each zone.
sg::Verdict OnKilledPre(const sg::Call& c) {
    if (IsClient()) return sg::Verdict::Cancel;
    sg::MarkScope(c, g_bonusBit);
    return sg::Verdict::Run;
}

sg::Verdict OnSpawnGruntPre(const sg::Call& c) {
    if (IsClient()) return sg::Verdict::Cancel;
    N::Session* const s = Hosting();
    if (!s || g_inRoll || !c.object) return sg::Verdict::Run;
    if (!SP::SeamsReady(SP::kPlayerPawn | SP::kPlayerCamera)) {
        if (Unsaid(kSaidSeams)) UE_LOGW("madness: the player reads cannot be answered -- grunts are the host's alone");
        return sg::Verdict::Run;
    }
    RollZones(*s, c.object, (sg::ChainBits() & g_bonusBit) != 0);
    return sg::Verdict::Cancel;
}

sg::Verdict OnGruntBeginPlayPre(const sg::Call& c) {
    if (g_target != 0 && c.object) SP::Serve(c.object, g_target, SP::kPlayerCamera);
    return sg::Verdict::Run;
}

// The running event's end, told to every guest with its last score.
void EndEvent(int32_t score) {
    g_master.Reset();  // the grunts its end breaks are no kills
    if (Hosting() && !Red("end")) {
        Send(kCueMadnessEnd, static_cast<float>(score));
        UE_LOGI("madness: the host's event ends at %d kill(s) -- sent", score);
    }
}

sg::Verdict OnTrackEndPre(const sg::Call& c) {
    if (IsClient()) return g_ending ? sg::Verdict::Run : sg::Verdict::Cancel;
    // A second master may run over the first: only the running one's end is the event's.
    if (c.object == g_master.Raw()) EndEvent(CountOf(CountWidget(c.object)));
    return sg::Verdict::Run;
}

void OnAddCountPost(const sg::Call& c) {
    if (!g_master.Alive() || c.object != CountWidget(g_master.Get())) return;
    g_lastScore = CountOf(c.object);
    if (Hosting() && !Red("score")) Send(kCueMadnessScore, static_cast<float>(g_lastScore));
}

void Watch() {
    if (g_watched) return;
    g_watched = true;  // a refusal is final for this game build: one attempt
    bool all = sg::WatchName(kRowBeginPlay, kTagBeginPlay, &OnBeginPlayPre, nullptr);
    all = sg::WatchName(kRowTick, kTagRefuse, &OnRefusePre, nullptr) && all;
    g_bonusBit = sg::ScopeBitFor(&g_bonusOwner);
    all = g_bonusBit != 0 && all;
    all = sg::WatchName(kRowKilled, kTagRefuse, &OnKilledPre, nullptr) && all;
    all = sg::WatchName(kRowSpawnGrunt, kTagSpawnGrunt, &OnSpawnGruntPre, nullptr) && all;
    all = sg::WatchName(kRowTrackEnd, kTagTrackEnd, &OnTrackEndPre, nullptr) && all;
    all = sg::WatchName(kRowAddCount, kTagAddCount, nullptr, &OnAddCountPost) && all;
    all = sg::WatchName(kRowGruntBeginPlay, kTagGrunt, &OnGruntBeginPlayPre, nullptr) && all;
    if (!all) UE_LOGE("madness: a watch on the event's functions was refused -- it is not every player's");
}

}  // namespace

void Install(N::Session* session) {
    g_session.store(session, std::memory_order_release);
    Watch();
}

void Tick() {
    if (g_owedScore > 0 && g_copy.Alive()) ApplyScore();
    if (!g_master.Raw()) return;
    // A master gone without its track's end, with the host's world replaced: the guests' copy is ended with it.
    if (!g_master.Alive()) return EndEvent(g_lastScore);
    if (N::Session* const s = Hosting()) GiveGuns(*s);
}

bool OnCue(const N::EventCuePayload& p) {
    if (p.cueId < kCueMadnessStart || p.cueId > kCueMadnessEnd) return false;
    if (!IsClient() || !std::isfinite(p.x) || p.x < 0.f) return true;
    if (p.cueId == kCueMadnessStart) {
        StartCopy(p.x > kMaxPlayedS ? kMaxPlayedS : p.x);
        return true;
    }
    g_owedScore = static_cast<int32_t>(std::lround(p.x > kMaxScore ? kMaxScore : p.x));
    if (p.cueId == kCueMadnessEnd) EndCopy();
    else ApplyScore();
    return true;
}

void SendJoin(int slot) {
    N::Session* const s = Hosting();
    void* master = nullptr;
    // Asked of the world and not of what this module saw: the event may have begun with nobody connected.
    if (!s || Red("join") || ue_wrap::world_instances::Find(kMasterClass, &master, 1) < 1) return;
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(master), L"GetGameTimeSinceCreation"));
    const bool aged = f.valid() && ue_wrap::Call(master, f);
    if (!aged && Unsaid(kSaidAge)) UE_LOGW("madness: the event's age does not read -- a joiner's copy plays from the start");
    const float played = aged ? f.Get<float>(L"ReturnValue") : 0.f;
    const int32_t score = CountOf(CountWidget(master));
    Send(kCueMadnessStart, played, slot);
    if (score > 0) Send(kCueMadnessScore, static_cast<float>(score), slot);
    UE_LOGI("madness: slot %d joined the event %.0f s in, at %d kill(s) -- sent", slot, played, score);
}

void OnClientWorldReady() { g_owedScore = 0; }

bool IsCopy(void* source) { return source && source == g_copy.Raw() && g_copy.Alive() && !Red("copy"); }

namespace dev {
bool GunsDecided(int slot) {
    N::Session* const s = Hosting();
    return s && slot > 0 && slot < PL::kMaxPeers && g_done[slot] != 0 && g_done[slot] == s->peerGenerationForSlot(slot);
}
}  // namespace dev

// On LastPeerLeft the session lives on, and so does the record of the guns given in the running event.
void OnDisconnect(coop::subsystems::DisconnectEdge edge) {
    g_copy.Reset();  // the host's master stands on: it is the world's, and the next guest is told of it
    g_owedScore = 0;
    if (edge == coop::subsystems::DisconnectEdge::LastPeerLeft) return;
    g_session.store(nullptr, std::memory_order_release);
    g_given.clear();
    std::memset(g_done, 0, sizeof(g_done));
    g_said = 0;
}

}  // namespace coop::madness_sync

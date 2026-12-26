// coop/world/ambient_fixture_sync.cpp -- see coop/world/ambient_fixture_sync.h.

#include "coop/world/ambient_fixture_sync.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/host_keep_drill.h"  // [dev] the keep drill: a fixture sent to a joiner, its census-end, a client's copy
#include "coop/dev/murderfur_red.h"    // [dev] the grave's red arms
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/net/wire_key_util.h"
#include "coop/player/players_registry.h"
#include "coop/player/slot_mask.h"
#include "coop/props/prop_key_index.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/world/ambient_births.h"
#include "coop/world/murderfur_grave.h"  // the grave's step, and what a copy of it does
#include "coop/world/spawn_authority.h"
#include "coop/world/spawner_roll_intent.h"

#include "ue_wrap/actors/ambient_creature.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/world_identity.h"  // AddWorldChangeListener: the kept fixtures belong to one world
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace coop::ambient_fixture_sync {
namespace {

namespace AB = coop::ambient_births;
namespace AC = ue_wrap::ambient_creature;
namespace E = ue_wrap::engine;
namespace MG = coop::murderfur_grave;
namespace PKI = coop::prop_key_index;
namespace R = ue_wrap::reflection;
namespace RED = coop::dev::murderfur_red;
namespace SG = ue_wrap::script_gate;
using Payload = coop::net::AmbientFixtureStatePayload;
namespace fam = coop::net::ambient_fixture;

constexpr int kSendsPerTick = 64;  // a hexahive's field arrives whole in one tick

// The branch's own edges. getBee binds the nest's `touched` (BeginPlay of a spawned branch, processKeys of a loaded one),
// loadData reads the saved key, touched forgets the nest when a player takes it, ReceiveDestroyed destroys the nest it holds.
UE_FACT_FN(kRowGetBeeBeehiveBranch, "ambient_fixture_sync", L"beehiveBranch_C", L"getBee", Declared);
UE_FACT_FN(kRowLoadDataBeehiveBranch, "ambient_fixture_sync", L"beehiveBranch_C", L"loadData", Declared);
UE_FACT_FN(kRowTouchedBeehiveBranch, "ambient_fixture_sync", L"beehiveBranch_C", L"touched", Declared);
UE_FACT_FN(kRowReceiveDestroyedBeehiveBranch, "ambient_fixture_sync", L"beehiveBranch_C", L"ReceiveDestroyed", Declared);
constexpr int kTag = 0x41465853;  // 'AFXS'

std::atomic<coop::net::Session*> g_session{nullptr};
std::vector<AB::Event> g_events;  // reused by every drain
Counters g_counters;              // the drill's read

// The field drill's red arms, read once: no_bind leaves a loaded branch unbound by its key (the host's branch then comes as a
// copy beside it), no_census makes the census-end end nothing, no_ships makes the client take no warp arrow.
bool RedArm(const char* arm) {
    static const std::string s_arm = coop::config::ResolveEnum(coop::config_registry::rows::ambient_field_red);
    return s_arm == arm;
}

bool IsHost() {
    auto* s = g_session.load(std::memory_order_acquire);
    return s && s->role() == coop::net::Role::Host;
}

// HOST: each fixture by its actor: its number and place, the key a branch's nest was born with, and what still has to go out.
struct Known {
    int32_t  index = -1;
    Payload  wire{};
    bool     placed = false;
    bool     keyKnown = false;     // a branch: wire.birthKey holds the key
    uint64_t holdUntil = 0;        // a branch whose key came from loadData waits one tick for the load's own getBee
    bool     sentAny = false;
    uint8_t  sentState = 0;        // the last wire state sent: a branch's nest, a grave's step
    bool     pendingAll = true;    // goes to every client
    coop::players::SlotMask pendingSlots;  // goes to these joiners alone
};
std::unordered_map<void*, Known> g_known;
uint32_t g_nextId = 1;
uint64_t g_tick = 0;
bool g_work = false;               // something in g_known needs a pass: an edge, a pending send, a census
coop::players::SlotMask g_censusSlots;  // the joiners whose census-end is owed
std::vector<Payload> g_ends;       // ends not yet sent
bool g_keylessSaid = false;

// ---- HOST ----

Known& Ensure(void* obj, int32_t index, uint8_t family) {
    auto it = g_known.find(obj);
    if (it != g_known.end() && it->second.index != index) {
        g_known.erase(it);  // the slot was taken by another actor at this address; the old one's death is dropped by its index
        it = g_known.end();
    }
    if (it == g_known.end()) {
        it = g_known.emplace(obj, Known{}).first;
        it->second.index = index;
        it->second.wire.id = g_nextId++;
        it->second.wire.family = family;
        it->second.wire.alive = 1;
    }
    g_work = true;
    return it->second;
}

void RecordKey(Known& k, const std::wstring& key) {
    if (k.keyKnown || key.empty()) return;
    coop::net::WireKeyFromString(key, k.wire.birthKey);
    k.keyKnown = true;
}

// A branch the host's own events have not named a key for: read it where it stands (a seeded branch, a spawned one whose
// begin play has run).
void TryReadKey(void* obj, Known& k) {
    std::wstring key;
    void* hive = nullptr;
    if (AC::ReadBranch(obj, key, hive)) RecordKey(k, key);
}

void OnGetBeePost(const SG::Call& call) {
    if (!IsHost() || !call.object) return;
    std::wstring key;
    void* hive = nullptr;
    if (!AC::ReadBranch(call.object, key, hive) || !hive) return;
    if (key.empty()) {
        if (!g_keylessSaid) {
            g_keylessSaid = true;
            UE_LOGW("ambient_fixture_sync: a branch bound a nest that has no key -- it is not sent (the first this run)");
        }
        return;
    }
    const int32_t index = R::InternalIndexOf(call.object);
    if (index < 0) return;
    Known& k = Ensure(call.object, index, fam::kBranch);
    RecordKey(k, key);
    k.holdUntil = 0;  // the load's own getBee has come
}

void OnLoadDataPost(const SG::Call& call) {
    if (!IsHost() || !call.object) return;
    std::wstring key;
    void* hive = nullptr;
    if (!AC::ReadBranch(call.object, key, hive) || key.empty()) return;
    const int32_t index = R::InternalIndexOf(call.object);
    if (index < 0) return;
    Known& k = Ensure(call.object, index, fam::kBranch);
    if (!k.keyKnown) k.holdUntil = g_tick + 1;
    RecordKey(k, key);
}

// A player took the nest: the branch forgets it, and the key it was born with stays here.
void OnTouchedPost(const SG::Call& call) {
    if (!IsHost() || !call.object) return;
    const auto it = g_known.find(call.object);
    if (it != g_known.end()) g_work = true;
}

// A client's copy ends with the nest still standing: the nest is the prop lane's.
SG::Verdict OnDestroyedPre(const SG::Call& call) {
    if (coop::spawn_authority::IsActiveClientSession() && call.object) {
        std::wstring key;
        void* hive = nullptr;
        if (AC::ReadBranch(call.object, key, hive)) ++(hive ? g_counters.hiveDropped : g_counters.hiveGone);
        AC::DropBranchNest(call.object);
    }
    return SG::Verdict::Run;
}

bool ReadPlace(void* obj, Known& k) {
    ue_wrap::FVector at{};
    ue_wrap::FRotator rot{};
    if (!E::TryGetActorLocation(obj, at) || !E::TryGetActorRotation(obj, rot)) return false;
    k.wire.x = at.X;
    k.wire.y = at.Y;
    k.wire.z = at.Z;
    k.wire.pitch = rot.Pitch;
    k.wire.yaw = rot.Yaw;
    k.wire.roll = rot.Roll;
    k.placed = true;
    return true;
}

// A fixture ended. Never sent means no client has it, and a join sends only the living. The end of a branch, a warp
// arrow and a grave is the host's and crosses; a hole ends by each viewer's own distance and view (susDirtHole's 600 s
// check), so the host's end of one is its own and no end of a hole is sent. MTA decides a per-player element's presence
// on the server and removes it for that player alone
// (reference/mtasa-blue/Server/mods/deathmatch/logic/CPerPlayerEntity.cpp:186-239); here the game's own camera test
// decides, on each peer (principle 6).
void Retire(const Known& k) {
    const bool crosses = k.wire.family != fam::kHole;
    if (k.sentAny && crosses) {
        Payload end = k.wire;
        end.alive = 0;
        end.state = 0;
        g_ends.push_back(end);
        g_work = true;
    }
    UE_LOGI("ambient_fixture_sync: fixture %u family=%u ended%s", k.wire.id, k.wire.family,
            crosses ? "" : " here alone (a hole's end is each viewer's)");
}

void DrainHost() {
    for (const AB::Event& e : g_events) {
        if (e.cls == AB::Class::Nest || e.cls == AB::Class::Tree) continue;  // the prop lane's and the creature lane's
        const uint8_t family = e.cls == AB::Class::Hole    ? fam::kHole
                               : e.cls == AB::Class::Ship  ? fam::kShip
                               : e.cls == AB::Class::Grave ? fam::kGrave
                                                           : fam::kBranch;
        if (e.kind == AB::Kind::Death) {
            if (family == fam::kHole) coop::spawner_roll_intent::OnHoleEnded(e.obj, e.index);  // it stops counting
            const auto it = g_known.find(e.obj);
            if (it == g_known.end() || it->second.index != e.index) continue;
            Retire(it->second);
            g_known.erase(it);
            continue;
        }
        if (!R::IsLiveByIndex(e.obj, e.index)) continue;
        if (family == fam::kGrave && RED::Is(RED::Red::Grave)) continue;
        const bool fresh = !g_known.count(e.obj);
        Known& k = Ensure(e.obj, e.index, family);
        if (fresh && family == fam::kGrave) UE_LOGI("ambient_fixture_sync: grave %u numbered", k.wire.id);
        if (family == fam::kBranch && !k.keyKnown) TryReadKey(e.obj, k);
    }
}

coop::players::SlotMask ConnectedSlots(const coop::net::Session& s) {
    coop::players::SlotMask mask;
    for (int slot = 1; slot < coop::players::kMaxPeers; ++slot)
        if (s.IsSlotConnected(slot)) mask.Set(slot);
    return mask;
}

// A fixture left, to every client or (a slot above 0) to one joiner.
void NoteSent(void* obj, const Known& k, int slot) {
    ++g_counters.sent;
    coop::dev::host_keep_drill::NoteFixtureSent(obj, k.wire.id, k.wire.family);
    if (k.wire.family == fam::kGrave)
        UE_LOGI("ambient_fixture_sync: grave %u sent at step %u (slot %d, 0 is all)", k.wire.id, k.wire.state, slot);
}

// The ends queued so far, sent; what the channel refused stays in g_ends for the next pass.
void SendEnds(coop::net::Session& s) {
    for (size_t i = 0; i < g_ends.size();) {
        if (s.SendReliable(coop::net::ReliableKind::AmbientFixtureState, &g_ends[i], sizeof(Payload))) {
            ++g_counters.sent;
            g_ends.erase(g_ends.begin() + static_cast<std::ptrdiff_t>(i));
        } else {
            ++i;
        }
    }
}

void HostPass(coop::net::Session& s) {
    const coop::players::SlotMask connected = ConnectedSlots(s);
    g_censusSlots.Keep(connected);
    bool again = false;
    int sends = 0;

    for (auto it = g_known.begin(); it != g_known.end();) {
        void* obj = it->first;
        Known& k = it->second;
        k.pendingSlots.Keep(connected);  // a joiner that left is owed nothing
        ++it;
        if (!k.placed && !ReadPlace(obj, k)) {
            again = true;
            continue;
        }
        uint8_t state = 0;
        if (k.wire.family == fam::kGrave) state = MG::WireStep(obj);
        if (k.wire.family == fam::kBranch) {
            // A keyless branch is not sent (the save would destroy it); an edge names its key when it has one.
            if (!k.keyKnown) TryReadKey(obj, k);
            if (!k.keyKnown) continue;
            if (g_tick < k.holdUntil) {
                again = true;
                continue;
            }
            std::wstring key;
            void* hive = nullptr;
            if (AC::ReadBranch(obj, key, hive) && hive) state = 1;
        }
        if (k.sentAny && k.sentState != state) k.pendingAll = true;
        k.wire.state = state;
        if (k.pendingAll) {
            if (sends >= kSendsPerTick) {
                again = true;
                continue;
            }
            if (s.SendReliable(coop::net::ReliableKind::AmbientFixtureState, &k.wire, sizeof(Payload))) {
                k.pendingAll = false;
                k.pendingSlots.ClearAll();
                k.sentAny = true;
                k.sentState = state;
                ++sends;
                NoteSent(obj, k, 0);
            } else {
                again = true;
            }
        } else if (k.pendingSlots.Any()) {
            for (int slot = 1; slot < coop::players::kMaxPeers; ++slot) {
                if (!k.pendingSlots.Has(slot)) continue;
                if (s.SendReliableToSlot(slot, coop::net::ReliableKind::AmbientFixtureState, &k.wire, sizeof(Payload))) {
                    k.pendingSlots.Clear(slot);
                    k.sentAny = true;  // a joiner holds it now, so its end must reach that joiner
                    k.sentState = state;
                    NoteSent(obj, k, slot);
                } else
                    again = true;
            }
        }
    }

    // After the loop: an end queued while the pass ran goes out in it, whatever raised it.
    SendEnds(s);

    // A joiner's census ends once every fixture is sent to it, so the loaded branches nothing named are the host's lack.
    for (int slot = 1; slot < coop::players::kMaxPeers; ++slot) {
        if (!g_censusSlots.Has(slot)) continue;
        bool owed = false;
        for (const auto& kv : g_known)
            if (kv.second.pendingSlots.Has(slot)) owed = true;
        if (owed) {
            again = true;
            continue;
        }
        Payload end{};
        end.family = fam::kCensusEnd;
        end.alive = 1;
        if (s.SendReliableToSlot(slot, coop::net::ReliableKind::AmbientFixtureState, &end, sizeof(end))) {
            g_censusSlots.Clear(slot);
            ++g_counters.censusSent;
            UE_LOGI("ambient_fixture_sync: census to slot %d complete, %zu fixtures stand", slot, g_known.size());
            coop::dev::host_keep_drill::NoteCensusEnd(slot);
        } else {
            again = true;
        }
    }
    if (sends) UE_LOGI("ambient_fixture_sync: sent %d fixtures, %zu stand", sends, g_known.size());
    g_work = again || !g_ends.empty();
}

void HostTick(coop::net::Session& s) {
    ++g_tick;
    DrainHost();
    // A send reaches only a world-ready peer; a joiner still loading is answered whole by the connect replay at its edge, so
    // the pass waits, with its work kept, until one is ready.
    if (g_work && s.AnyWorldReadyPeer()) HostPass(s);
}

// ---- CLIENT ----

struct Ref {
    void*   obj = nullptr;
    int32_t index = -1;
};
bool Live(const Ref& r) { return r.obj && R::IsLiveByIndex(r.obj, r.index); }

// A copy of a host fixture, or a loaded branch bound to it, and the nest a branch still waits for.
struct Copy {
    Ref          actor;
    std::wstring nestKey;
    bool         wantNest = false;
    bool         told = false;  // a grave: a step has reached it
};

std::vector<Payload> g_inbox;
std::unordered_map<uint32_t, Copy> g_copies;     // by the host's number; bound branches too
std::unordered_map<void*, int32_t> g_spawned;    // the copies this lane made, with their slots
std::vector<Ref> g_loadCandidates;               // the branches born before the load edge
std::unordered_map<std::wstring, Ref> g_loaded;  // the loaded branches by the key their save gave them, until bound
std::vector<Ref> g_shipCandidates;               // the warp arrows born before the load edge
std::vector<Ref> g_loadedShips;                  // the loaded warp arrows, until bound by place
std::vector<Ref> g_graveCandidates;              // the graves born before the load edge
std::vector<Ref> g_loadedGraves;                 // the loaded graves, until bound by place
bool g_loadedRead = false;
bool g_retryNest = false;                        // a nest was born: ask for the ones still wanted
uint64_t g_keyVersionSeen = 0;
bool g_anyWant = false;

// A copy, or a loaded branch bound to one, that ended: IsLiveByIndex compares a slot's pointer and flags and no serial, so a
// slot taken again at the same address would pass for it. No reference to it outlives its end.
void ForgetEnded(void* obj, int32_t index) {
    const auto sp = g_spawned.find(obj);
    if (sp != g_spawned.end() && sp->second == index) g_spawned.erase(sp);
    for (auto it = g_copies.begin(); it != g_copies.end();) {
        if (it->second.actor.obj == obj && it->second.actor.index == index) it = g_copies.erase(it);
        else ++it;
    }
    for (auto it = g_loaded.begin(); it != g_loaded.end();) {
        if (it->second.obj == obj && it->second.index == index) it = g_loaded.erase(it);
        else ++it;
    }
    for (std::vector<Ref>* list : {&g_loadedShips, &g_shipCandidates, &g_loadedGraves, &g_graveCandidates})
        for (size_t i = 0; i < list->size(); ++i)
            if ((*list)[i].obj == obj && (*list)[i].index == index) {
                list->erase(list->begin() + static_cast<std::ptrdiff_t>(i));
                break;
            }
}

// A birth may be announced twice (coop/world/ambient_births); listed twice, one entry is bound to the host's and the
// census-end ends the actor by the other.
void AddOnce(std::vector<Ref>& list, const Ref& r) {
    for (const Ref& have : list)
        if (have.obj == r.obj && have.index == r.index) return;
    list.push_back(r);
}

void DrainClient() {
    for (const AB::Event& e : g_events) {
        if (e.cls == AB::Class::Nest) {
            if (e.kind == AB::Kind::Birth) g_retryNest = true;
            continue;
        }
        if (e.cls == AB::Class::Tree || e.cls == AB::Class::BlackFog) continue;  // other lanes'
        if (e.kind == AB::Kind::Death) {
            ForgetEnded(e.obj, e.index);
            for (size_t i = 0; i < g_loadCandidates.size(); ++i) {
                if (g_loadCandidates[i].obj != e.obj || g_loadCandidates[i].index != e.index) continue;
                g_loadCandidates.erase(g_loadCandidates.begin() + static_cast<std::ptrdiff_t>(i));
                break;
            }
            continue;
        }
        // The save's branches are met as births until the load edge reads them; a hole copy is spawned, never taken.
        if (e.cls == AB::Class::Branch && !g_loadedRead) g_loadCandidates.push_back(Ref{e.obj, e.index});
        if (e.cls == AB::Class::Ship && !g_loadedRead) AddOnce(g_shipCandidates, Ref{e.obj, e.index});
        if (e.cls == AB::Class::Grave && !g_loadedRead) AddOnce(g_graveCandidates, Ref{e.obj, e.index});
    }
}

// The save's branches come with its objects, late in the load; each holds the key its save gave it, which names the host's
// branch it is. Read once at the load edge, as the host's arrive after, onto what the load made.
void ReadLoaded() {
    g_loadedRead = true;
    for (const Ref& r : g_loadCandidates) {
        std::wstring key;
        void* hive = nullptr;
        if (Live(r) && AC::ReadBranch(r.obj, key, hive) && !key.empty()) g_loaded[key] = r;
    }
    g_counters.loaded = g_loaded.size();
    for (const Ref& r : g_shipCandidates)
        if (Live(r)) g_loadedShips.push_back(r);
    g_counters.shipsLoaded = g_loadedShips.size();
    for (const Ref& r : g_graveCandidates)
        if (Live(r)) g_loadedGraves.push_back(r);
    UE_LOGI("ambient_fixture_sync: the load brought %zu keyed branches, %zu warp arrows and %zu graves",
            g_loaded.size(), g_loadedShips.size(), g_loadedGraves.size());
    g_loadCandidates.clear();
    g_shipCandidates.clear();
    g_graveCandidates.clear();
}

bool BindNest(Copy& c) {
    if (c.nestKey.empty()) return false;
    void* nest = PKI::Find(c.nestKey);
    if (!nest) return false;
    c.wantNest = false;
    if (AC::BindBranchNest(c.actor.obj, nest)) ++g_counters.nestsBound;
    else UE_LOGW("ambient_fixture_sync: a branch could not bind its nest %p", nest);
    return true;
}

// A branch holds its nest as the host's does: the game's own binder half, once the nest's mirror has its key.
void ApplyNest(Copy& c, uint8_t hasNest) {
    if (!Live(c.actor)) return;
    std::wstring key;
    void* hive = nullptr;
    if (!AC::ReadBranch(c.actor.obj, key, hive)) return;
    if (!hasNest) {
        c.wantNest = false;
        if (hive) AC::ReleaseBranchNest(c.actor.obj);
        return;
    }
    if (hive) {
        c.wantNest = false;  // the load's own binder found it
        return;
    }
    c.wantNest = true;
    if (!BindNest(c)) g_anyWant = true;
}

// The nests a branch still waits for are asked again when a key is filed in the index (a nest's key registers after its
// birth) or a nest is born: a retry on a signalled change, with nothing to count.
void TryNests() {
    if (!g_anyWant) return;
    const uint64_t version = PKI::Version();
    if (version == g_keyVersionSeen && !g_retryNest) return;
    g_keyVersionSeen = version;
    g_retryNest = false;
    bool still = false;
    for (auto& kv : g_copies) {
        Copy& c = kv.second;
        if (!c.wantNest) continue;
        if (!Live(c.actor)) {
            c.wantNest = false;
            continue;
        }
        if (!BindNest(c)) still = true;
    }
    g_anyWant = still;
}

void ApplyGrave(Copy& c, const Payload& p) {
    if (!Live(c.actor)) return;
    MG::Apply(c.actor.obj, p.id, p.state, !c.told);
    c.told = true;
}

void EndCopy(const Ref& r) {
    if (Live(r)) AC::Destroy(r.obj);  // its ReceiveDestroyed row leaves the nest to the prop lane
    g_spawned.erase(r.obj);
}

void ApplyCensus() {
    ++g_counters.censusEnds;
    if (RedArm("no_census")) {
        g_loaded.clear();
        return;
    }
    size_t ended = 0;
    for (auto& kv : g_loaded) {
        if (!Live(kv.second)) continue;
        AC::Destroy(kv.second.obj);
        ++ended;
    }
    g_counters.censusEnded += ended;
    size_t ships = 0;
    for (const Ref& r : g_loadedShips) {
        if (!Live(r)) continue;
        AC::Destroy(r.obj);
        ++ships;
    }
    g_counters.shipsEnded += ships;
    size_t graves = 0;
    for (const Ref& r : g_loadedGraves) {
        if (RED::Is(RED::Red::Census) || !Live(r)) continue;
        AC::Destroy(r.obj);
        ++graves;
    }
    UE_LOGI("ambient_fixture_sync: census end -- %zu loaded branches, %zu warp arrows and %zu graves "
            "the host lacks ended",
            ended, ships, graves);
    g_loaded.clear();
    g_loadedShips.clear();
    g_loadedGraves.clear();
}

// A loaded warp arrow or grave is the host's that stands where it does: the save put both there.
Ref TakeLoadedAt(std::vector<Ref>& loaded, const Payload& p) {
    constexpr float kSamePlaceCm = 100.f;
    for (size_t i = 0; i < loaded.size(); ++i) {
        const Ref r = loaded[i];
        ue_wrap::FVector at{};
        if (!Live(r) || !E::TryGetActorLocation(r.obj, at)) continue;
        const float dx = at.X - p.x, dy = at.Y - p.y, dz = at.Z - p.z;
        if (dx * dx + dy * dy + dz * dz > kSamePlaceCm * kSamePlaceCm) continue;
        loaded.erase(loaded.begin() + static_cast<std::ptrdiff_t>(i));
        return r;
    }
    return Ref{};
}

void ApplyInbox() {
    std::vector<Payload> inbox;
    inbox.swap(g_inbox);
    for (const Payload& p : inbox) {
        if (p.family == fam::kCensusEnd) {
            ApplyCensus();
            continue;
        }
        const bool branch = p.family == fam::kBranch;
        const bool ship = p.family == fam::kShip;
        const bool grave = p.family == fam::kGrave;
        if (ship && RedArm("no_ships")) continue;
        auto it = g_copies.find(p.id);
        if (!p.alive) {
            if (it == g_copies.end()) continue;
            EndCopy(it->second.actor);
            g_copies.erase(it);
            if (ship) ++g_counters.shipEnds;
            UE_LOGI("ambient_fixture_sync: fixture %u ended here", p.id);
            continue;
        }
        if (it != g_copies.end()) {
            if (branch) ApplyNest(it->second, p.state);
            if (grave) ApplyGrave(it->second, p);
            continue;
        }
        Copy c;
        c.nestKey = coop::net::StringFromWireKey(p.birthKey);
        if (branch && !c.nestKey.empty() && !RedArm("no_bind")) {
            const auto lt = g_loaded.find(c.nestKey);
            if (lt != g_loaded.end()) {
                if (Live(lt->second)) {
                    c.actor = lt->second;
                    ++g_counters.bound;
                }
                g_loaded.erase(lt);
            }
        }
        if (ship && (c.actor = TakeLoadedAt(g_loadedShips, p)).obj) ++g_counters.shipsBound;
        if (grave && (c.actor = TakeLoadedAt(g_loadedGraves, p)).obj)
            UE_LOGI("ambient_fixture_sync: grave %u bound to the loaded one", p.id);
        if (!c.actor.obj) {
            const wchar_t* const placed = ship ? L"arirShipVanishing_C" : grave ? L"murderKerfuroDig_C" : nullptr;
            void* copy = placed ? AC::SpawnFixtureOf(placed, {p.x, p.y, p.z}, {p.pitch, p.yaw, p.roll})
                                : AC::SpawnFixture(branch, {p.x, p.y, p.z}, {p.pitch, p.yaw, p.roll});
            if (!copy) {
                UE_LOGW("ambient_fixture_sync: fixture %u family=%u did not spawn", p.id, p.family);
                continue;
            }
            c.actor = Ref{copy, R::InternalIndexOf(copy)};
            g_spawned[copy] = c.actor.index;
            if (grave) UE_LOGI("ambient_fixture_sync: grave %u copy spawned", p.id);
            else ++(ship ? g_counters.shipCopies : branch ? g_counters.branchCopies : g_counters.holeCopies);
        }
        Copy& stored = g_copies.emplace(p.id, c).first->second;
        coop::dev::host_keep_drill::NoteFixtureHeld(p.id, p.family);  // [dev] the keep drill: a copy made, or a loaded fixture bound
        if (branch) ApplyNest(stored, p.state);
        if (grave) ApplyGrave(stored, p);
    }
}

void ClientTick() {
    DrainClient();
    if (!coop::net_pump::HasAnnouncedWorldReady() || coop::join_progress::CurrentPhase() != coop::join_progress::Phase::Idle) return;
    if (!g_loadedRead) ReadLoaded();
    ApplyInbox();
    TryNests();
}

void ResolveWatches() {
    static bool sTried = false;
    if (sTried) return;
    sTried = true;
    // A refusal is final for this game build: one attempt, the outcome said once.
    const bool bee = SG::WatchName(kRowGetBeeBeehiveBranch, kTag, nullptr, &OnGetBeePost);
    const bool load = SG::WatchName(kRowLoadDataBeehiveBranch, kTag, nullptr, &OnLoadDataPost);
    const bool touched = SG::WatchName(kRowTouchedBeehiveBranch, kTag, nullptr, &OnTouchedPost);
    const bool destroyed = SG::WatchName(kRowReceiveDestroyedBeehiveBranch, kTag, &OnDestroyedPre, nullptr);
    if (bee && load && touched && destroyed)
        UE_LOGI("ambient_fixture_sync: the beehive branch's four watches are registered");
    else
        UE_LOGE("ambient_fixture_sync: a watch on the beehive branch was refused (getBee=%d loadData=%d touched=%d destroyed=%d) -- "
                "branches and their nests may not agree", bee ? 1 : 0, load ? 1 : 0, touched ? 1 : 0, destroyed ? 1 : 0);
}

}  // namespace

namespace {

// The world changed: the fixtures a host kept across its last client's leaving name actors of the world that left, and
// their addresses can be taken by new ones. They go now; the id counter stays, so no number is ever given twice. A client
// holds none of these, so this is a no-op there.
void OnWorldChange() noexcept {
    g_known.clear();
    g_ends.clear();
    g_censusSlots.ClearAll();
    g_work = false;
}

}  // namespace

void Wake() { g_work = true; }

void* ActorOf(uint32_t number) {
    const bool any = RED::Is(RED::Red::Kind);  // [dev] red: the number is not checked to name a grave
    for (const auto& [obj, k] : g_known)
        if (k.wire.id == number && (any || k.wire.family == fam::kGrave))
            return R::IsLiveByIndex(obj, k.index) ? obj : nullptr;
    return nullptr;
}

uint32_t NumberOf(void* actor) {
    for (const auto& [number, c] : g_copies)
        if (c.actor.obj == actor && Live(c.actor)) return number;
    return 0;
}

void Install(coop::net::Session* session) {
    g_session.store(session);
    MG::SetFixtureLane(&Wake, &NumberOf);
    MG::Install(session);
    static bool s_listening = false;  // a latched one-time registration
    if (s_listening) return;
    s_listening = true;
    ue_wrap::world_identity::AddWorldChangeListener(&OnWorldChange);
}

void Tick() {
    coop::net::Session* s = g_session.load();
    if (!s) return;
    ResolveWatches();
    g_events.clear();
    AB::Drain(static_cast<AB::Mask>(AB::Bit(AB::Class::Hole) | AB::Bit(AB::Class::Branch) | AB::Bit(AB::Class::Nest) |
                                    AB::Bit(AB::Class::Ship) | AB::Bit(AB::Class::Grave)),
              g_events);
    if (s->role() == coop::net::Role::Host) HostTick(*s);
    else if (s->role() == coop::net::Role::Client) ClientTick();
}

void OnState(const coop::net::AmbientFixtureStatePayload& p) { g_inbox.push_back(p); }

Counters Read() { return g_counters; }

// A joiner is sent every fixture the host holds, to it alone, and then the census-end; a branch whose key is not known yet
// is sent to everyone when it is. MTA sends a joiner the whole element tree in one add packet
// (reference/mtasa-blue/Server/mods/deathmatch/logic/CMapManager.cpp:195-301), but a joiner's world here is a save, not an
// empty world, so the snapshot needs an end marker that one atomic packet does not.
void QueueConnectBroadcastForSlot(int slot) {
    if (slot <= 0 || slot >= coop::players::kMaxPeers) return;
    for (auto& kv : g_known) {
        Known& k = kv.second;
        if (k.wire.family == fam::kBranch && !k.keyKnown) continue;
        k.pendingSlots.Set(slot);
        k.holdUntil = 0;
    }
    g_censusSlots.Set(slot);
    g_work = true;
}

void OnDisconnect(coop::subsystems::DisconnectEdge edge) {
    // A host whose last client left lives on: its fixtures and their numbers stay (a rejoiner is sent the same ones, none
    // reused), and what the departed peers held goes: the joiners a fixture was still owed to, the census-ends owed, the
    // ends queued for them. A world change drops the fixtures (OnWorldChange). MTA: CGame::QuitPlayer deletes the
    // player's element alone, reference/mtasa-blue/Server/mods/deathmatch/logic/CGame.cpp:1596.
    if (edge == coop::subsystems::DisconnectEdge::LastPeerLeft) {
        for (auto& kv : g_known) {
            kv.second.pendingSlots.ClearAll();
            kv.second.sentAny = false;  // no client holds it now: a death while alone queues no end for a joiner who never had it
        }
        g_censusSlots.ClearAll();
        g_ends.clear();
        UE_LOGI("ambient_fixture_sync: the last client left -- %zu fixture(s) stay with the host, the next number is %u",
                g_known.size(), g_nextId);
        return;
    }
    g_counters = Counters{};
    if (g_session.load() && g_session.load()->role() == coop::net::Role::Client) {
        for (const auto& kv : g_spawned)
            if (R::IsLiveByIndex(kv.first, kv.second)) AC::Destroy(kv.first);
    }
    g_known.clear();
    g_nextId = 1;
    g_tick = 0;
    g_work = false;
    g_censusSlots.ClearAll();
    g_ends.clear();
    g_keylessSaid = false;
    g_events.clear();
    g_inbox.clear();
    g_copies.clear();
    g_spawned.clear();
    g_loadCandidates.clear();
    g_loaded.clear();
    g_shipCandidates.clear();
    g_loadedShips.clear();
    g_graveCandidates.clear();
    g_loadedGraves.clear();
    MG::OnDisconnect();
    g_loadedRead = false;
    g_retryNest = false;
    g_keyVersionSeen = 0;
    g_anyWant = false;
    g_session.store(nullptr);
}

}  // namespace coop::ambient_fixture_sync

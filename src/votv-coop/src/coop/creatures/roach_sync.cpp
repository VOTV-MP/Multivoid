// coop/creatures/roach_sync.cpp -- see coop/creatures/roach_sync.h for the
// design + the bytecode ground truth. Shapes reused: serverbox_sync (lazy
// resolve + 1 Hz host poll + client apply of the host's row + connect
// replay), prop lanes (IsLiveByIndex liveness on a tracked set).

#include "coop/creatures/roach_sync.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"  // kMaxPeers

#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/class_ready.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile_names.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/world/world_singleton.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <random>
#include <string>
#include <vector>

namespace coop::roach_sync {
namespace {

namespace R  = ue_wrap::reflection;
namespace GT = ue_wrap::game_thread;

std::atomic<coop::net::Session*> g_session{nullptr};

constexpr long long kPollIntervalMs     = 1000;   // host poll + client liveness scan
constexpr long long kKeepaliveMs        = 10000;  // periodic full resend (join/loss convergence)
constexpr float     kDriftResendDist    = 25.f;   // any roach moved this far -> resend
constexpr float     kApplyMoveEpsilon   = 1.f;    // skip SetWorldLocation under this delta
constexpr float     kApplyScaleEpsilon  = 0.05f;
constexpr float     kAdjudicateRadius   = 200.f;  // RoachConsumed nearest-match cap
constexpr int       kMaxIntentsPerTick  = 4;      // client consumption-intent send cap

// ---- resolution (class_ready: set when the group is ready, dropped when a class of it is unlisted) ----
int32_t g_offMaster    = -1;       // AcockroachMaster_C* cockroachMaster (0x910 in the dump)
int32_t g_offRoaches   = -1;       // TArray<UStaticMeshComponent*> roaches (0x238)
int32_t g_offCount     = -1;       // int32 Count, what addRoach checks against maxAmount (optional)
int32_t g_offMaxAmount = -1;       // int32 maxAmount, this peer's own roach setting (optional)
void*   g_addRoachFn   = nullptr;  // addRoach(FVector Location, FVector Size, bool bypassCheck)
void*   g_delRoachFn   = nullptr;  // deleteRoach(int32 IndexToRemove, bool crush)
void*   g_getLocFn     = nullptr;  // USceneComponent::K2_GetComponentLocation
void*   g_getScaleFn   = nullptr;  // USceneComponent::K2_GetComponentScale
void*   g_setLocFn     = nullptr;  // USceneComponent::K2_SetWorldLocation
void*   g_setScaleFn   = nullptr;  // USceneComponent::SetWorldScale3D

struct Vec3 { float x, y, z; };

ue_wrap::class_ready::Group* g_group = nullptr;

bool Resolved() { return ue_wrap::class_ready::IsReady(g_group); }

// The game mode, the master and the engine's scene component are loaded, and again each time any is listed anew
// (class_ready). Refused when a member is missing: the lane stays off for this listing.
bool OnReady(void*, void* const* classes) {
    void* const gmCls = classes[0];
    void* const masterCls = classes[1];
    void* const sceneCls = classes[2];
    g_offMaster = R::FindPropertyOffset(gmCls, L"cockroachMaster");
    if (g_offMaster < 0)
        UE_LOGW("roach_sync: mainGamemode_C has no cockroachMaster -- off for this listing; game version mismatch?");
    g_offRoaches = R::FindPropertyOffset(masterCls, L"roaches");
    g_offCount = R::FindPropertyOffset(masterCls, L"Count");
    g_offMaxAmount = R::FindPropertyOffset(masterCls, L"maxAmount");
    g_addRoachFn = R::FindFunction(masterCls, L"addRoach");
    g_delRoachFn = R::FindFunction(masterCls, L"deleteRoach");
    g_getLocFn   = R::FindFunction(sceneCls, L"K2_GetComponentLocation");
    g_getScaleFn = R::FindFunction(sceneCls, L"K2_GetComponentScale");
    g_setLocFn   = R::FindFunction(sceneCls, L"K2_SetWorldLocation");
    g_setScaleFn = R::FindFunction(sceneCls, L"SetWorldScale3D");
    const bool complete = g_offMaster >= 0 && g_offRoaches >= 0 && g_addRoachFn && g_delRoachFn && g_getLocFn &&
                          g_getScaleFn && g_setLocFn && g_setScaleFn;
    if (!complete) {
        UE_LOGW("roach_sync: resolution INCOMPLETE (master=0x%X roaches@0x%X addRoach=%s deleteRoach=%s scene verbs=%s) -- "
                "off for this listing; game version mismatch?", g_offMaster, g_offRoaches,
                g_addRoachFn ? "yes" : "no", g_delRoachFn ? "yes" : "no",
                (g_getLocFn && g_getScaleFn && g_setLocFn && g_setScaleFn) ? "yes" : "no");
        return false;
    }
    UE_LOGI("roach_sync: resolved (master@0x%X roaches@0x%X count@%d maxAmount@%d addRoach=%p deleteRoach=%p "
            "loc/scale get+set=ok)", g_offMaster, g_offRoaches, g_offCount, g_offMaxAmount, g_addRoachFn, g_delRoachFn);
    return true;
}

void OnGone(void*) {
    g_offMaster = g_offRoaches = g_offCount = g_offMaxAmount = -1;
    g_addRoachFn = g_delRoachFn = g_getLocFn = g_getScaleFn = g_setLocFn = g_setScaleFn = nullptr;
}

// Watches the three classes once; the callback above answers when they are loaded.
void ResolvePass() {
    if (g_group) return;
    static const wchar_t* const kNames[] = {L"mainGamemode_C", L"cockroachMaster_C", L"SceneComponent"};
    g_group = ue_wrap::class_ready::Watch(kNames, 3, &OnReady, &OnGone, nullptr);
}

// ---- the live master, read off the world's gamemode ----

void* Master() {
    void* gm = ue_wrap::world_singleton::Gamemode();
    if (!gm || g_offMaster < 0) return nullptr;
    void* m = *reinterpret_cast<void* const*>(reinterpret_cast<uint8_t*>(gm) + g_offMaster);
    if (!m || !R::IsLive(m)) return nullptr;
    return m;
}

struct FArrayRaw { void* Data; int32_t Num; int32_t Max; };

// Valid (non-null, live) roach components in array order, with their RAW index
// (deleteRoach takes the raw index; the wire carries the ORDINAL order).
struct RoachSlot { void* comp; int32_t rawIdx; };

void ReadRoaches(void* master, std::vector<RoachSlot>& out) {
    out.clear();
    if (!master || g_offRoaches < 0) return;
    const FArrayRaw* arr = reinterpret_cast<const FArrayRaw*>(
        reinterpret_cast<uint8_t*>(master) + g_offRoaches);
    if (!arr->Data || arr->Num <= 0) return;
    void* const* elems = reinterpret_cast<void* const*>(arr->Data);
    for (int32_t i = 0; i < arr->Num && out.size() < coop::net::kRoachSnapshotCap; ++i) {
        void* c = elems[i];
        if (c && R::IsLive(c)) out.push_back({c, i});
    }
}

bool GetCompLocation(void* comp, Vec3& out) {
    ue_wrap::ParamFrame f(g_getLocFn);
    if (!f.valid() || !ue_wrap::Call(comp, f)) return false;
    return f.GetRaw(L"ReturnValue", &out, sizeof(out));
}

bool GetCompScale(void* comp, Vec3& out) {
    ue_wrap::ParamFrame f(g_getScaleFn);
    if (!f.valid() || !ue_wrap::Call(comp, f)) return false;
    return f.GetRaw(L"ReturnValue", &out, sizeof(out));
}

void SetCompLocation(void* comp, const Vec3& v) {
    ue_wrap::ParamFrame f(g_setLocFn);
    if (!f.valid()) return;
    f.SetRaw(L"NewLocation", &v, sizeof(v));
    f.Set<bool>(L"bSweep", false);
    f.Set<bool>(L"bTeleport", true);
    ue_wrap::Call(comp, f);
}

void SetCompScale(void* comp, float s) {
    Vec3 v{s, s, s};
    ue_wrap::ParamFrame f(g_setScaleFn);
    if (!f.valid()) return;
    // USceneComponent::SetWorldScale3D(FVector NewScale): a write under another name fails and the call
    // would go out with a zero scale, which hid the roach. No call without the write.
    if (!f.SetRaw(L"NewScale", &v, sizeof(v))) return;
    ue_wrap::Call(comp, f);
}

float Dist2(const Vec3& a, const Vec3& b) {
    const float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
    return dx * dx + dy * dy + dz * dz;
}

long long NowMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

long long g_lastPollMs = 0;

// ---- HOST: snapshot + change detection + paged send ----
struct SnapEntry { Vec3 loc; float scale; };
std::vector<SnapEntry> g_lastSent;    // baseline for drift detection
uint32_t  g_seq = 0;
long long g_lastSendMs = 0;
void*     g_polledMaster = nullptr;   // re-prime on world/save reload

bool ReadSnapshot(void* master, std::vector<SnapEntry>& out) {
    std::vector<RoachSlot> slots;
    ReadRoaches(master, slots);
    out.clear();
    out.reserve(slots.size());
    for (const auto& s : slots) {
        SnapEntry e{};
        if (!GetCompLocation(s.comp, e.loc)) continue;
        Vec3 sc{1.f, 1.f, 1.f};
        GetCompScale(s.comp, sc);
        e.scale = sc.x;  // uniform (the game scales roaches uniformly)
        out.push_back(e);
    }
    return true;
}

bool SnapshotChanged(const std::vector<SnapEntry>& cur) {
    if (cur.size() != g_lastSent.size()) return true;
    const float d2 = kDriftResendDist * kDriftResendDist;
    for (size_t i = 0; i < cur.size(); ++i) {
        if (Dist2(cur[i].loc, g_lastSent[i].loc) > d2) return true;
        if (std::fabs(cur[i].scale - g_lastSent[i].scale) > kApplyScaleEpsilon) return true;
    }
    return false;
}

// Send the full snapshot as pages; toSlot < 0 broadcasts to every client.
void SendSnapshot(coop::net::Session* s, const std::vector<SnapEntry>& snap, int toSlot) {
    ++g_seq;
    const int total = static_cast<int>(snap.size());
    const int pages = total == 0 ? 1
                                 : (total + coop::net::kRoachEntriesPerPage - 1) /
                                       coop::net::kRoachEntriesPerPage;
    for (int pg = 0; pg < pages; ++pg) {
        coop::net::RoachStatePayload p{};
        p.seq        = g_seq;
        p.page       = static_cast<uint8_t>(pg);
        p.pageCount  = static_cast<uint8_t>(pages);
        p.totalCount = static_cast<uint8_t>(total);
        const int base = pg * coop::net::kRoachEntriesPerPage;
        int n = 0;
        for (; n < coop::net::kRoachEntriesPerPage && base + n < total; ++n) {
            const SnapEntry& e = snap[base + n];
            p.entries[n] = {e.loc.x, e.loc.y, e.loc.z, e.scale};
        }
        p.entryCount = static_cast<uint8_t>(n);
        const bool ok = toSlot < 0
            ? s->SendReliable(coop::net::ReliableKind::RoachState, &p, sizeof(p))
            : s->SendReliableToSlot(toSlot, coop::net::ReliableKind::RoachState, &p, sizeof(p));
        if (!ok) {
            UE_LOGW("roach_sync: RoachState send FAILED (seq=%u page %d/%d, toSlot=%d)",
                    g_seq, pg + 1, pages, toSlot);
            return;  // partial snapshot: receiver's seq/page assembly discards it
        }
    }
}

// ---- CLIENT: page assembly + ordinal apply + local-consumption tracking ----
uint32_t g_asmSeq = 0;
uint16_t g_asmPagesGot = 0;      // bitmask (pageCount <= 11 for 128 roaches)
uint8_t  g_asmPageCount = 0;
uint8_t  g_asmTotal = 0;
SnapEntry g_asmEntries[coop::net::kRoachSnapshotCap];

// The tracked mirror set: component + internal index + last applied position.
// Liveness on THIS set is the local-consumption detector (a native eat/stomp
// K2_DestroyComponent's the entry -- no polling dispatches needed).
// `burger` is the look this peer gave the copy (the burger look, below): the mesh is set only when the roll differs.
struct TrackedRoach { void* comp; int32_t idx; Vec3 loc; bool burger = false; };
std::vector<TrackedRoach> g_tracked;
bool  g_haveApplied = false;
// [dev] what the roach drill reads (DevRead): the snapshots applied, the rebuilds they made, and the roaches the last look
// roll passed over.
uint32_t g_dApplied = 0;
uint32_t g_dRebuilds = 0;
int      g_dRollSaw = 0;
uint32_t g_dIntervalFailed = 0;   // the summoner's tick interval reads that failed
void* g_trackedMaster = nullptr;  // the master the tracked set belongs to (teardown guard)

// `carryLooks`: the components are the ones the last set held (an ordinal drive moves them), so each keeps its look; after
// a rebuild every component is new, and a recycled address must not inherit one.
void RebuildTracked(void* master, bool carryLooks) {
    std::vector<TrackedRoach> before;
    if (carryLooks) before.swap(g_tracked);
    g_tracked.clear();
    g_trackedMaster = master;
    std::vector<RoachSlot> slots;
    ReadRoaches(master, slots);
    for (const auto& s : slots) {
        Vec3 loc{};
        if (!GetCompLocation(s.comp, loc)) continue;
        const int32_t idx = R::InternalIndexOf(s.comp);
        bool burger = false;
        for (const TrackedRoach& b : before)
            if (b.comp == s.comp && b.idx == idx) { burger = b.burger; break; }
        g_tracked.push_back({s.comp, idx, loc, burger});
    }
}

// The host's roaches this peer's addRoach takes. cockroachMaster_C::addRoach (its Blueprint bytecode)
// returns without adding when the roach's distance to GetPlayerCameraManager(0)->K2_GetActorLocation() is not under
// 10000 (`Vector_Distance < 10000`), and when `count < maxAmount` fails (this peer's own setting): given every host
// roach, a client away from them rebuilt every second for a count it never reached (Ghezra/Multivoid issue 42: 12,628
// rebuilds in 4.5 h, each a delete and re-add of every roach). kNearCm keeps 500 cm inside the BP's 10000, so a roach
// at the edge is not added and refused in turn. The distance is read from the same actor the BP reads, the local
// player's camera manager, so there is no "unread" value to stand in for: when that actor or its location is not
// there yet, nothing is taken and the next snapshot (a keepalive every 10 s) is applied instead. False then.
constexpr float kNearCm = 9500.f;
bool TakeableHere(void* master, const SnapEntry* entries, int total, std::vector<SnapEntry>& out) {
    out.clear();
    // roach_take_all_off: every host roach is asked of this peer's addRoach, as before the filter, the roach drill's red arm.
    static const bool takeAll = coop::config::ResolveFlag(coop::config_registry::rows::roach_take_all_off);
    if (takeAll) {
        out.assign(entries, entries + total);
        return true;
    }
    void* const camMgr = ue_wrap::world_singleton::Find(ue_wrap::profile::name::PlayerCameraManagerClass);
    ue_wrap::FVector cam{};
    if (!camMgr || !ue_wrap::engine::TryGetActorLocation(camMgr, cam)) return false;
    const Vec3 c{cam.X, cam.Y, cam.Z};
    int cap = total;
    if (g_offMaxAmount >= 0) cap = *reinterpret_cast<const int32_t*>(static_cast<const uint8_t*>(master) + g_offMaxAmount);
    for (int i = 0; i < total && static_cast<int>(out.size()) < cap; ++i) {
        const Vec3 at{entries[i].loc.x, entries[i].loc.y, entries[i].loc.z};
        if (Dist2(at, c) <= kNearCm * kNearCm) out.push_back(entries[i]);
    }
    return true;
}

// ---- the burger look (CLIENT) ----
// The game's own timer for the look is an actor tick: ticker_roachSummoner_C.ReceiveTick calls
// cockroachMaster.summonRoach(), which, for each roach, runs setStaticMesh(randomBoolWithWeight(clamp(food, 0, 15) / 15)
// ? cockroach : burger) on the local save's food (the Blueprint bytecode of ticker_roachSummoner and cockroachMaster; the
// class default TickInterval is 1 s). A client's summoner and master are parked, so that tick never reaches its roaches, and
// nothing announces the roll: below 15 food a roach shows as a burger with the chance 1 - food/15, rolled again at every
// tick of that timer. The look is the hungry player's own sight and the roach under it is the host's, so a client rolls
// the look of its own copies from its own food at the ticker's default interval (this is the timer's emulation, not a poll
// of a signal) and after each rebuild; the host's game rolls the host's, and no look is ever sent.
void* g_burgerMesh = nullptr;
void* g_roachMesh = nullptr;
void* g_meshesSoughtFor = nullptr;  // the master they were sought for: a walk of the static meshes once a world
long long g_lookEveryMs = 0;   // the summoner's tick interval, read once
long long g_nextLookMs = 0;
bool g_rollNow = false;        // a rebuild made new copies, with the roach mesh
int g_lastHungry = -1;      // 1 hungry, 0 fed: the look log says each change of it

bool FindLookMeshes() {
    if (g_burgerMesh && g_roachMesh && R::IsLive(g_burgerMesh) && R::IsLive(g_roachMesh)) return true;
    if (g_meshesSoughtFor == g_trackedMaster) return false;
    g_meshesSoughtFor = g_trackedMaster;
    g_burgerMesh = g_roachMesh = nullptr;
    for (void* m : R::FindObjectsByClass(L"StaticMesh")) {
        const std::wstring n = R::ToString(R::NameOf(m));
        if (n == L"burger") g_burgerMesh = m;
        else if (n == L"cockroach") g_roachMesh = m;
    }
    UE_LOGI("roach_sync: the burger look's meshes -- burger=%p cockroach=%p", g_burgerMesh, g_roachMesh);
    return g_burgerMesh && g_roachMesh;
}

// The summoner's tick interval, read once from its class default object (the way lib_C's and GameplayStatics' defaults are
// reached, R::FindClassDefaultObject, a walk of the object array). 0 while it cannot be read: the class is not loaded yet
// (the object index says so without a walk, and only a loaded class is walked for its default object), or the read
// failed or gave no interval, which is tried again after kIntervalRetryMs, never at every poll. Nothing is latched
// but a value read.
constexpr long long kIntervalRetryMs = 30000;
long long g_intervalRetryMs = 0;
long long SummonEveryMs() {
    if (g_lookEveryMs) return g_lookEveryMs;
    if (!ue_wrap::object_index::ClassByName(L"ticker_roachSummoner_C")) return 0;
    const long long now = NowMs();
    if (now < g_intervalRetryMs) return 0;
    g_intervalRetryMs = now + kIntervalRetryMs;
    void* const cdo = R::FindClassDefaultObject(L"ticker_roachSummoner_C");
    // roach_interval_off, the roach drill's red arm (interval): the function is not looked up, so the read fails as it did
    // when it asked the summoner's own class alone.
    static const bool intervalOff = coop::config::ResolveFlag(coop::config_registry::rows::roach_interval_off);
    ue_wrap::ParamFrame f(cdo && !intervalOff
                              ? R::FindDispatchFunction(R::ClassOf(cdo), L"GetActorTickInterval", nullptr)
                              : nullptr);
    if (!cdo || !f.valid() || !ue_wrap::Call(cdo, f) || !(f.Get<float>(L"ReturnValue") > 0.f)) {
        ++g_dIntervalFailed;
        UE_LOGW("roach_sync: the summoner's tick interval could not be read (default object %p); asked again in %lld s",
                cdo, kIntervalRetryMs / 1000);
        return 0;
    }
    g_lookEveryMs = static_cast<long long>(f.Get<float>(L"ReturnValue") * 1000.f);
    UE_LOGI("roach_sync: the burger look is rolled every %lld ms here", g_lookEveryMs);
    return g_lookEveryMs;
}

// A roach whose roll differs from the look it has gets the mesh set; one that does not is not called.
void RollLooks() {
    if (g_tracked.empty() || !FindLookMeshes()) return;
    g_dRollSaw = static_cast<int>(g_tracked.size());
    // roach_look_off: the roll is counted and nothing is set, the roach drill's red arm.
    static const bool lookOff = coop::config::ResolveFlag(coop::config_registry::rows::roach_look_off);
    if (lookOff) return;
    float food = 100.f;
    if (!ue_wrap::vitals::Read(ue_wrap::vitals::Field::Food, &food)) return;
    const float roachWeight = std::clamp(food, 0.f, 15.f) / 15.f;
    static std::mt19937 rng{std::random_device{}()};
    std::uniform_real_distribution<float> roll(0.f, 1.f);
    int burgers = 0;
    for (TrackedRoach& t : g_tracked) {
        if (!R::IsLiveByIndex(t.comp, t.idx)) continue;
        const bool burger = !(roll(rng) < roachWeight);   // roachWeight 1 (food 15 or more): never
        if (burger != t.burger && ue_wrap::engine::SetStaticMesh(t.comp, burger ? g_burgerMesh : g_roachMesh))
            t.burger = burger;
        burgers += t.burger ? 1 : 0;
    }
    // Said when the player passes between hungry (below 15 food) and fed, not at each roll: below 15 the count is random.
    const int hungry = food < 15.f ? 1 : 0;
    if (hungry != g_lastHungry) {
        g_lastHungry = hungry;
        UE_LOGI("roach_sync: this player is %s: %d of %zu roach(es) look like burgers (food %.1f)", hungry ? "hungry" : "fed",
                burgers, g_tracked.size(), food);
    }
}

void ApplySnapshot(const SnapEntry* hostEntries, int hostTotal) {
    void* master = Master();
    if (!master) return;  // no world/master yet; the next snapshot re-delivers
    std::vector<RoachSlot> slots;
    ReadRoaches(master, slots);
    std::vector<SnapEntry> near;
    if (!TakeableHere(master, hostEntries, hostTotal, near)) return;   // the camera manager is not readable: the next snapshot
    const SnapEntry* entries = near.data();
    const int total = static_cast<int>(near.size());
    ++g_dApplied;

    if (static_cast<int>(slots.size()) == total) {
        // Ordinal drive: k-th local valid slot <- k-th snapshot entry.
        for (int i = 0; i < total; ++i) {
            Vec3 cur{};
            const Vec3 want{entries[i].loc.x, entries[i].loc.y, entries[i].loc.z};
            if (GetCompLocation(slots[i].comp, cur) &&
                Dist2(cur, want) > kApplyMoveEpsilon * kApplyMoveEpsilon) {
                SetCompLocation(slots[i].comp, want);
            }
            Vec3 sc{1.f, 1.f, 1.f};
            if (GetCompScale(slots[i].comp, sc) &&
                std::fabs(sc.x - entries[i].scale) > kApplyScaleEpsilon) {
                SetCompScale(slots[i].comp, entries[i].scale);
            }
        }
    } else {
        // Population rebuild via the game's OWN mutators (array/Count/collision
        // stay SP-consistent). deleteRoach nulls the slot (no index shift), so
        // deleting in array order is safe; addRoach appends.
        for (const auto& s : slots) {
            ue_wrap::ParamFrame del(g_delRoachFn);
            if (!del.valid()) break;
            del.Set<int32_t>(L"IndexToRemove", s.rawIdx);
            del.Set<bool>(L"crush", false);
            ue_wrap::Call(master, del);
        }
        // Every roach is gone, so the count addRoach checks is 0: a count that drifted above the array
        // (a component destroyed past deleteRoach) would refuse the adds below.
        if (g_offCount >= 0) *reinterpret_cast<int32_t*>(static_cast<uint8_t*>(master) + g_offCount) = 0;
        for (int i = 0; i < total; ++i) {
            ue_wrap::ParamFrame add(g_addRoachFn);
            if (!add.valid()) break;
            const Vec3 loc{entries[i].loc.x, entries[i].loc.y, entries[i].loc.z};
            const Vec3 size{entries[i].scale, entries[i].scale, entries[i].scale};
            add.SetRaw(L"Location", &loc, sizeof(loc));
            add.SetRaw(L"Size", &size, sizeof(size));
            add.Set<bool>(L"bypassCheck", true);
            ue_wrap::Call(master, add);
        }
        // addRoach returns silently for a roach it refuses: past the 100 m or the cap (filtered above), or, with bypassCheck
        // too, when the line trace 100 cm under the location hits nothing or a simulating body. The array says how many
        // it took, so a rebuild that is refused some says how many, and the rebuild rate stays readable.
        std::vector<RoachSlot> added;
        ReadRoaches(master, added);
        const int refused = total - static_cast<int>(added.size());
        UE_LOGI("roach_sync: client REBUILT population (%zu local -> %zu added of %d asked, the host has %d: the rest past "
                "this player's 95 m or its cap)%s", slots.size(), added.size(), total, hostTotal,
                refused > 0 ? " -- addRoach refused some of those it was asked (no floor within 100 cm under, or a "
                              "simulating body there)" : "");
        g_rollNow = true;  // the new copies carry the roach mesh
        ++g_dRebuilds;
    }
    RebuildTracked(master, /*carryLooks*/ static_cast<int>(slots.size()) == total);
    g_haveApplied = true;
}

// Client 1 Hz: any tracked component that died locally (and not via our own
// apply, which rebuilds g_tracked) was consumed by the LOCAL player's native
// eat/stomp event -> forward the intent.
void DetectLocalConsumption(coop::net::Session* s) {
    if (!g_haveApplied || g_tracked.empty()) return;
    // Master-liveness gate. A client WORLD TEARDOWN while the session is still
    // connected -- an idle death dropping to the menu does it -- kills every tracked
    // component at once, and without this gate that mass death would stream false
    // RoachConsumed intents at host-correct positions and WIPE the host's live
    // population. A dead or REPLACED master means the deaths were structural, not
    // consumption.
    void* master = Master();
    if (!master || master != g_trackedMaster) {
        g_tracked.clear();
        g_haveApplied = false;
        return;
    }
    int sent = 0;
    size_t w = 0;
    for (size_t r = 0; r < g_tracked.size(); ++r) {
        TrackedRoach& t = g_tracked[r];
        if (R::IsLiveByIndex(t.comp, t.idx)) { g_tracked[w++] = t; continue; }
        if (sent < kMaxIntentsPerTick) {
            coop::net::RoachConsumedPayload p{t.loc.x, t.loc.y, t.loc.z};
            if (s->SendReliable(coop::net::ReliableKind::RoachConsumed, &p, sizeof(p))) {
                ++sent;
                UE_LOGI("roach_sync: local roach consumed at (%.0f,%.0f,%.0f) -> intent to host",
                        t.loc.x, t.loc.y, t.loc.z);
            } else {
                g_tracked[w++] = t;  // send failed -> keep, retry next tick
            }
        } else {
            g_tracked[w++] = t;      // over the per-tick cap -> retry next tick
        }
    }
    g_tracked.resize(w);
}

}  // namespace

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
}

void Tick() {
    if (!GT::IsGameThread()) return;
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->connected()) return;
    const long long now = NowMs();
    if (now - g_lastPollMs < kPollIntervalMs) return;
    g_lastPollMs = now;
    ResolvePass();
    if (!Resolved()) return;

    if (s->role() != coop::net::Role::Host) {
        DetectLocalConsumption(s);
        if (g_haveApplied && (g_rollNow || now >= g_nextLookMs)) {
            const bool afterRebuild = g_rollNow;
            g_rollNow = false;
            const long long every = SummonEveryMs();
            g_nextLookMs = now + every;   // 0 while the interval is unread: it is read again at the next poll
            if (afterRebuild || every) RollLooks();
        }
        return;
    }

    // HOST: poll -> paged broadcast on change / drift / keepalive.
    void* master = Master();
    if (!master) return;
    std::vector<SnapEntry> snap;
    ReadSnapshot(master, snap);
    if (master != g_polledMaster) {
        // World/save reload minted a new master -- re-prime silently (the
        // serverbox re-prime rule: a prime never masquerades as an edge).
        g_polledMaster = master;
        g_lastSent = snap;
        g_lastSendMs = now;
        return;
    }
    const bool changed   = SnapshotChanged(snap);
    const bool keepalive = (now - g_lastSendMs >= kKeepaliveMs) &&
                           (!snap.empty() || !g_lastSent.empty());
    if (!changed && !keepalive) return;
    g_lastSent = snap;
    g_lastSendMs = now;
    SendSnapshot(s, snap, -1);
    if (changed)
        UE_LOGI("roach_sync: host broadcast %zu roach(es) (seq=%u)", snap.size(), g_seq);
}

void OnState(const coop::net::RoachStatePayload& payload) {
    if (!GT::IsGameThread()) { UE_LOGW("roach_sync: OnState off-game-thread -- dropping"); return; }
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s) return;
    ResolvePass();
    if (!Resolved()) return;  // the keepalive re-delivers post-resolve
    if (payload.pageCount == 0 || payload.page >= payload.pageCount ||
        payload.pageCount > (coop::net::kRoachSnapshotCap + coop::net::kRoachEntriesPerPage - 1) /
                                coop::net::kRoachEntriesPerPage ||
        payload.totalCount > coop::net::kRoachSnapshotCap ||
        payload.entryCount > coop::net::kRoachEntriesPerPage) {  // entries[] is Entry[12] -- OOB read otherwise
        UE_LOGW("roach_sync: malformed RoachState (page %u/%u entries=%u total=%u) -- dropping",
                payload.page, payload.pageCount, payload.entryCount, payload.totalCount);
        return;
    }
    if (payload.seq != g_asmSeq) {  // new snapshot -> restart assembly
        g_asmSeq = payload.seq;
        g_asmPagesGot = 0;
        g_asmPageCount = payload.pageCount;
        g_asmTotal = payload.totalCount;
    }
    const int base = payload.page * coop::net::kRoachEntriesPerPage;
    for (int i = 0; i < payload.entryCount && base + i < coop::net::kRoachSnapshotCap; ++i) {
        const auto& e = payload.entries[i];
        g_asmEntries[base + i] = SnapEntry{{e.x, e.y, e.z}, e.scale};
    }
    g_asmPagesGot |= static_cast<uint16_t>(1u << payload.page);
    const uint16_t want = static_cast<uint16_t>((1u << g_asmPageCount) - 1u);
    if ((g_asmPagesGot & want) != want) return;  // more pages coming (in-order lane)
    ApplySnapshot(g_asmEntries, g_asmTotal);
}

void OnConsumedIntent(const coop::net::RoachConsumedPayload& payload, int senderPeerSlot) {
    if (!GT::IsGameThread()) { UE_LOGW("roach_sync: OnConsumedIntent off-game-thread -- dropping"); return; }
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || s->role() != coop::net::Role::Host) return;
    if (senderPeerSlot <= 0) {
        UE_LOGW("roach_sync: RoachConsumed from slot=%d (not a client) -- dropping", senderPeerSlot);
        return;
    }
    ResolvePass();
    if (!Resolved()) return;
    void* master = Master();
    if (!master) return;
    std::vector<RoachSlot> slots;
    ReadRoaches(master, slots);
    const Vec3 at{payload.x, payload.y, payload.z};
    int32_t bestIdx = -1;
    float bestD2 = kAdjudicateRadius * kAdjudicateRadius;
    for (const auto& slot : slots) {
        Vec3 loc{};
        if (!GetCompLocation(slot.comp, loc)) continue;
        const float d2 = Dist2(loc, at);
        if (d2 <= bestD2) { bestD2 = d2; bestIdx = slot.rawIdx; }
    }
    if (bestIdx < 0) {
        // Already gone (host trim raced the intent) or a stale/duplicate
        // intent -- benign; the periodic snapshot has converged everyone.
        UE_LOGI("roach_sync: consumed-intent from slot %d matched no roach within %.0f -- no-op",
                senderPeerSlot, kAdjudicateRadius);
        return;
    }
    ue_wrap::ParamFrame del(g_delRoachFn);
    if (!del.valid()) return;
    del.Set<int32_t>(L"IndexToRemove", bestIdx);
    del.Set<bool>(L"crush", false);
    ue_wrap::Call(master, del);
    UE_LOGI("roach_sync: slot %d consumed roach rawIdx=%d (d=%.0f) -- deleted; next poll broadcasts",
            senderPeerSlot, bestIdx, std::sqrt(bestD2));
}

void QueueConnectBroadcastForSlot(int slot) {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->connected() || s->role() != coop::net::Role::Host) return;
    if (slot < 0 || slot >= static_cast<int>(coop::players::kMaxPeers)) return;
    if (!Resolved()) return;  // no world yet -> the keepalive delivers state
    void* master = Master();
    if (!master) return;
    std::vector<SnapEntry> snap;
    ReadSnapshot(master, snap);
    if (snap.empty()) return;  // joiner starts at zero roaches natively
    SendSnapshot(s, snap, slot);
    UE_LOGI("roach_sync: connect-snapshot -- %zu roach(es) to slot %d", snap.size(), slot);
}

DevReading DevRead() {
    DevReading r;
    r.applied = g_dApplied;
    r.rebuilds = g_dRebuilds;
    r.rollSaw = g_dRollSaw;
    r.intervalMs = g_lookEveryMs;
    r.intervalFailed = g_dIntervalFailed;
    void* const master = Master();
    std::vector<RoachSlot> slots;
    ReadRoaches(master, slots);
    r.local = static_cast<int>(slots.size());
    // The meshes the engine holds, not the look this lane kept: a component's own StaticMesh against the burger asset.
    for (const TrackedRoach& t : g_tracked) {
        if (!R::IsLiveByIndex(t.comp, t.idx)) continue;
        ++r.tracked;
        const int32_t off = g_burgerMesh ? R::FindPropertyOffset(R::ClassOf(t.comp), L"StaticMesh") : -1;
        if (off >= 0 && *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(t.comp) + off) == g_burgerMesh) ++r.burgers;
    }
    return r;
}

bool DevSetMaxAmount(int value) {
    void* const master = Master();
    if (!master || g_offMaxAmount < 0) return false;
    *reinterpret_cast<int32_t*>(static_cast<uint8_t*>(master) + g_offMaxAmount) = value;
    return true;
}

bool DevAddRoach(float x, float y, float z) {
    void* const master = Master();
    if (!master || !g_addRoachFn) return false;
    std::vector<RoachSlot> before, after;
    ReadRoaches(master, before);
    ue_wrap::ParamFrame add(g_addRoachFn);
    if (!add.valid()) return false;
    const Vec3 loc{x, y, z};
    const Vec3 size{0.8f, 0.8f, 0.8f};
    add.SetRaw(L"Location", &loc, sizeof(loc));
    add.SetRaw(L"Size", &size, sizeof(size));
    add.Set<bool>(L"bypassCheck", true);
    ue_wrap::Call(master, add);
    ReadRoaches(master, after);
    return after.size() > before.size();
}

bool DevCrushFirst() {
    void* const master = Master();
    std::vector<RoachSlot> slots;
    ReadRoaches(master, slots);
    Vec3 at{};
    if (slots.empty() || !GetCompLocation(slots[0].comp, at)) return false;
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(master), L"tryCrush"));
    return f.valid() && f.SetRaw(L"loc", &at, sizeof(at)) && f.Set<void*>(L"object", slots[0].comp) &&
           ue_wrap::Call(master, f);
}

void OnDisconnect() {
    g_polledMaster = nullptr;
    g_lastSent.clear();
    g_lastSendMs = 0; g_lastPollMs = 0;
    g_asmSeq = 0; g_asmPagesGot = 0; g_asmPageCount = 0; g_asmTotal = 0;
    g_tracked.clear();
    g_trackedMaster = nullptr;
    g_haveApplied = false;
    g_lastHungry = -1;
    g_intervalRetryMs = 0;
    g_session.store(nullptr, std::memory_order_release);
}

}  // namespace coop::roach_sync

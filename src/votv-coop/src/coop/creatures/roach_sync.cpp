// coop/creatures/roach_sync.cpp -- see coop/creatures/roach_sync.h for the
// design + the bytecode ground truth. Shapes reused: serverbox_sync (lazy
// resolve + the host's timed read + client apply of the host's row + connect
// replay), prop lanes (IsLiveAt liveness on a tracked set). The host reads
// its roaches at the snapshot pace (SendEveryMs), a client walks its copies
// between snapshots (roach_glide) and asks for the one it removes (roach_consume).

#include "coop/creatures/roach_sync.h"

#include "coop/creatures/roach_consume.h"
#include "coop/creatures/roach_glide.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"  // kMaxPeers

#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/core/cached_obj_ref.h"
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
#include <bitset>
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

constexpr long long kPollIntervalMs     = 1000;   // the client's look roll
constexpr long long kKeepaliveMs        = 10000;  // periodic full resend (join/loss convergence)
constexpr float     kDriftResendDist    = 2.f;    // any roach moved this far -> resend
constexpr float     kTurnResendDeg      = 3.f;    // or turned this far
constexpr float     kApplyScaleEpsilon  = 0.05f;
constexpr float     kAdjudicateRadius   = 200.f;  // RoachConsumed nearest-match cap

// ---- resolution (class_ready: set when the group is ready, dropped when a class of it is unlisted) ----
int32_t g_offMaster    = -1;       // AcockroachMaster_C* cockroachMaster (0x910 in the dump)
int32_t g_offRoaches   = -1;       // TArray<UStaticMeshComponent*> roaches (0x238)
int32_t g_offCount     = -1;       // int32 Count, what addRoach checks against maxAmount (optional)
int32_t g_offMaxAmount = -1;       // int32 maxAmount, this peer's own roach setting (optional)
void*   g_addRoachFn   = nullptr;  // addRoach(FVector Location, FVector Size, bool bypassCheck)
void*   g_delRoachFn   = nullptr;  // deleteRoach(int32 IndexToRemove, bool crush)
void*   g_getLocFn     = nullptr;  // USceneComponent::K2_GetComponentLocation
void*   g_getScaleFn   = nullptr;  // USceneComponent::K2_GetComponentScale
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
    g_setScaleFn = R::FindFunction(sceneCls, L"SetWorldScale3D");
    const bool complete = g_offMaster >= 0 && g_offRoaches >= 0 && g_addRoachFn && g_delRoachFn && g_getLocFn &&
                          g_getScaleFn && g_setScaleFn;
    if (!complete) {
        UE_LOGW("roach_sync: resolution INCOMPLETE (master=0x%X roaches@0x%X addRoach=%s deleteRoach=%s scene verbs=%s) -- "
                "off for this listing; game version mismatch?", g_offMaster, g_offRoaches,
                g_addRoachFn ? "yes" : "no", g_delRoachFn ? "yes" : "no",
                (g_getLocFn && g_getScaleFn && g_setScaleFn) ? "yes" : "no");
        return false;
    }
    UE_LOGI("roach_sync: resolved (master@0x%X roaches@0x%X count@%d maxAmount@%d addRoach=%p deleteRoach=%p "
            "loc/scale get+set=ok)", g_offMaster, g_offRoaches, g_offCount, g_offMaxAmount, g_addRoachFn, g_delRoachFn);
    return true;
}

void OnGone(void*) {
    g_offMaster = g_offRoaches = g_offCount = g_offMaxAmount = -1;
    g_addRoachFn = g_delRoachFn = g_getLocFn = g_getScaleFn = g_setScaleFn = nullptr;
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

// The host's snapshot pace: four a second, slowed by a tenth of a second a page past two and a half pages. A full
// infestation (15 pages) still costs more bytes a second than a small one, about 2.2 KB against 0.9 KB for one page.
// The client reads the same pace off a snapshot's page count, the time its roaches take to walk to its poses.
long long SendEveryMs(int pages) { return std::max(250LL, 100LL * pages); }

// A rotation axis on the wire: 65536 steps a turn, a whole turn wrapping to 0.
uint16_t PackAxis(float deg) {
    return static_cast<uint16_t>(static_cast<int32_t>(std::lround(deg * 65536.f / 360.f)) & 0xFFFF);
}
float UnpackAxis(uint16_t v) { return static_cast<float>(v) * 360.f / 65536.f; }

// ---- HOST: snapshot + change detection + paged send ----
// `ordinal`, on a client: the entry's place in the host's snapshot, kept through the filtering.
struct SnapEntry { Vec3 loc; float scale; ue_wrap::FRotator rot; int ordinal = 0; };
std::vector<SnapEntry> g_lastSent;    // baseline for drift detection
uint32_t  g_seq = 0;
long long g_lastSendMs = 0;
int       g_lastPages = 1;            // the pages of the last snapshot sent: the host's pace
void*     g_polledMaster = nullptr;   // re-prime on world/save reload
std::bitset<coop::players::kMaxPeers> g_owed;   // slots skipped for their reliable backlog, owed the current population

uint32_t  g_dPagesSent = 0;           // [dev] the host's RoachState pages sent (DevRead)
uint32_t  g_dSendFailed = 0;          // [dev] the host's failed sends
uint32_t  g_dSkipped = 0;             // [dev] snapshots a slot was skipped for, its reliable backlog not clear

bool ReadSnapshot(void* master, std::vector<SnapEntry>& out) {
    std::vector<RoachSlot> slots;
    ReadRoaches(master, slots);
    out.clear();
    out.reserve(slots.size());
    for (const auto& s : slots) {
        SnapEntry e{};
        if (!GetCompLocation(s.comp, e.loc)) continue;
        ue_wrap::engine::TryGetComponentWorldRotation(s.comp, e.rot);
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
        if (ue_wrap::engine::RotatorAngleDeg(cur[i].rot, g_lastSent[i].rot) > kTurnResendDeg) return true;
    }
    return false;
}

// Send the full snapshot as pages to one client.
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
            p.entries[n] = {e.loc.x, e.loc.y, e.loc.z, e.scale, PackAxis(e.rot.Pitch), PackAxis(e.rot.Yaw),
                            PackAxis(e.rot.Roll), 0};
        }
        p.entryCount = static_cast<uint8_t>(n);
        const bool ok = s->SendReliableToSlot(toSlot, coop::net::ReliableKind::RoachState, &p, sizeof(p));
        if (ok) ++g_dPagesSent;
        if (!ok) {
            ++g_dSendFailed;
            UE_LOGW("roach_sync: RoachState send FAILED (seq=%u page %d/%d, toSlot=%d)",
                    g_seq, pg + 1, pages, toSlot);
            return;  // partial snapshot: receiver's seq/page assembly discards it
        }
    }
}

bool Listens(coop::net::Session* s, int slot) { return s->HasPeerConn(slot) && s->IsSlotWorldReady(slot); }

// A slot skipped for its backlog gets the population as it is now, once the backlog is clear: one current snapshot, never
// a queue of old ones. One that left the world is owed nothing: its world-ready replay sends the population.
void SendOwed(coop::net::Session* s) {
    std::bitset<coop::players::kMaxPeers> due;
    for (int slot = 1; slot < coop::players::kMaxPeers; ++slot) {
        if (!g_owed[slot]) continue;
        if (!Listens(s, slot)) g_owed.reset(slot);
        else if (s->SlotBacklogClear(slot)) due.set(slot);
    }
    void* const master = due.any() ? Master() : nullptr;
    if (!master) return;
    std::vector<SnapEntry> snap;
    ReadSnapshot(master, snap);
    for (int slot = 1; slot < coop::players::kMaxPeers; ++slot) {
        if (!due[slot]) continue;
        SendSnapshot(s, snap, slot);
        g_owed.reset(slot);
    }
}

// ---- CLIENT: page assembly + ordinal apply + local-consumption tracking ----
uint32_t g_asmSeq = 0;
uint16_t g_asmPagesGot = 0;      // bitmask (pageCount <= 15 for 128 roaches)
static_assert((coop::net::kRoachSnapshotCap + coop::net::kRoachEntriesPerPage - 1) / coop::net::kRoachEntriesPerPage <= 16,
              "a snapshot's pages must fit the 16-bit page mask");
uint8_t  g_asmPageCount = 0;
uint8_t  g_asmTotal = 0;
SnapEntry g_asmEntries[coop::net::kRoachSnapshotCap];

// The tracked mirror set: component + internal index, the roaches the look roll passes over.
// `burger` is the look this peer gave the copy (the burger look, below): the mesh is set only when the roll differs.
struct TrackedRoach { void* comp; R::SlotId idx; bool burger = false; };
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
// a rebuild every component is new, and a recycled address must not inherit one. The k-th roach mirrors the k-th of the
// applied entries, which is told to roach_consume with the host's count.
void RebuildTracked(void* master, bool carryLooks, const SnapEntry* entries, int total, int hostTotal) {
    std::vector<TrackedRoach> before;
    if (carryLooks) before.swap(g_tracked);
    g_tracked.clear();
    g_trackedMaster = master;
    std::vector<RoachSlot> slots;
    ReadRoaches(master, slots);
    std::vector<coop::roach_consume::Mirrored> mirrored;
    for (int k = 0; k < static_cast<int>(slots.size()); ++k) {
        void* const comp = slots[k].comp;
        const R::SlotId idx = R::SlotOf(comp);
        bool burger = false;
        for (const TrackedRoach& b : before)
            if (b.comp == comp && b.idx == idx) { burger = b.burger; break; }
        g_tracked.push_back({comp, idx, burger});
        if (k < total)
            mirrored.push_back({comp, idx, entries[k].ordinal, entries[k].loc.x, entries[k].loc.y, entries[k].loc.z});
    }
    coop::roach_consume::Track(master, g_offRoaches, std::move(mirrored), hostTotal);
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
ue_wrap::CachedObjRef g_burgerMesh;
ue_wrap::CachedObjRef g_roachMesh;
void* g_meshesSoughtFor = nullptr;  // the master they were sought for: a walk of the static meshes once a world
long long g_lookEveryMs = 0;   // the summoner's tick interval, read once
long long g_nextLookMs = 0;
bool g_rollNow = false;        // a rebuild made new copies, with the roach mesh
int g_lastHungry = -1;      // 1 hungry, 0 fed: the look log says each change of it

bool FindLookMeshes() {
    if (g_burgerMesh.Alive() && g_roachMesh.Alive()) return true;
    if (g_meshesSoughtFor == g_trackedMaster) return false;
    g_meshesSoughtFor = g_trackedMaster;
    g_burgerMesh.Reset();
    g_roachMesh.Reset();
    for (void* m : R::FindObjectsByClass(L"StaticMesh")) {
        const std::wstring n = R::ToString(R::NameOf(m));
        if (n == L"burger") g_burgerMesh.Set(m);
        else if (n == L"cockroach") g_roachMesh.Set(m);
    }
    UE_LOGI("roach_sync: the burger look's meshes -- burger=%p cockroach=%p", g_burgerMesh.Get(), g_roachMesh.Get());
    return g_burgerMesh.Alive() && g_roachMesh.Alive();
}

// The summoner's tick interval, read once from its class default object (the way lib_C's and GameplayStatics' defaults are
// reached, R::FindClassDefaultObject). 0 while it cannot be read: the class is not loaded yet, or the read failed or
// gave no interval, which is tried again after kIntervalRetryMs, never at every poll. Nothing is latched but a value
// read.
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
        if (!R::IsLiveAt(t.comp, t.idx)) continue;
        const bool burger = !(roll(rng) < roachWeight);   // roachWeight 1 (food 15 or more): never
        if (burger != t.burger && ue_wrap::engine::SetStaticMesh(t.comp, burger ? g_burgerMesh.Get() : g_roachMesh.Get()))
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

long long g_lastApplyMs = 0;

// The roaches of `slots` toward the first entries' poses, in order: glided, or set at once on the glide's red arm and
// after a rebuild (`walk` false).
void DriveRoaches(const std::vector<RoachSlot>& slots, const SnapEntry* entries, int n, bool walk, int pages) {
    static const bool glideOff = coop::config::ResolveFlag(coop::config_registry::rows::roach_glide_off);
    std::vector<coop::roach_glide::Target> targets;
    targets.reserve(n);
    for (int i = 0; i < n; ++i) {
        const SnapEntry& e = entries[i];
        targets.push_back({slots[i].comp, R::SlotOf(slots[i].comp),
                           {e.loc.x, e.loc.y, e.loc.z, e.rot.Pitch, e.rot.Yaw, e.rot.Roll}});
    }
    const long long now = NowMs();
    // The walk lasts the time since the last snapshot when that is near the host's pace, else the pace itself (the
    // first snapshot after a still spell).
    const long long every = SendEveryMs(pages);
    const long long since = now - g_lastApplyMs;
    g_lastApplyMs = now;
    if (!walk || glideOff) {
        coop::roach_glide::Set(targets);
        return;
    }
    coop::roach_glide::Start(targets, now, since >= every / 2 && since <= every * 2 ? since : every);
}

void ApplySnapshot(const SnapEntry* hostEntries, int hostTotal) {
    void* master = Master();
    if (!master) return;  // no world/master yet; the next snapshot re-delivers
    std::vector<RoachSlot> slots;
    ReadRoaches(master, slots);
    // A roach consumed here is still listed until the host has handled the ask: its entry is not applied.
    coop::roach_consume::NoteSnapshot(hostTotal);
    std::vector<SnapEntry> kept;
    kept.reserve(hostTotal);
    for (int i = 0; i < hostTotal; ++i)
        if (!coop::roach_consume::LeftOut(i)) kept.push_back(hostEntries[i]);
    std::vector<SnapEntry> near;
    if (!TakeableHere(master, kept.data(), static_cast<int>(kept.size()), near)) return;   // no camera yet: the next snapshot
    const SnapEntry* entries = near.data();
    const int total = static_cast<int>(near.size());
    ++g_dApplied;

    if (static_cast<int>(slots.size()) == total) {
        // Ordinal drive: k-th local valid slot <- k-th snapshot entry, walked there (roach_glide).
        DriveRoaches(slots, entries, total, /*walk*/ true, g_asmPageCount);
        for (int i = 0; i < total; ++i) {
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
        coop::roach_glide::Clear();
        const coop::roach_consume::OwnDelete ours;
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
        // addRoach places a roach upright; each takes the host's rotation at once. In order: past a refused add the
        // poses are a roach off, until the next snapshot.
        DriveRoaches(added, entries, std::min(total, static_cast<int>(added.size())), /*walk*/ false, g_asmPageCount);
        const int refused = total - static_cast<int>(added.size());
        UE_LOGI("roach_sync: client REBUILT population (%zu local -> %zu added of %d asked, the host has %d: the rest past "
                "this player's 95 m or its cap)%s", slots.size(), added.size(), total, hostTotal,
                refused > 0 ? " -- addRoach refused some of those it was asked (no floor within 100 cm under, or a "
                              "simulating body there)" : "");
        g_rollNow = true;  // the new copies carry the roach mesh
        ++g_dRebuilds;
    }
    RebuildTracked(master, /*carryLooks*/ static_cast<int>(slots.size()) == total, entries, total, hostTotal);
    g_haveApplied = true;
}

}  // namespace

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    coop::roach_consume::Install(session);
}

void Tick() {
    if (!GT::IsGameThread()) return;
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->connected()) return;
    const long long now = NowMs();
    const bool host = s->role() == coop::net::Role::Host;
    if (!host) {
        coop::roach_glide::Frame(now);   // every frame: the roaches walk between snapshots
        coop::roach_consume::Retry();    // nothing to do unless an ask's send was refused
    } else if (g_owed.any() && Resolved()) {
        SendOwed(s);                     // every frame while a slot is owed: as soon as its backlog is clear
    }
    if (now - g_lastPollMs < (host ? SendEveryMs(g_lastPages) : kPollIntervalMs)) return;
    g_lastPollMs = now;
    ResolvePass();
    if (!Resolved()) return;

    if (!host) {
        if (g_haveApplied && (g_rollNow || now >= g_nextLookMs)) {
            const bool afterRebuild = g_rollNow;
            g_rollNow = false;
            const long long every = SummonEveryMs();
            g_nextLookMs = now + every;   // 0 while the interval is unread: it is read again at the next poll
            if (afterRebuild || every) RollLooks();
        }
        return;
    }

    // HOST: a timed read -> paged snapshot to each client on change / drift / keepalive. It stays a poll: addRoach and
    // deleteRoach are script functions that can be watched, but nothing announces a roach's step or turn. The read is at the
    // snapshot pace (SendEveryMs), the roaches array alone, never an object-array scan.
    void* master = Master();
    if (!master) return;
    // Nobody to tell: no read, and a peer's world-ready replay sends the population then. A new master still drops the old
    // world's baseline, so it is never compared against.
    if (!s->AnyWorldReadyPeer()) {
        if (master != g_polledMaster) {
            g_polledMaster = master;
            g_lastSent.clear();
        }
        return;
    }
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
    const bool population = snap.size() != g_lastSent.size();
    g_lastSent = snap;
    g_lastSendMs = now;
    g_lastPages = std::max(1, (static_cast<int>(snap.size()) + coop::net::kRoachEntriesPerPage - 1) /
                                  coop::net::kRoachEntriesPerPage);
    for (int slot = 1; slot < coop::players::kMaxPeers; ++slot) {
        if (!Listens(s, slot)) continue;
        if (!s->SlotBacklogClear(slot)) {   // behind: skipped and owed (SendOwed)
            g_owed.set(slot);
            ++g_dSkipped;
            continue;
        }
        g_owed.reset(slot);
        SendSnapshot(s, snap, slot);
    }
    if (population)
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
        payload.entryCount > coop::net::kRoachEntriesPerPage) {  // entries[] is Entry[9] -- OOB read otherwise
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
        g_asmEntries[base + i] = SnapEntry{{e.x, e.y, e.z}, e.scale,
                                           ue_wrap::FRotator{UnpackAxis(e.pitch), UnpackAxis(e.yaw), UnpackAxis(e.roll)},
                                           base + i};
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
    if (payload.husk > 1 || payload._pad[0] || payload._pad[1] || payload._pad[2]) {
        UE_LOGW("roach_sync: malformed RoachConsumed, slot %d, husk %u -- dropping", senderPeerSlot, payload.husk);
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
    void* bestComp = nullptr;
    float bestD2 = kAdjudicateRadius * kAdjudicateRadius;
    for (const auto& slot : slots) {
        Vec3 loc{};
        if (!GetCompLocation(slot.comp, loc)) continue;
        const float d2 = Dist2(loc, at);
        if (d2 <= bestD2) { bestD2 = d2; bestIdx = slot.rawIdx; bestComp = slot.comp; }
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
    const bool husk = payload.husk && coop::roach_consume::MakeHusk(bestComp);
    const coop::roach_consume::OwnDelete ours;
    del.Set<int32_t>(L"IndexToRemove", bestIdx);
    del.Set<bool>(L"crush", false);
    ue_wrap::Call(master, del);
    UE_LOGI("roach_sync: slot %d consumed roach rawIdx=%d (d=%.0f) -- deleted%s; next poll broadcasts",
            senderPeerSlot, bestIdx, std::sqrt(bestD2), husk ? ", its husk left" : "");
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
    g_owed.reset(slot);
    UE_LOGI("roach_sync: connect-snapshot -- %zu roach(es) to slot %d", snap.size(), slot);
}

DevReading DevRead() {
    DevReading r;
    r.applied = g_dApplied;
    r.rebuilds = g_dRebuilds;
    r.rollSaw = g_dRollSaw;
    r.intervalMs = g_lookEveryMs;
    r.intervalFailed = g_dIntervalFailed;
    r.pagesSent = g_dPagesSent;
    r.sendFailed = g_dSendFailed;
    r.skipped = g_dSkipped;
    void* const master = Master();
    std::vector<RoachSlot> slots;
    ReadRoaches(master, slots);
    r.local = static_cast<int>(slots.size());
    // The meshes the engine holds, not the look this lane kept: a component's own StaticMesh against the burger asset.
    void* const burgerMesh = g_burgerMesh.Get();
    for (const TrackedRoach& t : g_tracked) {
        if (!R::IsLiveAt(t.comp, t.idx)) continue;
        ++r.tracked;
        const int32_t off = burgerMesh ? R::FindPropertyOffset(R::ClassOf(t.comp), L"StaticMesh") : -1;
        if (off >= 0 && *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(t.comp) + off) == burgerMesh) ++r.burgers;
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

void OnDisconnect() {
    g_polledMaster = nullptr;
    g_lastSent.clear();
    g_owed.reset();
    coop::roach_glide::Clear();
    g_lastSendMs = 0; g_lastPollMs = 0;
    g_asmSeq = 0; g_asmPagesGot = 0; g_asmPageCount = 0; g_asmTotal = 0;
    g_tracked.clear();
    g_trackedMaster = nullptr;
    g_haveApplied = false;
    g_lastHungry = -1;
    g_intervalRetryMs = 0;
    coop::roach_consume::Reset();
    g_session.store(nullptr, std::memory_order_release);
}

}  // namespace coop::roach_sync

// coop/dev/object_overlay.cpp -- see coop/dev/object_overlay.h.

#include "coop/dev/object_overlay.h"

#include "coop/cheats/world_cheats.h"
#include "coop/element/registry.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/permissions/grants_core.h"
#include "coop/player/players_registry.h"
#include "coop/session/local_grants.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"  // UStruct_SuperStruct (the Character-lineage walk)
#include "ue_wrap/core/types.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace coop::dev::object_overlay {

namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace UP = ue_wrap::prop;

namespace {

namespace CF = ::coop::config;
namespace CR = ::coop::config_registry;

// The rows as last read. The config's notifier runs a row's subscribers on the game thread, where Update runs too; a
// change marks the candidate cache dirty, so the next Update rebuilds instead of waiting out the refresh interval.
struct Rows {
    bool  on = false;
    bool  names = true;
    bool  net = true;
    bool  phys = false;
    bool  health = true;
    float radiusM = 25.f;
};
Rows g_rows;
bool g_dirty = false;

void ReadRows() {
    UE_ASSERT_GAME_THREAD("object_overlay::ReadRows");
    const bool was = g_rows.on;
    g_rows.on = CF::ResolveFlag(CR::rows::object_overlay);
    g_rows.names = CF::ResolveFlag(CR::rows::object_overlay_names);
    g_rows.net = CF::ResolveFlag(CR::rows::object_overlay_net);
    g_rows.phys = CF::ResolveFlag(CR::rows::object_overlay_phys);
    g_rows.health = CF::ResolveFlag(CR::rows::object_overlay_health);
    g_rows.radiusM = static_cast<float>(CF::ResolveInt(CR::rows::object_overlay_radius));
    g_dirty = true;
    if (was || g_rows.on)
        UE_LOGI("object_overlay: %s (names=%d net=%d phys=%d health=%d r=%.0fm)", g_rows.on ? "ON" : "OFF",
                g_rows.names ? 1 : 0, g_rows.net ? 1 : 0, g_rows.phys ? 1 : 0, g_rows.health ? 1 : 0, g_rows.radiusM);
}

// Subscribed before the first read, so that no set falls between the two.
bool Follow() {
    CF::Subscribe(CR::rows::object_overlay, &ReadRows);
    CF::Subscribe(CR::rows::object_overlay_names, &ReadRows);
    CF::Subscribe(CR::rows::object_overlay_net, &ReadRows);
    CF::Subscribe(CR::rows::object_overlay_phys, &ReadRows);
    CF::Subscribe(CR::rows::object_overlay_health, &ReadRows);
    CF::Subscribe(CR::rows::object_overlay_radius, &ReadRows);
    ReadRows();
    return true;
}

// The candidate cache, game thread only (built by Refresh_, read by Project_). Larger than
// kMaxLabels: the player moves between refreshes, so the per-tick projection re-gates by
// current distance against a deeper distance-sorted pool.
constexpr int kMaxEntries = 96;
// Refresh cadence: the rebuild walks the object array and reads every candidate's location,
// one-shot work never done per frame; every 2 s behind an explicit dev toggle keeps it cold,
// and the per-tick projection keeps the label positions live in between.
constexpr int kRefreshEveryNTicks = 120;

struct Entry {
    void*   actor = nullptr;
    int32_t idx   = -1;     // object-array index for the per-tick by-index revalidation (a purge frees actors without notice)
    uint8_t kind  = 2;
    char    line1[56] = {};
    char    line2[56] = {};
    char    line3[40] = {};
};

std::vector<Entry> g_entries;
int  g_tick = 0;
int  g_sinceRefresh = kRefreshEveryNTicks;  // first enabled tick refreshes immediately
int  g_trackedInRange = 0;
int  g_untrackedInRange = 0;
// Registry totals for the status line, sampled at refresh cadence: reading them per
// projection took the registry mutex 60 times a second for a number that only needs to be
// 2 s fresh.
size_t g_regHost = 0;
size_t g_regLocal = 0;
uint32_t g_refreshes = 0;  // candidate rebuilds since the process began
Snapshot g_snap;

// No label, only the line that says why.
void PublishEmpty_(const char* status) {
    g_snap.on = true;
    g_snap.count = 0;
    ++g_snap.serial;
    std::snprintf(g_snap.status, sizeof(g_snap.status), "%s", status);
}

// The overlay does not run: the snapshot says so once, and the next run refreshes at once.
void Clear_() {
    if (g_snap.on) {
        g_snap.on = false;
        g_snap.count = 0;
        g_snap.status[0] = '\0';
        ++g_snap.serial;
    }
    if (!g_entries.empty()) g_entries.clear();
    g_sinceRefresh = kRefreshEveryNTicks;
}

// Narrow a reflection wstring into a fixed ASCII buffer; FName strings are ASCII in practice,
// anything else becomes '?'.
void AsciiInto_(char* dst, size_t cap, const std::wstring& w) {
    size_t i = 0;
    for (; i + 1 < cap && i < w.size(); ++i) {
        const wchar_t c = w[i];
        dst[i] = (c >= 32 && c < 127) ? static_cast<char>(c) : '?';
    }
    dst[i] = '\0';
}

float DistCm_(const ue_wrap::FVector& a, const ue_wrap::FVector& b) {
    const float dx = a.X - b.X, dy = a.Y - b.Y, dz = a.Z - b.Z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// The health layer. Sources, in order: a float 'health' property anywhere on the actor's
// class chain (creatures and a few special props such as the ATV, with a class-chain
// 'maxHealth' when present); then the prop fallback, the physics-impact component's live
// health and its damage data's configured maximum. Raw memory reads through
// reflection-resolved offsets, no UFunction dispatch, read at projection time so the numbers
// are live during damage testing. Offsets cache per class pointer (game thread only); a class
// pointer recycled across a world swap aliases an old entry, but a re-cooked same-blueprint
// class has the identical layout, so a stale hit still reads the right offsets. Decals: every
// dirt, crack or blood decal is a grime actor with a process pool (how much until it
// disappears), read as a second vital source through the same class-chain offset cache.
struct HealthOff {
    int32_t health = -1;
    int32_t maxHealth = -1;
    int32_t process = -1;
    int32_t maxProcess = -1;
};
std::unordered_map<void*, HealthOff> g_healthOff;

int32_t g_offPropPhysImpact = -2;  // Aprop_C.physicsImpact  (-2 = not resolved yet)
int32_t g_offCompHealth     = -2;  // comp_physicsImpact_C.health
int32_t g_offCompDamageData = -2;  // comp_physicsImpact_C.damageData

template <class T>
T RawRead_(void* obj, int32_t off) {
    return *reinterpret_cast<T*>(reinterpret_cast<uint8_t*>(obj) + off);
}

// `isProcess`: the numbers are a decal process pool, not hp.
bool ReadVitals_(void* actor, float& cur, float& max, bool& isProcess) {
    isProcess = false;
    void* cls = R::ClassOf(actor);
    if (!cls) return false;
    auto it = g_healthOff.find(cls);
    if (it == g_healthOff.end()) {
        HealthOff ho;
        ho.health    = R::FindPropertyOffset(cls, L"health");
        ho.maxHealth = R::FindPropertyOffset(cls, L"maxHealth");
        // Only probe the decal pool where no health exists (a class with both would show hp
        // anyway).
        if (ho.health < 0) {
            ho.process    = R::FindPropertyOffset(cls, L"process");
            ho.maxProcess = R::FindPropertyOffset(cls, L"maxProcess");
        }
        it = g_healthOff.emplace(cls, ho).first;
    }
    if (it->second.health >= 0) {
        cur = RawRead_<float>(actor, it->second.health);
        max = it->second.maxHealth >= 0 ? RawRead_<float>(actor, it->second.maxHealth) : 0.f;
        return true;
    }
    if (it->second.process >= 0 && it->second.maxProcess >= 0) {
        cur = RawRead_<float>(actor, it->second.process);
        max = RawRead_<float>(actor, it->second.maxProcess);
        isProcess = true;
        return true;
    }
    if (!UP::IsDescendantOfProp(actor)) return false;
    if (g_offPropPhysImpact == -2) {
        void* propCls = R::FindClass(L"prop_C");
        if (!propCls) return false;  // stay unresolved; retry next call
        g_offPropPhysImpact = R::FindPropertyOffset(propCls, L"physicsImpact");
    }
    if (g_offPropPhysImpact < 0) return false;
    void* comp = RawRead_<void*>(actor, g_offPropPhysImpact);
    if (!comp || !R::IsLive(comp)) return false;
    if (g_offCompHealth == -2) {
        void* compCls = R::ClassOf(comp);
        if (!compCls) return false;
        g_offCompHealth     = R::FindPropertyOffset(compCls, L"health");
        g_offCompDamageData = R::FindPropertyOffset(compCls, L"damageData");
    }
    if (g_offCompHealth < 0) return false;
    cur = RawRead_<float>(comp, g_offCompHealth);
    max = g_offCompDamageData >= 0 ? RawRead_<float>(comp, g_offCompDamageData) : 0.f;
    return true;
}

// Extra admissions for the health layer's candidate walk (a sticky class pointer and a
// superstruct walk, the prop lineage test's idiom): Character for creatures and puppets (the
// local player is skipped at the call site, a label pinned to the camera being noise) and the
// grime class for the decal family.
bool IsLineageOf_(void*& sticky, const wchar_t* clsName, void* obj) {
    if (!sticky) sticky = R::FindClass(clsName);
    void* const base = sticky;
    if (!base) return false;
    void* cls = R::ClassOf(obj);
    for (int hops = 0; hops < 16 && cls; ++hops) {
        if (cls == base) return true;
        cls = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(cls) +
                                        ue_wrap::profile::off::UStruct_SuperStruct);
    }
    return false;
}
void* g_characterCls = nullptr;
void* g_grimeCls = nullptr;

// Identity text for one candidate, baked once per refresh; the per-tick work is position and
// projection only.
void BuildLines_(Entry& e, void* obj, bool tracked, uint32_t eid, bool mirror,
                 bool wantNames, bool wantNet, bool wantPhys) {
    const bool isProp = UP::IsDescendantOfProp(obj);

    if (wantNames) {
        char cls[40] = {};
        AsciiInto_(cls, sizeof(cls), R::ClassNameOf(obj));
        char row[16] = {};
        if (isProp) AsciiInto_(row, sizeof(row), UP::GetPropNameString(obj));
        if (row[0]) std::snprintf(e.line1, sizeof(e.line1), "%s [%s]", cls, row);
        else        std::snprintf(e.line1, sizeof(e.line1), "%s", cls);
    }

    if (wantNet) {
        // Key suffix: the save key is a long GUID-like string, and its last 8 characters are enough
        // to match a log line. Untracked but keyed is itself a finding (a keyed actor the tracker
        // never seeded), so the key shows for untracked entries too.
        const std::wstring key = UP::GetInteractableKeyString(obj);
        char keySuf[12] = {};
        if (!key.empty() && key != L"None") {
            const std::wstring tail =
                key.size() > 8 ? key.substr(key.size() - 8) : key;
            AsciiInto_(keySuf, sizeof(keySuf), tail);
        }
        if (tracked) {
            std::snprintf(e.line2, sizeof(e.line2), "eid 0x%X %s%s%s",
                          eid, mirror ? "MIRROR" : "LOCAL",
                          keySuf[0] ? " key .." : "", keySuf);
        } else {
            std::snprintf(e.line2, sizeof(e.line2), "UNTRACKED%s%s",
                          keySuf[0] ? " key .." : " (no eid)", keySuf);
        }
    }

    if (wantPhys && isProp) {
        // Live body state against the save flags: `sleep` is what the save says, the at-rest query
        // is what physics is doing.
        const bool sim = !E::IsActorRootBodyAtRest(obj);
        std::snprintf(e.line3, sizeof(e.line3), "%s%s%s%s",
                      sim ? "sim" : "rest",
                      UP::IsStatic(obj)   ? " static" : "",
                      UP::IsFrozen(obj)   ? " frozen" : "",
                      UP::IsSleeping(obj) ? " sleep"  : "");
    }
}

// Rebuild the candidate cache: the tracked element-registry entries (Prop and Npc) plus an
// object-array walk for untracked prop-lineage, keyed-interactable and chipPile actors; the
// local-only orphans are exactly the problem objects this overlay exists to expose. Game
// thread.
void Refresh_(const ue_wrap::FVector& eye, void* lp) {
    ++g_refreshes;
    const float radiusCm  = g_rows.radiusM * 100.f;
    const bool  wantNames = g_rows.names;
    const bool  wantNet   = g_rows.net;
    const bool  wantPhys  = g_rows.phys;
    const bool  wantHp    = g_rows.health;

    struct Cand {
        void*    actor;
        int32_t  idx;
        float    dist;
        uint32_t eid;
        bool     mirror;
        bool     tracked;
    };
    std::vector<Cand> cands;
    cands.reserve(256);
    std::unordered_set<void*> seen;
    seen.reserve(512);

    // Tracked elements. The snapshot copies under the registry mutex; the actor pointers may
    // already be purged, so the by-index liveness check comes before any dereference.
    auto& reg = element::Registry::Get();
    std::vector<element::Registry::ActorIdPair> pairs;
    for (const auto type : {element::ElementType::Prop, element::ElementType::Npc}) {
        reg.SnapshotActorsByType(type, pairs);
        for (const auto& p : pairs) {
            if (!p.actor || !R::IsLiveByIndex(p.actor, p.internalIdx)) continue;
            if (!seen.insert(p.actor).second) continue;
            ue_wrap::FVector at{};
            if (!E::TryGetActorLocation(p.actor, at)) continue;   // unreadable: no label
            const float d = DistCm_(at, eye);
            if (d > radiusCm) continue;
            cands.push_back({p.actor, p.internalIdx, d, p.id, p.mirror, true});
        }
    }
    g_trackedInRange = static_cast<int>(cands.size());

    // Untracked world objects of the prop family, the same walk idiom and universe predicate as
    // the tracker's seed walk (the CDO skip by name, the liveness gate): the keyed-interactable
    // lineages. Deliberately not doors or appliances, which sync through the interactable
    // channels rather than the element registry, so an untracked label on them would be a false
    // alarm.
    const int32_t n = R::NumObjects();
    for (int32_t i = 0; i < n; ++i) {
        void* obj = R::ObjectAt(i);
        if (!obj) continue;
        // Check order, the cheap lineage pointer compares first and the liveness check last: the
        // liveness check's first act is a dereference of the object's memory, so hoisting it gains
        // no safety and would run the guarded check on every slot instead of the few lineage
        // matches. An object-array pointer stays mapped for the duration of this game-thread task
        // (purges run between tasks). The health layer also admits Character-lineage actors
        // (creatures, puppets) and grime decals, the same pointer-walk cost class; the local player
        // is skipped.
        if (!UP::IsKeyedInteractable(obj) &&
            !(wantHp && obj != lp &&
              (IsLineageOf_(g_characterCls, L"Character", obj) ||
               IsLineageOf_(g_grimeCls, L"grime_C", obj)))) continue;
        if (seen.count(obj)) continue;
        if (R::ToString(R::NameOf(obj)).rfind(L"Default__", 0) == 0) continue;
        if (!R::IsLive(obj)) continue;
        ue_wrap::FVector at{};
        if (!E::TryGetActorLocation(obj, at)) continue;   // unreadable: no label
        const float d = DistCm_(at, eye);
        if (d > radiusCm) continue;
        cands.push_back({obj, R::InternalIndexOf(obj), d, 0, false, false});
    }
    g_untrackedInRange = static_cast<int>(cands.size()) - g_trackedInRange;
    g_regHost  = reg.HostCount();
    g_regLocal = reg.LocalCount();

    // Nearest first; keep the closest kMaxEntries (the per-tick projection caps again at
    // kMaxLabels by current distance).
    std::sort(cands.begin(), cands.end(),
              [](const Cand& a, const Cand& b) { return a.dist < b.dist; });
    if (cands.size() > static_cast<size_t>(kMaxEntries))
        cands.resize(static_cast<size_t>(kMaxEntries));

    g_entries.clear();
    g_entries.reserve(cands.size());
    for (const auto& c : cands) {
        Entry e;
        e.actor = c.actor;
        e.idx   = c.idx;
        e.kind  = c.tracked ? (c.mirror ? 0 : 1) : 2;
        BuildLines_(e, c.actor, c.tracked, c.eid, c.mirror,
                    wantNames, wantNet, wantPhys);
        g_entries.push_back(e);
    }
}

// Re-project the cached candidates at their current location and publish. An object's position has no event to wait for
// (a falling wall moves between refreshes, and the label must track it), so it is read at every projection.
void Project_(void* pc, const ue_wrap::FVector& eye) {
    const float radiusCm = g_rows.radiusM * 100.f;
    const float fadeFromCm = radiusCm * 0.85f;  // opaque inside, fading at the rim
    const bool  wantHp = g_rows.health;

    Snapshot& snap = g_snap;
    snap.on = true;
    snap.count = 0;
    for (const Entry& e : g_entries) {
        if (snap.count >= kMaxLabels) break;
        if (!R::IsLiveByIndex(e.actor, e.idx)) continue;  // GC'd since refresh
        ue_wrap::FVector loc{};
        if (!E::TryGetActorLocation(e.actor, loc)) continue;   // unreadable: no label this frame
        const float d = DistCm_(loc, eye);
        if (d > radiusCm) continue;
        ue_wrap::FVector2D scr{};
        if (!E::ProjectWorldToScreen(pc, loc, scr, false)) continue;  // behind camera

        Label& L = snap.labels[snap.count];
        L = Label{};
        L.actor = e.actor;
        L.actorIdx = e.idx;
        L.x = scr.X;
        L.y = scr.Y;
        L.dist = d;
        L.alpha = (d <= fadeFromCm)
                      ? 1.f
                      : std::max(0.f, 1.f - (d - fadeFromCm) / (radiusCm - fadeFromCm));
        L.kind = e.kind;
        std::memcpy(L.line1, e.line1, sizeof(L.line1));
        std::memcpy(L.line2, e.line2, sizeof(L.line2));
        std::memcpy(L.line3, e.line3, sizeof(L.line3));
        if (wantHp) {
            // Built live per projection, unlike the identity lines: hp and process move between
            // refreshes, and watching them tick is the point.
            float cur = 0.f, max = 0.f;
            bool isProc = false;
            if (ReadVitals_(e.actor, cur, max, isProc)) {
                const char* tag = isProc ? "proc" : "hp";
                if (max > 0.f) {
                    L.healthFrac = std::clamp(cur / max, 0.f, 1.f);
                    std::snprintf(L.line4, sizeof(L.line4), "%s %.1f/%.1f", tag, cur, max);
                } else if (cur > 0.f) {
                    std::snprintf(L.line4, sizeof(L.line4), "%s %.1f", tag, cur);
                }
                // Zero with no maximum is an uninitialised or absent pool (every plain prop):
                // meaningless, so stay silent.
            }
        }
        ++snap.count;
    }

    std::snprintf(snap.status, sizeof(snap.status),
                  "obj overlay: %d shown | range: %d trk %d untrk | reg %zu+%zu | r %.0fm",
                  snap.count, g_trackedInRange, g_untrackedInRange,
                  g_regHost, g_regLocal, g_rows.radiusM);
    snap.refresh = g_refreshes;
    ++snap.serial;
}

}  // namespace

void Update() {
    static const bool sFollowing = Follow();
    (void)sFollowing;
    // The row first, so a tick with the overlay off costs a compare; then the host's grant, whose revoke turns the
    // overlay off with the same self-clear.
    if (!g_rows.on || !IsEnabled()) {
        Clear_();
        return;
    }

    void* lp = coop::players::Registry::Get().Local();
    if (!lp) {
        PublishEmpty_("obj overlay: waiting for player/world");
        g_entries.clear();
        g_sinceRefresh = kRefreshEveryNTicks;
        return;
    }
    void* pc = E::GetController(lp);
    if (!pc) {
        PublishEmpty_("obj overlay: no controller");
        return;
    }

    // The viewer is the camera eye, falling back to the actor when the camera manager is not
    // resolvable (the first frames of a level).
    ue_wrap::FVector eye = E::GetCameraLocation();
    if (eye.X == 0.f && eye.Y == 0.f && eye.Z == 0.f && !E::TryGetActorLocation(lp, eye)) {
        PublishEmpty_("obj overlay: no viewer position");
        return;
    }

    ++g_tick;
    if (++g_sinceRefresh >= kRefreshEveryNTicks || g_dirty) {
        g_dirty = false;
        g_sinceRefresh = 0;
        Refresh_(eye, lp);
    }

    // Projection at 30 Hz (every other pump tick) halves the per-tick location and projection
    // call load for up to kMaxEntries candidates; visually indistinguishable for debug labels.
    if (g_tick & 1) return;
    Project_(pc, eye);
}

const Snapshot& Current() { return g_snap; }

bool IsEnabled() {
    static const bool sMaster = CF::MasterEnabled();
    // The rows keep what the ini says; they draw only with cheats and the developer keys on, and the node granted.
    return g_rows.on && sMaster && coop::cheats::world_cheats::Developer() &&
           coop::session::local_grants::Has(coop::permissions::grants::Projected::Overlay);
}

}  // namespace coop::dev::object_overlay

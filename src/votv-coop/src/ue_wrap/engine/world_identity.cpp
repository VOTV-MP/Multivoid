// ue_wrap/engine/world_identity.cpp -- see ue_wrap/engine/world_identity.h.

#include "ue_wrap/engine/world_identity.h"

#include "ue_wrap/core/cached_obj_ref.h"  // the drill measures the SHIPPED predicate
#include "ue_wrap/core/class_ready.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/core/world_provider.h"

#include <windows.h>  // GetTickCount64, GetEnvironmentVariableA

#include <atomic>
#include <vector>

namespace ue_wrap::world_identity {

namespace R = ue_wrap::reflection;
namespace P = ue_wrap::profile;

namespace {

// The published state: written on the game thread, read from anywhere. The pointer is an
// identity, never dereferenced by a reader, so publishing a world that dies a microsecond
// later is harmless; the comparison stops matching, which is the correct answer.
std::atomic<void*>    g_currentWorld{nullptr};
std::atomic<uint32_t> g_generation{1};   // 0 is reserved for "never stamped"
std::atomic<bool>     g_degraded{false};
// The game mode's own fields (isMainMenu, editor, playerInterface) did not resolve on mainGamemode_C: the kind can never be
// decided, which is a recook as much as a missing OwningWorld is, and is said so.
std::atomic<bool>     g_gameModeFieldsMissing{false};
std::atomic<WorldKind> g_worldKind{WorldKind::Unknown};

// Game thread only.
// Unbounded, as the object index keeps its listeners (Source's entity list, entitylist.h:82): a fixed table refuses its
// next consumer at boot.
std::vector<WorldChangeFn> g_listeners;

// A kind edge: told once per world generation, at the first refresh that reads the world's kind as `kind`.
struct KindEdge {
    WorldKind               kind;
    std::vector<GameplayFn> listeners;
    uint32_t                toldGen = 0;   // the generation whose edge was told; 0 = none yet
};
KindEdge g_gameplayEdge{WorldKind::Gameplay};
KindEdge g_otherEdge{WorldKind::Other};

bool AddToEdge(KindEdge& edge, GameplayFn fn) {
    if (!fn) return false;
    for (size_t i = 0; i < edge.listeners.size(); ++i)
        if (edge.listeners[i] == fn) return true;
    edge.listeners.push_back(fn);
    return true;
}

// Resolution, name-driven: the version surface.
void*   g_levelCls         = nullptr;
void*   g_worldCls         = nullptr;
int32_t g_owningWorldOff   = -1;   // ULevel::OwningWorld
int32_t g_authorityOff     = -1;   // UWorld::AuthorityGameMode
int32_t g_localPlayersOff  = -1;   // UGameInstance::LocalPlayers (TArray<ULocalPlayer*>)
int32_t g_playerCtrlOff    = -1;   // UPlayer::PlayerController

// The GameInstance, cached as a raw pointer and index rather than a CachedObjRef, whose Alive
// consults this module and would recurse.
void*   g_gameInstance     = nullptr;
int32_t g_gameInstanceIdx  = -1;

// The UE4.27 TArray header: data, num, max.
struct ArrayHeader {
    void*   data;
    int32_t num;
    int32_t max;
};

// The class of `obj`, or null; split out so the outer climb reads once.
inline void* ClassOfSafe(void* o) { return o ? R::ClassOf(o) : nullptr; }

class_ready::Group* g_group = nullptr;

// The four classes are loaded, and again each time any is listed anew (class_ready). Resolves the property offsets by name,
// so a game recook is a loud degraded miss rather than a wrong read at a stale offset. The native declaring classes are
// asked, not the game's blueprint subclasses: the first cached-reference stamp of the process runs during boot, before any
// blueprint class has loaded, while the native classes are registered at static init. A loaded class without its property
// refuses the group and says so at once.
bool OnReady(void*, void* const* classes) {
    g_levelCls = classes[0];
    g_worldCls = classes[1];
    g_owningWorldOff = R::FindPropertyOffset(classes[0], L"OwningWorld");
    g_authorityOff = R::FindPropertyOffset(classes[1], L"AuthorityGameMode");
    g_localPlayersOff = R::FindPropertyOffset(classes[2], L"LocalPlayers");
    // PlayerController is declared on UPlayer; ULocalPlayer derives from it.
    g_playerCtrlOff = R::FindPropertyOffset(classes[3], L"PlayerController");
    LogResolutionStateOnce();
    return g_owningWorldOff >= 0 && g_authorityOff >= 0 && g_localPlayersOff >= 0 && g_playerCtrlOff >= 0;
}

// Drops the classes and offsets of the listing and the GameInstance found through them. Degraded is left as it stands: a
// class that left is a world change, which the world terms already wait out, not a recook.
void OnGone(void*) {
    g_levelCls = g_worldCls = nullptr;
    g_owningWorldOff = g_authorityOff = g_localPlayersOff = g_playerCtrlOff = -1;
    g_gameInstance = nullptr;
    g_gameInstanceIdx = -1;
}

// Watches the four classes once. A class_ready refusal (a call from inside the index's drain) leaves the watch to the next
// refresh. When the game's own game mode class is listed and the four are still not ready, the identity is DEGRADED, once:
// the world is up and its chain cannot be read, which fails the world terms open.
void EnsureResolved() {
    if (!g_group) {
        static const wchar_t* const kNames[] = {L"Level", P::name::WorldClass, L"GameInstance", L"LocalPlayer"};
        g_group = class_ready::Watch(kNames, 4, &OnReady, &OnGone, nullptr);
    }
    if (class_ready::IsReady(g_group) || g_degraded.load(std::memory_order_relaxed)) return;
    static bool sReported = false;
    if (sReported || !ue_wrap::object_index::ClassByName(P::name::GamemodeClass)) return;
    sReported = true;
    g_degraded.store(true, std::memory_order_relaxed);
    UE_LOGE("world_identity: DEGRADED -- %ls is listed, so a world is up, and Level / %ls / GameInstance / LocalPlayer are not "
            "all listed with their chain members. Every world-currency term in the tree now fails OPEN.",
            P::name::GamemodeClass, P::name::WorldClass);
}

// The GameInstance, revalidated by slot, never by dereferencing a possibly freed pointer;
// process-immortal in practice.
void* GameInstance() {
    if (g_gameInstance && !R::IsLiveByIndex(g_gameInstance, g_gameInstanceIdx)) {
        g_gameInstance = nullptr;
        g_gameInstanceIdx = -1;
    }
    if (!g_gameInstance) {
        // One object-array walk, cached for the process; the only walk in this module.
        g_gameInstance = R::FindObjectByClass(P::name::GameInstanceClass);
        g_gameInstanceIdx = g_gameInstance ? R::InternalIndexOf(g_gameInstance) : -1;
    }
    return g_gameInstance;
}

// The local PlayerController the engine currently owns: GameInstance, LocalPlayers[0],
// PlayerController. The local player outlives world travel (it is outered to the
// GameInstance), and the engine repoints its controller field at each new world's
// controller, which is exactly the travel signal a liveness test cannot see.
void* CurrentPlayerController_() {
    if (g_localPlayersOff < 0 || g_playerCtrlOff < 0) return nullptr;
    void* gi = GameInstance();
    if (!gi) return nullptr;
    const auto* arr = reinterpret_cast<const ArrayHeader*>(
        reinterpret_cast<const uint8_t*>(gi) + g_localPlayersOff);
    if (!arr->data || arr->num <= 0) return nullptr;
    void* lp = *reinterpret_cast<void* const*>(arr->data);  // LocalPlayers[0]
    if (!lp) return nullptr;
    return *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(lp) +
                                           g_playerCtrlOff);
}

// The kind of `world` by what its own game mode says, and Unknown until the game mode can say it. The world's
// AuthorityGameMode is read off the world itself (never world_singleton, which finds a gamemode through the refresh that
// is running). A game mode that is not mainGamemode_C makes the world Other. A mainGamemode_C decides in its begin play,
// by one switch on the level's name (GetCurrentLevelName != "menu", mainGamemode.cpp:4620-4645): the menu's sets
// isMainMenu, every other level creates the player interface and stores it in playerInterface. So a world whose gamemode
// has isMainMenu is Other, one whose gamemode holds a playerInterface has run it, and one with neither has not: Unknown,
// never Gameplay by default. A gamemode that began without a save is not a gameplay world either: its begin play sets
// `editor` in its no-save branch (mainGamemode.cpp:2954-3016, :2974), the game's own "began with no save" flag, and the
// preload world takes that branch though it takes the non-menu one of the switch. Measured on the rig: preLoad editor=1,
// slotName empty, save_gameInst none; the menu editor=1; a world loaded from a save editor=0, slotName set, save_gameInst
// valid. So Gameplay is a mainGamemode_C that is not the menu, has run the switch, and has editor false. Game thread only.
WorldKind ClassifyWorld(void* world) {
    // Not memoised by the world's address: a freed world's address is reused by the next one, and a bare pointer key served
    // the dead world's kind to its successor. The read is three byte reads and a class lookup, at the refresh's 10 Hz. The
    // three field offsets are resolved on the first mainGamemode_C and latched, and a missing one is the loud failure below,
    // not an Unknown that retries at 10 Hz forever; EnsureResolved asks the native classes only, and a blueprint class is
    // not loaded yet when the first world stamp is made, so they are not resolved there.
    if (g_authorityOff < 0 || g_gameModeFieldsMissing.load(std::memory_order_relaxed)) return WorldKind::Unknown;
    void* const gm = *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(world) + g_authorityOff);
    if (!gm || !R::IsLive(gm)) return WorldKind::Unknown;
    void* const gmBase = R::FindClass(P::name::GamemodeClass);
    if (!gmBase) return WorldKind::Unknown;
    void* const gmCls = R::ClassOf(gm);
    WorldKind kind = WorldKind::Other;
    if (R::IsDescendantOfAny(gmCls, &gmBase, 1)) {
        static int32_t sMenuOff = -1, sUiOff = -1, sEditorOff = -1;
        static uint8_t sMenuMask = 0, sEditorMask = 0;
        if (sMenuOff < 0) R::FindBoolProperty(gmCls, L"isMainMenu", sMenuOff, sMenuMask);
        if (sEditorOff < 0) R::FindBoolProperty(gmCls, L"editor", sEditorOff, sEditorMask);
        if (sUiOff < 0) sUiOff = R::FindPropertyOffset(gmCls, L"playerInterface");
        if (sMenuOff < 0 || sUiOff < 0 || sEditorOff < 0) {
            // The names moved: said once, and the identity is degraded; the kind is never guessed.
            UE_LOGE("world_identity: DEGRADED -- mainGamemode_C::isMainMenu=%d editor=%d playerInterface=%d (-1 = not found): "
                    "no world's kind can be decided, so every Gameplay or Other gate stays closed. A game recook that "
                    "renamed one of these fields looks exactly like this.", sMenuOff, sEditorOff, sUiOff);
            g_gameModeFieldsMissing.store(true, std::memory_order_relaxed);
            return WorldKind::Unknown;
        }
        const uint8_t* const at = static_cast<const uint8_t*>(gm);
        void* const ui = *reinterpret_cast<void* const*>(at + sUiOff);
        if ((at[sMenuOff] & sMenuMask) != 0) kind = WorldKind::Other;
        else if (!ui || !R::IsLive(ui)) return WorldKind::Unknown;
        else kind = (at[sEditorOff] & sEditorMask) != 0 ? WorldKind::Other : WorldKind::Gameplay;
    }
    return kind;
}

// The refresh cadence: 100 ms is two orders below a world transition and two orders above the
// per-frame rate Alive is asked at, so the read is effectively free and the staleness
// invisible.
constexpr unsigned long long kRefreshMs = 100;

void RefreshOnGameThread_() {
    // The re-entrancy brake: this path calls reflection, reflection caches classes through
    // CachedObjRef, and its Alive calls CurrentWorld, which lands here. One nested level is
    // harmless; a loop is not.
    static thread_local bool tInRefresh = false;
    if (tInRefresh) return;
    static unsigned long long sNextMs = 0;
    const unsigned long long now = ::GetTickCount64();
    if (now < sNextMs) return;
    sNextMs = now + kRefreshMs;
    tInRefresh = true;
    struct Guard { ~Guard() { tInRefresh = false; } } _g;

    EnsureResolved();
    void* pc = CurrentPlayerController_();
    // WorldOf dereferences the controller and climbs its outer chain, so the controller is
    // validated first, with the fresh-pointer contract (bare IsLive), legitimate because it was
    // read out of the engine's own field a few instructions ago rather than cached across tasks;
    // otherwise the refresh is an unguarded multi-object deref at 10 Hz through world teardown,
    // surviving only because the engine nulls strong references at GC.
    void* world = (pc && R::IsLive(pc)) ? WorldOf(pc) : nullptr;

    // Classified here, where the world is a pointer the engine handed over microseconds ago, not
    // a cached one: reading a world's game mode requires dereferencing it, and every consumer is forbidden to.
    WorldKind kind = WorldKind::Unknown;
    if (world && R::IsLive(world)) kind = ClassifyWorld(world);
    g_worldKind.store(kind, std::memory_order_relaxed);

    void* prev = g_currentWorld.exchange(world, std::memory_order_relaxed);
    if (prev != world) {
        g_generation.fetch_add(1, std::memory_order_relaxed);
        // The edge, at info: the line that answers why a cache survived a travel.
        UE_LOGI("world_identity: current world %p -> %p (gen=%u, pc=%p)", prev, world,
                g_generation.load(std::memory_order_relaxed), pc);
        for (size_t i = 0; i < g_listeners.size(); ++i) g_listeners[i]();
    }
    // The kind edges: once per generation, at the refresh that first reads the world's kind as the edge's. Told after the
    // world-change listeners, so a world's own listeners have forgotten the old one before a consumer starts on the new.
    for (KindEdge* edge : {&g_gameplayEdge, &g_otherEdge}) {
        if (kind != edge->kind) continue;
        const uint32_t gen = g_generation.load(std::memory_order_relaxed);
        if (gen == edge->toldGen) continue;
        edge->toldGen = gen;
        for (size_t i = 0; i < edge->listeners.size(); ++i) edge->listeners[i]();
    }
}

}  // namespace

void LogResolutionStateOnce() {
    // The flag is refreshed on every call; only the log line is once, or a transient boot-window
    // miss would be reported as permanent after a later retry succeeded. The classes belong in
    // the predicate too: WorldOf rejects unconditionally on either class, so a class-name break
    // would leave every world term dead while a line reported health.
    const bool bad = (g_owningWorldOff < 0 || g_authorityOff < 0 || g_localPlayersOff < 0 || g_playerCtrlOff < 0 ||
                      g_levelCls == nullptr || g_worldCls == nullptr);
    g_degraded.store(bad, std::memory_order_relaxed);
    static bool sLogged = false;
    if (sLogged) return;
    sLogged = true;
    if (bad) {
        // A permanent negative latch with no diagnostic is how a recook silently brings the
        // stale-pawn window back; every term is named, so the log says which one moved.
        UE_LOGE("world_identity: DEGRADED -- ULevel::OwningWorld=%d UWorld::AuthorityGameMode=%d "
                "UGameInstance::LocalPlayers=%d UPlayer::PlayerController=%d "
                "(-1 = not found; ULevel=%p UWorld=%p, null = the CLASS itself did not "
                "resolve). Every world-currency term in the tree now fails "
                "OPEN, i.e. back to liveness-only caches and the "
                "stale-cross-world-pawn class of bug. A game recook that renamed one "
                "of these fields looks exactly like this.",
                g_owningWorldOff, g_authorityOff, g_localPlayersOff, g_playerCtrlOff, g_levelCls, g_worldCls);
    } else {
        UE_LOGI("world_identity: resolved OwningWorld=+0x%X LocalPlayers=+0x%X "
                "PlayerController=+0x%X", g_owningWorldOff, g_localPlayersOff,
                g_playerCtrlOff);
    }
}

// A pure read that deliberately does not call EnsureResolved, and that is load-bearing:
// CachedObjRef's Set calls this, and reflection calls Set from PrimeClassWalk while holding
// its class-cache mutex, a non-recursive one, so nothing reachable from here may take it,
// and EnsureResolved can, through GameInstance and FindObjectByClass. Resolution belongs to
// the refresh path, entered from Alive rather than Set. Before resolution this answers null,
// no world term, for the handful of objects stamped during the boot window.
void* WorldOf(void* obj) {
    if (!obj) return nullptr;
    if (!g_levelCls || !g_worldCls || g_owningWorldOff < 0) return nullptr;
    // A bounded climb: an actor is outered to its level (one step), a component to its actor
    // (two), a nested subobject a little deeper. 8 is past anything the engine builds and makes
    // a corrupted outer ring terminate.
    void* o = obj;
    for (int depth = 0; o && depth < 8; ++depth) {
        void* cls = ClassOfSafe(o);
        if (cls == g_worldCls) return o;            // a UWorld answers for itself
        if (cls == g_levelCls) {
            return *reinterpret_cast<void* const*>(
                reinterpret_cast<const uint8_t*>(o) + g_owningWorldOff);
        }
        o = R::OuterOf(o);
    }
    // Not world-scoped: a class, a function, a CDO, a cooked asset, the GameInstance; their outer
    // chain reaches a package and stops. Null here means no world term, not a failed lookup (see
    // Degraded).
    return nullptr;
}

WorldKind KindOfWorldOf(void* obj) {
    UE_ASSERT_GAME_THREAD("world_identity::KindOfWorldOf");
    void* const world = WorldOf(obj);
    return (world && R::IsLive(world)) ? ClassifyWorld(world) : WorldKind::Unknown;
}

void* CurrentWorld() {
    // Only the game thread may walk engine memory; everyone else reads the publish.
    if (ue_wrap::game_thread::IsGameThread()) RefreshOnGameThread_();
    return g_currentWorld.load(std::memory_order_relaxed);
}

std::wstring CurrentWorldName() {
    UE_ASSERT_GAME_THREAD("world_identity::CurrentWorldName");
    void* const world = CurrentWorld();
    return (world && R::IsLive(world)) ? R::ToString(R::NameOf(world)) : std::wstring();
}

void* LocalController() {
    UE_ASSERT_GAME_THREAD("world_identity::LocalController");
    void* const pc = CurrentPlayerController_();
    return (pc && R::IsLive(pc)) ? pc : nullptr;
}

uint32_t Generation() { return g_generation.load(std::memory_order_relaxed); }

bool AddWorldChangeListener(WorldChangeFn fn) {
    UE_ASSERT_GAME_THREAD("world_identity::AddWorldChangeListener");
    if (!fn) return false;
    for (size_t i = 0; i < g_listeners.size(); ++i)
        if (g_listeners[i] == fn) return true;
    g_listeners.push_back(fn);
    return true;
}

bool AddGameplayListener(GameplayFn fn) {
    UE_ASSERT_GAME_THREAD("world_identity::AddGameplayListener");
    return AddToEdge(g_gameplayEdge, fn);
}

bool AddOtherListener(OtherFn fn) {
    UE_ASSERT_GAME_THREAD("world_identity::AddOtherListener");
    return AddToEdge(g_otherEdge, fn);
}

WorldKind CurrentWorldKind() {
    // The same shape as CurrentWorld: the game thread drives the refresh, everyone else reads the
    // publish, so a consumer that only asks for the kind still keeps the refresh going.
    if (ue_wrap::game_thread::IsGameThread()) RefreshOnGameThread_();
    return g_worldKind.load(std::memory_order_relaxed);
}

bool Degraded() {
    return g_degraded.load(std::memory_order_relaxed) || g_gameModeFieldsMissing.load(std::memory_order_relaxed);
}

// Hands the substrate its world readers (core/world_provider). A static initializer, so the slot is
// filled at DLL load before any thread exists and no reader races the write; the slot is constant-
// initialized, so the order against other translation units does not matter. This object file is
// always linked, since other modules call its functions (input_owner.cpp calls CurrentWorld), so the
// initializer cannot be dropped by the linker.
namespace {
const bool g_registered = [] {
    world_provider::Set({&CurrentWorld, &WorldOf, &Generation, &Degraded});
    return true;
}();
}  // namespace

// The dev instrument. The design that consumes this module rests on one measured premise:
// that the local player's controller field moves at a solo quit-to-menu. Pass means that
// during a menu window after solo play this module's world differs from the world of the
// pawn the registry still hands out.
void TickProbe(void* localPawnForCompare) {
    static int sOn = -1;
    if (sOn == -1) {
        char v[8]{};
        sOn = (::GetEnvironmentVariableA("VOTVCOOP_WORLD_ID_PROBE", v, sizeof(v)) > 0 &&
               v[0] == '1') ? 1 : 0;
    }
    if (sOn != 1) return;
    if (!ue_wrap::game_thread::IsGameThread()) return;
    static unsigned long long sNext = 0;
    const unsigned long long now = ::GetTickCount64();
    if (now < sNext) return;
    sNext = now + 1000;

    EnsureResolved();
    void* pc  = CurrentPlayerController_();
    void* wA  = CurrentWorld();                       // candidate A: the immortal chain
    void* wB  = R::FindObjectByClass(P::name::WorldClass);  // candidate B: what the reaper uses

    // Candidate B's ambiguity, measured: how many live worlds exist right now. If a dying world
    // lingers in the array, FindObjectByClass answers whichever is indexed first, which is why B
    // is not the owner.
    int liveWorlds = 0;
    const int32_t n = R::NumObjects();
    for (int32_t i = 0; i < n; ++i) {
        void* o = R::ObjectAt(i);
        if (!o || R::ClassOf(o) != g_worldCls) continue;
        if (!R::IsLive(o)) continue;
        if (R::NameStartsWith(R::NameOf(o), L"Default__")) continue;
        ++liveWorlds;
    }
    // The verdict field: the world of whatever the registry still believes is the local pawn.
    // Stale is the storm condition, a pawn from a world no longer current, which a liveness-only
    // cache cannot see.
    void* pawnWorld = localPawnForCompare ? WorldOf(localPawnForCompare) : nullptr;
    const int stale = (localPawnForCompare && pawnWorld && wA && pawnWorld != wA) ? 1 : 0;

    // The drill. The fields above read WorldOf live off the pawn, which is not the shipped
    // predicate: CachedObjRef stamps at Set and never reads the object again, and the storm does
    // not reproduce on every machine (the dead pawn may purge within seconds), so the shipped
    // path could ship having never been observed to reject anything. So the pawn is latched
    // through the real CachedObjRef once, while healthy, and the shipped verdict is reported
    // beside the raw slot liveness: alive false with the slot live is the fix working.
    static CachedObjRef sLatch;
    static void* sLatchPtr = nullptr;
    if (localPawnForCompare && localPawnForCompare != sLatchPtr) {
        sLatch.Set(localPawnForCompare);
        sLatchPtr = localPawnForCompare;
    }
    const int slotLive = (sLatch.Raw() && R::IsLiveByIndex(sLatch.Raw(), sLatch.Idx())) ? 1 : 0;
    const int latchAlive = sLatch.Alive() ? 1 : 0;

    UE_LOGI("world_id_probe: pc=%p A(chain)=%p B(findfirst)=%p liveWorlds=%d gen=%u "
            "degraded=%d pawn=%p pawnWorld=%p STALE=%d | latch=%p stamp=%p slotLive=%d "
            "latchAlive=%d", pc, wA, wB, liveWorlds,
            g_generation.load(std::memory_order_relaxed), Degraded() ? 1 : 0,
            localPawnForCompare, pawnWorld, stale,
            sLatch.Raw(), sLatch.StampedWorld(), slotLive, latchAlive);

    // The negative control: everything above can only show the predicate accepting, since when
    // the dead pawn's slot dies within a second the liveness term rejects first and the world
    // term never decides. So force it: hold the object, the slot and the serial constant, change
    // only the current world, and require the verdict to flip. If this prints pass with the
    // latch still alive, the world term is not participating in Alive at all.
    static int sDrill = -1;
    if (sDrill == -1) {
        char v[8]{};
        sDrill = (::GetEnvironmentVariableA("VOTVCOOP_WORLD_ID_DRILL", v, sizeof(v)) > 0 &&
                  v[0] == '1') ? 1 : 0;
    }
    if (sDrill == 1 && slotLive == 1 && latchAlive == 1 && sLatch.StampedWorld()) {
        static int sDrillsRun = 0;
        if (sDrillsRun < 3) {
            ++sDrillsRun;
            void* const real = g_currentWorld.load(std::memory_order_relaxed);
            // A sentinel that is not any world and is never dereferenced; the module treats these
            // as comparison tokens.
            void* const poison =
                reinterpret_cast<void*>(static_cast<uintptr_t>(0xDEADD00DDEADD00Dull));
            struct Restore {
                void* v;
                ~Restore() { g_currentWorld.store(v, std::memory_order_relaxed); }
            } _r{real};
            g_currentWorld.store(poison, std::memory_order_relaxed);
            const int poisonedAlive = sLatch.Alive() ? 1 : 0;
            UE_LOGI("world_id_drill: stamp=%p real=%p poisoned=%p -> slotLive=%d "
                    "aliveBefore=1 alivePoisoned=%d  [%s]",
                    sLatch.StampedWorld(), real, poison, slotLive, poisonedAlive,
                    poisonedAlive == 0 ? "PASS -- the world term rejects on its own"
                                       : "FAIL -- world term NOT participating in Alive()");
        }
    }
}

}  // namespace ue_wrap::world_identity

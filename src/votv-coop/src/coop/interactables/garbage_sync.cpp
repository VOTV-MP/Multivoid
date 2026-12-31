// coop/interactables/garbage_sync.cpp -- a client's open container runs no brain of its own.
// ONE body is cancelled, prop_openContainer_C::ReceiveTick, on every open container (garbage containers, bowls, plates,
// baskets, fridge shelves, buckets), at the script gate, so it also meets the call a subclass's own tick makes to that
// body (prop_bucket_C's), which no ProcessEvent hook sees; the subclass's own body still runs.
//
// Read from the cook: upright and not held, that body walks a fresh Box.GetOverlappingActors query on each tick and
// APPENDS each accepted prop to itemsInside, calling setPropProps and K2_AttachToActor on it; propAwoken then unfreezes
// every prop in the array and writes the container's own velocities into it, most often when a player grabs one of them.
// So the cancel stops a real second author (on a client those props are mirrors); the client learns its contents from
// the host (coop/interactables/garbage_bin_sync).
//
// checkPickup is not hooked here: its three callers are EX_LocalVirtualFunction inside the ubergraph, invisible to a
// ProcessEvent interceptor (docs/coop-dispatch-visibility.md). The host's copy is watched through the script gate
// (garbage_bin_sync); a client's canHold/canCollect are written from the host's state, as that tick is cancelled.

#include "coop/interactables/garbage_sync.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <string>

namespace coop::garbage_sync {

namespace R = ue_wrap::reflection;
namespace GT = ue_wrap::game_thread;
namespace sg = ue_wrap::script_gate;

namespace {

// The session pointer.
std::atomic<coop::net::Session*> g_session_ptr{nullptr};

coop::net::Session* LoadSession() {
    return g_session_ptr.load(std::memory_order_acquire);
}

// Installer state, one-shot per process: set once the open-container half has settled, installed or
// refused for good. The container watch is keyed on names, so it matches every incarnation of its class, and the
// spawners' functions are declared on classes loaded at the main menu that live for the process
// (coop/dev/class_lifetime_probe measures it), so their registrations hold across a world change.
// prop_garbageContainer_C itself does not: it is unloaded with a world and comes back at another address.
std::atomic<bool> g_installed{false};

constexpr int kTagContainerTick = 0x47535443;   // 'GSTC'

// The garbage container bodies cancelled (the rejoin drill counts them), and the class as the install found it (read by
// the red garbage_match_pointer alone).
std::atomic<uint64_t> g_containerCancels{0};
std::atomic<uint64_t> g_cancelled{0};   // every open container's cancel of this session, said at its end
std::atomic<void*> g_latchedClass{nullptr};

// Whether `self` is of exactly the class whose name is given: by name, since a class held by pointer from one world matches
// nothing in the next. The callers keep the engine's own name, which outlives a world, so the compare is two integers: the
// container body is asked about on every open container's tick. EXACT, so a future
// subclass would not be caught and would need a descendant test here. The container guard asks it for its drills alone.
bool IsExactly(void* self, const R::FName& className) {
    void* const cls = R::ClassOf(self);
    if (!cls) return false;
    const R::FName& own = R::NameOf(cls);
    return own.ComparisonIndex == className.ComparisonIndex && own.Number == className.Number;
}

// The watch: a connected client's copy skips the blueprint body; every other peer's runs it. The session and the role
// are asked before any class work, since the tick runs for every open container.
sg::Verdict OnOpenContainerReceiveTickPre(const sg::Call& c) {
    auto* s = LoadSession();
    // Gated on connected, not a bare role: the role is the config's, and the stop never resets it, so a bare role gate
    // keeps cancelling in solo play after a client session ends.
    if (!s || !s->connected() || s->role() != coop::net::Role::Client) return sg::Verdict::Run;
    void* const self = c.object;
    // [dev] open_container_off, the open container drill's reds: 1 the garbage container alone, bucket a bucket's tick
    // alone runs as before. The rejoin drill's red arm, garbage_match_pointer, narrows it to that class as the first
    // world held it.
    static const std::string s_off = coop::config::ResolveEnum(coop::config_registry::rows::open_container_off);
    static const bool s_binsOnly = s_off == "1";
    static const bool s_byPointer = coop::config::ResolveFlag(coop::config_registry::rows::garbage_match_pointer);
    static const R::FName s_container = ue_wrap::fname_utils::StringToFName(L"prop_garbageContainer_C");
    static const R::FName s_bucket = ue_wrap::fname_utils::StringToFName(L"prop_bucket_C");
    if (s_off == "bucket" && IsExactly(self, s_bucket)) return sg::Verdict::Run;
    const bool isGarbage = s_byPointer ? R::ClassOf(self) == g_latchedClass.load(std::memory_order_acquire)
                                       : IsExactly(self, s_container);
    if ((s_binsOnly || s_byPointer) && !isGarbage) return sg::Verdict::Run;
    if (isGarbage) g_containerCancels.fetch_add(1, std::memory_order_relaxed);
    // The first three cancels are said, so the path shows it fires; the session's total is said at its end. A bucket ticks
    // every frame while it is drawn, so a line per so many cancels would flood the log.
    const uint64_t n = g_cancelled.fetch_add(1, std::memory_order_relaxed) + 1;
    if (n <= 3) {
        UE_LOGI("garbage_sync[ReceiveTick PRE]: cancelling BP body on client open container %p (call #%llu)",
                self, static_cast<unsigned long long>(n));
    }
    return sg::Verdict::Cancel;
}

// Host-authoritative spawner suppression. Three spawners whose output is in the trash and
// keyed sync universe cancel on the client, so only the host rolls those spawns and their
// output rides the prop pipeline back to the client. The toolgun spawner is deliberately not
// suppressed: toolgun fire is a per-shot local player action (augment single player, route
// per player inside its systems), and its spawn output is captured by the init observer on
// the firing peer and broadcast from there. The underground garbage spawner is not a row here: its mounds are the host's
// (coop/world/bury drains them to every joiner), and a client's own spawner timer is refused by that lane's choke. All three use
// one shared callback that role-gates on the client and returns true, cancel-throttled per
// class to keep the log readable while still proving the path fires.

// The generic role-gated cancel for a periodic or event spawner. The callback uses a static
// counter per call site (the macro), so each spawner's first three and every sixtieth log
// lines are distinguishable.
#define MAKE_SPAWNER_CANCEL(fn_name, log_tag)                                       \
bool fn_name(void* self, void* /*params*/) {                                        \
    auto* s = LoadSession();                                                        \
    /* running()-gated, not bare role() -- the post-session SP-bleed class (see above) */ \
    if (!s || !s->running() || s->role() != coop::net::Role::Client) return false;  \
    static std::atomic<uint64_t> sCount{0};                                         \
    const uint64_t n = sCount.fetch_add(1, std::memory_order_relaxed) + 1;          \
    if (n <= 3 || (n % 60) == 0) {                                                  \
        UE_LOGI("garbage_sync[%s PRE]: client-cancel spawner %p (call #%llu)",      \
                log_tag, self, static_cast<unsigned long long>(n));                 \
    }                                                                               \
    return true;                                                                    \
}

MAKE_SPAWNER_CANCEL(OnEventTrashPilesOverlapPre,
                    "event_trashPiles.BndEvt")
MAKE_SPAWNER_CANCEL(OnArirTrasherTrashPre,
                    "arirTrasher.trash")
#undef MAKE_SPAWNER_CANCEL

// The cleaner is NOT a spawner and cannot use the macro above. Its begin-play box-overlaps and
// DESTROYS actors, so cancelling it on a client is only right where the host's destroy reaches
// the client some other way -- which is true of the trash bits and of nothing else in the family.
// The verb is declared on baseCleaner_C, so the one UFunction also dispatches for the clump,
// grime and wall-crack cleaners; wall cracks have no sync lane anywhere in this tree, so a
// family-wide cancel would leave a client holding cracks the host cleaned, with nothing to
// reconcile them. Hence the instance filter, the same shape the container guard uses above.
bool OnBaseCleanerTrashBitsBeginPlayPre(void* self, void* /*params*/) {
    auto* s = LoadSession();
    if (!s || !s->running() || s->role() != coop::net::Role::Client) return false;
    static const R::FName s_trashBits = ue_wrap::fname_utils::StringToFName(L"baseCleaner_trashBits_C");
    if (!IsExactly(self, s_trashBits)) return false;
    static std::atomic<uint64_t> sCount{0};
    const uint64_t n = sCount.fetch_add(1, std::memory_order_relaxed) + 1;
    if (n <= 3 || (n % 60) == 0) {
        UE_LOGI("garbage_sync[baseCleaner_trashBits.BeginPlay PRE]: client-cancel cleaner %p "
                "(call #%llu)", self, static_cast<unsigned long long>(n));
    }
    return true;
}

// State for the spawner installs, independent of the container latch so one success does
// not pre-empt the other's retry loop.
std::atomic<bool> g_spawnersInstalled{false};

UE_FACT_FN(kRowTrashPilesOverlap, "garbage_sync", L"event_trashPiles_C",
           L"BndEvt__event_funnyGascans_Box_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature",
           Dispatch);
UE_FACT_FN(kRowArirTrasherTrash, "garbage_sync", L"arirTrasher_C", L"trash", Dispatch);
UE_FACT_FN(kRowTrashBitsBeginPlay, "garbage_sync", L"baseCleaner_trashBits_C", L"ReceiveBeginPlay", Dispatch);
UE_FACT_FN(kRowReceiveTick, "garbage_sync", L"prop_openContainer_C", L"ReceiveTick", Declared);

bool InstallSpawnerSuppressors() {
    if (g_spawnersInstalled.load(std::memory_order_acquire)) return true;
    using ue_wrap::game_thread::UFunctionInterceptor;
    struct Target {
        const ue_wrap::facts::Function* row;
        UFunctionInterceptor cb;
        const char* tag;
        bool settled;     // registered, or refused for good: a settled row is not tried again
        bool registered;
    };
    // The bound-event name for the trash-piles event is the full canonical delegate signature
    // from the header dump; long names are routine in blueprint overlap handlers, and the
    // function lookup matches by name.
    //
    // Each row is asked for the DISPATCH function, not the declaration. The trash-bits cleaner
    // declares nothing at all and inherits its begin-play from the base cleaner, so FindFunction
    // -- exact-owner by contract -- returned null for it and the cancel was never installed at
    // all, leaving a client to run a body that box-overlaps and destroys props the host holds.
    // The declarer being the base means one UFunction serves all four cleaners, so the callback
    // filters on the instance; the comment above it says why the family is the wrong scope.
    static Target targets[] = {
        {&kRowTrashPilesOverlap,
            &OnEventTrashPilesOverlapPre,
            "event_trashPiles.BndEvt", false, false},
        {&kRowArirTrasherTrash,
            &OnArirTrasherTrashPre,
            "arirTrasher.trash", false, false},
        {&kRowTrashBitsBeginPlay,
            &OnBaseCleanerTrashBitsBeginPlayPre,
            "baseCleaner_trashBits.BeginPlay", false, false},
    };
    int settled = 0;
    for (auto& t : targets) {
        if (t.settled) { ++settled; continue; }
        // One index probe while the class is not loaded; the next call asks again.
        void* cls = ue_wrap::object_index::ClassByName(t.row->Class());
        if (!cls) continue;
        // A Blueprint class loads with its functions, so from here the row settles either way: a
        // missing name is a recooked Blueprint, and a full table is a capacity fault to fix, not a
        // slot to wait for.
        t.settled = true;
        ++settled;
        const ue_wrap::facts::Resolved fn = ue_wrap::facts::ResolveOn(*t.row, cls);
        if (!fn) {
            UE_LOGW("garbage_sync[spawner]: UFunction '%ls' not found on %ls or its supers -- that "
                    "spawner runs on a client", t.row->Name(), t.row->Class());
            continue;
        }
        void* const declarer = R::OuterOf(fn.Fn());  // the class the dispatch climb stopped on
        if (declarer != cls) {
            // One UFunction for the whole family under `declarer`, so this row's callback must
            // filter on the instance -- logged, because a silent family-wide seam is how a
            // sibling class gets cancelled by accident.
            UE_LOGI("garbage_sync[spawner]: %ls::%ls is declared on %ls -- one object for that "
                    "family, so the callback filters on the instance",
                    t.row->Class(), t.row->Name(), R::ToString(R::NameOf(declarer)).c_str());
        }
        if (!GT::RegisterInterceptor(fn, t.cb)) {
            UE_LOGE("garbage_sync[spawner]: RegisterInterceptor failed for %ls::%ls (the interceptor "
                    "table is full) -- that spawner runs on a client", t.row->Class(), t.row->Name());
            continue;
        }
        t.registered = true;
        UE_LOGI("garbage_sync[spawner]: PRE-interceptor installed -- %ls::%ls (%s)",
                t.row->Class(), t.row->Name(), t.tag);
    }
    // Latched once every row has settled. Install drives this half on its own until then: it used
    // to be called only from the tail of the container install, which had already latched and
    // returned early, so a class not loaded at that one instant stayed ungated for the session.
    const int total = static_cast<int>(sizeof(targets) / sizeof(targets[0]));
    if (settled == total) {
        g_spawnersInstalled.store(true, std::memory_order_release);
        int registered = 0;
        for (const auto& t : targets) registered += t.registered ? 1 : 0;
        UE_LOGI("garbage_sync[spawner]: install complete -- %d of %d spawners suppressed on client (tool_garbageSpawner_C deliberately allow-through per principle 6)",
                registered, total);
        return true;
    }
    return false;
}

}  // namespace

void SetSession(coop::net::Session* session) {
    g_session_ptr.store(session, std::memory_order_release);
}

uint64_t ContainerCancels() { return g_containerCancels.load(std::memory_order_relaxed); }

void OnDisconnect() {
    const uint64_t n = g_cancelled.exchange(0, std::memory_order_relaxed);
    if (n) UE_LOGI("garbage_sync: %llu open-container tick bodies cancelled this session", static_cast<unsigned long long>(n));
}

void Install() {
    // The two halves settle independently, each on the classes the other does not resolve; a class
    // lookup is one index probe, so both run on every call until they have.
    InstallSpawnerSuppressors();
    if (g_installed.load(std::memory_order_acquire)) return;
    // Waits for the garbage container's class, which the red garbage_match_pointer holds by pointer.
    void* garbageCls = ue_wrap::object_index::ClassByName(L"prop_garbageContainer_C");
    if (!garbageCls) return;
    // Settled from here, as a spawner row is above.
    g_latchedClass.store(garbageCls, std::memory_order_release);
    g_installed.store(true, std::memory_order_release);
    if (!sg::WatchName(kRowReceiveTick, kTagContainerTick, &OnOpenContainerReceiveTickPre, nullptr) ||
        !sg::NameWatchLive(kRowReceiveTick, kTagContainerTick)) {
        UE_LOGE("garbage_sync: the script-body gate took no watch on %ls::%ls -- the containers run on a client",
                kRowReceiveTick.Class(), kRowReceiveTick.Name());
        return;
    }
    UE_LOGI("garbage_sync: installed -- ReceiveTick watched at the script gate (client-side, garbageContainer "
            "UClass=%p)", garbageCls);
}

}  // namespace coop::garbage_sync

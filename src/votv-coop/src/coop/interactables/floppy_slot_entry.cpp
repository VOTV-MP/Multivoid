// coop/interactables/floppy_slot_entry.cpp -- see coop/interactables/floppy_slot_entry.h.

#include "coop/interactables/floppy_slot_entry.h"

#include "coop/net/session.h"
#include "coop/player/hand_item.h"    // IsHandAxisActor (the settled-disc line)
#include "coop/props/remote_prop.h"   // IsActorUnderAnyDrive (a disc another peer holds)

#include "ue_wrap/actors/floppy_disc.h"
#include "ue_wrap/actors/prop.h"      // GetKeyString (the settled-disc line)
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/class_ready.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile_names.h"
#include "ue_wrap/core/ufunction_hook.h"
#include "ue_wrap/devices/floppy_slot.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <chrono>
#include <cstdint>

namespace coop::floppy_slot_entry {
namespace {

namespace R  = ue_wrap::reflection;
namespace GT = ue_wrap::game_thread;
namespace FD = ue_wrap::floppy_disc;
namespace FS = ue_wrap::floppy_slot;
namespace P  = ue_wrap::profile;

// One window for every device, because the mark is on the DISC and a disc does not know which slot
// it came out of. It has to clear the frame or two the hitbox entry needs to fire, and to end
// before the SHORTER of the two pauses a device holds its own hitbox off for -- the entry is edge
// triggered at that re-enable, so cancelling it does not postpone the device's own re-take, it
// removes it. Under both, nothing an ejecting peer does changes. Lapsing costs nothing: the native
// rule resumes, with nobody waiting on it. Both constants: docs/base-computer.md, "The floppy slot".
constexpr uint64_t kTransitMs = 400;

// A disc materialising is a spawn, and a spawn burst is a join. Sized so a join's worth of discs
// keeps its marks; the eviction counter says when it was not, rather than going quietly blind.
constexpr size_t kMaxTransit = 32;

struct Transit {
    ue_wrap::CachedObjRef disc;
    uint64_t              bornMs = 0;
    unsigned              logged = 0;   // refusals printed for this entry, capped
};

Transit g_transit[kMaxTransit];

std::atomic<coop::net::Session*> g_session{nullptr};
std::atomic<bool> g_installed{false};
std::atomic<bool> g_spawnSeam{false};

// The spawn seam is installed by a class_ready group on GameplayStatics, from a posted task of its ready: the install step
// below waits on the seam, one step a tick, and a seam that cannot be installed is said once and never retried.
UE_FACT_FN(kRowBeginDeferredSpawn, "floppy_slot_entry", L"GameplayStatics", L"BeginDeferredActorSpawnFromClass",
           Declared);
bool     g_resolveGaveUp = false;

// The interceptor registrations, kept so the session teardown can hand them back: the overlap
// UFunctions are dropped with the rest of the device cache when the world goes, and an entry left
// pointing at a stale one would judge whatever recycles that address.
void*  g_registered[FS::kDeviceKindCount * FS::kMaxSlotOverlapEntries] = {};
size_t g_registeredCount = 0;
bool   g_registerWarned  = false;

// Counters, read at the session summary. A refusal is the lane doing its job; an eviction is the
// lane admitting it lost a mark it should have kept.
std::atomic<unsigned long long> g_seen{0};
std::atomic<unsigned long long> g_refused{0};
std::atomic<unsigned long long> g_marked{0};
std::atomic<unsigned long long> g_evicted{0};
// Settled discs the native entry was allowed to take, and the ones refused because another peer's
// hold was driving them.
std::atomic<unsigned long long> g_settled{0};
std::atomic<unsigned long long> g_remoteHeld{0};

uint64_t NowMs() {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

// The counters have to land WHILE a session runs. A rig peer is killed rather than disconnected,
// so a summary that only prints at teardown prints nothing at all, and a lane that refuses nothing
// then looks the same as a lane nobody asked. Every 15 s, and only once the numbers have moved.
uint64_t g_nextReportMs = 0;
unsigned long long g_lastReported = ~0ull;

void ReportCounters(const char* when) {
    UE_LOGI("floppy_slot_entry: %s -- overlaps seen=%llu, inserts refused as in-transit=%llu, "
            "discs marked=%llu, marks evicted before their window closed=%llu, settled discs let "
            "in=%llu, refused as held by another peer=%llu. Seen=0 means the entry is not "
            "dispatched where this interceptor sits; refused=0 with seen>0 means no disc was in "
            "transit when one came.",
            when, g_seen.load(std::memory_order_relaxed),
            g_refused.load(std::memory_order_relaxed), g_marked.load(std::memory_order_relaxed),
            g_evicted.load(std::memory_order_relaxed), g_settled.load(std::memory_order_relaxed),
            g_remoteHeld.load(std::memory_order_relaxed));
}

void ReportPeriodic() {
    const uint64_t now = NowMs();
    if (now < g_nextReportMs) return;
    g_nextReportMs = now + 15000;
    const unsigned long long sum = g_seen.load(std::memory_order_relaxed) +
                                   g_refused.load(std::memory_order_relaxed) +
                                   g_marked.load(std::memory_order_relaxed) +
                                   g_remoteHeld.load(std::memory_order_relaxed);
    if (sum == g_lastReported) return;   // nothing moved; the last line still describes the lane
    g_lastReported = sum;
    ReportCounters("COUNTERS");
}

// Take the slot whose window closed longest ago; if every slot is still inside its window, take
// the oldest anyway and say so, because a silent overwrite would read exactly like the bug.
Transit& SlotFor(uint64_t now) {
    Transit* best = &g_transit[0];
    for (auto& t : g_transit) {
        if (!t.disc.Raw() || now - t.bornMs >= kTransitMs) return t;
        if (t.bornMs < best->bornMs) best = &t;
    }
    g_evicted.fetch_add(1, std::memory_order_relaxed);
    return *best;
}

// The mark, set where the disc appears. Every birth reaches it -- the game's own eject spawn and
// our spawn of a disc another peer ejected alike -- because the seams below are the spawn calls
// themselves, and neither birth is a player putting the disc anywhere.
//
// Re-marking would push the window out, so an actor that already holds a live mark keeps it and
// the caller learns nothing was added. The liveness test is what makes that safe: this lane
// destroys and re-spawns discs continuously, so a new disc lands on a just-freed address often,
// and matching a DEAD entry by address alone would hand the new one an expired mark and give it
// none of its own.
bool Mark(void* disc) {
    const uint64_t now = NowMs();
    for (auto& t : g_transit)
        if (t.disc.Raw() == disc && t.disc.Alive() && now - t.bornMs < kTransitMs) return false;
    Transit& t = SlotFor(now);
    t.disc.Set(disc);
    t.bornMs = now;
    t.logged = 0;
    g_marked.fetch_add(1, std::memory_order_relaxed);
    return true;
}

// Is this actor a disc still inside its transit window? Pointer identity plus the ref's slot and
// world check. The zero-serial impostor the ref's own header documents as open stays open here,
// and costs at most one refused insert on a disc that replaced a marked one at the same address
// within the window.
Transit* FindTransit(void* actor, uint64_t now) {
    for (auto& t : g_transit) {
        if (t.disc.Raw() != actor) continue;
        if (now - t.bornMs >= kTransitMs) return nullptr;
        if (!t.disc.Alive()) return nullptr;
        return &t;
    }
    return nullptr;
}

// A disc NOT in transit reaching the entry. The one refused here is a disc another peer is HOLDING:
// that peer's pose drives this machine's mirror of it, and when the holder brings it to a slot the
// mirror enters this machine's copy of the slot too. The native entry took it -- a second insert of
// one disc, from the peer that only watched, its slot lane claiming it and its destroy relayed, and
// the host keeping whichever claim landed last. A live run showed it: a client's laptop swallowed the
// host's held disc at the moment the host inserted it, and a third peer's claim of its own copy
// replaced the host's slot (#39's report). The holder's own insert is the one that counts, so a disc
// under another peer's drive is refused on every peer, the host included; every other settled disc
// is let in, and each case is said, capped, since a slot takes a disc rarely.
constexpr unsigned long long kMaxSettledLines = 64;

bool RefuseSettledDisc(void* device, void* disc) {
    if (!FD::IsDiscClass(R::ClassOf(disc))) return false;
    const bool held = coop::remote_prop::IsActorUnderAnyDrive(disc);
    const unsigned long long n =
        (held ? g_remoteHeld : g_settled).fetch_add(1, std::memory_order_relaxed) + 1;
    if (n <= kMaxSettledLines) {
        FD::DiscContent c;
        const bool read = FD::ReadDiscContent(disc, c);
        UE_LOGI("floppy_slot_entry: %s device=%p '%ls' disc=%p key='%ls' cls='%ls' rw=%d rows=%zu "
                "hand display=%d -- %s", held ? "REFUSED HELD" : "ENTRY", device,
                R::ClassNameOf(device).c_str(), disc, ue_wrap::prop::GetKeyString(disc).c_str(),
                R::ClassNameOf(disc).c_str(), read ? c.readWrites : -1,
                read ? c.data.size() : static_cast<size_t>(0),
                coop::hand_item::IsHandAxisActor(disc) ? 1 : 0,
                held ? "another peer is holding this disc; its own insert is the one that counts"
                     : "not in transit and nobody else holds it, so the native entry takes it");
    }
    return held;
}

// ---- the seams ----------------------------------------------------------------------------

// The spawn seam, and it has to be the DEFERRED half. A spawn's components register inside
// FinishSpawningActor, and registering a collider reports its overlaps there and then -- so a disc
// materialising inside a box raises the box's entry BEFORE FinishSpawningActor has returned, and a
// mark set on the way out is set after the box has already claimed it. The deferred call hands the
// actor over before any of that: constructed, unregistered, still at the origin.
//
// Fires for EVERY deferred spawn in the game, so it does one class test and nothing else on the
// miss. Neither the world context nor the issuing Blueprint is read: the rule is about the disc,
// not about who spawned it, so a caller list would be a second thing to keep current.
void OnBeginDeferredSpawn(void* /*context*/, void* /*sourceObject*/, void* spawnedResult) {
    if (!spawnedResult) return;                       // a spawn the world refused
    if (!FD::IsDiscClass(R::ClassOf(spawnedResult))) return;
    Mark(spawnedResult);
}

// The overlap entry, one interceptor for every device kind and both roles.
//
// On the thread rule: an interceptor CAN fire off the game thread, and this one reads a table the
// spawn seams write, so it would not be safe if it did. It does not -- a component reports its
// overlaps from UpdateOverlaps and both spawn seams are actor spawns, all three game-thread only,
// so the table has one writer and one reader on one thread. The transit verdict calls no engine
// function and touches no actor memory; the settled-disc verdict reads the disc the delegate has
// just handed over, which is live for the length of the dispatch, and the drive table, which is
// game-thread only as well.
bool OnSlotOverlapPre(void* self, void* params) {
    if (!params) return false;
    // The delegate signature is (UPrimitiveComponent* Overlapped, AActor* OtherActor, ...): the
    // entering actor is the second pointer, as the coin's collect interceptor reads it.
    void* other = *reinterpret_cast<void**>(static_cast<uint8_t*>(params) + sizeof(void*));
    if (!other) return false;
    g_seen.fetch_add(1, std::memory_order_relaxed);

    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->connected()) return false;          // solo: the native rule is the whole rule

    Transit* t = FindTransit(other, NowMs());
    if (!t) return RefuseSettledDisc(self, other);    // a held disc, an ordinary one, or no disc

    g_refused.fetch_add(1, std::memory_order_relaxed);
    if (t->logged < 3) {
        ++t->logged;
        UE_LOGI("floppy_slot_entry: REFUSED device=%p overlap by disc=%p -- the disc materialised "
                "%llu ms ago and is still in transit out of a slot. This peer did not eject it and "
                "nobody put it here; the native entry would swallow it and relay the destroy, "
                "killing it on every peer.",
                self, other, static_cast<unsigned long long>(NowMs() - t->bornMs));
    }
    return true;                                      // replace the dispatch: no insert, no destroy
}

// A device kind's class was unlisted: its overlap UFunctions are gone, so the interceptors on them go back and the install step
// runs again once the wrapper has the entries of the new listing.
void OnOverlapGone() {
    for (size_t i = 0; i < g_registeredCount; ++i)
        GT::UnregisterInterceptor(g_registered[i], &OnSlotOverlapPre);
    g_registeredCount = 0;
    g_registerWarned = false;
    g_installed.store(false, std::memory_order_release);
}

// A posted task of the group's ready: GameplayStatics is listed, so the row resolves or never will.
void InstallSpawnSeam() {
    if (g_spawnSeam.load(std::memory_order_acquire) || g_resolveGaveUp) return;
    const ue_wrap::facts::Resolved fn = ue_wrap::facts::Resolve(kRowBeginDeferredSpawn);
    if (fn && ue_wrap::ufunction_hook::InstallPostHook(fn, &OnBeginDeferredSpawn)) {
        g_spawnSeam.store(true, std::memory_order_release);
        UE_LOGI("floppy_slot_entry: spawn seam installed on %ls -- a disc that materialises is "
                "marked in transit for %llu ms", P::name::BeginDeferredSpawnFn,
                static_cast<unsigned long long>(kTransitMs));
    } else {
        g_resolveGaveUp = true;
        UE_LOGE("floppy_slot_entry: %ls did not resolve or would not take a post hook -- GIVING UP. Nothing is "
                "marked in transit, so a device on the peer that did not eject will swallow a disc and its destroy "
                "will be relayed.", P::name::BeginDeferredSpawnFn);
    }
}

// The class is listed (in the index's drain, where nothing is created): the install is posted. A native class is never
// unlisted and a Func patch has no unpatch, so the group has no gone.
bool OnClassReady(void* /*ctx*/, void* const* /*classes*/) {
    GT::Post([] { InstallSpawnSeam(); });
    return true;
}

}  // namespace

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    FS::SetOverlapGoneFn(&OnOverlapGone);

    static ue_wrap::class_ready::Group* s_group = nullptr;
    static const wchar_t* const kNames[] = {L"GameplayStatics"};
    if (!s_group) s_group = ue_wrap::class_ready::Watch(kNames, 1, &OnClassReady, nullptr, nullptr);

    // The spawn seam first: without it every mark is missing and the interceptors below would
    // register and refuse nothing.
    if (!g_spawnSeam.load(std::memory_order_acquire)) return;   // one step a tick; the interceptors go on once the marks exist

    if (g_installed.load(std::memory_order_acquire)) { ReportPeriodic(); return; }

    size_t registered = 0, named = 0;
    for (uint8_t k = 0; k < FS::kDeviceKindCount; ++k) {
        ue_wrap::facts::Resolved fns[FS::kMaxSlotOverlapEntries] = {};
        const size_t n = FS::SlotOverlapEntries(static_cast<FS::DeviceKind>(k), fns,
                                                FS::kMaxSlotOverlapEntries);
        // A kind that declares no entry has nothing to guard and must not hold the install open;
        // a kind whose class has not loaded answers the same way, so the two are told apart by
        // asking the wrapper whether this kind names any entry at all.
        if (n == 0) {
            if (FS::SlotOverlapEntryCount(static_cast<FS::DeviceKind>(k)) == 0) continue;
            return;   // not loaded yet: all or nothing, retried on the wrapper's own backoff
        }
        named += n;
        for (size_t i = 0; i < n; ++i) {
            if (!GT::RegisterInterceptor(fns[i], &OnSlotOverlapPre)) continue;
            ++registered;
            if (g_registeredCount < sizeof(g_registered) / sizeof(g_registered[0]))
                g_registered[g_registeredCount++] = fns[i].Fn();
        }
    }
    if (registered != named) {
        // Once. RegisterInterceptor refuses only a full table, which does not clear on its own, so
        // repeating this on a pump that runs about 60 times a second would flush the log at that rate.
        if (!g_registerWarned) {
            g_registerWarned = true;
            UE_LOGE("floppy_slot_entry: %zu of %zu overlap entries took an interceptor (table "
                    "full) -- the unregistered ones still swallow a disc in transit and relay its "
                    "destroy. Retrying silently.", registered, named);
        }
        return;   // a full table can free up, and a partial guard is the bug on some devices
    }
    g_installed.store(true, std::memory_order_release);
    UE_LOGI("floppy_slot_entry: installed -- %zu overlap entries intercepted across %u device "
            "kinds", registered, static_cast<unsigned>(FS::kDeviceKindCount));
}

void OnDisconnect() {
    ReportCounters("SESSION SUMMARY");
    g_seen.store(0, std::memory_order_relaxed);
    g_refused.store(0, std::memory_order_relaxed);
    g_marked.store(0, std::memory_order_relaxed);
    g_evicted.store(0, std::memory_order_relaxed);
    g_settled.store(0, std::memory_order_relaxed);
    g_remoteHeld.store(0, std::memory_order_relaxed);
    g_nextReportMs = 0;
    g_lastReported = ~0ull;
    // The marks are actors of the world that is going away. The interceptors go back too: the
    // device wrapper drops its overlap UFunctions with the rest of its cache, so a registration
    // left against one would have the table judging whatever takes that address next. The spawn
    // seam stays -- a Func patch has no unpatch, and its callback is world-agnostic.
    OnOverlapGone();
    for (auto& t : g_transit) { t.disc.Reset(); t.bornMs = 0; t.logged = 0; }
    g_session.store(nullptr, std::memory_order_release);
}

}  // namespace coop::floppy_slot_entry

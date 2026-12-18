// coop/dev/class_load_probe.cpp -- see coop/dev/class_load_probe.h.

// What it measures is the order and the gaps of a class's life, so a later step can decide which signal says "this class is
// readable". Per class:
//   listed   the object index put the class object on its class log (read on from a cursor each tick: one array read per new
//            position, no per-object cost, so the cursor is the cheaper of the two ways to meet every class once; a create
//            listener would pay a call per object of the whole process to find the few that are classes);
//   loaded   the first tick the class's slot reads clear of the loading bits (ClassLogAt's `loaded`), found by checking the
//            pending set (listed, not yet loaded) once a tick;
//   cdo      the class's default object was born (a listener's OnCreated, an object named Default__...);
//   inst     the class's first object that is not its default object was born (the same listener), and OnClassAppeared's first
//            instance, which the index announces once per class, is stamped beside it.
// A time is the tick (one frame-tail call) and the microseconds since the first tick. What the index listed before the arming
// tick, and what the replay handed the listener, carries the arming tick's time: marked `*`, an upper bound and no latency.
// The cursor sees a class a frame after the drain listed it, so a class that finished loading in that frame reads loaded at
// once: those are counted apart from the ones that waited.

#include "coop/dev/class_load_probe.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/player/players_registry.h"
#include "coop/session/rig_verdict.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"

#include <algorithm>
#include <chrono>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cwchar>
#include <string>
#include <unordered_map>
#include <vector>

namespace coop::dev::class_load_probe {
namespace {

namespace OI = ue_wrap::object_index;
namespace R  = ue_wrap::reflection;

constexpr const char* kTag = "classload-probe";
constexpr int64_t kSecondSummaryUs = 60LL * 1000 * 1000;   // the second summary, counted from the world-ready
constexpr int64_t kBoundUs = 900LL * 1000 * 1000;          // from the first tick; past it the verdict says INVALID, never DONE

// The ten named classes, each from a needs-class site of the c13 census of class lookups:
// the floppy disc (floppy_disc.cpp), the hook (hook.cpp), the serverbox (serverbox.cpp), the drive chain (drive_chain.cpp, two
// classes), the SAT console and the desk (sat_console.cpp, comp_pane.cpp, console_desk.cpp), the email (email.cpp, with
// mainGamemode_C and saveSlot_C) and the floppy slot's library class (floppy_slot.cpp, class and its default object).
constexpr const wchar_t* kTargets[] = {
    L"prop_floppyDisc_C", L"hook_C",          L"serverBox_C",  L"driveSlot_C",  L"prop_drive_C",
    L"analogDScreenTest_C", L"ui_consolesAtlas_C", L"saveSlot_C", L"mainGamemode_C", L"lib_C",
};
constexpr int kTargetCount = static_cast<int>(sizeof(kTargets) / sizeof(kTargets[0]));
constexpr int kMaxPerTarget = 4;   // a class loaded twice is listed twice; more than this is not printed

bool On() {
    static const bool on = ::coop::config::ResolveFlag(::coop::config_registry::rows::class_load_probe);
    return on;
}

using Clock = std::chrono::steady_clock;
Clock::time_point g_t0;
int64_t NowUs() { return std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - g_t0).count(); }

uint32_t g_tick = 0, g_armTick = 0, g_worldTick = 0;
int64_t  g_worldUs = 0;

struct Stamp {
    int64_t  us = -1;
    uint32_t tick = 0;
    bool Set() const { return us >= 0; }
    void Take(int64_t at) { if (!Set()) { us = at; tick = g_tick; } }
};

struct Rec {
    void*    cls = nullptr;
    void*    cdo = nullptr;
    uint64_t listingId = 0;
    size_t   pos = 0;
    Stamp    listed, loaded, cdoSt, inst, appeared;
    bool     loadedAtSight = false;   // read loaded on the tick that listed it: no wait was seen
    bool     unlisted = false;        // left the index before it read loaded
    int8_t   target = -1;
};

enum class Ph { Wait, World, Hold, Done };
Ph       g_ph = Ph::Wait;
bool     g_armed = false, g_listenerOn = false;
size_t   g_cursor = 0, g_relisted = 0, g_dupLog = 0, g_skipped = 0;
std::vector<Rec>                       g_recs;
std::unordered_map<void*, uint32_t>    g_byCls;
std::vector<uint32_t>                  g_pending;

// The costs the probe asks the tree to believe in: the pending check (per tick), the cursor's listing, the listener.
size_t   g_maxPending = 0, g_checks = 0, g_checkTicks = 0;
int64_t  g_checkUsTotal = 0, g_checkUsMax = 0, g_listUsTotal = 0, g_listUsMax = 0;
uint64_t g_createdCalls = 0, g_createdUsTotal = 0, g_renders = 0;

void Fact(const char* at, const char* fmt, ...) {
    char buf[560];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    UE_LOGI("class-load-probe: %s: %s", at, buf);
}

uint32_t RecOf(void* cls) {
    auto it = g_byCls.find(cls);
    if (it != g_byCls.end()) return it->second;
    Rec r;
    r.cls = cls;
    g_recs.push_back(r);
    const uint32_t i = static_cast<uint32_t>(g_recs.size() - 1);
    g_byCls[cls] = i;
    return i;
}

// An object of a recorded class was born (or announced): is it the class's default object, or its first other object.
// The name is rendered only while neither is known, so a class costs one render, not one per object.
void Note(Rec& r, void* obj, int64_t at) {
    if (obj == r.cdo || r.inst.Set()) return;
    bool isCdo = false;
    if (!r.cdo) {
        ++g_renders;
        isCdo = R::NameStartsWith(R::NameOf(obj), L"Default__");
    }
    if (isCdo) {
        r.cdo = obj;
        r.cdoSt.Take(at);
    } else {
        r.inst.Take(at);
    }
}

void OnCreated(void*, void* obj, void* cls, int32_t) {
    const int64_t t = NowUs();
    ++g_createdCalls;
    if (obj && cls) Note(g_recs[RecOf(cls)], obj, t);
    g_createdUsTotal += static_cast<uint64_t>(NowUs() - t);
}

void OnAppeared(void*, void* cls, void* firstObj) {
    const int64_t t = NowUs();
    Rec& r = g_recs[RecOf(cls)];
    r.appeared.Take(t);
    if (firstObj) Note(r, firstObj, t);
}

const OI::Listener kListener{nullptr, &OnCreated, nullptr, &OnAppeared, nullptr};

int8_t TargetOf(void* cls) {
    const std::wstring name = R::ToString(R::NameOf(cls));
    for (int i = 0; i < kTargetCount; ++i)
        if (::_wcsicmp(name.c_str(), kTargets[i]) == 0) return static_cast<int8_t>(i);
    return -1;
}

// New positions of the class log become records; a class already known by its object (an instance was heard first, or the
// replay named it) takes the listing, and a class listed again after an unload starts a record of its own.
void ReadCursor(int64_t now) {
    const size_t size = OI::ClassLogSize();
    if (g_cursor >= size) return;
    const int64_t t0 = NowUs();
    for (; g_cursor < size; ++g_cursor) {
        bool loaded = false;
        void* const cls = OI::ClassLogAt(g_cursor, &loaded);
        if (!cls) { ++g_skipped; continue; }
        const uint64_t id = OI::ClassListingId(cls);
        uint32_t i = RecOf(cls);
        if (g_recs[i].listed.Set()) {
            if (g_recs[i].listingId == id) { ++g_dupLog; continue; }
            ++g_relisted;
            Rec fresh;
            fresh.cls = cls;
            g_recs.push_back(fresh);
            i = static_cast<uint32_t>(g_recs.size() - 1);
            g_byCls[cls] = i;
        }
        Rec& r = g_recs[i];
        r.listingId = id;
        r.pos = g_cursor;
        r.listed.Take(now);
        r.target = TargetOf(cls);
        if (loaded) {
            r.loaded.Take(now);
            r.loadedAtSight = true;
        } else {
            g_pending.push_back(i);
        }
    }
    const int64_t spent = NowUs() - t0;
    g_listUsTotal += spent;
    g_listUsMax = std::max(g_listUsMax, spent);
}

// The pending set, once a tick: a class that reads loaded leaves it; a class the index unlisted leaves it unloaded.
void CheckPending(int64_t now) {
    if (g_pending.empty()) return;
    g_maxPending = std::max(g_maxPending, g_pending.size());
    const int64_t t0 = NowUs();
    size_t checked = 0;
    for (size_t k = 0; k < g_pending.size();) {
        Rec& r = g_recs[g_pending[k]];
        bool loaded = false;
        void* const cls = OI::ClassLogAt(r.pos, &loaded);
        ++checked;
        if (!cls) r.unlisted = true;
        else if (loaded) r.loaded.Take(now);
        if (!cls || loaded) { g_pending[k] = g_pending.back(); g_pending.pop_back(); }
        else ++k;
    }
    const int64_t spent = NowUs() - t0;
    g_checks += checked;
    ++g_checkTicks;
    g_checkUsTotal += spent;
    g_checkUsMax = std::max(g_checkUsMax, spent);
}

std::string Text(const Stamp& s) {
    if (!s.Set()) return "never";
    char b[48];
    std::snprintf(b, sizeof(b), "t%u/%.1fms%s", s.tick, static_cast<double>(s.us) / 1000.0, s.tick == g_armTick ? "*" : "");
    return b;
}

// Nearest rank: the smallest value with at least p of the sample at or under it.
int64_t Pct(const std::vector<int64_t>& sorted, double p) {
    if (sorted.empty()) return 0;
    size_t rank = static_cast<size_t>(p * static_cast<double>(sorted.size()) + 0.999999);
    rank = std::max<size_t>(1, std::min(rank, sorted.size()));
    return sorted[rank - 1];
}

void Latency(const char* at, const char* what, std::vector<int64_t> us, std::vector<int64_t> ticks) {
    std::sort(us.begin(), us.end());
    std::sort(ticks.begin(), ticks.end());
    Fact(at, "latency %s: n=%zu, ms p50=%.1f p95=%.1f max=%.1f, ticks p50=%lld p95=%lld max=%lld", what, us.size(),
         static_cast<double>(Pct(us, 0.50)) / 1000.0, static_cast<double>(Pct(us, 0.95)) / 1000.0,
         static_cast<double>(Pct(us, 1.0)) / 1000.0, static_cast<long long>(Pct(ticks, 0.50)),
         static_cast<long long>(Pct(ticks, 0.95)), static_cast<long long>(Pct(ticks, 1.0)));
}

void Summary(const char* at) {
    size_t listed = 0, seed = 0, loadedN = 0, atSight = 0, waited = 0, unlisted = 0;
    size_t noInst = 0, noInstNoCdo = 0, withInst = 0, seedWaited = 0;
    std::vector<int64_t> liveUs, liveTk, waitUs, waitTk;
    for (const Rec& r : g_recs) {
        if (!r.listed.Set()) continue;
        ++listed;
        const bool isSeed = r.listed.tick == g_armTick;
        if (isSeed) ++seed;
        if (r.unlisted) ++unlisted;
        if (!r.loaded.Set()) continue;
        ++loadedN;
        if (r.inst.Set()) ++withInst;
        else { ++noInst; if (!r.cdoSt.Set()) ++noInstNoCdo; }
        const int64_t gapUs = r.loaded.us - r.listed.us;
        const int64_t gapTk = static_cast<int64_t>(r.loaded.tick) - static_cast<int64_t>(r.listed.tick);
        if (!isSeed) { liveUs.push_back(gapUs); liveTk.push_back(gapTk); }
        if (r.loadedAtSight) { if (!isSeed) ++atSight; continue; }
        ++waited;
        if (isSeed) ++seedWaited;
        waitUs.push_back(gapUs);
        waitTk.push_back(gapTk);
    }
    Fact(at, "now tick=%u ms=%.1f; method listed=cursor on the class log, cdo and inst=OnCreated listener, appeared=OnClassAppeared",
         g_tick, static_cast<double>(NowUs()) / 1000.0);
    Fact(at, "classes listed=%zu (at the arming tick %zu, listed live %zu, listed again %zu, same listing seen twice %zu, unlisted "
             "before the cursor met them %zu)", listed, seed, listed - seed, g_relisted, g_dupLog, g_skipped);
    Fact(at, "loaded: %zu live classes read loaded the tick they were seen, %zu classes waited (%zu of them listed at the arming "
             "tick, measured from it), %zu still pending, %zu unlisted before loaded", atSight, waited, seedWaited, g_pending.size(),
         unlisted);
    Latency(at, "listed->loaded, every class listed live", liveUs, liveTk);
    Latency(at, "listed->loaded, the classes that waited", waitUs, waitTk);
    Fact(at, "pending set: max size=%zu; checks=%zu over %zu ticks; per-tick check cost max=%lld us, total=%lld us", g_maxPending,
         g_checks, g_checkTicks, static_cast<long long>(g_checkUsMax), static_cast<long long>(g_checkUsTotal));
    Fact(at, "cursor listing cost: max=%lld us in one tick, total=%lld us; listener OnCreated: %llu calls, %llu us, %llu name renders",
         static_cast<long long>(g_listUsMax), static_cast<long long>(g_listUsTotal), static_cast<unsigned long long>(g_createdCalls),
         static_cast<unsigned long long>(g_createdUsTotal), static_cast<unsigned long long>(g_renders));
    Fact(at, "classes loaded=%zu: with an instance=%zu, with no instance=%zu (no default object either %zu)", loadedN, withInst,
         noInst, noInstNoCdo);
    for (int t = 0; t < kTargetCount; ++t) {
        int printed = 0;
        for (const Rec& r : g_recs) {
            if (r.target != t || !r.listed.Set()) continue;
            if (++printed > kMaxPerTarget) break;
            Fact(at, "named %ls: listed=%s loaded=%s cdo=%s inst=%s appeared=%s%s", kTargets[t], Text(r.listed).c_str(),
                 Text(r.loaded).c_str(), Text(r.cdoSt).c_str(), Text(r.inst).c_str(), Text(r.appeared).c_str(),
                 r.unlisted ? " (unlisted)" : "");
        }
        if (printed == 0) Fact(at, "named %ls: never listed", kTargets[t]);
    }
}

void Finish() {
    if (g_listenerOn) OI::RemoveListener(kListener);
    g_listenerOn = false;
    g_ph = Ph::Done;
}

}  // namespace

void Tick() {
    if (!On() || g_ph == Ph::Done) return;
    if (g_tick == 0) g_t0 = Clock::now();
    ++g_tick;
    const int64_t now = NowUs();
    if (now > kBoundUs && g_ph != Ph::Hold) {
        coop::rig_verdict::Say(kTag, coop::rig_verdict::Outcome::Invalid, "no world-ready within %lld s of the first tick",
                               static_cast<long long>(kBoundUs / 1000000));
        Finish();
        return;
    }
    if (!g_armed) {
        if (!OI::IsSeeded()) return;
        g_armed = true;
        g_armTick = g_tick;
        g_listenerOn = OI::AddListener(kListener);   // the replay's appearances carry this tick's time
        Fact("armed", "tick=%u ms=%.1f, listener %s, class log holds %zu", g_tick, static_cast<double>(now) / 1000.0,
             g_listenerOn ? "added" : "REFUSED", OI::ClassLogSize());
        g_ph = Ph::World;
    }
    ReadCursor(now);
    CheckPending(now);
    if (g_ph == Ph::World) {
        if (!coop::players::Registry::Get().Local() || OI::Backlog() != 0) return;
        g_worldTick = g_tick;
        g_worldUs = now;
        Fact("world-ready", "tick=%u ms=%.1f", g_worldTick, static_cast<double>(now) / 1000.0);
        Summary("world-ready");
        g_ph = Ph::Hold;
        return;
    }
    if (g_ph == Ph::Hold && now - g_worldUs >= kSecondSummaryUs) {
        Summary("world-ready+60s");
        Finish();
        UE_LOGI("rig: VERDICT %s DONE", kTag);   // a measure's own end: the contract's PASS|FAIL|INVALID say a drill's verdict
    }
}

}  // namespace coop::dev::class_load_probe

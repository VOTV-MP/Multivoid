// coop/world/ambient_births.cpp -- see coop/world/ambient_births.h.

#include "coop/world/ambient_births.h"

#include "coop/element/death_seam.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"

#include <cstddef>

namespace coop::ambient_births {
namespace {

namespace DS = coop::element::death_seam;
namespace OI = ue_wrap::object_index;
namespace R = ue_wrap::reflection;

constexpr size_t kClasses = 7;
constexpr const wchar_t* kNames[kClasses] = {L"walkingTree_C", L"susDirtHole_C", L"beehiveBranch_C", L"prop_waspnest_bee_C",
                                             L"arirShipVanishing_C", L"blackFog_C", L"murderKerfuroDig_C"};

// A level load brings the hexahive's field of holes in one go; a queue this size holds every ambient actor of a world.
constexpr size_t kCap = 4096;

bool g_active = false;
bool g_listening = false;
bool g_fullSaid = false;

// The seven class objects, by name. A pointer is dropped when the index unlists its class (the listing id moves). A
// null one is asked again when the index's class set has moved since the last ask, and once per pump tick besides: a
// class answers null while it loads and its finishing moves no number (object_index.h:55-58). Never per birth. A birth
// heard while its class still answers null is not recognised, so the tick a class first resolves it is seeded once:
// every instance the index lists then is announced as a birth (the header allows a repeat).
void*    g_cls[kClasses] = {};
uint64_t g_listingId[kClasses] = {};
bool     g_seeded[kClasses] = {};       // this class's standing instances have been announced since it last resolved
bool     g_seedPending[kClasses] = {};  // it resolved just now: the next pump tick seeds it
uint64_t g_unlistSeen = 0;
uint64_t g_setAsked = ~uint64_t{0};
uint64_t g_tick = 0;  // the pump tick, counted by Install
uint64_t g_tickAsked = ~uint64_t{0};

std::vector<Event> g_raw;      // what the listener heard, in order
std::vector<Event> g_ready;    // what Settle passed on, in order
std::vector<Event> g_loading;  // births whose object is still loading: handed over when it reads

void SayFull(const char* which) {
    if (g_fullSaid) return;
    g_fullSaid = true;
    UE_LOGW("ambient_births: the %s queue is full (%zu) -- events are dropped until a lane drains it (the first this run)", which,
            kCap);
}

void Resolve(size_t i) {
    g_cls[i] = OI::ClassByName(kNames[i]);
    g_listingId[i] = g_cls[i] ? OI::ClassListingId(g_cls[i]) : 0;
    if (g_cls[i] && !g_seeded[i]) g_seedPending[i] = true;
}

bool Recognise(void* cls, Class& out) {
    const uint64_t v = OI::ClassUnlistVersion();
    if (v != g_unlistSeen) {
        g_unlistSeen = v;
        for (size_t i = 0; i < kClasses; ++i) {
            if (!g_cls[i] || OI::ClassListingId(g_cls[i]) == g_listingId[i]) continue;
            g_cls[i] = nullptr;
            g_seeded[i] = g_seedPending[i] = false;  // a class loaded again has new instances to seed
            g_setAsked = ~uint64_t{0};  // the dropped class is asked again now
        }
    }
    const uint64_t set = OI::ClassSetVersion();
    const bool ask = set != g_setAsked || g_tick != g_tickAsked;
    g_setAsked = set;
    g_tickAsked = g_tick;
    for (size_t i = 0; i < kClasses; ++i) {
        if (!g_cls[i] && ask) Resolve(i);
        if (g_cls[i] && g_cls[i] == cls) {
            out = static_cast<Class>(i);
            return true;
        }
    }
    return false;
}

void Push(const Event& e) {
    if (g_raw.size() >= kCap) {
        SayFull("listener");
        return;
    }
    g_raw.push_back(e);
}

// The engine's announcements: a class compare and a push, no engine call.
void OnCreated(void*, void* obj, void* cls, int32_t) {
    Class c;
    if (g_active && Recognise(cls, c)) Push(Event{obj, R::SlotOf(obj), Kind::Birth, c});
}

// An actor's end of play, from the death seam's drain: the engine ends it at EndPlay, well before the object is freed,
// and the free is the moment the object index announces, at the next collection. One handler per class, as the seam's
// handlers carry no context. The object may be marked for death: only its pointer and slot are kept.
template <Class C>
void OnEnd(const DS::ActorEnd& end) {
    if (g_active) Push(Event{end.actor, end.slot, Kind::Death, C});
}

// The class subscriptions, asked again each pump until the seam installs and every class name resolves; then
// never again (the seam's table has no unsubscribe).
void SubscribeEnds() {
    static bool s_all = false;
    static bool s_one[kClasses] = {};
    if (s_all || !DS::Install()) return;
    const DS::ClassHandler handlers[kClasses] = {&OnEnd<Class::Tree>, &OnEnd<Class::Hole>, &OnEnd<Class::Branch>,
                                                 &OnEnd<Class::Nest>, &OnEnd<Class::Ship>, &OnEnd<Class::BlackFog>,
                                                 &OnEnd<Class::Grave>};
    bool all = true;
    for (size_t i = 0; i < kClasses; ++i) {
        if (!s_one[i]) s_one[i] = DS::SubscribeClass(kNames[i], handlers[i]);
        all = all && s_one[i];
    }
    s_all = all;
}

void Ready(const Event& e) {
    if (g_ready.size() >= kCap) {
        SayFull("ready");
        return;
    }
    g_ready.push_back(e);
}

// A birth is handed over once its object reads; a death by its slot alone.
void Settle() {
    if (g_raw.empty() && g_loading.empty()) return;
    size_t keep = 0;
    for (size_t i = 0; i < g_loading.size(); ++i) {
        const Event e = g_loading[i];
        if (R::ObjectAt(e.index.index) != e.obj || (R::SlotFlags(e.index.index) & R::slot_flags::Unreachable)) continue;
        if (R::SlotFlags(e.index.index) & R::slot_flags::NotYetReadable) {
            g_loading[keep++] = e;
            continue;
        }
        if (R::IsLiveAt(e.obj, e.index) && !R::NameStartsWith(R::NameOf(e.obj), L"Default__")) Ready(e);
    }
    g_loading.resize(keep);

    for (const Event& e : g_raw) {
        if (e.kind == Kind::Death) {
            for (size_t i = 0; i < g_loading.size(); ++i) {
                if (g_loading[i].obj == e.obj && g_loading[i].index == e.index) {
                    g_loading.erase(g_loading.begin() + static_cast<std::ptrdiff_t>(i));
                    break;
                }
            }
            Ready(e);
            continue;
        }
        if (!R::IsLiveAt(e.obj, e.index)) continue;
        if (R::SlotFlags(e.index.index) & R::slot_flags::NotYetReadable) {
            g_loading.push_back(e);
            continue;
        }
        if (!R::NameStartsWith(R::NameOf(e.obj), L"Default__")) Ready(e);
    }
    g_raw.clear();
}

void SeedOne(void* ctx, void* obj, int32_t) {
    Push(Event{obj, R::SlotOf(obj), Kind::Birth, *static_cast<Class*>(ctx)});
}

// Each pump tick: a null class is asked for by name, and a class that resolved since its instances were last announced has
// them announced now. A class loads with the first thing that needs it, and the save's own actors are born in that very
// tick, before the class answers to its name: those births were heard and not recognised.
void SeedLate() {
    for (size_t i = 0; i < kClasses; ++i) {
        if (!g_cls[i]) Resolve(i);
        if (!g_seedPending[i] || !g_cls[i]) continue;
        g_seedPending[i] = false;
        g_seeded[i] = true;
        Class c = static_cast<Class>(i);
        const size_t before = g_raw.size();
        OI::ForEachInstance(g_cls[i], &SeedOne, &c);
        if (g_raw.size() != before)
            UE_LOGI("ambient_births: %ls resolved after its first births: %zu standing announced", kNames[i], g_raw.size() - before);
    }
}

// Every instance that stands, announced as a birth: the classes are asked by name once. Births it repeats are the
// header's allowed repeat.
void SeedStanding() {
    g_setAsked = ~uint64_t{0};
    for (size_t i = 0; i < kClasses; ++i) g_seeded[i] = g_seedPending[i] = false;
    for (size_t i = 0; i < kClasses; ++i) {
        Class c = static_cast<Class>(i);
        Class seen;
        void* cls = OI::ClassByName(kNames[i]);
        if (cls && Recognise(cls, seen)) {
            g_seeded[i] = true;
            g_seedPending[i] = false;
            OI::ForEachInstance(cls, &SeedOne, &c);
        }
    }
}

// A host whose last client left: the queues and the recording stay, and the lanes that dropped what they tracked (the
// fog; the fixture lane keeps its own) are told every standing instance again, appended behind the events kept.
bool g_reseed = false;

}  // namespace

// The session pump calls this every tick until the session ends: the end subscriptions are asked until they take, the
// listener is added once (the list has no remove) and a session already recording returns at once.
void Install() {
    ++g_tick;
    SubscribeEnds();
    if (g_active) {
        SeedLate();
        if (g_reseed) {
            g_reseed = false;
            const size_t before = g_raw.size();
            SeedStanding();
            UE_LOGI("ambient_births: the last client left; %zu standing ambient actors announced again", g_raw.size() - before);
        }
        return;
    }
    if (!g_listening) {
        g_raw.reserve(kCap);
        g_ready.reserve(kCap);
        g_listening = OI::AddListener(OI::Listener{nullptr, &OnCreated, nullptr});
        if (!g_listening) {
            static bool sRefusalSaid = false;
            if (!sRefusalSaid) {
                sRefusalSaid = true;
                UE_LOGE("ambient_births: the object index refused the birth listener (a drain was running); the next tick retries");
            }
            return;   // recording starts once the listener is in, so no birth is missed
        }
    }
    g_raw.clear();
    g_ready.clear();
    g_loading.clear();
    g_fullSaid = false;
    g_reseed = false;
    g_active = true;
    SeedStanding();
    UE_LOGI("ambient_births: recording; %zu ambient actors stand", g_raw.size());
}

void Drain(Mask mask, std::vector<Event>& out) {
    if (!g_active) return;
    Settle();
    size_t keep = 0;
    for (size_t i = 0; i < g_ready.size(); ++i) {
        const Event& e = g_ready[i];
        if (mask & Bit(e.cls)) out.push_back(e);
        else g_ready[keep++] = e;
    }
    g_ready.resize(keep);
}

void OnDisconnect(coop::subsystems::DisconnectEdge edge) {
    // The queues hold what happened since the last drain (a lane drains every tick), the death of a fixture the host
    // keeps among it: they stay, and so does the recording. A queued object is checked live or compared by its slot by
    // each consumer, so none needs dropping on a world change.
    if (edge == coop::subsystems::DisconnectEdge::LastPeerLeft) {
        g_reseed = true;
        return;
    }
    g_active = false;
    g_raw.clear();
    g_ready.clear();
    g_loading.clear();
}

}  // namespace coop::ambient_births

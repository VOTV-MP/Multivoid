// coop/dev/show_census.cpp -- see coop/dev/show_census.h. The hooks, the records and the tables; the drive is
// show_census_drill.cpp.

#include "coop/dev/show_census.h"

#include "drill_turns.h"  // Heal (src-local)

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/creatures/creature_show_table.h"
#include "coop/creatures/npc_mirror_brain.h"
#include "coop/dev/frame_gaps.h"
#include "coop/dev/presented_frame.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_path.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_calls.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/ufunction_hook.h"
#include "ue_wrap/facts/function_row.h"

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

namespace coop::dev::show_census {
namespace {

namespace B  = coop::npc_mirror_brain;
namespace T  = coop::creature_show_table;
namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;
namespace H  = ue_wrap::ufunction_hook;

UE_FACT_FN(kRowPlayAt, "show_census", L"GameplayStatics", L"PlaySoundAtLocation", Declared);
UE_FACT_FN(kRowSpawnSoundAt, "show_census", L"GameplayStatics", L"SpawnSoundAtLocation", Declared);
UE_FACT_FN(kRowSpawnSoundOn, "show_census", L"GameplayStatics", L"SpawnSoundAttached", Declared);
UE_FACT_FN(kRowEmitterAt, "show_census", L"GameplayStatics", L"SpawnEmitterAtLocation", Declared);
UE_FACT_FN(kRowEmitterOn, "show_census", L"GameplayStatics", L"SpawnEmitterAttached", Declared);
UE_FACT_FN(kRowPlay2D, "show_census", L"GameplayStatics", L"PlaySound2D", Declared);
UE_FACT_FN(kRowMontage, "show_census", L"PlayMontageCallbackProxy", L"CreateProxyObjectForPlayMontage", Declared);
UE_FACT_FN(kRowAudioPlay, "show_census", L"AudioComponent", L"Play", Declared);
UE_FACT_FN(kRowAudioSetSound, "show_census", L"AudioComponent", L"SetSound", Declared);
UE_FACT_FN(kRowAudioStop, "show_census", L"AudioComponent", L"Stop", Declared);
UE_FACT_FN(kRowActivate, "show_census", L"ActorComponent", L"Activate", Declared);
UE_FACT_FN(kRowDeactivate, "show_census", L"ActorComponent", L"Deactivate", Declared);
UE_FACT_FN(kRowSetActive, "show_census", L"ActorComponent", L"SetActive", Declared);
UE_FACT_FN(kRowMeshStop, "show_census", L"SkeletalMeshComponent", L"Stop", Declared);

// Whose a call is: its WorldContextObject, the component it attaches to, the montage's mesh, or the component it runs on.
enum class Owner : uint8_t { World, Attach, Mesh, Self };

struct Verb {
    const char* name;
    const ue_wrap::facts::Function* row;
    Owner owner;
    const wchar_t* ownerParam;  // null for Self
    const wchar_t* assetParam;  // null: the component's own sound or template
    const wchar_t* volParam;
    const wchar_t* pitchParam;
    const wchar_t* attachParam;
};
constexpr int kVerbs = 14;
const Verb kVerb[kVerbs] = {
    {"PlaySoundAtLocation", &kRowPlayAt, Owner::World, L"WorldContextObject", L"Sound", L"VolumeMultiplier",
     L"PitchMultiplier", nullptr},
    {"SpawnSoundAtLocation", &kRowSpawnSoundAt, Owner::World, L"WorldContextObject", L"Sound", L"VolumeMultiplier",
     L"PitchMultiplier", nullptr},
    {"SpawnSoundAttached", &kRowSpawnSoundOn, Owner::Attach, L"AttachToComponent", L"Sound", L"VolumeMultiplier",
     L"PitchMultiplier", L"AttachPointName"},
    {"SpawnEmitterAtLocation", &kRowEmitterAt, Owner::World, L"WorldContextObject", L"EmitterTemplate", nullptr, nullptr,
     nullptr},
    {"SpawnEmitterAttached", &kRowEmitterOn, Owner::Attach, L"AttachToComponent", L"EmitterTemplate", nullptr, nullptr,
     L"AttachPointName"},
    {"PlaySound2D", &kRowPlay2D, Owner::World, L"WorldContextObject", L"Sound", L"VolumeMultiplier",
     L"PitchMultiplier", nullptr},
    {"PlayMontage", &kRowMontage, Owner::Mesh, L"InSkeletalMeshComponent", L"MontageToPlay", nullptr, L"PlayRate",
     L"StartingSection"},
    {"AudioPlay", &kRowAudioPlay, Owner::Self, nullptr, nullptr, nullptr, nullptr, nullptr},
    {"AudioSetSound", &kRowAudioSetSound, Owner::Self, nullptr, L"NewSound", nullptr, nullptr, nullptr},
    {"AudioStop", &kRowAudioStop, Owner::Self, nullptr, nullptr, nullptr, nullptr, nullptr},
    {"Activate", &kRowActivate, Owner::Self, nullptr, nullptr, nullptr, nullptr, nullptr},
    {"Deactivate", &kRowDeactivate, Owner::Self, nullptr, nullptr, nullptr, nullptr, nullptr},
    {"SetActive", &kRowSetActive, Owner::Self, nullptr, nullptr, nullptr, nullptr, nullptr},
    {"MeshStop", &kRowMeshStop, Owner::Self, nullptr, nullptr, nullptr, nullptr, nullptr},
};

struct Installed {
    void* fn = nullptr;
    bool in = false;
    bool refused = false;
    int32_t owner = -1, asset = -1, vol = -1, pitch = -1, attach = -1;
};
Installed g_hook[kVerbs];

struct Native {
    uint64_t calls = 0;
    uint64_t owned = 0;
    uint64_t second = 0;
    uint32_t inSecond = 0;
    uint32_t peak = 0;
    uint64_t ticks = 0;  // QPC inside our callback
};
Native g_native[kVerbs];

enum class Scope : uint8_t { Shown, Allowed, Replayed, Outside };
const char* const kScope[] = {"marked", "allowed", "replayed", "outside"};
const char* const kListing[] = {"unlisted", "allowed", "replayed"};

struct Record {
    // the key
    int32_t cls;
    int verb;
    void* asset;
    int32_t entry;
    Scope scope;
    void* caller;
    // rendered at the first occurrence
    std::wstring className, assetPath, callerName, attached, componentName;
    int listing;  // -1: outside any graph run
    int component;
    bool inList, looping, element;
    float duration;
    float vol, pitch;  // of the last occurrence
    uint32_t count;
};
constexpr size_t kMaxRecords = 512;
std::vector<Record> g_records;  // reserved once, so a repeat never allocates
uint32_t g_recordsDropped = 0;

struct ClassStat {
    int32_t cls;
    std::wstring name;
    ue_wrap::CachedObjRef ref;
    uint32_t total = 0;
    uint64_t second = 0;
    uint32_t inSecond = 0;
    uint32_t peak = 0;
    uint64_t firstMs = 0, lastMs = 0;
    bool listed = false;  // its asset and component lists have been said
};
std::vector<ClassStat> g_classes;

struct Seen {
    ue_wrap::CachedObjRef actor;
    uint32_t shows = 0;
};
constexpr size_t kMaxCreatures = 64;
Seen g_seen[kMaxCreatures];
size_t g_seenCount = 0;
uint32_t g_shows = 0, g_outside = 0;

// The marked graph runs open on this thread, by the gate's depth.
struct Run {
    void* actor;
    int32_t entry;
    int depth;
    B::Listing listing;
};
constexpr int kRuns = 64;
Run g_runs[kRuns];

bool g_probing = false;
bool g_armed = false;
uint64_t g_armedSinceMs = 0, g_armedMs = 0;
bool g_installSaid = false;
bool g_closed = false;
uint64_t g_healAtMs = 0;

enum class Mode { Off, Log, Drill };
Mode ReadMode() {
    static const Mode s_mode = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::show_census);
        return v == "drill" ? Mode::Drill : v == "log" ? Mode::Log : Mode::Off;
    }();
    return s_mode;
}

uint64_t Ticks() {
    LARGE_INTEGER t{};
    ::QueryPerformanceCounter(&t);
    return static_cast<uint64_t>(t.QuadPart);
}

double TickUs(uint64_t ticks) {
    static const double s_usPerTick = [] {
        LARGE_INTEGER f{};
        return ::QueryPerformanceFrequency(&f) && f.QuadPart > 0 ? 1000000.0 / static_cast<double>(f.QuadPart) : 0.0;
    }();
    return static_cast<double>(ticks) * s_usPerTick;
}

void Rate(uint64_t nowMs, uint64_t& second, uint32_t& inSecond, uint32_t& peak) {
    const uint64_t s = nowMs / 1000;
    if (s != second) {
        second = s;
        inSecond = 0;
    }
    if (++inSecond > peak) peak = inSecond;
}

// A creature of a parked family that is this machine's own: on the host, which alone takes the hooks, every one.
bool Creature(void* o) { return o && B::IsParkedClass(R::ClassOf(o)) && !B::IsMarkedMirror(o); }

void* CreatureOf(void* o) {
    if (!o) return nullptr;
    if (Creature(o)) return o;
    void* const outer = R::OuterOf(o);
    return Creature(outer) ? outer : nullptr;
}

template <class V>
V Param(const uint8_t* parms, int32_t off, V fallback) {
    if (off < 0 || !parms) return fallback;
    V v;
    std::memcpy(&v, parms + off, sizeof(v));
    return v;
}

// The members a component verb reads, per component class, since a property is found by rendering names: once per
// class, so a repeated call renders nothing.
struct Members {
    void* cls = nullptr;
    int32_t sound = -1, effect = -1, volume = -1, pitch = -1;
};
Members g_members[32];

const Members& MembersOf(void* component) {
    static const Members s_none;
    void* const cls = component ? R::ClassOf(component) : nullptr;
    if (!cls) return s_none;
    for (Members& m : g_members) {
        if (m.cls == cls) return m;
        if (!m.cls) {
            m = {cls, R::FindPropertyOffset(cls, L"Sound"), R::FindPropertyOffset(cls, L"Template"),
                 R::FindPropertyOffset(cls, L"VolumeMultiplier"), R::FindPropertyOffset(cls, L"PitchMultiplier")};
            return m;
        }
    }
    return s_none;
}

template <class V>
V Member(void* obj, int32_t off, V fallback) {
    return obj && off >= 0 ? *reinterpret_cast<V*>(static_cast<uint8_t*>(obj) + off) : fallback;
}

// The sound asset's length and whether it loops (a cue that loops reports the endless length). First occurrence only.
void ReadSound(void* sound, float& duration, bool& looping) {
    duration = -1.f;
    looping = false;
    if (!sound || T::KindOf(sound) != T::AssetKind::Sound) return;
    void* const cls = R::ClassOf(sound);
    duration = Member<float>(sound, R::FindPropertyOffset(cls, L"Duration"), -1.f);
    int32_t off = -1;
    uint8_t mask = 0;
    if (R::FindBoolProperty(cls, L"bLooping", off, mask) && off >= 0)
        looping = (static_cast<uint8_t*>(sound)[off] & mask) != 0;
    if (duration >= 9999.f) looping = true;
}

ClassStat& StatOf(void* cls, int32_t index) {
    for (ClassStat& s : g_classes)
        if (s.cls == index) {
            if (!s.ref.Is(cls)) {  // the class was loaded again
                s.ref.Set(cls);
                s.listed = false;
            }
            return s;
        }
    ClassStat s;
    s.cls = index;
    s.name = R::ToString(R::NameOf(cls));
    s.ref.Set(cls);
    g_classes.push_back(std::move(s));
    return g_classes.back();
}

void CountCreature(void* creature) {
    for (size_t i = 0; i < g_seenCount; ++i)
        if (g_seen[i].actor.Is(creature)) {
            ++g_seen[i].shows;
            return;
        }
    if (g_seenCount < kMaxCreatures) {
        g_seen[g_seenCount].actor.Set(creature);
        g_seen[g_seenCount++].shows = 1;
    }
}

void Say(const Record& r) {
    UE_LOGI("show_census: SHOW class=%ls verb=%hs asset=%ls inList=%d entry=%d scope=%hs row=%hs caller=%ls "
            "component=%d:%ls attached=%ls loop=%d duration=%.2f vol=%.2f pitch=%.2f element=%d count=%u",
            r.className.c_str(), kVerb[r.verb].name, r.assetPath.c_str(), r.inList ? 1 : 0, r.entry,
            kScope[static_cast<int>(r.scope)], r.listing < 0 ? "-" : kListing[r.listing], r.callerName.c_str(),
            r.component, r.componentName.c_str(), r.attached.c_str(), r.looping ? 1 : 0, r.duration, r.vol, r.pitch,
            r.element ? 1 : 0, r.count);
}

// One show of `creature`: keyed on what it is, rendered once, said at each power of two.
void Note(int v, void* creature, void* context, const uint8_t* parms, uint64_t nowMs) {
    const Verb& verb = kVerb[v];
    const Installed& in = g_hook[v];
    void* const cls = R::ClassOf(creature);
    const int32_t clsIndex = R::NameOf(cls).ComparisonIndex;

    void* component = nullptr;
    void* asset = Param<void*>(parms, in.asset, nullptr);
    // The call's volume and pitch (a montage's: none and its play rate), a component's own for the verbs on it.
    float vol = Param<float>(parms, in.vol, -1.f);
    float pitch = Param<float>(parms, in.pitch, -1.f);
    if (verb.owner == Owner::Self) {
        component = context;
        const Members& m = MembersOf(component);
        if (!asset) asset = Member<void*>(component, m.sound, nullptr);
        if (!asset) asset = Member<void*>(component, m.effect, nullptr);
        vol = Member<float>(component, m.volume, -1.f);
        pitch = Member<float>(component, m.pitch, -1.f);
    } else if (verb.owner != Owner::World) {
        component = Param<void*>(parms, in.owner, nullptr);
    }

    // Where the call stands: in a graph run of this creature that the host marked, or outside every one.
    int32_t entry = -1;
    int listing = -1;
    Scope scope = Scope::Outside;
    uintptr_t bits = 0;
    const int depth = B::HostRunBit() ? sg::FindMarkedScope(creature, B::HostRunBit(), &bits) : 0;
    if (depth > 0) {
        const Run& run = g_runs[depth % kRuns];
        if (run.actor == creature && run.depth == depth) {
            entry = run.entry;
            listing = static_cast<int>(run.listing);
        }
        scope = (bits & B::HostShownBit()) ? Scope::Shown
                : listing == static_cast<int>(B::Listing::Replayed) ? Scope::Replayed
                                                                    : Scope::Allowed;
    }
    void* const caller = H::CurrentCallerFrame().function;

    ++g_shows;
    if (scope == Scope::Outside) ++g_outside;
    CountCreature(creature);
    ClassStat& stat = StatOf(cls, clsIndex);
    ++stat.total;
    Rate(nowMs, stat.second, stat.inSecond, stat.peak);
    if (!stat.firstMs) stat.firstMs = nowMs;
    stat.lastMs = nowMs;

    for (Record& r : g_records) {
        if (r.cls != clsIndex || r.verb != v || r.asset != asset || r.entry != entry || r.scope != scope ||
            r.caller != caller)
            continue;
        r.vol = vol;
        r.pitch = pitch;
        if ((++r.count & (r.count - 1)) == 0) Say(r);
        return;
    }
    if (g_records.size() >= kMaxRecords) {
        ++g_recordsDropped;
        return;
    }
    Record r{};
    r.cls = clsIndex;
    r.verb = v;
    r.asset = asset;
    r.entry = entry;
    r.scope = scope;
    r.caller = caller;
    r.listing = listing;
    r.count = 1;
    r.vol = vol;
    r.pitch = pitch;
    r.className = stat.name;
    r.assetPath = asset ? ue_wrap::object_path::Of(asset) : L"-";
    r.callerName = caller ? R::ToString(R::NameOf(caller)) : L"-";
    // The socket a sound or emitter attaches to, a montage's starting section.
    r.attached = verb.attachParam ? R::ToString(Param<R::FName>(parms, in.attach, R::FName{})) : L"-";
    const T::Lists* const lists = T::Of(cls);
    r.inList = lists && asset && T::AssetIndex(*lists, asset) >= 0;
    r.component = lists && component ? T::ComponentIndex(*lists, creature, component) : -1;
    r.componentName = component ? R::ToString(R::NameOf(component)) : L"-";
    ReadSound(asset, r.duration, r.looping);
    r.element = coop::element::Registry::Get().EidForActor(creature) != coop::element::kInvalidId;
    g_records.push_back(std::move(r));
    Say(g_records.back());
}

void OnShow(int v, void* context, const uint8_t* parms) {
    if (g_probing) return;
    const uint64_t t0 = Ticks();
    const uint64_t nowMs = ::GetTickCount64();
    Native& n = g_native[v];
    ++n.calls;
    Rate(nowMs, n.second, n.inSecond, n.peak);
    const Verb& verb = kVerb[v];
    void* const subject = verb.owner == Owner::Self ? context : Param<void*>(parms, g_hook[v].owner, nullptr);
    if (void* const creature = CreatureOf(subject)) {
        ++n.owned;
        Note(v, creature, context, parms, nowMs);
    }
    n.ticks += Ticks() - t0;
}

template <int V>
sg::Verdict Pre(void* context, void* /*sourceObject*/, const uint8_t* parms) {
    OnShow(V, context, parms);
    return sg::Verdict::Run;
}
constexpr H::PreNativeCallback kPre[kVerbs] = {&Pre<0>, &Pre<1>, &Pre<2>,  &Pre<3>,  &Pre<4>,  &Pre<5>,  &Pre<6>,
                                               &Pre<7>, &Pre<8>, &Pre<9>, &Pre<10>, &Pre<11>, &Pre<12>, &Pre<13>};

void OnHostRun(void* creature, int32_t entry, int depth, B::Listing listing, bool /*shown*/) {
    g_runs[depth % kRuns] = {creature, entry, depth, listing};
}

int32_t ParamAt(void* fn, const wchar_t* name, const char* verb) {
    if (!name) return -1;
    const int32_t off = R::FindParamOffset(fn, name);
    if (off < 0) UE_LOGW("show_census: %hs has no parameter %ls -- it reads as its default", verb, name);
    return off;
}

// True once every verb is in or refused.
bool InstallHooks() {
    bool settled = true;
    for (int v = 0; v < kVerbs; ++v) {
        Installed& in = g_hook[v];
        if (in.in || in.refused) continue;
        const ue_wrap::facts::Resolved fn = ue_wrap::facts::Resolve(*kVerb[v].row);
        if (!fn) {
            settled = false;
            continue;
        }
        if (!H::InstallPreHook(fn, kPre[v], /*armed=*/false)) {
            in.refused = true;
            UE_LOGE("show_census: the pre hook on %hs was refused -- its calls are not counted", kVerb[v].name);
            continue;
        }
        const Verb& verb = kVerb[v];
        in.fn = fn.Fn();
        in.owner = ParamAt(fn.Fn(), verb.ownerParam, verb.name);
        in.asset = ParamAt(fn.Fn(), verb.assetParam, verb.name);
        in.vol = ParamAt(fn.Fn(), verb.volParam, verb.name);
        in.pitch = ParamAt(fn.Fn(), verb.pitchParam, verb.name);
        in.attach = ParamAt(fn.Fn(), verb.attachParam, verb.name);
        in.in = true;
    }
    return settled;
}

// What the class can show, and what the bytecode walker would have listed for it, said once per class.
void SayLists(ClassStat& stat) {
    stat.listed = true;
    void* const cls = stat.ref.Get();
    const T::Lists* const lists = T::Of(cls);
    if (!lists) return;
    std::vector<void*> functions, found, objects;
    int undecoded = 0;
    for (void* c = cls; c; c = R::SuperStructOf(c)) R::ClassFunctions(c, functions);
    for (void* f : functions) {
        if (!ue_wrap::script_calls::EnumerateObjects(f, objects)) ++undecoded;
        for (void* o : objects)
            if (T::KindOf(o) != T::AssetKind::None && std::find(found.begin(), found.end(), o) == found.end())
                found.push_back(o);
    }
    size_t walkerOnly = 0, listOnly = 0;
    for (void* o : found)
        if (T::AssetIndex(*lists, o) < 0) ++walkerOnly;
    for (const T::Asset& a : lists->assets)
        if (std::find(found.begin(), found.end(), a.object) == found.end()) ++listOnly;
    UE_LOGI("show_census: LIST class=%ls functions=%d unreadArrays=%d undecoded=%d fromReferences=%zu "
            "fromBytecode=%zu bytecodeOnly=%zu referencesOnly=%zu components=%zu",
            stat.name.c_str(), lists->functions, lists->unread, undecoded, lists->assets.size(), found.size(),
            walkerOnly, listOnly, lists->components.size());
    if (lists->assets.empty())
        UE_LOGW("show_census: LIST class=%ls the reference arrays gave NO asset; the bytecode names %zu",
                stat.name.c_str(), found.size());
    for (size_t i = 0; i < lists->assets.size(); ++i)
        UE_LOGI("show_census: LIST class=%ls asset[%zu]=%ls kind=%d", stat.name.c_str(), i,
                lists->assets[i].path.c_str(), static_cast<int>(lists->assets[i].kind));
    for (void* o : found)
        if (T::AssetIndex(*lists, o) < 0)
            UE_LOGI("show_census: LIST class=%ls bytecodeOnly=%ls", stat.name.c_str(),
                    ue_wrap::object_path::Of(o).c_str());
    for (size_t i = 0; i < lists->components.size(); ++i)
        UE_LOGI("show_census: LIST class=%ls component[%zu]=%ls type=%ls", stat.name.c_str(), i,
                lists->components[i].name.c_str(),
                R::ToString(R::NameOf(lists->components[i].propertyClass)).c_str());
}

}  // namespace

Totals Read() { return {g_shows, static_cast<uint32_t>(g_seenCount), g_outside}; }

uint32_t ShowsOf(void* creature) {
    uint32_t shows = 0;
    for (size_t i = 0; i < g_seenCount; ++i)  // by address alone: the body may be gone by now
        if (g_seen[i].actor.Raw() == creature) shows += g_seen[i].shows;
    return shows;
}

void SetProbing(bool probing) { g_probing = probing; }

void SetHooksArmed(bool armed) {
    if (armed == g_armed) return;
    g_armed = armed;
    const uint64_t now = ::GetTickCount64();
    if (armed)
        g_armedSinceMs = now;
    else
        g_armedMs += now - g_armedSinceMs;
    for (int v = 0; v < kVerbs; ++v)
        if (g_hook[v].in) H::SetArmed(g_hook[v].fn, kPre[v], armed);
    UE_LOGI("show_census: the hooks are %hs", armed ? "armed" : "disarmed");
}

void PrintClosing(const char* why) {
    if (g_closed) return;
    g_closed = true;
    const uint64_t armedMs = g_armedMs + (g_armed ? ::GetTickCount64() - g_armedSinceMs : 0);
    const double seconds = armedMs > 0 ? armedMs / 1000.0 : 1.0;
    UE_LOGI("show_census: TABLE (%hs) armed for %.0f s", why, seconds);
    for (int v = 0; v < kVerbs; ++v) {
        const Native& n = g_native[v];
        UE_LOGI("show_census: NATIVE %hs hooked=%d calls=%llu ofCreatures=%llu perSecondMean=%.2f perSecondPeak=%u "
                "callbackUsPerCall=%.3f",
                kVerb[v].name, g_hook[v].in ? 1 : 0, static_cast<unsigned long long>(n.calls),
                static_cast<unsigned long long>(n.owned), n.calls / seconds, n.peak,
                n.calls ? TickUs(n.ticks) / static_cast<double>(n.calls) : 0.0);
    }
    UE_LOGI("show_census: NATIVE the forwarder's stepping of the parameters is not timed (ufunction_hook times nothing); "
            "the drill's FRAMES lines compare the hooks armed and disarmed");
    for (const ClassStat& s : g_classes) {
        const double span = (s.lastMs - s.firstMs) / 1000.0 + 1.0;
        UE_LOGI("show_census: CLASS %ls shows=%u perSecondPeak=%u perSecondMean=%.2f over %.0f s", s.name.c_str(),
                s.total, s.peak, s.total / span, span);
    }
    for (const Record& r : g_records) Say(r);
    UE_LOGI("show_census: TOTAL shows=%u creatures=%zu outside=%u recordsDropped=%u", g_shows, g_seenCount, g_outside,
            g_recordsDropped);
}

void OnBoot() {
    if (ReadMode() == Mode::Drill) coop::dev::presented_frame::Need("show_census");
}

void Install(coop::net::Session* session) {
    static bool s_done = false;
    static uint64_t s_retryAtMs = 0;
    if (s_done || ReadMode() == Mode::Off || !session || session->role() != coop::net::Role::Host) return;
    const uint64_t now = ::GetTickCount64();
    if (now < s_retryAtMs) return;
    s_retryAtMs = now + 1000;
    g_records.reserve(kMaxRecords);
    if (!InstallHooks()) return;
    if (!B::SetShowMarks(true)) UE_LOGE("show_census: no scope bit is left -- every show reads as outside any scope");
    B::SetHostRunListener(&OnHostRun);
    s_done = true;
    SetHooksArmed(true);
}

void Tick(coop::net::Session* session) {
    if (ReadMode() == Mode::Off || !session) return;
    // The class lists are said off the hook, a class a tick.
    for (ClassStat& s : g_classes)
        if (!s.listed) {
            SayLists(s);
            break;
        }
    if (ReadMode() != Mode::Drill) return;
    const uint64_t now = ::GetTickCount64();
    if (now < g_healAtMs) return;
    g_healAtMs = now + 500;
    coop::dev::drill_turns::Heal();
}

void OnDisconnect() {
    if (ReadMode() == Mode::Off) return;
    if (g_shows || g_native[0].calls) PrintClosing("session end");
}

}  // namespace coop::dev::show_census

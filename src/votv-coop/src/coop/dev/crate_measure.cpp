// coop/dev/crate_measure.cpp -- see coop/dev/crate_measure.h.
//
// One crate, one run. The host spawns it and names its element id; the first client binds its copy and says so. In `host` the host then
// calls the ubergraph at the alarm entry and measures; in `client` the client is walked to its copy and presses the game's own verb,
// and measures; in `userleg` the client's press is cancelled at the gate at the verb's entry and the presser's leg is then called alone.
// All run the same measure: the entries the crate's ubergraph runs (a script-gate watch), the `alarm` field at each,
// the actors born in the first seconds (the object index's births), the alarm cue and the local control rotation.

#include "coop/dev/crate_measure.h"

#include "prop_act_verb_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/director/director.h"
#include "coop/dev/drill_marker.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/actors/prop_use.h"
#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace coop::dev::crate_measure {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace DM = coop::dev::drill_marker;
namespace D  = coop::dev::prop_act_verb_drill::detail;
namespace RV = coop::rig_verdict;
namespace OI = ue_wrap::object_index;
namespace sg = ue_wrap::script_gate;

// The crate's own graph: every entry its Blueprint reaches is a call of this function (the verb's, a Delay's resume).
UE_FACT_FN(kRowCrateGraph, "dev.crate_measure", L"prop_arirContainer_v2_C", L"ExecuteUbergraph_prop_arirContainer_v2", Declared);

enum class Mode : uint8_t { Off, Host, Client, UserLeg };

Mode CurrentMode() {
    static const Mode m = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::crate_measure);
        return v == "host" ? Mode::Host : v == "client" ? Mode::Client : v == "userleg" ? Mode::UserLeg : Mode::Off;
    }();
    return m;
}

constexpr const wchar_t* kCratePath = L"/Game/objects/prop_arirContainer_v2.prop_arirContainer_v2_C";
constexpr const wchar_t* kUbergraph = L"ExecuteUbergraph_prop_arirContainer_v2";
constexpr int32_t kAlarmEntry = 1955;   // the alarm leg: `alarm = true`, the slapper, Delay(0.1)
constexpr int32_t kVerbEntry = 2269;    // the verb's entry: actionOptionIndex fills the frame, then calls the graph here
constexpr int32_t kUserLegEntry = 2216; // the presser's leg: sparks, the camera's jerk, dropGrabObject, punch
constexpr int32_t kAlarmOffEntry = 15;  // the resume of Delay(10): the alarm off
constexpr uint8_t kPressAction = 4;     // the action the verb drill's open presses; the crate's graph does not read it
constexpr int kTagGraph = 0x4352544D;   // 'CRTM'

// The words ride the chest drill's marker tag: the drills never run together.
constexpr DM::Tag kTag = DM::Tag::kPropActVerb;
constexpr uint32_t kEid = 0x40000000u;          // host to clients: | the crate's element id
constexpr uint32_t kBound = 0x04000000u;        // a client to the host: | its slot; its copy is bound
constexpr uint32_t kClientDone = 0x02000000u;   // a client to the host: | its slot; its measure is said
constexpr uint32_t kKindMask = 0x7F000000u;
constexpr uint32_t kBodyMask = 0x00FFFFFFu;

constexpr float kAheadCm = 300.f;
constexpr float kWalkReachCm = 150.f;
constexpr int kWalkDeadlineS = 120;
constexpr float kJerkDeg = 0.05f;
constexpr uint64_t kCueEarlyMs = 200, kViewMs = 500, kBirthsMs = 2000, kCueLateMs = 11000, kEndMs = 15000;
constexpr size_t kMaxBorn = 4096, kMaxEntries = 64;
constexpr int kMaxDepth = 8;

coop::net::Session* g_session = nullptr;
bool g_started = false;
uint32_t g_markBase = 0, g_read = 0;

bool IsHost() { return g_session && g_session->role() == coop::net::Role::Host; }
const char* WhoName() { return IsHost() ? "host" : CurrentMode() == Mode::UserLeg ? "userleg" : "client"; }

void Say(const char* fmt, ...) {
    char buf[600];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    UE_LOGI("[CRATE-MEASURE] %s %s", WhoName(), buf);
}

bool NextWord(uint32_t& word) {
    const uint32_t n = DM::Count(kTag) - g_markBase;
    if (g_read >= n) return false;
    word = DM::TokenAt(kTag, g_markBase + g_read);
    ++g_read;
    return true;
}

uint32_t Slot() { return coop::players::Registry::Get().LocalPeerId(); }

// ---- what the crate's own graph runs ----

ue_wrap::CachedObjRef g_crate;   // the host's spawn, or the client's copy of it
sg::EntryReader g_entry;
int32_t g_depthEntry[kMaxDepth] = {};   // the entry of the call open at each nesting depth, for the POST's line
int32_t g_entries[kMaxEntries] = {};
size_t g_entryCount = 0;
bool g_off = false;             // the alarm-off entry was reached
uint64_t g_offAt = 0;
int g_lastAlarm = -1;
bool g_watching = false;
bool g_armed = false;       // userleg: the next call at the verb's entry on this crate is cancelled
bool g_cancelled = false;   // userleg: it was

bool ReadAlarm(void* crate, int& out) {
    static R::BoolOffset s_alarm(L"alarm");
    int32_t off = -1;
    uint8_t mask = 0;
    if (!crate || !s_alarm.Of(crate, off, mask)) return false;
    out = (*(static_cast<const uint8_t*>(crate) + off) & mask) ? 1 : 0;
    return true;
}

// The graph's call, before its body: the entry it starts from. The entry is read here: the parameter is not the call's value once the
// body has run.
sg::Verdict OnGraphPre(const sg::Call& c) {
    if (!c.object || c.object != g_crate.Raw()) return sg::Verdict::Run;
    const int32_t entry = g_entry.Of(c);
    if (c.depth >= 0 && c.depth < kMaxDepth) g_depthEntry[c.depth] = entry;
    if (g_entryCount < kMaxEntries) g_entries[g_entryCount++] = entry;
    if (entry == kAlarmOffEntry && !g_off) {
        g_off = true;
        g_offAt = D::Now();
    }
    int alarm = -1;
    ReadAlarm(c.object, alarm);
    Say("entry %d begins, alarm=%d (%s)", entry, alarm, c.fromOurCode ? "our call" : "the game's own");
    if (g_armed && entry == kVerbEntry) {
        g_armed = false;
        g_cancelled = true;
        Say("%d cancelled", entry);
        return sg::Verdict::Cancel;
    }
    return sg::Verdict::Run;
}

void OnGraphPost(const sg::Call& c) {
    if (!c.object || c.object != g_crate.Raw()) return;
    int alarm = -1;
    ReadAlarm(c.object, alarm);
    const int32_t entry = c.depth >= 0 && c.depth < kMaxDepth ? g_depthEntry[c.depth] : -1;
    Say("entry %d ends, alarm=%d%s", entry, alarm, alarm != g_lastAlarm ? " (changed)" : "");
    g_lastAlarm = alarm;
}

// Registered once, then asked each tick until the gate's name resolves.
bool WatchLive() {
    if (!g_watching) g_watching = sg::WatchName(kRowCrateGraph, kTagGraph, &OnGraphPre, &OnGraphPost);
    sg::ResolvePendingNames();
    return g_watching && sg::NameWatchLive(kRowCrateGraph, kTagGraph);
}

bool WatchDead() { return g_watching && sg::NameWatchSettled(kRowCrateGraph, kTagGraph) && !sg::NameWatchLive(kRowCrateGraph, kTagGraph); }

// ---- what was born ----

struct Born {
    void* obj;
    void* cls;
    int32_t index;
};
std::vector<Born> g_born;
bool g_window = false, g_listenerAdded = false;

// The engine's own report of a birth, kept while a window is open: a push into a reserved vector, no engine call.
void OnCreated(void*, void* obj, void* cls, int32_t index) {
    if (!g_window || !obj || g_born.size() >= kMaxBorn) return;
    g_born.push_back({obj, cls, index});
}

void OpenWindow() {
    if (!g_listenerAdded) {
        g_listenerAdded = true;
        if (!OI::AddListener(OI::Listener{nullptr, &OnCreated, nullptr}))
            UE_LOGE("crate_measure: the object index has no free listener slot -- births are not seen");
    }
    g_born.clear();
    g_born.reserve(kMaxBorn);
    g_window = true;
}

// Close the window and say each actor the engine announced in it; how many.
size_t CloseWindow() {
    g_window = false;
    void* const actor = R::FindClass(L"Actor");
    void* const crate = g_crate.Get();
    ue_wrap::FVector home{};
    const bool haveHome = crate && E::TryGetActorLocation(crate, home);
    std::unordered_map<void*, bool> isActor;
    size_t n = 0;
    for (const Born& b : g_born) {
        auto it = isActor.find(b.cls);
        if (it == isActor.end()) it = isActor.emplace(b.cls, actor && R::IsDescendantOfAny(b.cls, &actor, 1)).first;
        if (!it->second) continue;
        const bool live = R::IsLiveByIndex(b.obj, b.index);
        std::wstring name;
        if (live) name = R::ToString(R::NameOf(b.obj));
        if (name.compare(0, 9, L"Default__") == 0 || name.find(L"SKEL_") != std::wstring::npos ||
            name.find(L"REINST_") != std::wstring::npos)
            continue;
        ++n;
        ue_wrap::FVector at{};
        if (!live || !E::TryGetActorLocation(b.obj, at)) {
            Say("BORN class=%ls (gone before it was read)", R::ToString(R::NameOf(b.cls)).c_str());
            continue;
        }
        const float dx = at.X - home.X, dy = at.Y - home.Y, dz = at.Z - home.Z;
        Say("BORN class=%ls at=%.0f,%.0f,%.0f from_crate=%.0f cm", R::ToString(R::NameOf(b.cls)).c_str(), at.X, at.Y, at.Z,
            haveHome ? std::sqrt(dx * dx + dy * dy + dz * dz) : -1.f);
    }
    if (g_born.size() >= kMaxBorn) Say("the births list filled (%zu): later objects were not kept", kMaxBorn);
    g_born.clear();
    return n;
}

// ---- the cue and the view ----

bool CueActive(void* crate, int& out) {
    static R::InstanceOffset s_cue{L"arirCrateAlarm"};
    const int32_t off = crate ? s_cue.Of(crate) : -1;
    void* cue = nullptr;
    if (off >= 0) std::memcpy(&cue, static_cast<const uint8_t*>(crate) + off, sizeof(cue));
    if (!cue || !R::IsLive(cue)) return false;
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(cue), L"IsActive"));
    if (!f.valid() || !ue_wrap::Call(cue, f)) return false;
    out = f.Get<bool>(L"ReturnValue") ? 1 : 0;
    return true;
}

bool ReadView(ue_wrap::FRotator& out) {
    void* const me = coop::players::Registry::Get().Local();
    void* const ctrl = me ? E::GetController(me) : nullptr;
    if (!ctrl) return false;
    out = E::GetControlRotation(ctrl);
    return true;
}

bool Moved(const ue_wrap::FRotator& a, const ue_wrap::FRotator& b) {
    return std::fabs(std::remainder(a.Pitch - b.Pitch, 360.f)) > kJerkDeg || std::fabs(std::remainder(a.Yaw - b.Yaw, 360.f)) > kJerkDeg ||
           std::fabs(std::remainder(a.Roll - b.Roll, 360.f)) > kJerkDeg;
}

// ---- the run: the same measure after the host's call and after the client's press ----

float g_healthBefore = -1.f, g_healthAfter = -1.f;
bool g_cueEarly = false, g_viewDone = false, g_birthsDone = false, g_cueLate = false, g_jerk = false;
uint64_t g_t0 = 0;
ue_wrap::FRotator g_viewBefore{};
size_t g_bornCount = 0;

// Before the trigger: the view, the births window.
bool BeginRun(void* crate) {
    if (!ReadView(g_viewBefore)) return false;
    int alarm = -1;
    ReadAlarm(crate, alarm);
    g_lastAlarm = alarm;
    Say("before: alarm=%d, control rotation %.2f,%.2f,%.2f", alarm, g_viewBefore.Pitch, g_viewBefore.Yaw, g_viewBefore.Roll);
    if (!ue_wrap::vitals::Read(ue_wrap::vitals::Field::Health, &g_healthBefore)) g_healthBefore = -1.f;
    OpenWindow();
    return true;
}

// After the trigger returned.
void StartClock(void* crate, bool ran) {
    g_t0 = D::Now();
    int alarm = -1;
    ReadAlarm(crate, alarm);
    Say("the trigger ran=%d, alarm right after=%d", ran ? 1 : 0, alarm);
    g_lastAlarm = alarm;
}

void Cue(void* crate, const char* when) {
    int on = -1;
    CueActive(crate, on);
    Say("the alarm cue IsActive=%d %s", on, when);
}

// One tick of the run. True once it is over: the cues, the view and the births read, and the alarm off (or its bound passed).
bool RunTick() {
    void* const crate = g_crate.Get();
    const uint64_t t = D::Now() - g_t0;
    if (!g_cueEarly && t >= kCueEarlyMs) {
        g_cueEarly = true;
        Cue(crate, "after 0.2 s");
    }
    if (!g_viewDone && t >= kViewMs) {
        g_viewDone = true;
        ue_wrap::FRotator after{};
        const bool read = ReadView(after);
        g_jerk = read && Moved(g_viewBefore, after);
        Say("control rotation 0.5 s after: %.2f,%.2f,%.2f read=%d jerk=%d", after.Pitch, after.Yaw, after.Roll, read ? 1 : 0, g_jerk ? 1 : 0);
        if (!ue_wrap::vitals::Read(ue_wrap::vitals::Field::Health, &g_healthAfter)) g_healthAfter = -1.f;
        Say("the player's health %.1f before, %.1f after (-1 = not read)", g_healthBefore, g_healthAfter);
    }
    if (!g_birthsDone && t >= kBirthsMs) {
        g_birthsDone = true;
        g_bornCount = CloseWindow();
        Say("actors born in the first 2 s: %zu", g_bornCount);
    }
    // The presser's leg alone starts no alarm and no cue to wait on: it ends with the births window.
    if (CurrentMode() == Mode::UserLeg) return g_birthsDone;
    if (!g_cueLate && t >= kCueLateMs) {
        g_cueLate = true;
        Cue(crate, "after 11 s");
    }
    return g_cueLate && (g_off || t >= kEndMs);
}

// The run's end: the alarm field and the alarm-off entry's time.
void Summary(char (&out)[96]) {
    int alarm = -1;
    ReadAlarm(g_crate.Get(), alarm);
    if (g_off) std::snprintf(out, sizeof(out), "alarm=%d born=%zu jerk=%d off_at=%.1f", alarm, g_bornCount, g_jerk ? 1 : 0,
                             static_cast<double>(g_offAt - g_t0) / 1000.0);
    else std::snprintf(out, sizeof(out), "alarm=%d born=%zu jerk=%d off_at=never", alarm, g_bornCount, g_jerk ? 1 : 0);
}

std::string EntryList() {
    std::string s;
    for (size_t i = 0; i < g_entryCount; ++i) {
        if (i) s += ',';
        s += std::to_string(g_entries[i]);
    }
    return s;
}

void Invalid(const char* why) {
    RV::Say("crate-measure", RV::Outcome::Invalid, "%s", why);
    Say("INVALID %s", why);
}

// ---- the host ----

enum class St : uint8_t { WaitPeers, Spawn, WaitEid, WaitBound, Call, Run, WaitClient, Done };
St g_st = St::WaitPeers;
uint64_t g_at = 0;
bool g_boundSeen = false, g_clientDone = false;

void Go(St s) {
    g_st = s;
    g_at = D::Now();
}

void Stop(const char* why) {
    Invalid(why);
    g_st = St::Done;
}

bool Late(const char* why) {
    if (D::Now() - g_at <= D::kBoundMs) return false;
    Stop(why);
    return true;
}

bool CallGraph(void* crate, int32_t entry) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(crate), kUbergraph));
    return f.valid() && f.Set<int32_t>(L"EntryPoint", entry) && ue_wrap::Call(crate, f);
}

void HostWords() {
    uint32_t w = 0;
    while (NextWord(w)) {
        const uint32_t slot = w & kBodyMask;
        if ((w & kKindMask) == kBound && slot == D::kAskerSlot) g_boundSeen = true;
        if ((w & kKindMask) == kClientDone && slot == D::kAskerSlot) g_clientDone = true;
    }
}

void HostTick(coop::net::Session& s) {
    HostWords();
    switch (g_st) {
    case St::WaitPeers:
        if (!s.IsSlotWorldReady(D::kAskerSlot)) return;
        Go(St::Spawn);
        return;
    case St::Spawn:
        g_crate.Set(D::Spawn(kCratePath, kAheadCm, 0.f));
        if (!g_crate.Get()) return Stop("the crate could not be spawned");
        Go(St::WaitEid);
        return;
    case St::WaitEid: {
        if (WatchDead()) return Stop("the watch on the crate's ubergraph is dead");
        const uint32_t eid = D::EidOf(g_crate.Get());
        if (eid == 0 || !WatchLive()) {
            Late("the spawned crate never took an element id, or the graph watch never went live");
            return;
        }
        D::SendWord(s, kEid | eid);
        Say("the crate's eid %u is named, mode=%s", eid, CurrentMode() == Mode::Host ? "host" : CurrentMode() == Mode::Client ? "client" : "userleg");
        Go(St::WaitBound);
        return;
    }
    case St::WaitBound:
        if (!g_boundSeen) {
            Late("the client never bound the crate");
            return;
        }
        Say("the client's copy is bound");
        Go(CurrentMode() == Mode::Host ? St::Call : St::WaitClient);
        return;
    case St::Call: {
        void* const crate = g_crate.Get();
        if (!crate) return Stop("the crate is gone before the call");
        if (!BeginRun(crate)) return Stop("the host's control rotation does not read");
        const bool ran = CallGraph(crate, kAlarmEntry);
        StartClock(crate, ran);
        if (!ran) return Stop("the ubergraph could not be called");
        Go(St::Run);
        return;
    }
    case St::Run:
        if (!RunTick()) return;
        {
            char out[96];
            Summary(out);
            Say("MEASURED %s", out);
        }
        g_st = St::Done;
        return;
    case St::WaitClient:
        if (g_clientDone) {
            Say("the client said its measure");
            g_st = St::Done;
        } else {
            Late("the client never said its measure");
        }
        return;
    case St::Done:
        return;
    }
}

// ---- the client ----

enum class Cs : uint8_t { Bind, Walk, Run, Done };
Cs g_cs = Cs::Bind;
uint32_t g_eidWord = 0;
std::shared_ptr<coop::director::BackgroundWalk> g_walk;

void ClientStop(const char* why) {
    Invalid(why);
    g_cs = Cs::Done;
}

void ClientTick(coop::net::Session& s) {
    uint32_t w = 0;
    while (NextWord(w))
        if ((w & kKindMask) == kEid) g_eidWord = w & kBodyMask;
    // The second client is the rig's observer, when it is there: it measures nothing.
    if (Slot() != D::kAskerSlot || !g_eidWord || g_cs == Cs::Done) return;
    switch (g_cs) {
    case Cs::Bind: {
        void* const copy = coop::element::LivePropActor(static_cast<coop::element::ElementId>(g_eidWord));
        if (!copy || !WatchLive()) return;
        g_crate.Set(copy);
        D::SendWord(s, kBound | Slot());
        Say("the copy of eid %u is bound, mode=%s", g_eidWord, CurrentMode() == Mode::Host ? "host" : CurrentMode() == Mode::Client ? "client" : "userleg");
        if (CurrentMode() == Mode::Host) {
            g_cs = Cs::Done;
            return;
        }
        ue_wrap::FVector at{};
        if (!E::TryGetActorLocation(copy, at)) return ClientStop("the copy's place does not read");
        g_walk = coop::director::StartBackgroundWalk(at, kWalkReachCm, kWalkDeadlineS);
        if (!g_walk) return ClientStop("the walk to the copy did not start");
        g_cs = Cs::Walk;
        return;
    }
    case Cs::Walk: {
        const int ws = g_walk->state.load();   // 0 running, 1 arrived, 2 failed
        if (ws == 0) return;
        if (ws == 2) return ClientStop("the walk to the copy did not arrive");
        void* const copy = g_crate.Get();
        void* const me = coop::players::Registry::Get().Local();
        ue_wrap::FVector at{};
        if (!copy || !me || !E::TryGetActorLocation(copy, at) || !BeginRun(copy))
            return ClientStop("the copy, the player or the control rotation does not read");
        g_armed = CurrentMode() == Mode::UserLeg;
        bool ran = ue_wrap::prop_use::CallActionOptionIndex(copy, me, nullptr, at, kPressAction, nullptr);
        g_armed = false;
        if (CurrentMode() == Mode::UserLeg) {
            // The press returned, so its cancelled call is over and the frame it filled stays on the copy: the presser's leg is called
            // here, outside the gate's callback, on the same tick.
            if (ran && !g_cancelled) return ClientStop("the press never reached the verb's entry");
            ran = ran && CallGraph(copy, kUserLegEntry);
        }
        StartClock(copy, ran);
        if (!ran) return ClientStop("the press could not be made on the copy, or the presser's leg could not be called");
        g_cs = Cs::Run;
        return;
    }
    case Cs::Run: {
        if (!RunTick()) return;
        char out[96];
        Summary(out);
        Say("at the end: %s", out);
        const std::string entries = EntryList();
        if (CurrentMode() == Mode::UserLeg) {
            int alarm = -1;
            ReadAlarm(g_crate.Get(), alarm);
            Say("MEASURED entries=%s alarm=%d jerk=%d born=%zu", entries.c_str(), alarm, g_jerk ? 1 : 0, g_bornCount);
        } else {
            Say("MEASURED entries=%s jerk=%d born=%zu", entries.c_str(), g_jerk ? 1 : 0, g_bornCount);
        }
        D::SendWord(s, kClientDone | Slot());
        g_cs = Cs::Done;
        return;
    }
    case Cs::Done:
        return;
    }
}

}  // namespace

void Tick(coop::net::Session* session) {
    if (!session || CurrentMode() == Mode::Off) return;
    // The words ride the chest drill's marker tag, as the hit measure's do: one reader at a time.
    static const bool sharesTag = coop::config::ResolveEnum(::coop::config_registry::rows::prop_act_verb_drill) != "off" ||
                                  coop::config::ResolveEnum(::coop::config_registry::rows::pd_measure) != "off";
    if (sharesTag) {
        static bool said = false;
        if (!said) {
            said = true;
            UE_LOGE("[CRATE-MEASURE] refused: prop_act_verb_drill or pd_measure is on, and all read the marker tag kPropActVerb");
        }
        return;
    }
    g_session = session;
    if (!g_started) {
        g_started = true;
        DM::Enable();
        g_markBase = DM::Count(kTag);
        g_read = 0;
    }
    if (IsHost()) HostTick(*session);
    else ClientTick(*session);
}

void OnDisconnect() {
    if (CurrentMode() == Mode::Off) return;
    g_started = false;
    g_read = 0;
    g_window = false;
    g_born.clear();
    g_crate.Reset();
    g_entryCount = 0;
    g_off = false;
    g_lastAlarm = -1;
    g_armed = g_cancelled = false;
    g_cueEarly = g_viewDone = g_birthsDone = g_cueLate = g_jerk = false;
    g_bornCount = 0;
    g_st = St::WaitPeers;
    g_boundSeen = g_clientDone = false;
    g_cs = Cs::Bind;
    g_eidWord = 0;
    if (g_walk) coop::director::CancelBackgroundWalk(*g_walk);
    g_walk.reset();
}

}  // namespace coop::dev::crate_measure

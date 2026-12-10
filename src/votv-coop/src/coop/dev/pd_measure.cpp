// coop/dev/pd_measure.cpp -- see coop/dev/pd_measure.h.
//
// The host runs each hit as a step: a window opens (the word to the client, then the call), the host logs what was born and the
// prop's state when the window closes, and the client logs what it saw between the same two words. A window is the host's five
// seconds; the client's is the span of its own words, so a birth belongs to the window whose open word had arrived when the
// engine announced it. Every wait but the client's bind ends on an event.

#include "coop/dev/pd_measure.h"

#include "prop_act_verb_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_act_families.h"
#include "coop/props/prop_act_state.h"

#include "ue_wrap/actors/prop_fire.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/ufunction_hook.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

namespace coop::dev::pd_measure {
namespace {

namespace R   = ue_wrap::reflection;
namespace E   = ue_wrap::engine;
namespace DM  = coop::dev::drill_marker;
namespace D   = coop::dev::prop_act_verb_drill::detail;
namespace PF  = coop::prop_act_families;
namespace PAS = coop::prop_act_state;
namespace OI  = ue_wrap::object_index;
namespace UH  = ue_wrap::ufunction_hook;
namespace RV  = coop::rig_verdict;

// The post of every spawn's finish, armed for a window: the spawn's source is the object whose script births the actor.
UE_FACT_FN(kRowFinish, "pd_measure", L"GameplayStatics", L"FinishSpawningActor", Declared);

enum class Target : uint8_t { Off, Nest, Bottle, Skull, Bench };

Target CurrentTarget() {
    static const Target t = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::pd_measure);
        return v == "nest" ? Target::Nest : v == "bottle" ? Target::Bottle : v == "skull" ? Target::Skull
             : v == "bench" ? Target::Bench : Target::Off;
    }();
    return t;
}

const char* TagOf(Target t) {
    switch (t) {
    case Target::Nest:   return "nest";
    case Target::Bottle: return "bottle";
    case Target::Skull:  return "skull";
    default:             return "bench";
    }
}

const wchar_t* PathOf(Target t) {
    switch (t) {
    case Target::Nest:   return L"/Game/objects/prop_waspnest.prop_waspnest_C";
    case Target::Bottle: return L"/Game/objects/prop_bombBottle.prop_bombBottle_C";
    case Target::Skull:  return L"/Game/objects/prop_wendSkull.prop_wendSkull_C";
    default:             return L"/Game/objects/prop_workbench.prop_workbench_C";
    }
}

// The words ride the chest drill's marker tag: the two drills never run together.
constexpr DM::Tag kTag = DM::Tag::kPropActVerb;
constexpr uint32_t kEid = 0x40000000u;       // host to clients: | the target's element id
constexpr uint32_t kOpen = 0x20000000u;      // host to clients: | the window's number
constexpr uint32_t kClose = 0x10000000u;     // host to clients: | the window's number
constexpr uint32_t kEnd = 0x08000000u;       // host to clients: no window follows
constexpr uint32_t kBound = 0x04000000u;     // a client to the host: | its slot; its copy is bound
constexpr uint32_t kClientDone = 0x02000000u;   // a client to the host: | its slot; its totals are said
constexpr uint32_t kKindMask = 0x7F000000u;
constexpr uint32_t kBodyMask = 0x00FFFFFFu;
constexpr uint64_t kWindowMs = 5000;
constexpr float kLethal = 1000000.f;   // as coop/props/container_break's lethal call
constexpr float kAheadCm = 300.f;
constexpr int kHookTries = 10;
constexpr size_t kMaxRecs = 256;
constexpr int kMaxWindows = 8;

coop::net::Session* g_session = nullptr;
bool g_started = false;
uint32_t g_markBase = 0, g_read = 0;

bool IsHost() { return g_session && g_session->role() == coop::net::Role::Host; }

void Say(const char* fmt, ...) {
    char buf[600];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    UE_LOGI("[PD-MEASURE] %s", buf);
}

bool NextWord(uint32_t& word, uint32_t& index) {
    const uint32_t n = DM::Count(kTag) - g_markBase;
    if (g_read >= n) return false;
    word = DM::TokenAt(kTag, g_markBase + g_read);
    index = g_read++;
    return true;
}

// ---- what was born and what changed: one record each, for the host's window or the client's whole run ----

enum class Kind : uint8_t { Birth, Destroy, State };

struct Rec {
    Kind kind = Kind::Birth;
    uint32_t stamp = 0;          // CLIENT: the words arrived when the engine announced it
    void* obj = nullptr;
    int32_t index = -1;
    bool hook = false, listed = false, located = false, skip = false;
    std::wstring cls, source;
    ue_wrap::FVector at{};
    uint32_t eid = 0;
    bool mirror = false;
    uint8_t flags = 0;
    const char* via = "";
};
std::vector<Rec> g_recs;
bool g_window = false;           // HOST: a window is open
bool g_listening = false;        // CLIENT: the copy is named, births are kept
bool g_listenerAdded = false;
ue_wrap::CachedObjRef g_target;  // HOST: the prop
void* g_hookFn = nullptr;
bool g_hookLive = false, g_hookSettled = false;
int g_hookTries = 0;

uint32_t Stamp() { return DM::Count(kTag) - g_markBase; }

bool WantedName(const std::wstring& n) {
    static const wchar_t* const kNames[] = {L"waspSwarm_C", L"fire_C", L"wendigoDreamer_C", L"wendussy_C"};
    for (const wchar_t* k : kNames)
        if (n == k) return true;
    return n.compare(0, 5, L"prop_") == 0;
}

// A pointer lookup per birth after the first of each class.
bool Wanted(void* cls) {
    static std::unordered_map<void*, bool> cache;
    if (!cls) return false;
    auto it = cache.find(cls);
    if (it == cache.end()) it = cache.emplace(cls, WantedName(R::ToString(R::NameOf(cls)))).first;
    return it->second;
}

Rec* RecFor(void* obj, int32_t index) {
    for (Rec& r : g_recs)
        if (r.kind == Kind::Birth && r.obj == obj && r.index == index) return &r;
    if (g_recs.size() >= kMaxRecs) return nullptr;
    g_recs.emplace_back();
    g_recs.back().obj = obj;
    g_recs.back().index = index;
    return &g_recs.back();
}

// The engine's own report of a birth: the host keeps it inside a window, a client from the copy's naming on.
void OnCreated(void*, void* obj, void* cls, int32_t index) {
    if (!obj || (IsHost() ? !g_window : !g_listening) || !Wanted(cls)) return;
    Rec* r = RecFor(obj, index);
    if (!r) return;
    r->listed = true;
    r->stamp = Stamp();
    r->cls = R::ToString(R::NameOf(cls));
}

void OnFinishPost(void*, void* source, void* result) {
    if (!g_window || !result) return;
    void* const cls = R::ClassOf(result);
    const bool fromTarget = source && source == g_target.Raw();
    if (!fromTarget && !Wanted(cls)) return;
    Rec* r = RecFor(result, R::InternalIndexOf(result));
    if (!r) return;
    r->hook = true;
    r->cls = R::ToString(R::NameOf(cls));
    r->source = !source ? L"-" : fromTarget ? L"<target>" : R::ClassNameOf(source);
}

void EnsureListener() {
    if (g_listenerAdded) return;
    g_listenerAdded = true;
    if (!OI::AddListener(OI::Listener{nullptr, &OnCreated, nullptr}))
        UE_LOGE("pd_measure: the object index has no free listener slot -- births are not seen");
}

void EnsureHook() {
    if (g_hookSettled) return;
    const ue_wrap::facts::Resolved fn = ue_wrap::facts::Resolve(kRowFinish);
    if (fn && UH::InstallPostHook(fn, &OnFinishPost, /*armed=*/false)) {
        g_hookFn = fn.Fn();
        g_hookLive = g_hookSettled = true;
    } else if (++g_hookTries >= kHookTries) {
        g_hookSettled = true;
        UE_LOGE("pd_measure: the FinishSpawningActor post-hook did not install -- the host's births carry no source");
    }
}

void ArmHook(bool on) {
    if (g_hookLive) UH::SetArmed(g_hookFn, &OnFinishPost, on);
}

// Where a birth stands now, once; a default object is no birth.
void Locate(Rec& r) {
    if (r.kind != Kind::Birth || r.located || r.skip || !R::IsLiveByIndex(r.obj, r.index)) return;
    const std::wstring name = R::ToString(R::NameOf(r.obj));
    if (name.compare(0, 9, L"Default__") == 0 || name.find(L"SKEL_") != std::wstring::npos ||
        name.find(L"REINST_") != std::wstring::npos) {
        r.skip = true;
        return;
    }
    if (!E::TryGetActorLocation(r.obj, r.at)) return;
    r.located = true;
    const coop::element::ElementId eid = coop::element::Registry::Get().EidForActor(r.obj);
    if (eid != coop::element::kInvalidId) {
        r.eid = static_cast<uint32_t>(eid);
        const coop::element::Element* const el = coop::element::Registry::Get().Get(eid);
        r.mirror = el && el->IsMirror();
    }
}

const char* ViaOf(const Rec& r) { return r.hook && r.listed ? "finish+index" : r.hook ? "finish" : "index"; }

// ---- the host ----

enum class Op : uint8_t { ImpactHalf, ImpactLethal, FireHalf, Ignite, FireLethal };

const char* NameOfOp(Op op) {
    switch (op) {
    case Op::ImpactHalf:   return "impactDamage(non-lethal)";
    case Op::ImpactLethal: return "impactDamage(lethal)";
    case Op::FireHalf:     return "fireDamage(non-lethal)";
    case Op::Ignite:       return "ignite(60)";
    default:               return "fireDamage(lethal)";
    }
}

size_t PlanOf(Target t, Op (&out)[3]) {
    switch (t) {
    case Target::Nest:   out[0] = Op::ImpactHalf; out[1] = Op::ImpactLethal; return 2;
    case Target::Skull:  out[0] = Op::FireHalf; out[1] = Op::Ignite; out[2] = Op::FireLethal; return 3;
    default:             out[0] = Op::ImpactLethal; return 1;   // the bottle and the bench: one lethal impact
    }
}

enum class St : uint8_t { WaitPeers, Spawn, WaitEid, WaitBound, Step, Window, WaitClient, Done };
St g_st = St::WaitPeers;
uint64_t g_at = 0;
bool g_boundSeen = false, g_clientDone = false;
size_t g_step = 0, g_births = 0;
bool g_wendigoSeen = false;
float g_healthFirst = 0.f, g_healthLast = 0.f;
bool g_haveHealth = false, g_lastHealthValid = false;
uint32_t g_changesBase = 0, g_bornBase = 0;
Op g_op = Op::ImpactLethal;
bool g_ran = false, g_liveAtCall = false;

void Go(St s) {
    g_st = s;
    g_at = D::Now();
}

void* ImpactComp(void* prop) {
    static R::InstanceOffset kImpact{L"physicsImpact"};
    const int32_t off = prop ? kImpact.Of(prop) : -1;
    void* comp = nullptr;
    if (off >= 0) std::memcpy(&comp, static_cast<const uint8_t*>(prop) + off, sizeof(comp));
    return comp && R::IsLive(comp) ? comp : nullptr;
}

bool ReadResistance(void* comp, float& out) {
    void* const cls = R::ClassOf(comp);
    const int32_t data = R::FindPropertyOffset(cls, L"damageData");
    void* const st = R::PropertyInnerStruct(cls, L"damageData");
    const int32_t res = st ? R::FindPropertyOffsetByPrefix(st, L"damageResistance_") : -1;
    if (data < 0 || res < 0) return false;
    std::memcpy(&out, static_cast<const uint8_t*>(comp) + data + res, sizeof(out));
    return true;
}

// The call container_break's Break makes on the component: the damage alone, the rest as the frame's zeros.
bool CallDamage(void* comp, bool fire, float damage) {
    void* const fn = comp ? R::FindDispatchFunction(R::ClassOf(comp), fire ? L"fireDamage" : L"impactDamage", nullptr) : nullptr;
    ue_wrap::ParamFrame f(fn);
    if (!fn || !f.valid()) return false;
    f.Set<float>(L"damage", damage);
    return ue_wrap::Call(comp, f);
}

// A non-lethal impact is one whose damage over the resistance is above 1 (the component's own gate) and below the health.
bool HalfImpact(void* prop, void* comp, float& damage) {
    float health = 0.f, res = 0.f;
    if (!ue_wrap::prop::ReadImpactHealth(prop, health) || !ReadResistance(comp, res) || res <= 0.f) return false;
    float taken = health * 0.5f;
    if (taken <= 1.f) taken = 1.01f;
    if (taken >= health) return false;
    damage = taken * res;
    return true;
}

bool RunOp(Op op) {
    void* const prop = g_target.Get();
    void* const comp = ImpactComp(prop);
    float damage = kLethal;
    switch (op) {
    case Op::ImpactHalf:
        if (!comp || !HalfImpact(prop, comp, damage)) return false;
        return CallDamage(comp, false, damage);
    case Op::ImpactLethal:
        return CallDamage(comp, false, kLethal);
    case Op::FireHalf: {
        float health = 0.f;
        if (!comp || !ue_wrap::prop::ReadImpactHealth(prop, health) || health <= 0.f) return false;
        return CallDamage(comp, true, health * 0.5f);
    }
    case Op::Ignite:
        return prop && ue_wrap::prop::CallIgnite(prop, 60.f);
    default:
        return CallDamage(comp, true, kLethal);
    }
}

// The prop's own state byte, as its family reads it; false for a prop of none.
bool ActiveOf(void* prop, uint8_t& flags) {
    int32_t value = 0;
    return prop && D::ReadState(prop, flags, value);
}

void FormatActive(void* prop, char (&out)[16]) {
    uint8_t f = 0;
    if (ActiveOf(prop, f)) std::snprintf(out, sizeof(out), "%u", static_cast<unsigned>(f));
    else std::snprintf(out, sizeof(out), "n/a");
}

void OpenWindow(uint32_t number) {
    g_recs.clear();
    g_window = true;
    ArmHook(true);
    g_changesBase = PAS::Read().changes;
    g_bornBase = PAS::Read().born;
    D::SendWord(*g_session, kOpen | number);
}

void CloseWindow(uint32_t number, Op op) {
    ArmHook(false);
    g_window = false;
    void* const prop = g_target.Get();
    float health = 0.f;
    const bool haveHealth = prop && ue_wrap::prop::ReadImpactHealth(prop, health);
    if (haveHealth) {
        g_healthLast = health;
        g_lastHealthValid = true;
    }
    char active[16];
    FormatActive(prop, active);
    const PAS::Counts c = PAS::Read();
    size_t births = 0;
    for (Rec& r : g_recs) {
        Locate(r);
        if (r.skip) continue;
        ++births;
        if (r.cls == L"wendigoDreamer_C" || r.cls == L"wendussy_C") g_wendigoSeen = true;
        Say("%s BORN step=%u class=%ls source=%ls via=%s at=%.0f,%.0f,%.0f eid=%u%s", TagOf(CurrentTarget()), number, r.cls.c_str(),
            r.source.empty() ? L"-" : r.source.c_str(), ViaOf(r), r.at.X, r.at.Y, r.at.Z, r.eid, r.located ? "" : " (gone before it was read)");
    }
    g_births += births;
    char hb[24];
    if (haveHealth) std::snprintf(hb, sizeof(hb), "%.1f", static_cast<double>(health));
    else std::snprintf(hb, sizeof(hb), "gone");
    Say("%s STEP %u %s ran=%d live_at_call=%d live=%d health=%s active=%s births=%zu states_told=%u states_born=%u", TagOf(CurrentTarget()),
        number, NameOfOp(op), g_ran ? 1 : 0, g_liveAtCall ? 1 : 0, prop ? 1 : 0, hb, active, births, c.changes - g_changesBase,
        c.born - g_bornBase);
    D::SendWord(*g_session, kClose | number);
}

// Whether the next step is owed a window: the wendigo is skipped when fire reached it, the lethal fire when the skull is gone.
bool StepOwed(Op op) {
    if (op == Op::Ignite && g_wendigoSeen) {
        Say("%s STEP %s SKIPPED: fire alone reached the skull (a wendigo was born)", TagOf(CurrentTarget()), NameOfOp(op));
        return false;
    }
    if ((op == Op::Ignite || op == Op::FireLethal) && !g_target.Get()) {
        Say("%s STEP %s SKIPPED: the skull is already gone", TagOf(CurrentTarget()), NameOfOp(op));
        return false;
    }
    return true;
}

void Invalid(const char* why) {
    RV::Say("pd-measure", RV::Outcome::Invalid, "%s", why);
    Say("%s INVALID %s", TagOf(CurrentTarget()), why);
    g_st = St::Done;
}

bool Late(const char* why) {
    if (D::Now() - g_at <= D::kBoundMs) return false;
    Invalid(why);
    return true;
}

void HostWords() {
    uint32_t w = 0, idx = 0;
    while (NextWord(w, idx)) {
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
        g_target.Set(D::Spawn(PathOf(CurrentTarget()), kAheadCm, 0.f));
        if (!g_target.Get()) return Invalid("the target could not be spawned");
        EnsureListener();
        Go(St::WaitEid);
        return;
    case St::WaitEid: {
        EnsureHook();
        const uint32_t eid = D::EidOf(g_target.Get());
        if (eid == 0) {
            Late("the spawned prop never took an element id");
            return;
        }
        if (!g_hookSettled) return;
        float h = 0.f;
        g_haveHealth = ue_wrap::prop::ReadImpactHealth(g_target.Get(), h);
        g_healthFirst = g_healthLast = h;
        g_lastHealthValid = g_haveHealth;
        D::SendWord(s, kEid | eid);
        Say("%s the target's eid %u is named; its health reads %.1f", TagOf(CurrentTarget()), eid, static_cast<double>(h));
        Go(St::WaitBound);
        return;
    }
    case St::WaitBound:
        if (g_boundSeen) {
            Say("%s the client's copy is bound", TagOf(CurrentTarget()));
            g_step = 0;
            Go(St::Step);
        } else {
            Late("the client never bound the target");
        }
        return;
    case St::Step: {
        Op plan[3];
        const size_t n = PlanOf(CurrentTarget(), plan);
        while (g_step < n && !StepOwed(plan[g_step])) ++g_step;
        if (g_step >= n) {
            D::SendWord(s, kEnd);
            Go(St::WaitClient);
            return;
        }
        g_op = plan[g_step];
        OpenWindow(static_cast<uint32_t>(g_step));
        g_liveAtCall = g_target.Get() != nullptr;
        g_ran = RunOp(g_op);
        Say("%s STEP %zu %s called ran=%d", TagOf(CurrentTarget()), g_step, NameOfOp(g_op), g_ran ? 1 : 0);
        Go(St::Window);
        return;
    }
    case St::Window:
        for (Rec& r : g_recs) Locate(r);
        if (D::Now() - g_at < kWindowMs) return;
        CloseWindow(static_cast<uint32_t>(g_step), g_op);
        ++g_step;
        Go(St::Step);
        return;
    case St::WaitClient:
        if (g_clientDone) {
            char hb[40];
            if (g_haveHealth && !g_target.Get()) std::snprintf(hb, sizeof(hb), "%.1f->gone", static_cast<double>(g_healthFirst));
            else std::snprintf(hb, sizeof(hb), "%.1f->%.1f", static_cast<double>(g_healthFirst),
                               static_cast<double>(g_lastHealthValid ? g_healthLast : g_healthFirst));
            Say("%s MEASURED births=%zu destroyed=%d health=%s", TagOf(CurrentTarget()), g_births, g_target.Get() ? 0 : 1, hb);
            g_st = St::Done;
        } else {
            Late("the client never said its totals");
        }
        return;
    case St::Done:
        return;
    }
}

// ---- the client ----

uint32_t g_eidWord = 0;
ue_wrap::CachedObjRef g_copy;
bool g_boundSent = false, g_lastLive = false, g_haveFlags = false, g_ended = false;
uint8_t g_lastFlags = 0;
uint32_t g_openAt[kMaxWindows] = {}, g_closeAt[kMaxWindows] = {};   // the arrived-word counts that bound each window
bool g_opened[kMaxWindows] = {}, g_closed[kMaxWindows] = {};

uint32_t Slot() { return coop::players::Registry::Get().LocalPeerId(); }

void OnWrite(void* prop, uint8_t kind, const uint8_t* bytes, uint8_t len, bool join) {
    if (!g_listening || !prop || prop != g_copy.Raw() || g_recs.size() >= kMaxRecs) return;
    g_recs.emplace_back();
    Rec& r = g_recs.back();
    r.kind = Kind::State;
    r.stamp = Stamp();
    r.flags = len >= 1 ? bytes[0] : 0;
    r.via = join ? "write(join)" : "write";
    (void)kind;
}

const char* NameOfKind(Kind k) { return k == Kind::Birth ? "birth" : k == Kind::Destroy ? "target destroyed" : "state"; }

void ReportWindow(uint32_t number, uint32_t lo, uint32_t hi) {
    uint32_t births = 0, destroys = 0, states = 0;
    for (Rec& r : g_recs) {
        if (r.stamp < lo || r.stamp > hi) continue;
        Locate(r);
        if (r.skip) continue;
        if (r.kind == Kind::Birth) {
            ++births;
            Say("c%u %s SAW birth step=%u class=%ls eid=%u mirror=%d via=%s at=%.0f,%.0f,%.0f%s", Slot(), TagOf(CurrentTarget()), number,
                r.cls.c_str(), r.eid, r.mirror ? 1 : 0, r.via, r.at.X, r.at.Y, r.at.Z, r.located ? "" : " (gone before it was read)");
        } else if (r.kind == Kind::Destroy) {
            ++destroys;
            Say("c%u %s SAW the target's copy destroyed step=%u", Slot(), TagOf(CurrentTarget()), number);
        } else {
            ++states;
            Say("c%u %s SAW state step=%u flags=%u via=%s", Slot(), TagOf(CurrentTarget()), number, static_cast<unsigned>(r.flags), r.via);
        }
    }
    char active[16];
    FormatActive(g_copy.Get(), active);
    Say("c%u %s SAW window=%u births=%u destroys=%u states=%u copy=%s active=%s", Slot(), TagOf(CurrentTarget()), number, births,
        destroys, states, g_copy.Get() ? "live" : "gone", active);
}

void ReportTotal() {
    uint32_t births = 0, outside = 0, destroys = 0, states = 0;
    for (Rec& r : g_recs) {
        Locate(r);
        if (r.skip) continue;
        if (r.kind == Kind::Destroy) ++destroys;
        else if (r.kind == Kind::State) ++states;
        else ++births;
        bool inside = false;
        for (int k = 0; k < kMaxWindows; ++k)
            inside = inside || (g_closed[k] && r.stamp >= g_openAt[k] && r.stamp <= g_closeAt[k]);
        if (!inside && r.kind == Kind::Birth) ++outside;
    }
    Say("c%u %s SAW TOTAL births=%u (%u outside every window) destroys=%u states=%u copy=%s", Slot(), TagOf(CurrentTarget()), births,
        outside, destroys, states, g_copy.Get() ? "live" : "gone");
}

void ClientWords(coop::net::Session& s) {
    uint32_t w = 0, idx = 0;
    while (NextWord(w, idx)) {
        const uint32_t body = w & kBodyMask;
        switch (w & kKindMask) {
        case kEid:
            g_eidWord = body;
            g_listening = true;
            EnsureListener();
            PAS::dev::SetOnWrite(&OnWrite);
            break;
        case kOpen:
            if (body < kMaxWindows) {
                g_openAt[body] = idx + 1;   // a birth announced with this many words arrived is after the open word
                g_opened[body] = true;
            }
            break;
        case kClose:
            if (body < kMaxWindows && g_opened[body]) {
                g_closeAt[body] = idx;
                g_closed[body] = true;
                ReportWindow(body, g_openAt[body], idx);
            }
            break;
        case kEnd:
            ReportTotal();
            D::SendWord(s, kClientDone | Slot());
            g_ended = true;
            g_listening = false;   // the run is over: later births are no one's measure
            break;
        default:
            break;
        }
    }
}

void ClientPoll(coop::net::Session& s) {
    if (!g_eidWord || g_ended) return;
    void* const copy = coop::element::LivePropActor(static_cast<coop::element::ElementId>(g_eidWord));
    if (!g_boundSent) {
        uint8_t f = 0;
        const bool needsState = copy && PF::StateFamilyOf(copy) != nullptr;
        if (!copy || (needsState && !ActiveOf(copy, f))) return;
        g_copy.Set(copy);
        g_lastLive = true;
        g_haveFlags = ActiveOf(copy, g_lastFlags);
        g_boundSent = true;
        D::SendWord(s, kBound | Slot());
        Say("c%u %s the copy of eid %u is bound", Slot(), TagOf(CurrentTarget()), g_eidWord);
        return;
    }
    if (g_lastLive && !copy && g_recs.size() < kMaxRecs) {
        g_recs.emplace_back();
        g_recs.back().kind = Kind::Destroy;
        g_recs.back().stamp = Stamp();
    }
    g_lastLive = copy != nullptr;
    uint8_t f = 0;
    if (copy && ActiveOf(copy, f) && (!g_haveFlags || f != g_lastFlags) && g_recs.size() < kMaxRecs) {
        g_haveFlags = true;
        g_lastFlags = f;
        g_recs.emplace_back();
        Rec& r = g_recs.back();
        r.kind = Kind::State;
        r.stamp = Stamp();
        r.flags = f;
        r.via = "poll";
    }
    for (Rec& r : g_recs) Locate(r);
}

void ClientTick(coop::net::Session& s) {
    ClientWords(s);
    ClientPoll(s);
}

}  // namespace

void Tick(coop::net::Session* session) {
    if (!session || CurrentTarget() == Target::Off) return;
    // The measure's words ride the verb drill's marker tag: the two never run together.
    static const bool sharesTag =
        coop::config::ResolveEnum(::coop::config_registry::rows::prop_act_verb_drill) != "off";
    if (sharesTag) {
        static bool said = false;
        if (!said) {
            said = true;
            UE_LOGE("[PD-MEASURE] refused: prop_act_verb_drill is on, and both read the marker tag kPropActVerb");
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
    if (CurrentTarget() == Target::Off) return;
    g_started = false;
    g_read = 0;
    g_recs.clear();
    g_window = false;
    g_listening = false;
    ArmHook(false);
    g_target.Reset();
    g_copy.Reset();
    g_st = St::WaitPeers;
    g_boundSeen = g_clientDone = false;
    g_step = g_births = 0;
    g_wendigoSeen = false;
    g_eidWord = 0;
    g_boundSent = g_lastLive = g_haveFlags = g_ended = false;
    for (int k = 0; k < kMaxWindows; ++k) g_opened[k] = g_closed[k] = false;
}

}  // namespace coop::dev::pd_measure

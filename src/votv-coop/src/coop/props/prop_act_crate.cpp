// coop/props/prop_act_crate.cpp -- the arir crate (family 22) of prop_act's registry: its alarm is the host's.
//
// 0.9.0n prop_arirContainer_v2_C: its whole verb is one ubergraph. `actionOptionIndex` fills the graph's frame and enters it at 2269,
// which pushes the presser's leg (entry 2216) and reaches 2070: `if (!alarm)` the alarm leg 1955 runs inline. 1955 sets `alarm`, births an
// arirSlapper_C (or the treehouse's tank shooter), and after Delay(0.1) the cue goes on (entry 1863); after Delay(10) entry 15 clears
// `alarm`, turns the cue off and plays the stop sound. The presser's leg (sparks, the camera's jerk, dropGrabObject, the punch, through the
// resumes 1066 and 1561) is the presser's own. Run alone (measured on the rig): the host's call of 1955 is the alarm and nothing of the
// user; a client that cancels its 2269 and calls 2216 gets the presser's leg and nothing of the alarm.
// So a client's press is split: its 2269 is cancelled at the gate and the host is asked to run 1955 (Apply::HostRun), and the stub's
// POST then runs 2216 on the copy, the presser's leg being the client's. The alarm is the host's state (kind 11, one byte): the host's POST
// on the graph tells it, and a copy takes it through the cue the game's own entries drive, never the alarm body.
// The press's sparks (sparksH_cue) are the presser's leg's, so only the presser heard them: the host sparks its own copy when it runs a
// client's alarm, and a copy taking the host's alarm live sparks unless this player pressed that crate in the last five seconds.
// Prior art for the shape: Ghezra/Multivoid's alarm lane (#313), which re-implemented the alarm by hand.

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/element.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/props/prop_act_families.h"
#include "coop/props/prop_act_request.h"
#include "coop/props/prop_act_run.h"
#include "coop/props/prop_act_state.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <vector>

namespace coop::prop_act_crate {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace EL = coop::element;
namespace sg = ue_wrap::script_gate;
namespace RQ = coop::prop_act_request;
namespace RU = coop::prop_act_run;
namespace PF = coop::prop_act_families;
namespace CC = ue_wrap::component_calls;
using coop::prop_act_host::Tally;

UE_FACT_FN(kRowGraph, "prop_act_crate", L"prop_arirContainer_v2_C", L"ExecuteUbergraph_prop_arirContainer_v2", Declared);
UE_FACT_FN(kRowAction, "prop_act_crate", L"prop_arirContainer_v2_C", L"actionOptionIndex", Declared);
constexpr int kTagGraph = 0x50435201, kTagAction = 0x50435202;   // "PCR" 1 and 2

constexpr const wchar_t* kClasses[] = {L"prop_arirContainer_v2_C", nullptr};
constexpr const wchar_t* kUbergraph = L"ExecuteUbergraph_prop_arirContainer_v2";
constexpr uint8_t kCrateKind = 11;
constexpr int32_t kVerbEntry = 2269;      // the stub's entry: its inline path tests `alarm` and runs the alarm leg
constexpr int32_t kAlarmEntry = 1955;     // the alarm leg: `alarm` set, the slapper or the tank shooter, Delay(0.1)
constexpr int32_t kUserLegEntry = 2216;   // the presser's leg: sparks, then the jerk and the punch through the resumes
constexpr int32_t kClearEntry = 15;       // the resume of Delay(10): `alarm` off, the cue off, the stop sound
constexpr int kMaxDepth = 16;
// The reach beyond the crate's bounds: twice the player's armLength (200 uu, the length of the use trace the game casts from the camera,
// mainPlayer's `arm`), the camera's height and the pose's lag being the other half, as the ATV's asks and the rune's are judged.
constexpr float kReachUU = 400.0f;
constexpr const char* kDead = "a client's press of an arir crate runs its own alarm, slapper and cue on its copy, and the host's alarm is never asked";
constexpr const char* kActionDead = "a client's press of an arir crate runs no user leg: its sparks, jerk and punch are lost";

R::BoolOffset s_alarm(L"alarm");
R::InstanceOffset s_cue(L"arirCrateAlarm"), s_stop(L"arirCrateAlarm_s"), s_sparks(L"sparksH_cue");

sg::EntryReader g_graphEntry;
int32_t g_depthEntry[kMaxDepth] = {};   // the entry of the graph call open at each nesting depth, which its POST reads
ue_wrap::CachedObjRef g_marked;         // the copy whose press was split: its stub's POST runs the presser's leg

bool FlagOf(void* o, bool& on) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!o || !s_alarm.Of(o, off, mask)) return false;
    on = (*(static_cast<const uint8_t*>(o) + off) & mask) != 0;
    return true;
}

void WriteAlarm(void* o, bool on) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!o || !s_alarm.Of(o, off, mask)) return;
    uint8_t& b = *(static_cast<uint8_t*>(o) + off);
    b = on ? static_cast<uint8_t>(b | mask) : static_cast<uint8_t>(b & ~mask);
}

// The audio component an object property of the crate names, or null while it is none or not live.
void* ComponentOf(void* o, R::InstanceOffset& f) {
    const int32_t off = o ? f.Of(o) : -1;
    void* const v = off >= 0 ? *reinterpret_cast<void**>(static_cast<char*>(o) + off) : nullptr;
    return v && R::IsLive(v) ? v : nullptr;
}

// The crates this player pressed lately: the press's own leg sparked the copy, so the host's alarm, a round trip later, does not.
constexpr uint64_t kOwnSparkMs = 5000;
struct Pressed {
    ue_wrap::CachedObjRef crate;
    uint64_t atMs = 0;
};
std::vector<Pressed> g_pressed;

void NotePressed(void* crate) {
    const uint64_t now = N::NowMs();
    std::erase_if(g_pressed, [now](const Pressed& p) { return now - p.atMs >= kOwnSparkMs; });
    Pressed p;
    p.crate.Set(crate);
    p.atMs = now;
    g_pressed.push_back(std::move(p));
}

bool PressedLately(void* crate) {
    const uint64_t now = N::NowMs();
    return std::any_of(g_pressed.begin(), g_pressed.end(),
                       [&](const Pressed& p) { return p.crate.Get() == crate && now - p.atMs < kOwnSparkMs; });
}

// The press's sparks on `crate`, unless they play already (the presser's own leg on its copy) or `off` (a drill's red) holds.
bool Spark(void* crate, bool off) {
    void* const sparks = off ? nullptr : ComponentOf(crate, s_sparks);
    bool active = false;
    return sparks && CC::IsActive(sparks, active) && !active && CC::Activate(sparks);
}

bool HostSparksOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::prop_act_crate_host_sparks_off);
    return s;
}

bool CopySparksOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::prop_act_crate_copy_sparks_off);
    return s;
}

// ---- the state ----

bool Read(void* prop, uint8_t* buf, uint8_t& len) {
    bool on = false;
    if (!FlagOf(prop, on)) return false;
    buf[0] = on ? 1 : 0;
    len = 1;
    return true;
}

// CLIENT: the host's alarm onto this copy, on a transition of the copy's own `alarm` only: a refusal's repeat of the state arrives as a
// live write too. 0 -> 1 turns the cue on (entry 1863's own call); 1 -> 0 turns it off and plays the stop sound (entry 15's own calls),
// a joiner's snapshot without the sound. The flag is written once the calls landed, so a write that did not land is retried whole.
// A live 0 -> 1 also sparks the copy, as the press does on the presser's.
bool Write(void* prop, const uint8_t* buf, uint8_t len, bool join) {
    bool cur = false;
    if (len != 1 || !FlagOf(prop, cur)) return false;
    const bool want = buf[0] != 0;
    if (want == cur) return true;
    void* const cue = ComponentOf(prop, s_cue);
    void* const stop = want || join ? nullptr : ComponentOf(prop, s_stop);
    if (!cue || (!want && !join && !stop)) return false;
    bool ok = want ? CC::Activate(cue) : CC::CallParamlessNamed(cue, L"Deactivate");
    if (stop) ok = CC::Activate(stop) && ok;
    if (!ok) return false;
    if (want && !join && !PressedLately(prop) && Spark(prop, CopySparksOff())) {
        static uint32_t s_sparked = 0;
        if (++s_sparked <= 3) UE_LOGI("prop_act_crate: the host's alarm sparked this copy (#%u)", s_sparked);
    }
    WriteAlarm(prop, want);
    return true;
}

bool Valid(const uint8_t* buf, uint8_t len) { return len == 1 && buf[0] <= 1; }

// ---- the watches ----

// The graph call's PRE, either role: the entry is kept for its POST by nesting depth. On a client, a press of a copy the host owns
// (entry 2269) is split: the call is cancelled and marked, and the host is asked for the alarm only while the copy's own `alarm` is
// clear (the BP's own test at 2070) and no ask of this crate is pending (a second press asks nothing and shows nothing; its user leg
// still runs). A mark a stub never took up goes at the next press, so a user leg never runs twice. The reds skip what they name: the
// one lets the call run, the other asks nothing.
sg::Verdict PreGraph(const sg::Call& c) {
    const int32_t entry = g_graphEntry.Of(c);
    if (c.depth >= 0 && c.depth < kMaxDepth) g_depthEntry[c.depth] = entry;
    if (entry == kVerbEntry) g_marked.Reset();
    if (entry != kVerbEntry || !c.object) return sg::Verdict::Run;
    N::Session* const s = RQ::internal::LinkedSession();
    if (!s || s->role() != N::Role::Client) return sg::Verdict::Run;
    EL::ElementId eid = EL::kInvalidId;
    if (!PF::SharedTarget(c.object, EL::ElementType::Prop, eid)) return sg::Verdict::Run;   // a copy the host does not own is the game's
    if (RU::ClientWritersOn()) return sg::Verdict::Run;
    g_marked.Set(c.object);
    bool alarm = false;
    const auto family = static_cast<uint8_t>(N::PropActFamily::Crate);
    if (!RU::PreOff() && !(FlagOf(c.object, alarm) && alarm) && !RQ::NewestWanted(family, static_cast<uint32_t>(eid))) {
        RQ::Pending p;
        p.eid = eid;
        p.row = RQ::kFamily;
        p.target.Set(c.object);
        RQ::Ask(p, N::PropActFamily::Crate);
    }
    return sg::Verdict::Cancel;
}

// HOST: the graph's entries that move `alarm` (the host's own press, the run for a client, the clear) tell the state when it moved.
void PostGraph(const sg::Call& c) {
    N::Session* const s = RQ::internal::LinkedSession();
    if (!s || s->role() != N::Role::Host || !c.object || c.depth < 0 || c.depth >= kMaxDepth) return;
    const int32_t entry = g_depthEntry[c.depth];
    if (entry == kVerbEntry || entry == kAlarmEntry || entry == kClearEntry) coop::prop_act_state::Changed(c.object);
}

// CLIENT: the stub returned with its graph call cancelled: the presser's leg runs on the copy, from the frame the stub filled, once the
// press has returned (the shape measured with the alarm leg and the presser's leg each run alone).
void PostAction(const sg::Call& c) {
    if (!c.object || g_marked.Raw() != c.object) return;
    void* const crate = g_marked.Get();
    g_marked.Reset();
    if (crate && ue_wrap::CallGraphEntry(crate, kUbergraph, kUserLegEntry)) NotePressed(crate);
}

// ---- the host's half ----

// The alarm carries nothing: its verb is all zero. An ask whose alarm is up already (a race: the asker's copy was behind) is no refusal.
std::optional<Tally> Judge(N::Session&, uint8_t, const N::PropActRequestPayload& req, void* crate) {
    for (const char b : req.verb)
        if (b != 0) return Tally::FitFamilyArg;
    bool alarm = false;
    if (!FlagOf(crate, alarm)) return Tally::FitFamilyUnread;
    return std::nullopt;
}

// The alarm leg on the host's copy, as the crate's own graph reaches it; it reads no player, so the asker's body is not needed. An
// alarm that is up already is the game's own silent no-op at entry 2070: the asker's copy is answered with the host's state, to it
// alone and with no hint (the switch's ask for the state the host already has).
bool ApplyHostRun(N::Session&, uint8_t slot, const N::PropActRequestPayload&, void* crate) {
    bool alarm = false;
    if (!FlagOf(crate, alarm)) return false;
    if (alarm) {
        coop::prop_act_state::SendStateTo(slot, crate);
        return true;
    }
    if (!ue_wrap::CallGraphEntry(crate, kUbergraph, kAlarmEntry) || !FlagOf(crate, alarm) || !alarm) return false;
    // The press's sparks, which the presser's leg plays on the asker's copy alone: the host's player hears them too.
    const bool sparked = Spark(crate, HostSparksOff());
    UE_LOGI("prop_act: slot %u's alarm of an arir crate ran on the host (sparked=%d)", static_cast<unsigned>(slot), sparked ? 1 : 0);
    coop::prop_act_state::Changed(crate);
    return true;
}

// The session ended: a mark of a press whose stub never returned goes, and the pressed crates.
void OnDisconnect() {
    g_marked.Reset();
    g_pressed.clear();
}

// ---- the registry's entry ----

const PF::WatchDef kWatches[] = {{kRowGraph, kTagGraph, &PreGraph, "crate alarm", kDead, &PostGraph},
                                 {kRowAction, kTagAction, nullptr, "crate user leg", kActionDead, &PostAction}};

const PF::Family kFamily = {
    .id = static_cast<uint8_t>(N::PropActFamily::Crate),
    .name = "arir crate",
    .target = EL::ElementType::Prop,
    .apply = PF::Apply::HostRun,
    .watches = kWatches,
    .watchCount = 2,
    .judge = &Judge,
    .onDisconnect = &OnDisconnect,
    .applyHostRun = &ApplyHostRun,
    .reachUU = kReachUU,
    .stateKind = kCrateKind,
    .stateClasses = kClasses,
    .read = &Read,
    .write = &Write,
    .valid = &Valid,
};
const PF::Registrar kRegister(kFamily);

}  // namespace
}  // namespace coop::prop_act_crate

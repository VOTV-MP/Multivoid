// harness/autotest/autotest_switch.cpp -- TEST-ONLY: a light's and the hot plate's switch are the host's
// (coop/props/prop_act_switch, a family of prop_act). A verdict is decided by an event; a bound passing with none is INVALID. Armed by
// switch_drill on both peers (VOTVCOOP_CAN_DIR); the host drops a desk lamp, a floor lamp, a wall light, a spotlight head,
// a hot plate, a beacon, a spotlight tripod and an arir lamp by the game's own spawn, in a row in front of itself.
//   press   The client walks to each prop with the director and presses its switch by the prop's own verb, the one the use
//         key ends in (the plate's switch, then its heat level; the tripod head's "use" by name). The family cancels the
//         press on the client's copy and asks the host: the copy must not change and the press must be asked once (FAIL
//         where it changed, INVALID, naming the class, where the verb neither asks nor changes anything). The client's
//         fence is the host's reply; the host then judges: its own copy holds the asked state (FAIL where it does not:
//         the host refused), told exactly one change for the press, and the client's copy reads the host's state.
//         `rig: VERDICT switch PASS|FAIL|INVALID`. Red: prop_switch_host_refuse.
//   refuse, remote, remote_other, record, join   autotest_switch_join.cpp; oillamp   autotest_switch_oillamp.cpp.
//   lamps   oillamp, remote and remote_other in one game, one verdict: `rig: VERDICT switch-lamps`.

#include "harness/autotest.h"
#include "disc_drills.h"      // co-located private headers (src tree, not include/)
#include "gt_wait.h"
#include "autotest_switch_detail.h"
#include "harness/autotest/meet.h"
#include "harness/autotest/peer_signal.h"
#include "harness/session_runtime.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_fails.h"
#include "coop/dev/drill_marker.h"
#include "coop/dev/drill_props.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_act_host.h"
#include "coop/props/prop_act_state.h"
#include "coop/props/prop_act_switch.h"
#include "ue_wrap/actors/item_spawn.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"

#include <windows.h>

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace harness::autotest::switch_drill {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace PS = harness::autotest::peer_signal;
namespace RV = coop::rig_verdict;
namespace SW = coop::prop_act_switch;
namespace AH = coop::prop_act_host;
namespace AS = coop::prop_act_state;
using disc_drill::OnGameThread;

// ---- the cast ----

HostCount ReadHost(uint32_t eid) {
    HostCount h;
    h.granted = AH::AnsweredFor(1, coop::net::PropActReason::Granted);
    h.refused = AH::AnsweredTotal(1) - h.granted;
    const AS::Counts s = AS::Read();
    h.changes = s.changes;
    h.told = eid ? AS::dev::ToldOf(eid, SW::kStateKind) : 0;
    h.resent = s.resent;
    const SW::Counts c = SW::Read();
    h.clicks = c.clicks;
    h.ran = c.ran;
    h.unlanded = c.unlanded;
    return h;
}

bool ForgeAsk(uint32_t eid, bool on, uint16_t id, uint8_t level) {
    coop::net::PropActRequestPayload p{};
    p.id = id;
    p.family = static_cast<uint8_t>(coop::net::PropActFamily::Switch);
    p.eid = eid;
    p.verb[0] = on ? 1 : 0;
    p.verb[1] = static_cast<char>(level);
    return harness::session_runtime::Session().SendReliableToSlot(0, coop::net::ReliableKind::PropActRequest, &p, sizeof(p));
}

void* PropOf(uint32_t eid) { return EL::LiveActorOfType(static_cast<EL::ElementId>(eid), EL::ElementType::Prop); }

void* SwitchedOf(uint32_t eid, size_t cast) {
    void* const actor = PropOf(eid);
    if (!actor || !kCast[cast].tripod) return actor;
    const int32_t off = R::FindPropertyOffset(R::ClassOf(actor), L"lighhead");
    void* const head = off >= 0 ? *reinterpret_cast<void**>(static_cast<char*>(actor) + off) : nullptr;
    return head && R::IsLive(head) ? head : nullptr;
}

Sw ReadSw(void* obj, size_t cast) {
    Sw s;
    int32_t off = -1;
    uint8_t mask = 0;
    if (!obj || !R::FindBoolProperty(R::ClassOf(obj), kCast[cast].field, off, mask) || off < 0) return s;
    s.on = (*(static_cast<uint8_t*>(obj) + off) & mask) != 0;
    if (kCast[cast].level) {
        const int32_t lo = R::FindPropertyOffset(R::ClassOf(obj), L"power");
        if (lo < 0) return s;
        s.level = *reinterpret_cast<const int32_t*>(static_cast<const char*>(obj) + lo);
    }
    s.ok = true;
    return s;
}

// The prop's own verb, the function the use key ends in. The player is none: none of these bodies reads it. The tripod
// head's menu verb is its `actionName` with the text "use".
bool PressAction(void* obj, const Press& press) {
    if (press.use) {
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(obj), L"actionName"));
        if (!f.valid()) return false;
        static const wchar_t kUse[] = L"use";
        struct { const wchar_t* data; int32_t n; int32_t m; } fs{kUse, 4, 4};
        f.SetRaw(L"Name", &fs, sizeof(fs));
        return ue_wrap::Call(obj, f);
    }
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(obj), L"actionOptionIndex"));
    if (!f.valid()) return false;
    f.Set<uint8_t>(L"action", press.action);
    return ue_wrap::Call(obj, f);
}

bool ForceSw(void* obj, size_t cast, bool on) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!obj || !R::FindBoolProperty(R::ClassOf(obj), kCast[cast].field, off, mask) || off < 0) return false;
    uint8_t& b = *(static_cast<uint8_t*>(obj) + off);
    b = on ? static_cast<uint8_t>(b | mask) : static_cast<uint8_t>(b & ~mask);
    void* const upd = R::FindDispatchFunctionCached(R::ClassOf(obj), L"upd");
    return upd && R::CallFunction(obj, upd, nullptr);
}

std::string SwText(const Sw& s) { return std::to_string(s.on ? 1 : 0) + " " + std::to_string(s.level); }

bool ParseSw(const std::string& t, Sw& out) {
    int on = 0, level = 0;
    if (sscanf_s(t.c_str(), "%d %d", &on, &level) != 2) return false;
    out.ok = true;
    out.on = on != 0;
    out.level = level;
    return true;
}

std::vector<std::string> Words(const std::string& text) {
    std::vector<std::string> out;
    for (size_t from = 0; from < text.size();) {
        const size_t sp = text.find(' ', from);
        out.push_back(text.substr(from, sp == std::string::npos ? std::string::npos : sp - from));
        from = sp == std::string::npos ? text.size() : sp + 1;
    }
    return out;
}

std::string Sig(const char* base, size_t k) { return std::string(base) + std::to_string(k); }

std::string EidsText(const uint32_t (&eids)[kCastCount]) {
    std::string t;
    for (const uint32_t e : eids) t += (t.empty() ? "" : " ") + std::to_string(e);
    return t;
}

// ---- the peers ----

namespace {

// The lamps series: its arm running, that arm's end, and in a red the arms that failed (the host's list).
bool g_series = false, g_legPassed = false, g_seriesSaid = false;
const char* g_leg = "";
coop::dev::DrillFails g_fails;
float g_side = 0.f;  // the series arm's props stand this far to the side

bool LampsRed() {
    using coop::config::ResolveFlag;
    return ResolveFlag(coop::config_registry::rows::prop_switch_oil_lamp_off) ||
           ResolveFlag(coop::config_registry::rows::prop_act_remote_reach_off) ||
           ResolveFlag(coop::config_registry::rows::prop_act_remote_resend_off) ||
           ResolveFlag(coop::config_registry::rows::prop_act_remote_key_off);
}

void SaySeries(RV::Outcome o, const char* why) {
    g_seriesSaid = true;
    if (g_fails.Any()) g_fails.Say(kTagLamps);
    else RV::Say(kTagLamps, o, "%s", why);
}

}  // namespace

void Decide(const char* tag, RV::Outcome o, const char* fmt, ...) {
    char text[352] = {};
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(text, sizeof(text), fmt, args);
    va_end(args);
    PS::Mark("end", std::string(1, o == RV::Outcome::Pass ? 'P' : o == RV::Outcome::Fail ? 'F' : 'I') + " " + text);
    if (!g_series) {
        RV::Say(tag, o, "%s", text);
    } else if (o == RV::Outcome::Pass) {
        g_legPassed = true;  // the series says its PASS once every arm has passed
    } else if (o == RV::Outcome::Fail && LampsRed()) {
        if (!IsClientRole()) g_fails.Add(kTagLamps, g_leg, text);
    } else {
        SaySeries(o, text);
    }
}

// The other peer's signal `name`, unless the run ended first (the other peer said its verdict, which is also this peer's
// end). False then, and on a bound, which says INVALID for both peers.
bool Await(const char* tag, const char* name, int seconds, std::string& text) {
    bool have = false, ended = false;
    std::string end;
    PS::WaitFor(name, seconds, [&] {
        have = PS::Peek(name, text);
        ended = !have && PS::Peek("end", end);
        return have || ended;
    });
    if (!have && !ended) PS::Mark("end", std::string("I no '") + name + "' from the other peer (" + tag + ")");
    // The client's failed arm in a red is the host's to record: the client's end word carries it.
    if (ended && g_series && !IsClientRole() && !end.empty() && end[0] == 'F' && LampsRed())
        g_fails.Add(kTagLamps, g_leg, end);
    return have;
}

// The client's puppet stands on the host, so a press is judged from a body it has.
bool ClientPuppetUp() {
    return WaitGT("the client's puppet on the host", 120, [] {
        coop::RemotePlayer* rp = coop::players::Registry::Get().Puppet(1);
        ue_wrap::FVector eye{};
        return rp && rp->valid() && rp->TryGetEyePosition(eye);
    });
}

// HOST: a prop of the cast's class `i`, dropped on the floor `ahead` cm in front of the host and `side` cm to its right,
// and its element id once the lane has enrolled it.
bool DropAt(size_t i, float ahead, float side, uint32_t& eid) { return DropClass(kCast[i].cls, ahead, side, eid); }

bool DropClass(const wchar_t* className, float ahead, float side, uint32_t& eid) {
    void* actor = nullptr;
    bool spawned = false;
    OnGameThread([&] {
        void* const me = coop::players::Registry::Get().Local();
        void* const cls = ue_wrap::item_spawn::LoadedClass(className);
        ue_wrap::FVector at{};
        if (!me || !cls || !E::TryGetActorLocation(me, at)) return;
        const ue_wrap::FVector fwd = E::GetActorForwardVector(me);
        const float right = side + g_side;
        const auto d = coop::dev::drill_props::DropOnFloor(me, cls, nullptr, at.X + fwd.X * ahead - fwd.Y * right,
                                                           at.Y + fwd.Y * ahead + fwd.X * right, at.Z, 400.f, 50.f, 20.f,
                                                           &actor);
        spawned = d == coop::dev::drill_props::Drop::Spawned && actor;
    });
    if (!spawned) return false;
    // Enrolled: the drain that mints the element id has run (the host's lane has announced it).
    return WaitGT("the dropped prop enrolled", 30, [&] {
        const EL::ElementId e = actor && R::IsLive(actor) ? EL::Registry::Get().EidForActor(actor) : EL::kInvalidId;
        if (e != EL::kInvalidId) eid = static_cast<uint32_t>(e);
        return e != EL::kInvalidId;
    });
}

bool DropAll(uint32_t (&eids)[kCastCount]) {
    for (size_t i = 0; i < kCastCount; ++i) {
        const float side = (static_cast<float>(i) - 3.f) * kApartCm;
        if (!DropAt(i, kAheadCm, side, eids[i])) {
            Decide(kTag, RV::Outcome::Invalid, "the %s could not be dropped on the floor", kCast[i].name);
            return false;
        }
    }
    return true;
}

bool CopiesUp(const uint32_t (&eids)[kCastCount]) {
    return WaitGT("the copies of the cast", 60, [&] {
        for (size_t i = 0; i < kCastCount; ++i)
            if (!SwitchedOf(eids[i], i)) return false;
        return true;
    });
}

// ---- press ----

void RunHost() {
    if (!disc_drill::HostWorldUp()) return;
    if (!PS::Await("client_ready", 480)) return;
    if (!WaitGT("the client's slot world-ready", 120, [] { return harness::session_runtime::Session().IsSlotWorldReady(1); })) return;
    if (!PS::Await("client_near", kStepSec)) return;
    if (!ClientPuppetUp()) return;
    uint32_t eids[kCastCount] = {};
    if (!DropAll(eids)) return;
    UE_LOGI("switch-drill: HOST dropped the cast, eids %s", EidsText(eids).c_str());
    PS::Mark("placed", EidsText(eids));
    std::string text;
    if (!Await(kTag, "copies", kStepSec, text)) return;

    for (size_t k = 0; k < kPressCount; ++k) {
        const Press& pr = kPresses[k];
        const Cast& c = kCast[pr.prop];
        if (!Await(kTag, Sig("ready", k).c_str(), kWalkSec, text)) return;
        // Before the go, so the client's press cannot land first: the host's copy as it stands and the lane's count.
        Sw was;
        HostCount h0;
        OnGameThread([&] {
            was = ReadSw(SwitchedOf(eids[pr.prop], pr.prop), pr.prop);
            h0 = ReadHost(eids[pr.prop]);
        });
        PS::Mark(Sig("go", k).c_str());
        std::string said;
        if (!Await(kTag, Sig("pressed", k).c_str(), kStepSec, said)) return;
        // The client's fence is the host's reply, so the host's copy and its counts are settled here.
        Sw host;
        HostCount h1;
        OnGameThread([&] {
            host = ReadSw(SwitchedOf(eids[pr.prop], pr.prop), pr.prop);
            h1 = ReadHost(eids[pr.prop]);
        });
        Sw client;
        if (!host.ok || !ParseSw(said, client)) {
            Decide(kTag, RV::Outcome::Invalid, "the %s's switch could not be read on the host or from the client's word '%s'",
                   c.name, said.c_str());
            return;
        }
        // A press toggles the switch, and the plate's level press steps its level modulo 5.
        Sw want = was;
        if (c.level && pr.action == kStepAction) want.level = (was.level + 1) % 5;
        else want.on = !was.on;
        if (!was.ok || !(host == want)) {
            Decide(kTag, RV::Outcome::Fail,
                   "the client's press of %s did not switch the host's copy: it read on=%d level=%d, then on=%d level=%d, wanted on=%d "
                   "level=%d (asks granted=%u refused=%u unlanded=%u)",
                   pr.what, was.on ? 1 : 0, was.level, host.on ? 1 : 0, host.level, want.on ? 1 : 0, want.level,
                   h1.granted - h0.granted, h1.refused - h0.refused, h1.unlanded - h0.unlanded);
            return;
        }
        // This lamp's own count: `changes` is every prop's, and a lamp's birth is told in the same window.
        if (h1.told - h0.told != 1) {
            Decide(kTag, RV::Outcome::Fail, "the host told %u states of its %s for the client's one press of %s", h1.told - h0.told,
                   c.name, pr.what);
            return;
        }
        if (!(client == host)) {
            Decide(kTag, RV::Outcome::Fail,
                   "after the client's press of %s the host's copy reads on=%d level=%d and the client's copy reads on=%d level=%d",
                   pr.what, host.on ? 1 : 0, host.level, client.on ? 1 : 0, client.level);
            return;
        }
        // The click: a lamp whose own action plays `lightswitch` clicks once on the host, which took the press, and once on
        // the client, which took the host's state; the client's count is its own word (the third number of its answer).
        int clientClicks = -1;
        {
            int on = 0, level = 0;
            if (sscanf_s(said.c_str(), "%d %d %d", &on, &level, &clientClicks) != 3) clientClicks = -1;
        }
        const uint32_t wantClicks = c.click ? 1u : 0u;
        const uint32_t hostClicks = h1.clicks - h0.clicks;
        if (clientClicks < 0 || hostClicks != wantClicks || static_cast<uint32_t>(clientClicks) != wantClicks) {
            Decide(kTag, RV::Outcome::Fail,
                   "the client's press of %s was heard as %u click(s) on the host and %d on the client, wanted %u on each",
                   pr.what, hostClicks, clientClicks, wantClicks);
            return;
        }
        UE_LOGI("switch-drill: HOST press %zu (%s) held: on=%d level=%d, one change told, %u click(s) on each peer", k, pr.what,
                host.on ? 1 : 0, host.level, wantClicks);
        PS::Mark(Sig("ok", k).c_str());
    }
    HostCount total;
    OnGameThread([&] { total = ReadHost(); });
    Decide(kTag, RV::Outcome::Pass,
           "the client's %zu presses were each cancelled on its copy and asked, switched the host's copy once, and the client's copy "
           "read the host's state (%u asks granted)",
           kPressCount, total.granted);
    UE_LOGI("switch-drill: DONE on host");
}

void RunClient() {
    if (!disc_drill::HostPuppetUp() || !disc_drill::ClientJoined()) return;
    PS::Mark("client_ready");
    if (!meet::WalkToHost(kTag, 300.f)) return;
    PS::Mark("client_near");
    std::string text;
    if (!Await(kTag, "placed", kStepSec, text)) return;
    uint32_t eids[kCastCount] = {};
    const std::vector<std::string> words = Words(text);
    bool parsed = words.size() == kCastCount;
    for (size_t i = 0; parsed && i < kCastCount; ++i) eids[i] = static_cast<uint32_t>(std::strtoul(words[i].c_str(), nullptr, 10));
    if (!parsed) {
        Decide(kTag, RV::Outcome::Invalid, "the host's placed text '%s' does not parse", text.c_str());
        return;
    }
    if (!CopiesUp(eids)) {
        PS::Mark("end", "I the copies of the cast did not come");
        return;
    }
    PS::Mark("copies");

    size_t walked = kCastCount;   // the prop this client has walked to last
    for (size_t k = 0; k < kPressCount; ++k) {
        const Press& pr = kPresses[k];
        const Cast& c = kCast[pr.prop];
        if (walked != pr.prop) {
            ue_wrap::FVector at{};
            bool read = false;
            OnGameThread([&] {
                void* const p = PropOf(eids[pr.prop]);
                read = p && E::TryGetActorLocation(p, at);
            });
            if (!read) {
                Decide(kTag, RV::Outcome::Invalid, "the %s's copy could not be placed for the walk", c.name);
                return;
            }
            if (!meet::WalkToPoint(kTag, at, kReachCm, c.name)) {
                PS::Mark("end", std::string("I the walk to the ") + c.name + " did not arrive");
                return;
            }
            walked = pr.prop;
        }
        PS::Mark(Sig("ready", k).c_str());
        if (!Await(kTag, Sig("go", k).c_str(), kStepSec, text)) return;

        // The press, as the use key ends it, on the client's copy: the family cancels it and asks the host, so the copy
        // stays as it was until the host's state comes back.
        Sw before, after;
        SW::Counts c0, c1;
        bool ran = false;
        OnGameThread([&] {
            void* const prop = PropOf(eids[pr.prop]);
            void* const sw = SwitchedOf(eids[pr.prop], pr.prop);
            before = ReadSw(sw, pr.prop);
            c0 = SW::Read();
            ran = prop && sw && PressAction(c.tripod ? sw : prop, pr);
            after = ReadSw(sw, pr.prop);
            c1 = SW::Read();
        });
        const uint32_t asked = c1.asked - c0.asked;
        if (!ran || !before.ok || !after.ok) {
            Decide(kTag, RV::Outcome::Invalid, "the %s's verb could not be run on its copy (%s, ran=%d)", c.name, pr.what, ran ? 1 : 0);
            return;
        }
        if (!(before == after)) {
            Decide(kTag, RV::Outcome::Fail,
                   "the press of %s ran on the client's copy (on=%d level=%d -> on=%d level=%d, asked=%u): it is refused here and asked",
                   pr.what, before.on ? 1 : 0, before.level, after.on ? 1 : 0, after.level, asked);
            return;
        }
        if (asked != 1) {
            // Nothing changed and nothing was asked: the verb does not reach the switch, or the lane's gate missed it. The
            // run cannot tell which, so it is not a verdict on the lane.
            Decide(kTag, RV::Outcome::Invalid,
                   "the %s's own verb (%s) asked the host %u times and changed nothing: it does not reach this switch, or the family's "
                   "press watch missed it",
                   c.name, pr.what, asked);
            return;
        }
        // The fence: the host's reply to the ask, which follows the state it told on the one ordered stream, whether it
        // switched or refused.
        if (!WaitGT("the host's reply for the pressed prop", kStepSec,
                    [&] { return SW::Read().replies > c0.replies && SW::Read().lastReplyEid == eids[pr.prop]; })) {
            PS::Mark("end", std::string("I the host answered nothing for ") + pr.what);
            return;
        }
        Sw now;
        uint32_t clicks = 0;
        OnGameThread([&] {
            now = ReadSw(SwitchedOf(eids[pr.prop], pr.prop), pr.prop);
            clicks = SW::Read().clicks - c0.clicks;   // the click is played as the state is taken, before the fence
        });
        PS::Mark(Sig("pressed", k).c_str(), SwText(now) + " " + std::to_string(clicks));
        if (!Await(kTag, Sig("ok", k).c_str(), kStepSec, text)) return;
    }
    UE_LOGI("switch-drill: DONE on client");
}

// Both peers: the three lamp arms one after another, their signals apart and their props beside each other. A green ends
// at its first failure; a red goes on and the host names every arm that failed.
void RunLamps() {
    struct LampArm {
        const char* name;
        Remote remote;
        bool oil;
    };
    constexpr LampArm kArms[] = {{"oillamp", Remote::No, true}, {"remote", Remote::Linked, false},
                                 {"remote_other", Remote::Other, false}};
    g_series = true;
    const bool client = IsClientRole();
    int i = 0;
    for (const LampArm& a : kArms) {
        g_leg = a.name;
        g_legPassed = false;
        g_side = -2.f * kApartCm * static_cast<float>(i++);
        PS::Leg(a.name);
        const size_t failed = g_fails.steps.size();
        if (client) {
            if (a.oil) RunOilLampClient();
            else RunRefuseClient(a.remote);
        } else {
            if (a.oil) RunOilLampHost();
            else RunRefuseHost(a.remote);
            if (!g_seriesSaid && !g_legPassed && g_fails.steps.size() == failed)
                SaySeries(RV::Outcome::Invalid, "an arm ended with no verdict of its own");
        }
        if (g_seriesSaid) return;
    }
    if (!client) SaySeries(RV::Outcome::Pass, "the oil lamp, the linked remote and the unlinked remote arms passed");
}

}  // namespace harness::autotest::switch_drill

namespace harness::autotest {

DWORD WINAPI SwitchDrillThread(LPVOID /*arg*/) {
    namespace D = switch_drill;
    const std::string arm = coop::config::ResolveEnum(coop::config_registry::rows::switch_drill);
    const bool join = arm == "join", refuse = arm == "refuse", record = arm == "record", smoke = arm == "smoke",
               toggle = arm == "toggle", level = arm == "level", bind = arm == "bindquiet", oil = arm == "oillamp";
    const D::Remote remote = arm == "remote" ? D::Remote::Linked : arm == "remote_other" ? D::Remote::Other : D::Remote::No;
    const bool lamps = arm == "lamps";
    if (smoke || lamps || remote != D::Remote::No) coop::dev::drill_marker::Enable();
    const char* const tag = join ? D::kTagJoin : refuse ? D::kTagRefuse : record ? D::kTagRecord : smoke ? D::kTagSmoke
                          : toggle ? D::kTagToggle : level ? D::kTagLevel : bind ? D::kTagBind : oil ? D::kTagOilLamp
                          : remote == D::Remote::Linked ? D::kTagRemote : remote == D::Remote::Other ? D::kTagRemoteOther
                          : lamps ? D::kTagLamps : D::kTag;
    if (!peer_signal::Begin(tag)) return 0;
    if (lamps) return D::RunLamps(), 0;
    if (!IsClientRole()) {
        if (smoke) D::RunSmokeHost();
        else if (join) D::RunJoinHost();
        else if (refuse || remote != D::Remote::No) D::RunRefuseHost(remote);
        else if (record) D::RunRecordHost();
        else if (toggle) D::RunToggleHost();
        else if (level) D::RunLevelHost();
        else if (bind) D::RunBindHost();
        else if (oil) D::RunOilLampHost();
        else D::RunHost();
    } else if (smoke) {
        D::RunSmokeClient();
    } else if (join) {
        if (coop::config::ReadEnv("VOTVCOOP_SWITCH_DRILL_REJOIN") == "1") D::RunRejoin();
        else D::RunJoinClient();
    } else if (refuse || remote != D::Remote::No) {
        D::RunRefuseClient(remote);
    } else if (record) {
        D::RunRecordClient();
    } else if (toggle) {
        D::RunToggleClient();
    } else if (level) {
        D::RunLevelClient();
    } else if (bind) {
        D::RunBindClient();
    } else if (oil) {
        D::RunOilLampClient();
    } else {
        D::RunClient();
    }
    return 0;
}

}  // namespace harness::autotest

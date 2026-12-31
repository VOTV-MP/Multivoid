// coop/dev/wire_drill.cpp -- see coop/dev/wire_drill.h.

#include "coop/dev/wire_drill.h"

#include "drill_creature_stage.h"  // the players stood ready (src-local)
#include "drill_turns.h"           // the turns and the verdict (src-local)

#include "harness/autotest.h"  // IsClientRole
#include "harness/session_runtime.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/config/list_knob.h"
#include "coop/dev/drill_hand.h"
#include "coop/dev/drill_marker.h"
#include "coop/element/bind_wait.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_drive_host.h"
#include "coop/props/save_key.h"
#include "coop/props/wire_sync.h"
#include "coop/save/save_transfer.h"  // WorldTakenFor

#include "ue_wrap/actors/item_spawn.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/hit_result.h"
#include "ue_wrap/world/world_instances.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace coop::dev::wire_drill {
namespace {

namespace BW = coop::element::bind_wait;
namespace CF = coop::config;
namespace DM = coop::dev::drill_marker;
namespace DS = coop::dev::drill_stage;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace N  = coop::net;
namespace PL = coop::players;
namespace PS = harness::autotest::peer_signal;
namespace R  = ue_wrap::reflection;
namespace TU = coop::dev::drill_turns;
namespace WS = coop::wire_sync;
using ue_wrap::FVector;

constexpr const wchar_t* kBattery = L"prop_wirebattery_C";
constexpr const wchar_t* kBulb = L"prop_wireComponent_bulb_C";
constexpr uint8_t kCutAction = 4;
constexpr uint32_t kNoSuchEid = 0xFFFFFFFEu;
constexpr uint16_t kBornKind = static_cast<uint16_t>(N::ReliableKind::WireBorn);

void* PropOf(uint32_t eid) {
    return eid ? EL::LiveActorOfType(static_cast<EL::ElementId>(eid), EL::ElementType::Prop) : nullptr;
}

void* PartOf(void* wire, R::InstanceOffset& prop) {
    const int32_t off = wire ? prop.Of(wire) : -1;
    void* part = nullptr;
    if (off >= 0) std::memcpy(&part, static_cast<const uint8_t*>(wire) + off, sizeof(part));
    return part;
}

R::InstanceOffset g_actorA(L"actor_a"), g_actorB(L"actor_b"), g_collB(L"coll_b");

// The wires standing on this machine from `a` to `b`: how many, and the last.
struct Between { void* a; void* b; int count = 0; void* wire = nullptr; };
Between WiresOf(uint32_t a, uint32_t b) {
    Between out{PropOf(a), PropOf(b)};
    if (!out.a || !out.b) return out;
    ue_wrap::world_instances::ForEach(
        L"wire_C",
        [](void* ctx, void* wire) {
            Between& w = *static_cast<Between*>(ctx);
            if (PartOf(wire, g_actorA) != w.a || PartOf(wire, g_actorB) != w.b) return;
            ++w.count;
            w.wire = wire;
        },
        &out);
    return out;
}

bool Attach(void* wire, const wchar_t* fn, void* actor, void* comp, const FVector& at) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(wire), fn));
    return f.valid() && ue_wrap::hit_result::Write(f, L"hit", actor, comp, at) &&
           f.Set<void*>(L"player", PL::Registry::Get().Local()) && ue_wrap::Call(wire, f);
}

// The wire tool's own calls: a wire spawned and attached to `a`, then to `b`. `from`, when given, is a wire whose second
// end is aimed at instead of `a`. False when a call did not run; `stands` says whether the wire outlived them.
bool Draw(void* a, void* from, void* b, bool& stands) {
    void* const first = from ? from : a;
    void* const comp = from ? PartOf(from, g_collB) : first ? E::RootComponentOf(first) : nullptr;
    void* const cls = ue_wrap::item_spawn::LoadedClass(L"wire_C");
    FVector la{}, lb{};
    stands = false;
    if (!cls || !comp || !b || !E::TryGetActorLocation(first, la) || !E::TryGetActorLocation(b, lb)) return false;
    void* const wire = E::SpawnActor(cls, la);
    if (!wire || !Attach(wire, L"attach_a", first, comp, la) || !R::IsLive(wire)) return false;
    if (!Attach(wire, L"attach_b", b, E::RootComponentOf(b), lb)) return false;
    stands = R::IsLive(wire);
    return true;
}

bool Cut(void* wire) {
    ue_wrap::ParamFrame f(wire ? R::FindDispatchFunctionCached(R::ClassOf(wire), L"actionOptionIndex") : nullptr);
    return f.valid() && f.Set<void*>(L"player", PL::Registry::Get().Local()) && f.Set<uint8_t>(L"action", kCutAction) &&
           ue_wrap::Call(wire, f);
}

// ---- the guest ----

// An ask the host refuses, sent behind the guest's act on the same ordered lane and in the same queue: once the host has
// counted that refusal it has judged whatever the act asked. A draw's names no prop, a cut's no wire.
bool Behind(bool cut) {
    bool sent = false;
    TU::OnGT([&] {
        N::Session& s = harness::session_runtime::Session();
        if (cut) {
            N::WireCutPayload p{};
            std::snprintf(p.key, sizeof(p.key), "%s", "behindthecut");
            sent = s.SendReliable(N::ReliableKind::WireCut, &p, sizeof(p));
        } else {
            N::WireAskPayload p{};
            p.a.kind = p.b.kind = N::kWireEndProp;
            p.a.eid = p.b.eid = kNoSuchEid;
            sent = s.SendReliable(N::ReliableKind::WireAsk, &p, sizeof(p));
        }
    });
    return sent;
}

// The wire tool into the guest's hand, which the host asks of a draw: `ok held` once the take is announced, `ok empty` for
// the red arm, which draws with an empty hand.
std::string GuestTool() {
    if (CF::ListHas(CF::ResolveString(coop::config_registry::rows::wire_red), "hand")) return "ok empty";
    bool taken = false;
    TU::OnGT([&] { taken = coop::dev::drill_hand::TakeIntoHandNow(L"wire", L"prop_wire_C"); });
    if (!taken) return "INVALID the guest could not take the wire tool";
    if (!TU::Poll("the guest's wire tool to be announced", 30, [] { return coop::hand_item::OwnAnnounced(L"prop_wire_C"); }))
        return "INVALID the guest's wire tool was never announced";
    return "ok held";
}

std::string GuestDraw(uint32_t fromA, uint32_t a, uint32_t b) {
    if (!TU::Poll("the copies of the ends", 30, [&] { return PropOf(a) && PropOf(b) && (!fromA || WiresOf(fromA, a).wire); }))
        return "INVALID the copies of the ends never stood on the guest";
    bool ran = false, stands = false;
    TU::OnGT([&] { ran = Draw(PropOf(a), fromA ? WiresOf(fromA, a).wire : nullptr, PropOf(b), stands); });
    if (!ran) return "INVALID the wire tool's calls did not run on the guest";
    if (stands) return "FAIL the guest's drawn wire stood on its copy: it is taken down and asked";
    return Behind(false) ? "ok" : "INVALID the word behind the draw was not sent";
}

// The guest's wires from `a` to `b`, counted once the host's number `mark` is here and no birth waits for either end:
// everything the host sent before its number has been applied by then. `ok <count> <key>`.
std::string Holds(uint32_t a, uint32_t b, uint32_t mark) {
    if (!TU::Poll("the host's number and the copies of the ends", 60, [&] {
            return DM::Last(DM::Tag::kWire) >= mark && PropOf(a) && PropOf(b) && !BW::Holds(a, kBornKind) &&
                   !BW::Holds(b, kBornKind);
        }))
        return "INVALID the guest never stood ready to count its wires";
    Between w{};
    std::string key;
    TU::OnGT([&] {
        w = WiresOf(a, b);
        key = w.wire ? coop::save_key::KeyOf(w.wire) : std::string{};
    });
    return TU::Text("ok %d %s", w.count, key.empty() ? "-" : key.c_str());
}

std::string GuestCut(uint32_t a, uint32_t b) {
    bool ran = false, stands = false;
    TU::OnGT([&] {
        ue_wrap::CachedObjRef wire;
        wire.Set(WiresOf(a, b).wire);
        ran = Cut(wire.Get());
        stands = wire.Get() != nullptr;
    });
    if (!ran) return "INVALID the cut did not run on the guest";
    if (!stands) return "FAIL the guest's cut ran on its copy: it is refused there and asked";
    return Behind(true) ? "ok" : "INVALID the word behind the cut was not sent";
}

// Asks no honest guest sends, on the lane's own kinds.
std::string Forge(uint32_t a, uint32_t b) {
    bool sent = false;
    TU::OnGT([&] {
        N::Session& s = harness::session_runtime::Session();
        N::WireAskPayload distant{};
        distant.a.kind = distant.b.kind = N::kWireEndProp;
        distant.a.eid = a;
        distant.b.eid = b;
        N::WireAskPayload bad = distant;
        bad.a.kind = 9;
        N::WireCutPayload none{};
        std::snprintf(none.key, sizeof(none.key), "%s", "nosuchwire");
        sent = s.SendReliable(N::ReliableKind::WireAsk, &distant, sizeof(distant)) &&
               s.SendReliable(N::ReliableKind::WireAsk, &bad, sizeof(bad)) &&
               s.SendReliable(N::ReliableKind::WireCut, &none, sizeof(none));
    });
    return sent ? "ok" : "INVALID the forged asks were not sent";
}

std::string RunCommand(int, const std::string& command) {
    char verb[16] = {};
    unsigned a = 0, b = 0, c = 0;
    sscanf_s(command.c_str(), "%15s %u %u %u", verb, static_cast<unsigned>(sizeof(verb)), &a, &b, &c);
    const std::string v = verb;
    if (v == "tool") return GuestTool();
    if (v == "draw") return GuestDraw(0, a, b);
    if (v == "chain") return GuestDraw(a, b, c);
    if (v == "holds") return Holds(a, b, c);
    if (v == "cut") return GuestCut(a, b);
    if (v == "forge") return Forge(a, b);
    const std::string said = DS::GuestCommand(command);
    return said.empty() ? "INVALID an unknown command" : said;
}

// ---- the host ----

// A prop of `cls` stood `cm` from `of`, its id in `out`. False with the verdict said.
bool Stand(void* (*of)(), const wchar_t* cls, float cm, float turn, uint32_t& out) {
    ue_wrap::CachedObjRef prop;
    TU::OnGT([&] {
        FVector at{};
        if (!DS::PlaceAhead(of(), cm, at, turn)) return;
        at.Z += 20.f;
        prop.Set(ue_wrap::item_spawn::Spawn(cls, at));
    });
    TU::Poll("a drill prop's id", 10, [&] {
        const EL::ElementId eid = prop.Get() ? EL::Registry::Get().EidForActor(prop.Get()) : EL::kInvalidId;
        out = eid == EL::kInvalidId ? 0u : static_cast<uint32_t>(eid);
        return PropOf(out) != nullptr;
    });
    if (!PropOf(out)) return TU::Invalid("a %ls did not stand on the host with its id", cls), false;
    return true;
}

struct Ends { uint32_t battery = 0, one = 0, two = 0, three = 0; };
bool StandAll(void* (*of)(), Ends& e) {
    return Stand(of, kBattery, 130.f, -45.f, e.battery) && Stand(of, kBulb, 130.f, -15.f, e.one) &&
           Stand(of, kBulb, 130.f, 15.f, e.two) && Stand(of, kBulb, 130.f, 45.f, e.three);
}

// The host holds `want` wires from `a` to `b` within `seconds`; `key` is the last one's. Its own acts only: a bound says
// INVALID.
bool HostHolds(uint32_t a, uint32_t b, int want, int seconds, std::string& key) {
    return TU::Poll("the host's wires", seconds, [&] {
        const Between w = WiresOf(a, b);
        key = w.wire ? coop::save_key::KeyOf(w.wire) : std::string{};
        return w.count == want;
    });
}

// The host holds `want` wires from `a` to `b` right now; `key` is the last one's.
bool HostHas(uint32_t a, uint32_t b, int want, std::string& key) {
    Between w{};
    TU::OnGT([&] {
        w = WiresOf(a, b);
        key = w.wire ? coop::save_key::KeyOf(w.wire) : std::string{};
    });
    return w.count == want;
}

// The guest's act (`command`), then the host's judgement of it: the refusal `behind` counted. False with the verdict said.
bool GuestActs(const std::string& command, WS::Why behind) {
    WS::Counts was{};
    TU::OnGT([&] { was = WS::Read(); });
    if (!TU::Asked(command, 60)) return false;
    const int i = static_cast<int>(behind);
    if (TU::Poll("the host's judgement of the guest's act", 30, [&] { return WS::Read().why[i] > was.why[i]; })) return true;
    TU::Invalid("the host never judged what the guest sent behind its act");
    return false;
}

// The guest holds one wire from `a` to `b` under the host's key, or none when the host has none.
bool GuestMatches(uint32_t a, uint32_t b, const std::string& key, const char* what) {
    static uint32_t s_mark = 0;
    const int want = key.empty() ? 0 : 1;
    const uint32_t mark = ++s_mark;
    bool sent = false;
    TU::OnGT([&] { sent = DM::SendToSlot(harness::session_runtime::Session(), 1, DM::Tag::kWire, mark); });
    if (!sent) return TU::Invalid("the host's number was not sent"), false;
    std::string text;
    if (TU::Ask(TU::Text("holds %u %u %u", a, b, mark), 90, text) != TU::Answer::Ok) return false;
    int count = -1;
    char theirs[64] = {};
    sscanf_s(text.c_str(), "%d %63s", &count, theirs, static_cast<unsigned>(sizeof(theirs)));
    if (count != want) return TU::Fail("%s: the host has %d, the guest %d", what, want, count), false;
    if (want && key != theirs)
        return TU::Fail("%s: the guest's wire is keyed %s, the host's %s", what, theirs, key.c_str()), false;
    return true;
}

// The drill's props lie still on the host, their bodies asleep. False with the verdict said.
bool AtRest(const Ends& e) {
    if (TU::Poll("the drill's props at rest", 30, [&] {
            for (const uint32_t eid : {e.battery, e.one, e.two, e.three}) {
                void* const prop = PropOf(eid);
                if (!prop || !coop::prop_drive_host::BodyAsleepForEnd(prop)) return false;
            }
            return true;
        }))
        return true;
    TU::Invalid("the drill's props never came to rest");
    return false;
}

bool HostDraw(uint32_t a, uint32_t b, std::string& key) {
    bool ran = false, stands = false;
    TU::OnGT([&] { ran = Draw(PropOf(a), nullptr, PropOf(b), stands); });
    if (!ran || !stands || !HostHolds(a, b, 1, 10, key) || key.empty())
        return TU::Invalid("the host's own wire did not stand with a key"), false;
    return true;
}

// The guest's drawing (`verb`) ends as one wire from `a` to `b` on both games.
bool GuestDraws(const char* step, const std::string& command, uint32_t a, uint32_t b) {
    TU::StepIs(step);
    if (!GuestActs(command, WS::Why::NoEnd)) return false;
    std::string key;
    if (!HostHas(a, b, 1, key)) return TU::Fail("the wire the guest drew was never made on the host"), false;
    TU::StepIs(std::string(step) + "-copy");  // named apart: a wire the host made and the guest lacks is another fault
    if (!GuestMatches(a, b, key, "the wire the guest drew")) return false;
    TU::StepIs(step);
    TU::StepPassed();
    return true;
}

bool Refused(const Ends& e) {
    TU::StepIs("refuse");
    // Both ends 25 m off, the second the one the reach is measured to.
    uint32_t farA = 0, farB = 0;
    if (!Stand(&DS::Puppet, kBattery, 2500.f, 0.f, farA) || !Stand(&DS::Puppet, kBulb, 2500.f, 4.f, farB)) return false;
    WS::Counts was{}, now{};
    TU::OnGT([&] { was = WS::Read(); });
    if (!TU::Asked(TU::Text("forge %u %u", farA, farB), 30)) return false;
    // The cut goes out last and its queue is served beside the ask's, so all three are judged once it and one more are.
    const auto up = [&](WS::Why w) { return now.why[static_cast<int>(w)] - was.why[static_cast<int>(w)]; };
    const bool judged = TU::Poll("the forged asks' judgement", 15, [&] {
        now = WS::Read();
        return up(WS::Why::NoWire) == 1 && (up(WS::Why::OutOfReach) == 1 || now.made > was.made);
    });
    if (now.made > was.made) return TU::Fail("a wire asked for 25 m from the guest was made"), false;
    if (!judged) return TU::Invalid("the forged asks were not judged"), false;
    if (up(WS::Why::BadField) != 1) return TU::Fail("an end of no kind was not refused as such"), false;
    std::string key;
    if (!HostHas(e.battery, e.two, 1, key)) return TU::Fail("a refused ask changed the host's wires"), false;
    TU::StepPassed();
    return true;
}

// The wire the host draws stands on the guest too.
bool HostDrawn(const Ends& e) {
    TU::StepIs("host-draw");
    std::string key;
    if (!HostDraw(e.battery, e.two, key) || !GuestMatches(e.battery, e.two, key, "the wire the host drew")) return false;
    TU::StepPassed();
    return true;
}

// The guest's cut of the wire the host drew takes it from both games.
void GuestCuts(const Ends& e) {
    TU::StepIs("guest-cut");
    std::string key;
    if (!GuestActs(TU::Text("cut %u %u", e.battery, e.two), WS::Why::NoWire)) return;
    if (!HostHas(e.battery, e.two, 0, key)) return TU::Fail("the guest's cut left the host's wire standing");
    if (GuestMatches(e.battery, e.two, {}, "the wire the guest cut")) TU::StepPassed();
}

// The host's cut of the chained wire takes it from both games.
void HostCuts(const Ends& e) {
    TU::StepIs("host-cut");
    std::string key;
    bool ran = false;
    TU::OnGT([&] { ran = Cut(WiresOf(e.one, e.three).wire); });
    if (!ran || !HostHolds(e.one, e.three, 0, 10, key)) return TU::Invalid("the host's own cut did not run");
    if (GuestMatches(e.one, e.three, {}, "the wire the host cut")) TU::StepPassed();
}

// A step runs when what it acts on stands: a red run goes on past a failed step, a green one ends at its first.
void Play() {
    if (!PS::Begin(TU::Tag()) || !DS::HostUp() || !DS::GuestAlive()) return;
    TU::StepIs("stage");
    Ends e;
    if (!StandAll(&DS::Puppet, e) || !AtRest(e)) return;
    std::string hand;
    if (TU::Ask("tool", 60, hand) != TU::Answer::Ok) return;
    if (hand == "held" && !TU::Poll("the guest's wire tool in the host's view", 30,
                                    [] { return coop::hand_item::HeldClassIs(1, L"prop_wire_C"); }))
        return TU::Invalid("the guest's wire tool never reached the host");
    const bool drawn = GuestDraws("draw", TU::Text("draw %u %u", e.battery, e.one), e.battery, e.one);
    if (TU::Over()) return;
    const bool hostDrawn = HostDrawn(e);
    if (TU::Over()) return;
    // From the second end of the wire that runs from the battery to the first bulb: the new wire's own end is that bulb.
    const bool chained = drawn && GuestDraws("chain", TU::Text("chain %u %u %u", e.battery, e.one, e.three), e.one, e.three);
    if (TU::Over()) return;
    if (hand == "held") Refused(e);  // a forged ask with an empty hand is refused for the hand before anything else
    if (TU::Over()) return;
    if (hostDrawn) GuestCuts(e);
    if (TU::Over()) return;
    if (chained) HostCuts(e);
    TU::PassAll();
}

void* HostPlayer() { return PL::Registry::Get().Local(); }

void Join() {
    if (!PS::Begin(TU::Tag()) || !DS::HostUp()) return;
    TU::StepIs("join");
    Ends e;
    std::string saved, cut, chained, late;
    bool early = false;
    if (!StandAll(&HostPlayer, e) || !AtRest(e)) return;
    if (!HostDraw(e.battery, e.one, saved) || !HostDraw(e.battery, e.two, cut)) return;
    // From the second end of the wire that will be cut: its own first end is that wire's bulb.
    bool drawn = false, stands = false;
    TU::OnGT([&] { drawn = Draw(PropOf(e.battery), WiresOf(e.battery, e.two).wire, PropOf(e.three), stands); });
    if (!drawn || !stands || !HostHolds(e.two, e.three, 1, 10, chained))
        return TU::Invalid("the host's own wire from the other's end did not stand");
    TU::OnGT([&] { early = !coop::save_transfer::WorldTakenFor(1); });
    if (!early) return TU::Invalid("the guest's save was taken before the drill's wires stood");
    if (!TU::Poll("the guest's save to be taken", 480, [] { return coop::save_transfer::WorldTakenFor(1); }))
        return TU::Invalid("no guest came for the save");
    bool ran = false, ready = true;
    std::string key;
    TU::OnGT([&] { ran = Cut(WiresOf(e.battery, e.two).wire); });
    if (!ran || !HostHolds(e.battery, e.two, 0, 10, key)) return TU::Invalid("the host's own cut did not run");
    if (!HostDraw(e.battery, e.three, late)) return;
    TU::OnGT([&] { ready = harness::session_runtime::Session().IsSlotWorldReady(1); });
    if (ready) return TU::Invalid("the guest was in the world before the cut and the draw were done");
    if (!DS::GuestAlive()) return;
    if (!GuestMatches(e.battery, e.one, saved, "the wire in the guest's save") ||
        !GuestMatches(e.battery, e.two, {}, "the wire cut while the guest loaded") ||
        !GuestMatches(e.battery, e.three, late, "the wire drawn while the guest loaded") ||
        !GuestMatches(e.two, e.three, chained, "the wire drawn from the end of the cut one"))
        return;
    TU::StepPassed();
    TU::PassAll();
}

}  // namespace

DWORD WINAPI Thread(LPVOID) {
    const std::string arm = CF::ResolveEnum(coop::config_registry::rows::wire_drill);
    if (arm == "off") return 0;
    TU::Open("wire", "wire");
    DM::Enable();
    // A red's verdict names every step its faults fail (the join arm's two hide each other: it ends at its first).
    if (arm == "play" && CF::ResolveString(coop::config_registry::rows::wire_red) != "off") TU::GoOn();
    if (harness::autotest::IsClientRole())
        TU::RunGuest(&DS::GuestReady, "", [] {}, &RunCommand);
    else if (arm == "play")
        Play();
    else
        Join();
    return 0;
}

}  // namespace coop::dev::wire_drill

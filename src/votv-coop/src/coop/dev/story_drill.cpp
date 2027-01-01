// coop/dev/story_drill.cpp -- see coop/dev/story_drill.h.

#include "coop/dev/story_drill.h"

#include "drill_creature_stage.h"  // the players stood ready (src-local)
#include "drill_turns.h"           // the turns and the verdict (src-local)

#include "coop/creatures/npc_world_enum.h"  // the birth catch's queue
#include "coop/creatures/served_player.h"
#include "coop/element/class_load_wait.h"   // a copy still to be made
#include "coop/element/mirror_managers.h"   // WaMirrors
#include "coop/element/registry.h"
#include "coop/element/world_actor.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/world/church_state_sync.h"
#include "coop/world/event_show_sync.h"
#include "coop/world/spawn_authority.h"
#include "coop/world/world_actor_sync.h"
#include "harness/autotest.h"  // IsClientRole
#include "harness/session_runtime.h"

#include "ue_wrap/actors/alien_jump.h"
#include "ue_wrap/actors/church.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/world_instances.h"

#include <sstream>
#include <string>

namespace coop::dev::story_drill {
namespace {

namespace AJ = ue_wrap::alien_jump;
namespace CH = ue_wrap::church;
namespace CS = coop::church_state_sync;
namespace DM = coop::dev::drill_marker;
namespace DS = coop::dev::drill_stage;
namespace E  = ue_wrap::engine;
namespace ES = coop::event_show_sync;
namespace PS = harness::autotest::peer_signal;
namespace R  = ue_wrap::reflection;
namespace SA = coop::spawn_authority;
namespace TU = coop::dev::drill_turns;
namespace WA = coop::world_actor_sync;
namespace sg = ue_wrap::script_gate;
using ue_wrap::FVector;

constexpr int kGuest = 1;  // the guest's slot
constexpr int kBound = 90;  // seconds a wait on an event may take before the run is INVALID
constexpr const char* kRejoin = "rejoin";
constexpr const char* kWalkerRow = "fakeRadarWalker.ReceiveBeginPlay";
constexpr const char* kStrikeRow = "outsideChurch.lightningStrike";
// The actors the drill makes, each with the asset its class loads from when this world has not loaded it.
struct Kind {
    const wchar_t* cls;
    const wchar_t* path;
};
constexpr Kind kBoarEvent{L"event_fossilBoarWar_C",
                          L"/Game/objects/misc/event_fossilBoarWar.event_fossilBoarWar_C"};
constexpr Kind kRoller{L"hillRollerSpawner_C", L"/Game/objects/hillRollerSpawner.hillRollerSpawner_C"};
constexpr Kind kAlien{L"alienJump_C", L"/Game/objects/alienJump.alienJump_C"};
constexpr Kind kBlip{L"fakeRadarWalker_C", L"/Game/objects/misc/fakeRadarWalker.fakeRadarWalker_C"};
constexpr Kind kPile{L"saltpile_C", L"/Game/objects/saltpile.saltpile_C"};
// The box function both event spawners carry, by the alien's own name for it.
constexpr const wchar_t* kBoxFn =
    L"BndEvt__hillRollerSpawner_Box_K2Node_ComponentBoundEvent_1_ComponentBeginOverlapSignature__DelegateSignature";

UE_FACT_FN(kRowThrow, "story_drill", L"alienJump_C", L"throw", Declared);
constexpr int kTagThrow = 0x53544401;  // 'STD'
void* g_pinned = nullptr;              // HOST: the cutout whose throw is refused, so that it stays up

sg::Verdict OnThrowPre(const sg::Call& c) {
    return c.object && c.object == g_pinned ? sg::Verdict::Cancel : sg::Verdict::Run;
}

// ---- both peers ----

void Count(void* n, void*) { ++*static_cast<int*>(n); }
void CountShown(void* n, void* alien) {
    bool hidden = true;
    if (AJ::ReadHidden(alien, hidden) && !hidden) ++*static_cast<int*>(n);
}
int Instances(const wchar_t* cls) {  // game thread
    int n = 0;
    ue_wrap::world_instances::ForEach(cls, &Count, &n);
    return n;
}

// What the guest played and holds, as counts since a snap.
struct Got {
    uint32_t sounds = 0, shakes = 0, rollers = 0, ups = 0, gones = 0, applied = 0, screams = 0, refused = 0;
    int angry = -1, harvests = -1;
};
Got g_base;  // GUEST: at the last snap

Got Now() {  // GUEST, game thread
    const ES::Counts e = ES::GetCounts();
    const CS::Counts c = CS::GetCounts();
    Got g;
    g.sounds = e.boarSounds;
    g.shakes = e.boarShakes;
    g.rollers = e.rollers;
    g.ups = e.alienUps;
    g.gones = e.alienGones;
    g.applied = c.applied;
    g.screams = c.screams;
    g.refused = static_cast<uint32_t>(SA::RefusalCount(kWalkerRow));
    bool angry = false;
    int32_t harvests = 0;
    if (CH::Read(CH::Find(), angry, harvests)) {
        g.angry = angry ? 1 : 0;
        g.harvests = harvests;
    }
    return g;
}

// ---- the guest ----

// This guest's copy of the host's element `eid`, when it is of `cls`; with eid 0, how many of the class it holds.
int Copies(const std::wstring& cls, uint32_t eid) {  // game thread
    if (!eid) return Instances(cls.c_str());
    coop::element::WorldActor* const el = coop::element::WaMirrors().Get(eid);
    void* const actor = el ? el->GetActor() : nullptr;
    return actor && el->HoldsLive(actor) && R::NameEquals(R::NameOf(R::ClassOf(actor)), cls.c_str()) ? 1 : 0;
}

// A copy still waiting on its class load is not there to be counted yet. False when the wait never ended.
bool Landed(uint32_t eid) {
    return !eid || TU::Poll("a copy's class to load", kBound, [eid] {
        return !coop::element::class_load_wait::IsParked("WorldActorSpawn", eid);
    });
}

std::string RunCommand(int, const std::string& command) {
    std::istringstream in(command);
    std::string verb;
    in >> verb;
    if (verb == kRejoin) return "ok";
    if (verb == "snap") {
        TU::OnGT([] { g_base = Now(); });
        return "ok";
    }
    if (verb == "strike") {
        std::string answer = "INVALID the guest's church did not take the call";
        TU::OnGT([&] {
            void* const church = CH::Find();
            const uint64_t before = SA::RefusalCount(kStrikeRow);
            bool striked = false;
            if (!CH::CallLightningStrike(church) || !CH::ReadStriked(church, striked)) return;
            answer = TU::Text("ok %u %d", static_cast<unsigned>(SA::RefusalCount(kStrikeRow) - before), striked ? 1 : 0);
        });
        return answer;
    }
    uint32_t token = 0;
    if (verb == "delta" || verb == "joined" || verb == "copy") {
        in >> token;
        if (!TU::AwaitMark(DM::Tag::kStory, token)) return "INVALID the host's mark never came";
    }
    std::string answer;
    if (verb == "delta") {
        TU::OnGT([&] {
            const Got n = Now();
            answer = TU::Text("ok %u %u %u %u %u %u %u %u %d %d", n.sounds - g_base.sounds, n.shakes - g_base.shakes,
                              n.rollers - g_base.rollers, n.ups - g_base.ups, n.gones - g_base.gones,
                              n.applied - g_base.applied, n.screams - g_base.screams, n.refused - g_base.refused,
                              n.angry, n.harvests);
        });
    } else if (verb == "copy") {
        std::string cls;
        uint32_t eid = 0;
        in >> cls >> eid;
        if (!Landed(eid)) return "INVALID the copy's class never loaded";
        TU::OnGT([&] { answer = TU::Text("ok %d", Copies(std::wstring(cls.begin(), cls.end()), eid)); });
    } else if (verb == "joined") {
        uint32_t pile = 0, alien = 0;
        in >> pile >> alien;
        if (!Landed(pile) || !Landed(alien)) return "INVALID a copy's class never loaded";
        TU::OnGT([&] {
            const Got n = Now();
            int shown = 0;
            ue_wrap::world_instances::ForEach(L"alienJump_C", &CountShown, &shown);
            answer = TU::Text("ok %d %d %d %d %u %u", Instances(L"saltpile_C"), shown, n.angry, n.harvests, n.applied,
                              n.screams);
        });
    } else {
        answer = DS::GuestCommand(command);
        if (answer.empty()) answer = "INVALID no such command";
    }
    return answer;
}

void SayReadyToRejoin() { UE_LOGI("story_drill: guest ready to rejoin"); }

// ---- the host ----

// A command that reads the guest behind all the host has sent.
bool Tell(const std::string& verb, const std::string& rest, std::string& answer) {
    const uint32_t token = TU::Mark(DM::Tag::kStory);
    return token != 0 && TU::Ask(verb + " " + std::to_string(token) + " " + rest, kBound, answer) == TU::Answer::Ok;
}

bool Delta(Got& g) {
    std::string answer;
    if (!Tell("delta", "", answer)) return false;
    std::istringstream in(answer);
    if (in >> g.sounds >> g.shakes >> g.rollers >> g.ups >> g.gones >> g.applied >> g.screams >> g.refused >> g.angry >>
        g.harvests)
        return true;
    return TU::Invalid("the guest's counts did not read: %s", answer.c_str()), false;
}

bool Snap() { return TU::Asked("snap", kBound); }

void* Me() { return coop::players::Registry::Get().Local(); }

void* SpawnAt(const Kind& kind, const FVector& at) {  // game thread
    void* klass = ue_wrap::object_index::ClassByName(kind.cls);
    if (!klass) klass = ue_wrap::asset_load::LoadObjectByPath(kind.path);
    return klass ? E::SpawnActor(klass, at) : nullptr;
}

// A new actor of the host's, `aside` from its player; null, with INVALID said, when it did not spawn.
void* Make(const Kind& kind, const FVector& aside) {
    void* actor = nullptr;
    TU::OnGT([&] {
        FVector at{};
        if (Me() && E::TryGetActorLocation(Me(), at))
            actor = SpawnAt(kind, {at.X + aside.X, at.Y + aside.Y, at.Z + aside.Z});
    });
    if (!actor) TU::Invalid("the host's %ls did not spawn", kind.cls);
    return actor;
}

// The same on open ground, `cm` from the host's player and `turn` degrees off its front.
void* MakeAhead(const Kind& kind, float cm, float turn) {
    void* actor = nullptr;
    TU::OnGT([&] {
        FVector at{};
        if (DS::PlaceAhead(Me(), cm, at, turn)) actor = SpawnAt(kind, at);
    });
    if (!actor) TU::Invalid("the host's %ls did not spawn", kind.cls);
    return actor;
}

void End(void* actor) {
    TU::OnGT([&] {
        if (actor && R::IsLive(actor)) E::DestroyActor(actor);
    });
}

bool CallBox(void* actor) {
    bool ran = false;
    TU::OnGT([&] {
        if (!R::IsLive(actor)) return;
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(actor), kBoxFn));
        ran = f.valid() && ue_wrap::Call(actor, f);
    });
    if (!ran) TU::Invalid("the box function did not run");
    return ran;
}

// The host's `actor` reads the player nearest it; FAIL said when it reads the host alone.
bool ServesNearest(void* actor, const char* what) {
    bool nearest = false;
    TU::OnGT([&] {
        nearest = coop::served_player::ServedSlot(actor) == coop::served_player::kNearestSlot;
    });
    return nearest || (TU::Fail("%s reads the host alone, not the player nearest it", what), false);
}

// The host's seam of `cue` has fired once more than `before`.
bool Fired(uint32_t cue, uint32_t before, const char* what) {
    if (TU::Poll(what, kBound, [&] { return ES::DevFired(cue) > before; })) return true;
    return TU::Invalid("%s never came on the host", what), false;
}

uint32_t FiredNow(uint32_t cue) {
    uint32_t n = 0;
    TU::OnGT([&] { n = ES::DevFired(cue); });
    return n;
}

bool BoarWar(bool held) {
    const uint32_t pass = held ? 0 : 1;
    TU::OnGT([&] { ES::DevHold(ES::kCueBoarWar, held); });
    const uint32_t fired = FiredNow(ES::kCueBoarWar);
    // Far outside the map: its traces find no ground, no beast comes, and the rumble still runs.
    if (!Snap() || !Make(kBoarEvent, {800000.f, 800000.f, 50000.f})) return false;
    Got g;
    if (!Fired(ES::kCueBoarWar, fired, "the boar war's rumble") || !Delta(g)) return false;
    if (g.sounds == 2 * pass && g.shakes == pass) return true;
    return TU::Fail("the boar war, held=%d: the guest played %u sounds and %u shakes", held ? 1 : 0, g.sounds,
                    g.shakes),
           false;
}

bool HillRoller(bool held) {
    TU::OnGT([&] { ES::DevHold(ES::kCueHillRoller, held); });
    const uint32_t fired = FiredNow(ES::kCueHillRoller);
    if (!Snap()) return false;
    void* const spawner = Make(kRoller, {3000.f, 0.f, 0.f});
    Got g;
    if (!spawner || !CallBox(spawner) || !Fired(ES::kCueHillRoller, fired, "the hill roller's spawn") || !Delta(g))
        return false;
    if (g.rollers == (held ? 0u : 1u)) return true;
    return TU::Fail("the hill roller, held=%d: the guest played %u rumbles", held ? 1 : 0, g.rollers), false;
}

bool Alien(bool held) {
    const uint32_t pass = held ? 0 : 1;
    TU::OnGT([&] {
        ES::DevHold(ES::kCueAlienUp, held);
        ES::DevHold(ES::kCueAlienGone, held);
    });
    const uint32_t fired = FiredNow(ES::kCueAlienGone);
    if (!Snap()) return false;
    void* const alien = MakeAhead(kAlien, 600.f, 0.f);
    Got g;
    // On open ground it is up for one 0.1 s tick: the guest latches that it stood up and that it threw.
    if (!alien || !ServesNearest(alien, "the cutout") || !CallBox(alien) || !Fired(ES::kCueAlienGone, fired, "the jumping alien's throw") || !Delta(g))
        return false;
    if (g.ups == pass && g.gones == pass) return true;
    return TU::Fail("the jumping alien, held=%d: the guest stood it up %u times and saw %u throws", held ? 1 : 0, g.ups,
                    g.gones),
           false;
}

// A birth the world-actor lane carries: the host waits for its element, or, held, for the catch to have run.
bool Born(void* actor, bool held, uint32_t& eid) {
    eid = 0;
    const bool came = TU::Poll("the host's birth", kBound, [&] {
        if (held) return coop::npc_world_enum::PendingExSpawnCount() == 0;
        const coop::element::ElementId id = coop::element::Registry::Get().EidForActor(actor);
        if (id == coop::element::kInvalidId) return false;
        eid = static_cast<uint32_t>(id);
        return true;
    });
    if (!came) TU::Invalid("the host's actor was never enrolled");
    return came;
}

bool Crossed(const Kind& kind, const FVector& aside, bool held, bool blip) {
    const int pass = held ? 0 : 1;
    const std::wstring name = kind.cls;
    const std::string narrow(name.begin(), name.end());
    TU::OnGT([&] { WA::DevHoldEnrol(held ? kind.cls : nullptr); });
    void* const actor = Snap() ? Make(kind, aside) : nullptr;
    uint32_t eid = 0;
    std::string answer;
    Got g;
    const bool served = actor && (!blip || ServesNearest(actor, "the blip"));
    const bool read = served && Born(actor, held, eid) && Tell("copy", narrow + " " + std::to_string(eid), answer) &&
                      (!blip || Delta(g));
    TU::OnGT([] { WA::DevHoldEnrol(nullptr); });
    End(actor);
    if (!read) return false;
    if (answer != std::to_string(pass))
        return TU::Fail("%s, held=%d: the guest has %s copies", narrow.c_str(), held ? 1 : 0, answer.c_str()), false;
    if (blip && (g.refused != 0) != !held)
        return TU::Fail("the blip, held=%d: the guest refused its begin play %u times", held ? 1 : 0, g.refused), false;
    return true;
}

bool SetChurch(bool angry, int32_t harvests) {
    bool ok = false;
    TU::OnGT([&] {
        void* const church = CH::Find();
        ok = CH::Write(church, angry, harvests) && CH::ShowEyes(church);
    });
    if (!ok) TU::Invalid("the host's church did not take the state");
    return ok;
}

bool Harvest() {
    bool ran = false;
    TU::OnGT([&] { ran = CH::CallHarvestedHerb(CH::Find()); });
    if (!ran) TU::Invalid("the host's harvestedHerb did not run");
    return ran;
}

bool Church(bool held) {
    const uint32_t pass = held ? 0 : 1;
    TU::OnGT([&] { CS::DevHold(held); });
    if (!SetChurch(false, 7) || !Snap()) return false;
    for (uint32_t call = 1; call <= 2; ++call) {
        Got g;
        if (!Harvest() || !Delta(g)) return false;
        if (g.applied != call * pass || g.screams != call * pass)
            return TU::Fail("the church, held=%d, harvest %u: the guest applied %u states and heard %u screams",
                            held ? 1 : 0, call, g.applied, g.screams),
                   false;
        if (!held && (g.angry != 1 || g.harvests != static_cast<int>(7 + call)))
            return TU::Fail("the church: the guest's is angry=%d harvests=%d after harvest %u", g.angry, g.harvests,
                            call),
                   false;
    }
    return true;
}

bool GuestStrikeRefused() {
    TU::StepIs("church strike");
    std::string answer;
    if (TU::Ask("strike", kBound, answer) != TU::Answer::Ok) return false;
    std::istringstream in(answer);
    unsigned refused = 0;
    int striked = 1;
    if (!(in >> refused >> striked)) return TU::Invalid("the guest's strike did not read: %s", answer.c_str()), false;
    if (refused >= 1 && striked == 0) return TU::StepPassed(), true;
    return TU::Fail("the guest's own church struck: refused %u, striked %d", refused, striked), false;
}

// The guest leaves and comes again to a pile, a cutout that is up and an angry church.
bool Rejoin(void*& pile, void*& alien) {
    TU::StepIs("join");
    uint32_t eid = 0;
    pile = MakeAhead(kPile, 300.f, 40.f);
    if (!pile || !Born(pile, false, eid)) return false;
    alien = MakeAhead(kAlien, 600.f, -40.f);
    if (!alien) return false;
    TU::OnGT([&] { g_pinned = alien; });
    const uint32_t fired = FiredNow(ES::kCueAlienUp);
    uint32_t alienEid = 0;
    if (!CallBox(alien) || !Fired(ES::kCueAlienUp, fired, "the cutout standing up") || !Born(alien, false, alienEid))
        return false;

    std::string answer;
    if (TU::Ask(kRejoin, kBound, answer) != TU::Answer::Ok) return false;
    if (!TU::Poll("the guest to leave", 600, [] { return !harness::session_runtime::Session().IsSlotWorldReady(kGuest); }))
        return TU::Invalid("the guest never left"), false;
    if (!DS::GuestAlive() || !Tell("joined", std::to_string(eid) + " " + std::to_string(alienEid), answer)) return false;
    std::istringstream in(answer);
    int piles = 0, shown = 0, angry = 0, harvests = 0;
    unsigned applied = 0, screams = 0;
    if (!(in >> piles >> shown >> angry >> harvests >> applied >> screams))
        return TU::Invalid("the joiner's state did not read: %s", answer.c_str()), false;
    if (piles != 1 || shown != 1 || angry != 1 || harvests != 9)
        return TU::Fail("the guest that came again has %d piles, %d cutouts up, church angry=%d harvests=%d", piles, shown,
                        angry, harvests),
               false;
    // The save the joiner loaded carries the church too: what says the host told it is the state applied, in silence.
    if (applied == 0 || screams != 0)
        return TU::Fail("the guest that came again was told the church %u times and heard %u screams", applied, screams), false;
    if (!ServesNearest(alien, "the cutout, after the guest came again")) return false;
    TU::StepPassed();
    return true;
}

bool Legs() {
    struct Leg {
        const char* name;
        bool (*run)(bool held);
    };
    static constexpr Leg kLegs[] = {
        {"boarwar", &BoarWar},
        {"hillroller", &HillRoller},
        {"alien", &Alien},
        {"blips", [](bool held) { return Crossed(kBlip, {0.f, 0.f, 30000.f}, held, true); }},
        {"salt", [](bool held) { return Crossed(kPile, {300.f, 0.f, 0.f}, held, false); }},
        {"church", &Church},
    };
    for (const Leg& leg : kLegs) {
        for (const bool held : {true, false}) {
            TU::StepIs(std::string(leg.name) + (held ? " held" : ""));
            if (!leg.run(held)) return false;
            TU::StepPassed();
        }
    }
    return true;
}

void Lead() {
    if (!PS::Begin(TU::Tag()) || !DS::HostUp() || !DS::GuestAlive()) return;
    bool ready = false, angry = false;
    int32_t harvests = 0;
    TU::OnGT([&] {
        ready = sg::WatchName(kRowThrow, kTagThrow, &OnThrowPre, nullptr) && CH::Read(CH::Find(), angry, harvests) &&
                Instances(L"saltpile_C") == 0 && DS::GuardSelf(true);
    });
    if (!ready) return TU::Invalid("no church, a salt pile already there, or a hold that did not stand");
    if (!TU::Asked("guard", kBound)) return;

    void* pile = nullptr;
    void* alien = nullptr;
    const bool passed = Legs() && GuestStrikeRefused() && Rejoin(pile, alien);

    // The church put back, and what the run left taken away.
    TU::OnGT([&] {
        g_pinned = nullptr;
        void* const church = CH::Find();
        if (CH::Write(church, angry, harvests)) CH::ShowEyes(church);
        DS::GuardSelf(false);
    });
    End(pile);
    End(alien);
    if (passed) TU::PassAll();
}

}  // namespace

DWORD WINAPI Thread(LPVOID) {
    TU::Open("story", "story");
    if (harness::autotest::IsClientRole())
        TU::RunGuest(&DS::GuestReady, kRejoin, &SayReadyToRejoin, &RunCommand);
    else
        Lead();
    return 0;
}

}  // namespace coop::dev::story_drill

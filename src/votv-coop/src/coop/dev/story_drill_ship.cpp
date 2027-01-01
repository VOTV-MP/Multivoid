// coop/dev/story_drill_ship.cpp -- the part of the arm `world` of coop/dev/story_drill with the Ariral ship, the guest's
// box, the fighter's flyby and the Antibreather's cave, then what a joiner finds of them. The drill's own watches refuse
// the ship's tick on both peers and the host's end of the ship's fade, which mails, and count the ends of the guest's.

#include "drill_creature_stage.h"  // the players stood ready (src-local)
#include "drill_turns.h"           // the turns and the verdict (src-local)
#include "story_drill_internal.h"  // what the parts share (src-local)

#include "coop/creatures/served_player.h"
#include "coop/dev/set_clock.h"
#include "coop/element/mirror_managers.h"  // WaMirrors
#include "coop/element/world_actor.h"
#include "coop/player/players_registry.h"
#include "coop/player/puppet_identity.h"
#include "coop/player/remote_player.h"
#include "coop/world/cave_rock_sync.h"
#include "coop/world/event_show_sync.h"
#include "coop/world/spawn_authority.h"
#include "coop/world/world_actor_sync.h"
#include "harness/autotest.h"  // IsClientRole

#include "ue_wrap/actors/arir_ship.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/cave_spawner.h"
#include "ue_wrap/world/world_instances.h"

#include <cstring>
#include <vector>

namespace coop::dev::story_drill::ship {
namespace {

namespace AS   = ue_wrap::arir_ship;
namespace CAVE = ue_wrap::cave_spawner;
namespace CRS  = coop::cave_rock_sync;
namespace DS   = coop::dev::drill_stage;
namespace E    = ue_wrap::engine;
namespace ES   = coop::event_show_sync;
namespace R    = ue_wrap::reflection;
namespace SA   = coop::spawn_authority;
namespace SC   = coop::dev::set_clock;
namespace TU   = coop::dev::drill_turns;
namespace WA   = coop::world_actor_sync;
namespace sg   = ue_wrap::script_gate;
using ue_wrap::FVector;

constexpr float kOneAm = 1.f / 24.f;
constexpr float kFarCm = 6000.f;  // past the 5000 the cave's block asks for
constexpr const char* kFadeRow = "arirShipAppear.fadeEnd";
constexpr const wchar_t* kFlyby = L"arirShip_C";
constexpr const wchar_t* kFlybyPath = L"/Game/objects/arirShip.arirShip_C";
constexpr const wchar_t* kBoxClass = L"trigger_box_N_C";
constexpr const wchar_t* kBoxName = L"TB_event_arirAppear";
constexpr const wchar_t* kBoxFn =
    L"BndEvt__Box_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature";
constexpr const wchar_t* kMusicFn =
    L"BndEvt__antibreatherSPawner_Sphere1_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature";

UE_FACT_FN(kRowShipTick, "story_drill", L"arirShipAppear_C", L"ReceiveTick", Declared);
UE_FACT_FN(kRowShipFade, "story_drill", L"arirShipAppear_C", L"a__FinishedFunc", Declared);
UE_FACT_FN(kRowBox, "story_drill", L"trigger_box_N_C",
           L"BndEvt__Box_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature", Declared);
constexpr int kTagTick = 0x53325401;  // 'S2T'
constexpr int kTagFade = 0x53324601;  // 'S2F'
constexpr int kTagBox = 0x53324201;   // 'S2B'

bool g_watching = false;
void* g_box = nullptr;  // the box whose calls are counted
uint32_t g_boxCalls = 0;
uint32_t g_boxRuns = 0;  // calls whose body ran

uint32_t g_fadeEnds = 0;  // GUEST: ends of its own ship's fade, refused or not
struct ShipBase {
    uint32_t fadeEnds = 0;
    uint64_t refusals = 0;
};
ShipBase g_base;       // GUEST: at the last snap
float g_sun = 0.f;     // HOST: the time of day the run found, to put back

sg::Verdict OnTickPre(const sg::Call&) { return sg::Verdict::Cancel; }
sg::Verdict OnFadePre(const sg::Call&) {
    if (!harness::autotest::IsClientRole()) return sg::Verdict::Cancel;
    ++g_fadeEnds;  // every PRE of a watched function runs, whichever of them cancels
    return sg::Verdict::Run;  // a guest's is the mod's to refuse
}
sg::Verdict OnBoxPre(const sg::Call& c) {
    if (c.object == g_box) ++g_boxCalls;
    return sg::Verdict::Run;
}
void OnBoxPost(const sg::Call& c) {
    if (c.object == g_box) ++g_boxRuns;
}

// ---- both peers, game thread ----

int ShipVisible() {
    bool visible = false;
    return AS::ReadVisible(AS::Find(), visible) ? (visible ? 1 : 0) : -1;
}

struct Rock {
    int shut = -1, canPlay = -1, collision = -1;
};
Rock ReadRock() {
    Rock r;
    void* const spawner = CAVE::Find();
    bool shut = false, canPlay = false;
    if (CAVE::Read(spawner, shut, canPlay)) {
        r.shut = shut ? 1 : 0;
        r.canPlay = canPlay ? 1 : 0;
        r.collision = CAVE::RockCollision(spawner);
    }
    return r;
}

bool Block() { return ue_wrap::component_calls::CallParamlessNamed(CAVE::Find(), L"block"); }

uint32_t MusicRefusals() {
    int n = 0;
    const coop::puppet_identity::RowCounter* const rows = coop::puppet_identity::Counters(n);
    for (int i = 0; i < n; ++i)
        if (std::strcmp(rows[i].row, "caveMusic") == 0) return rows[i].refused;
    return 0;
}

// ---- the guest ----

void FindBox(void* out, void* obj) {
    if (R::NameStartsWith(R::NameOf(obj), kBoxName)) *static_cast<void**>(out) = obj;
}

std::string OwnBox() {
    std::string answer = "INVALID the guest's box did not take the call";
    TU::OnGT([&] {
        g_box = nullptr;
        ue_wrap::world_instances::ForEach(kBoxClass, &FindBox, &g_box);
        if (!g_box) return;
        const uint32_t calls = g_boxCalls, runs = g_boxRuns;
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(g_box), kBoxFn));
        if (f.valid() && ue_wrap::Call(g_box, f))
            answer = TU::Text("ok %u %u", g_boxCalls - calls, g_boxRuns - runs);
    });
    return answer;
}

std::string OwnBlock() {
    std::string answer = "INVALID the guest's spawner did not take the block";
    TU::OnGT([&] {
        const Rock was = ReadRock();
        const uint32_t refused = CRS::GetCounts().refused;
        if (!Block()) return;
        const Rock now = ReadRock();
        answer = TU::Text("ok %u %d", CRS::GetCounts().refused - refused,
                          was.shut == now.shut && was.canPlay == now.canPlay && was.collision == now.collision ? 1 : 0);
    });
    return answer;
}

// The host's puppet walking into this guest's cave music.
std::string PuppetAtMusic() {
    std::string answer = "INVALID no puppet of the host's at the cave's music";
    TU::OnGT([&] {
        void* const spawner = CAVE::Find();
        coop::RemotePlayer* const host = coop::players::Registry::Get().Puppet(0);
        if (!spawner || !host || !host->valid()) return;
        const uint32_t before = MusicRefusals();
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(spawner), kMusicFn));
        if (f.valid() && f.Set<void*>(L"OtherActor", host->GetActor()) && ue_wrap::Call(spawner, f))
            answer = TU::Text("ok %u", MusicRefusals() - before);
    });
    return answer;
}

// ---- the host ----

bool RunShip(int index) {  // its runTrigger: 0 appears, 1 goes
    void* const ship = AS::Find();
    if (!ship) return false;
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(ship), L"runTrigger"));
    return f.valid() && f.Set<int32_t>(L"index", index) && ue_wrap::Call(ship, f);
}

// The host's ship raised through its own trigger, with its watch's firing read in the same look.
bool Raise() {
    bool fired = false;
    TU::OnGT([&] {
        const uint32_t before = ES::DevFired(ES::kCueShipUp);
        fired = RunShip(0) && ES::DevFired(ES::kCueShipUp) > before;
    });
    if (!fired) TU::Invalid("the host's ship never appeared");
    return fired;
}

// The game's own end of an event `sender` began: lib_C::setEvent(false). Game thread.
bool EndEvent(void* sender) {
    void* const lib = R::FindClassDefaultObject(L"lib_C");
    if (!lib || !sender) return false;
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(lib), L"setEvent"));
    return f.valid() && f.Set<bool>(L"isEventActive", false) && f.Set<bool>(L"deactivateAmbientTrack", false) &&
           f.Set<void*>(L"__WorldContext", sender) && ue_wrap::Call(lib, f);
}

// A second cue while the ship is up. The host's appear counts an event each time it runs, so the drill ends what its
// second run began and reads the host's count back in the same look, with no event of the world's between the two reads.
bool RaiseAgain() {
    bool fired = false, ended = false;
    int before = -1, after = -1;
    TU::OnGT([&] {
        before = Events();
        const uint32_t was = ES::DevFired(ES::kCueShipUp);
        fired = RunShip(0) && ES::DevFired(ES::kCueShipUp) > was;
        ended = fired && EndEvent(AS::Find());
        after = Events();
    });
    if (!fired) return TU::Invalid("the host's ship never appeared again"), false;
    if (!ended || before < 0 || after != before)
        return TU::Invalid("the host's count of active events was %d, and %d with the second cue ended", before, after),
               false;
    return true;
}

bool ShipLeg(bool held) {
    TU::OnGT([&] { ES::DevHold(ES::kCueShipUp, held); });
    std::string answer;
    if (!Tell("shipsnap", answer) || !Raise() || !Tell("ship", answer)) return false;
    if (answer != (held ? "0" : "1"))
        return TU::Fail("the ship, held=%d: the guest's visible is %s", held ? 1 : 0, answer.c_str()), false;
    if (held) {
        bool gone = false;
        TU::OnGT([&] { gone = RunShip(1); });
        return gone || (TU::Invalid("the host's ship would not go"), false);
    }
    // The end of the guest's fade is where its mails begin, ten seconds later: the mod's refusal of that end is read.
    if (!Tell("shipend", answer)) return false;
    if (answer == "0")
        return TU::Fail("the guest's ship ran the end of its fade, which mails: it was not refused"), false;
    std::string before, after;
    if (!Tell("count", before) || !RaiseAgain() || !Tell("count", after)) return false;
    if (before != after)
        return TU::Fail("a second cue moved the guest's events and ship from %s to %s", before.c_str(),
                        after.c_str()),
               false;
    return true;
}

bool BoxLeg() {
    std::string answer;
    if (TU::Ask("box", kBound, answer) != TU::Answer::Ok) return false;
    std::istringstream in(answer);
    unsigned calls = 0, runs = 0;
    if (!(in >> calls >> runs) || calls == 0)
        return TU::Invalid("the guest's box did not take the call: %s", answer.c_str()), false;
    if (runs != 0) return TU::Fail("the guest's own box ran its body"), false;
    return true;
}

bool FlybyLeg(bool held) {
    TU::OnGT([&] { WA::DevHoldEnrol(held ? kFlyby : nullptr); });
    void* actor = nullptr;
    ue_wrap::CachedObjRef born;
    TU::OnGT([&] {
        FVector at{};
        if (Me() && E::TryGetActorLocation(Me(), at)) actor = SpawnAt(kFlyby, kFlybyPath, {at.X, at.Y, at.Z + 20000.f});
        born.Set(actor);
    });
    uint32_t eid = 0;
    std::string answer;
    const bool read = actor && Born(actor, held, eid) && Tell("flyby " + std::to_string(eid), answer);
    bool ended = false;
    if (read) TU::OnGT([&] { ended = !born.Get(); });
    TU::OnGT([] { WA::DevHoldEnrol(nullptr); });
    if (!ended) End(actor);
    if (!actor) return TU::Invalid("the host's flyby did not spawn"), false;
    if (!read) return false;
    // It ends itself, and a guest asked after that end has no copy to hold, whatever the lane did.
    if (ended) return TU::Invalid("the host's flyby ended itself before the guest had answered"), false;
    if (answer != (held ? "0 0" : "1 1"))
        return TU::Fail("the flyby, held=%d: the guest has copies and tick %s", held ? 1 : 0, answer.c_str()), false;
    return held || Tell("gone " + std::to_string(eid), answer);
}

void EndHeads() {  // game thread
    std::vector<void*> heads;
    ue_wrap::world_instances::ForEach(
        L"centipedeHead_C", [](void* out, void* obj) { static_cast<std::vector<void*>*>(out)->push_back(obj); },
        &heads);
    for (void* head : heads) E::DestroyActor(head);
}

// The host's cave run by the game's own calls: a centipede and a block open it; with its heads gone a block shuts it.
bool Stage(bool open) {
    bool ran = false, fired = false, nearest = false;
    Rock r;
    TU::OnGT([&] {
        void* const spawner = CAVE::Find();
        if (open) {
            ran = ue_wrap::component_calls::CallParamlessNamed(spawner, L"cencipede");
        } else {
            EndHeads();
            ran = true;
        }
        const uint32_t before = CRS::DevFired();
        ran = ran && Block();
        fired = CRS::DevFired() > before;
        r = ReadRock();
        nearest = coop::served_player::ServedSlot(spawner) == coop::served_player::kNearestSlot;
    });
    if (!ran || !fired || r.shut != (open ? 0 : 1))
        return TU::Invalid("the host's cave did not %s: ran=%d fired=%d shut=%d", open ? "open" : "shut", ran ? 1 : 0,
                           fired ? 1 : 0, r.shut),
               false;
    return nearest || (TU::Fail("the host's cave spawner reads the host alone, not the player nearest it"), false);
}

bool GuestRock(Rock& r) {
    std::string answer;
    if (!Tell("cave", answer)) return false;
    std::istringstream in(answer);
    if (in >> r.shut >> r.canPlay >> r.collision) return true;
    return TU::Invalid("the guest's cave did not read: %s", answer.c_str()), false;
}

bool GuestOwnBlock() {
    std::string answer;
    if (TU::Ask("ownblock", kBound, answer) != TU::Answer::Ok) return false;
    std::istringstream in(answer);
    unsigned refused = 0;
    int same = 0;
    if (!(in >> refused >> same)) return TU::Invalid("the guest's block did not read: %s", answer.c_str()), false;
    if (refused == 0 || same != 1)
        return TU::Fail("the guest's own block: refused %u, the cave unchanged %d", refused, same), false;
    return true;
}

bool CaveLeg(bool held) {
    TU::OnGT([&] { CRS::DevHold(held); });
    Rock r;
    if (!Stage(true) || !GuestRock(r)) return false;
    if (held ? r.shut != 1 : (r.shut != 0 || r.canPlay != 1 || r.collision != 0))
        return TU::Fail("the open cave, held=%d: the guest's is shut=%d canPlay=%d collision=%d", held ? 1 : 0, r.shut,
                        r.canPlay, r.collision),
               false;
    // With the host's cave open, a guest with no creature of its own would shut it.
    if (!held && !GuestOwnBlock()) return false;
    if (!Stage(false) || !GuestRock(r)) return false;
    if (r.shut != 1 || r.canPlay != 0 || r.collision != 3)
        return TU::Fail("the shut cave, held=%d: the guest's is shut=%d canPlay=%d collision=%d", held ? 1 : 0, r.shut,
                        r.canPlay, r.collision),
               false;
    return true;
}

bool PuppetMusic() {
    std::string answer;
    if (TU::Ask("puppet", kBound, answer) != TU::Answer::Ok) return false;
    if (answer == "0") return TU::Fail("the host's puppet was let into the guest's cave music"), false;
    return true;
}

bool Far(void* player, const FVector& from) {  // game thread
    FVector at{};
    if (!player || !E::TryGetActorLocation(player, at)) return false;
    const float dx = at.X - from.X, dy = at.Y - from.Y, dz = at.Z - from.Z;
    return dx * dx + dy * dy + dz * dz > kFarCm * kFarCm;
}

}  // namespace

bool SetUp() {
    int hour = 0, minute = 0, day = 0;
    FVector cave{};
    void* const spawner = CAVE::Find();
    return g_watching && spawner && E::TryGetActorLocation(spawner, cave) && Far(Me(), cave) &&
           Far(DS::Puppet(), cave) && ShipVisible() == 0 && SC::ReadCurrent(hour, minute, day, g_sun) &&
           SC::ApplyTimeFraction(kOneAm);
}

bool PrepareJoin() {
    if (!Stage(true)) return false;
    int visible = 0;
    TU::OnGT([&] { visible = ShipVisible(); });
    return visible == 1 || (TU::Invalid("the host's ship is no longer up"), false);
}

bool CheckJoin() {
    std::string answer;
    if (!Tell("joinedship", answer)) return false;
    std::istringstream in(answer);
    int visible = 0;
    unsigned shipUps = 0, applied = 0;
    Rock r;
    if (!(in >> visible >> shipUps >> r.shut >> r.canPlay >> r.collision >> applied))
        return TU::Invalid("the joiner's state did not read: %s", answer.c_str()), false;
    if (visible != 1 || shipUps == 0)
        return TU::Fail("the guest that came again: ship visible=%d, raised %u times", visible, shipUps), false;
    if (r.shut != 0 || r.canPlay != 1 || r.collision != 0 || applied == 0)
        return TU::Fail("the guest that came again: cave shut=%d canPlay=%d collision=%d, applied %u times", r.shut,
                        r.canPlay, r.collision, applied),
               false;
    return true;
}

bool Legs() {
    struct Leg {
        const char* name;
        bool (*run)();
    };
    static constexpr Leg kLegs[] = {
        {"ship held", [] { return ShipLeg(true); }},
        {"ship", [] { return ShipLeg(false); }},
        {"box", &BoxLeg},
        {"flyby held", [] { return FlybyLeg(true); }},
        {"flyby", [] { return FlybyLeg(false); }},
        {"cave held", [] { return CaveLeg(true); }},
        {"cave", [] { return CaveLeg(false); }},
        {"puppet music", &PuppetMusic},
    };
    for (const Leg& leg : kLegs) {
        TU::StepIs(leg.name);
        if (!leg.run()) return false;
        TU::StepPassed();
    }
    return true;
}

void Register() {
    const bool tick = sg::WatchName(kRowShipTick, kTagTick, &OnTickPre, nullptr);
    const bool fade = sg::WatchName(kRowShipFade, kTagFade, &OnFadePre, nullptr);
    const bool box = sg::WatchName(kRowBox, kTagBox, &OnBoxPre, &OnBoxPost);
    g_watching = tick && fade && box;
}

std::string Command(const std::string& verb, std::istringstream& in) {
    std::string answer = "INVALID the guest did not read it";
    if (verb == "ready") return g_watching ? "ok" : "INVALID a watch of the guest's was refused";
    if (verb == "box") return OwnBox();
    if (verb == "ownblock") return OwnBlock();
    if (verb == "puppet") return PuppetAtMusic();
    if (verb == "shipsnap") {
        TU::OnGT([] { g_base = {g_fadeEnds, SA::RefusalCount(kFadeRow)}; });
        return "ok";
    }
    if (verb == "ship") {
        TU::OnGT([&] { answer = TU::Text("ok %d", ShipVisible()); });
        return answer;
    }
    if (verb == "shipend") {
        if (!TU::Poll("the guest's fade to end", kBound, [] { return g_fadeEnds > g_base.fadeEnds; }))
            return "INVALID the guest's fade never ended";
        TU::OnGT([&] {
            answer = TU::Text("ok %u", static_cast<unsigned>(SA::RefusalCount(kFadeRow) - g_base.refusals));
        });
        return answer;
    }
    if (verb == "count") {
        TU::OnGT([&] { answer = TU::Text("ok %d %d", Events(), ShipVisible()); });
        return answer;
    }
    if (verb == "flyby") {
        uint32_t eid = 0;
        in >> eid;
        if (!Landed(eid)) return "INVALID the copy's class never loaded";
        TU::OnGT([&] {
            const int n = Copies(kFlyby, eid);
            bool ticks = false;
            if (n == 1 && eid) {
                coop::element::WorldActor* const el = coop::element::WaMirrors().Get(eid);
                ticks = el && E::IsActorTickEnabled(el->GetActor());
            }
            answer = TU::Text("ok %d %d", n, ticks ? 1 : 0);
        });
        return answer;
    }
    if (verb == "gone") {
        uint32_t eid = 0;
        in >> eid;
        return TU::Poll("the flyby's copy to go", kBound, [eid] { return Copies(kFlyby, eid) == 0; })
                   ? "ok"
                   : "INVALID the flyby's copy never left";
    }
    if (verb == "cave") {
        TU::OnGT([&] {
            const Rock r = ReadRock();
            answer = TU::Text("ok %d %d %d", r.shut, r.canPlay, r.collision);
        });
        return answer;
    }
    if (verb == "joinedship") {
        TU::OnGT([&] {
            const Rock r = ReadRock();
            answer = TU::Text("ok %d %u %d %d %d %u", ShipVisible(), ES::GetCounts().shipUps, r.shut, r.canPlay,
                              r.collision, CRS::GetCounts().applied);
        });
        return answer;
    }
    return {};
}

// The holds, the creature, the rock, the ship and the clock.
void PutBack() {
    TU::OnGT([] {
        ES::DevHold(ES::kCueShipUp, false);
        WA::DevHoldEnrol(nullptr);
        CRS::DevHold(false);
        EndHeads();
        Block();
        if (ShipVisible() == 1) RunShip(1);  // a ship that never came has no event to end
        SC::ApplyTimeFraction(g_sun);
    });
}

}  // namespace coop::dev::story_drill::ship

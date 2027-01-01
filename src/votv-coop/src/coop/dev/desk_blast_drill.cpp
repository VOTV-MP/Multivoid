// coop/dev/desk_blast_drill.cpp -- see coop/dev/desk_blast_drill.h. The host's script: its steps, the counts of each, the
// red arms and the one verdict, and what either peer does for itself. A step runs: the desk cold, its stage, the desk on,
// the counts marked, its act, then rounds of counts until they agree and stand still, and its one check.

#include "coop/dev/desk_blast_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/desk_stand.h"
#include "coop/dev/director/aimed_grab.h"
#include "coop/dev/drill_ground.h"  // Settle, Stable, Quiet, Dist
#include "coop/dev/drill_marker.h"
#include "coop/dev/drill_reds.h"
#include "coop/dev/drill_waits.h"
#include "coop/element/registry.h"
#include "coop/interactables/physmods_panels.h"  // DeskHot
#include "coop/interactables/physmods_sync.h"    // PlugCalls
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/puppet_drive.h"
#include "coop/player/remote_player.h"
#include "coop/props/hand_give.h"
#include "coop/props/prop_element_tracker.h"
#include "coop/props/prop_hold.h"
#include "coop/props/prop_syncer_host.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/explosion_recipe.h"
#include "coop/world/explosion_request.h"
#include "coop/world/explosion_sync.h"
#include "desk_blast_drill_detail.h"
#include "physmods_drill_detail.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/desk/console_desk.h"
#include "ue_wrap/desk/phys_mods.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/world/game_rules.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <iterator>
#include <memory>

namespace coop::dev::desk_blast_drill {
namespace {

namespace DM = coop::dev::drill_marker;
namespace DG = coop::dev::drill_ground;
namespace RV = coop::rig_verdict;
namespace E  = ue_wrap::engine;
namespace PD = coop::dev::physmods_drill::detail;
namespace RC = coop::explosion_recipe;
using namespace detail;

constexpr const char* kTag = "desk-blast";
constexpr uint64_t kActMs = 60000;    // a guest's word or an outcome; INVALID only
constexpr uint64_t kWalkMs = 400000;  // a word with a walk in it; INVALID only
constexpr uint64_t kJoinMs = 600000;  // the two guests' boot and join; INVALID only
constexpr uint64_t kQuietMs = 2000;   // the counts stood still this long: no further touch came
constexpr uint64_t kRoundMs = 250;    // between two rounds of counts
constexpr float kPlaceCm = 200.f;     // an accepted blast's place, from where the guest stood
constexpr uint32_t kNear = 15, kFar = 20, kAway = 45;  // guest 1's stand from a slot, in tenths of a metre
constexpr float kHostStandCm = 300.f, kHostSideCm = 200.f;  // the host's own stand from E, clear of guest 1's
constexpr float kFeetCm = 70.f;       // the module at the host's feet, on the side away from the desk
// The places at its feet in turn, in degrees from straight away: the floor there has loose props a module can end under.
constexpr float kFeetDeg[] = {0.f, 40.f, -40.f, 80.f, -80.f};
constexpr float kAboveCm = 200.f;     // a module the host plugs itself is made this far above its slot, out of its trigger
constexpr const char* kStill = "every ask to be judged and the counts to stand still for 2 s";

constexpr const char* kRedNames[] = {"desk_blast_off", "desk_touch_off", "module_hand_keep"};

enum class Step : uint8_t { Join, Press, Use, Drop, Throw, FallIn, HostTake, Count };
constexpr const char* kSteps[] = {"the guests' join", "the press on A", "the use from the hand on B", "the drop before C",
                                  "the throw at D", "a module that falls in at E", "the host takes it up and puts it to E"};
static_assert(std::size(kSteps) == static_cast<size_t>(Step::Count), "one name a step");

enum class Phase : uint8_t { Cold, Stage, On, Mark, Acted, Settle };

// What one guest last reported.
struct Reported {
    int pending = 0;  // words sent that it has not done
    bool redsIn = false;
    uint32_t reds = 0, flags = 0, asks = 0, dissolved = 0, blasts = 0;
    uint8_t hand = 0, seenSlot = 0, seen = 0xFF;
    int carried = 0;
    int16_t at[3] = {};  // where it stood when it last acted, from the step's slot, in cm
};

// What the host has counted since the session began.
struct HostCounts {
    uint64_t accepted = 0;  // blasts asked for and accepted at a sender's body
    uint64_t refused[static_cast<int>(coop::explosion_request::Refusal::Count)] = {};
    uint32_t captured = 0;               // every explosion the host's game ran
};

// One round's counts since the mark: the step is judged when two rounds 2 s apart read the same.
struct Tally {
    uint32_t asks = 0, accepted = 0, refused = 0, captured = 0, one = 0, two = 0;
    int modules = 0, byte = 0, seenOne = 0, seenTwo = 0;
    bool operator==(const Tally&) const = default;
};

struct Run {
    bool started = false, ended = false, clientStarted = false, cold = false;
    uint32_t read = 0;
    Step step = Step::Join;
    Phase phase = Phase::Cold;
    int sub = 0;
    uint64_t deadline = 0, sentAt = 0, changedAt = 0;
    const char* waiting = "";
    Reported c[3];  // the two guests' slots, 1 and 2
    coop::dev::DrillReds reds{"DESK-BLAST", kRedNames, std::size(kRedNames)};
    // the step's own
    HostCounts mark;
    Tally last;
    int before = 0;               // modules counted before the act
    uint8_t filled = 0;           // the type A holds for the press
    ue_wrap::CachedObjRef module;  // the module set down for guest 1 to grip
    DG::Settle settle;
    Getup getup;
    coop::dev::DeskStand walk{"DESK-BLAST"};  // the host's own walk and grab
    std::unique_ptr<coop::director::AimedGrab> grab;
    size_t feet = 0;  // the place at the host's feet, by kFeetDeg
};
Run g;
coop::net::Session* g_session = nullptr;
coop::dev::DrillWaits g_waits{"DESK-BLAST"};

uint64_t Now() { return ::GetTickCount64(); }
const char* Name() { return kSteps[static_cast<size_t>(g.step)]; }
void* Me() { return coop::players::Registry::Get().Local(); }

// The host's own waits. A late one says where the run stands.
void Waits(const char* why) {
    g.waiting = why;
    if (g_waits.For(why))
        UE_LOGI("[DESK-BLAST] at '%s', phase %u, sub %d: words open %d and %d; since the mark the guests asked %u and %u, "
                "accepted %u, refused %u, the host ran %u, the guests saw %u and %u", Name(),
                static_cast<unsigned>(g.phase), g.sub, g.c[1].pending, g.c[2].pending, g.c[1].asks, g.c[2].asks,
                g.last.accepted, g.last.refused, g.last.captured, g.c[1].blasts, g.c[2].blasts);
}

// The run's one verdict, and the word that ends the guests.
void End(RV::Outcome o, const char* fmt, ...) {
    if (g.ended) return;
    char text[400] = {};
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(text, sizeof(text), fmt, args);
    va_end(args);
    RV::Say(kTag, o, "%s", text);
    Say(*g_session, Word::Ended, 0);
    g.walk.Cancel();
    if (PD::Grip(Me())) coop::director::CallOnPlayer(Me(), L"dropGrabObject");
    if (g.cold) TurnDeskOn();
    g.cold = false;
    g.getup.Give(Me());
    g.ended = true;
}

void NotMeasured(const char* fmt, ...) {
    char text[320] = {};
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(text, sizeof(text), fmt, args);
    va_end(args);
    End(RV::Outcome::Invalid, "%s, not measured: %s", Name(), text);
}

// A step's one check. `explains`: the reds whose damage a failure like this is.
void Judge(uint32_t explains, bool ok, const char* text) {
    switch (g.reds.Check(Name(), explains, ok, text)) {
    case coop::dev::DrillReds::Result::Fail: End(RV::Outcome::Fail, "%s: %s", Name(), text); return;
    case coop::dev::DrillReds::Result::AllSeen:
        End(RV::Outcome::Fail, "every red was seen (%s); the last, %s: %s", g.reds.List(g.reds.armed).c_str(), Name(),
            text);
        return;
    default: return;
    }
}

void Arm(uint64_t boundMs) { g.deadline = Now() + boundMs; }
bool Ready() { return !g.c[1].pending && !g.c[2].pending; }

// A round of counts arms no bound of its own: the rounds of a step share the one its settle began with.
void Send(int slot, Word word, uint32_t value) {
    ++g.c[slot].pending;
    if (word != Word::Report) {
        g_waits.Over();
        const bool walks = word == Word::Stand || word == Word::Press || word == Word::Use || word == Word::Drop ||
                           word == Word::Throw;
        Arm(walks ? kWalkMs : kActMs);
    }
    SayTo(*g_session, slot, word, value);
}

void SendBoth(Word word, uint32_t value) {
    Send(1, word, value);
    Send(2, word, value);
}

uint32_t At(int slot, uint32_t high) { return static_cast<uint32_t>(slot) | (high << 8); }

// The slot a step acts on.
int StepSlot() {
    switch (g.step) {
    case Step::Use: return PD::kB;
    case Step::Drop: return PD::kC;
    case Step::Throw: return PD::kD;
    case Step::FallIn:
    case Step::HostTake: return PD::kE;
    default: return PD::kA;
    }
}

// An act of guest 1 that blasts it.
bool GuestBlasts() {
    return g.step == Step::Press || g.step == Step::Use || g.step == Step::Drop || g.step == Step::Throw;
}

// Every module there is: the desk's and radar's slots, this world's module actors, the host's hand and bag, each guest's.
int Modules() {
    return PD::FilledSlots() + static_cast<int>(PD::WorldModules().size()) + PD::Carried() + g.c[1].carried +
           g.c[2].carried;
}

HostCounts ReadHost() {
    constexpr int kSelf = static_cast<int>(RC::RequestKind::Self) - 1;
    const auto asked = coop::explosion_request::GetCounters();
    HostCounts c;
    c.accepted = asked.requestsAccepted[kSelf];
    std::copy(std::begin(asked.refused), std::end(asked.refused), c.refused);
    c.captured = coop::explosion_sync::GetCounters().captured;
    return c;
}

// The first reason an ask was refused for since the mark, or null.
const char* RefusedFor(const HostCounts& now) {
    for (size_t i = 0; i < std::size(now.refused); ++i)
        if (now.refused[i] != g.mark.refused[i])
            return coop::explosion_request::RefusalName(static_cast<coop::explosion_request::Refusal>(i));
    return nullptr;
}

Tally ReadTally() {
    const HostCounts now = ReadHost();
    Tally t;
    t.asks = g.c[1].asks + g.c[2].asks;
    t.accepted = static_cast<uint32_t>(now.accepted - g.mark.accepted);
    for (size_t i = 0; i < std::size(now.refused); ++i) t.refused += static_cast<uint32_t>(now.refused[i] - g.mark.refused[i]);
    t.captured = now.captured - g.mark.captured;
    t.one = g.c[1].blasts;
    t.two = g.c[2].blasts;
    t.modules = Modules();
    t.byte = PD::SlotByte(StepSlot());
    t.seenOne = g.c[1].seenSlot == StepSlot() ? g.c[1].seen : -1;
    t.seenTwo = g.c[2].seenSlot == StepSlot() ? g.c[2].seen : -1;
    return t;
}

// ---- staging (the desk cold) ---------------------------------------------------------------------------------------
bool Body(int slot, ue_wrap::FVector& at) {
    coop::RemotePlayer& rp = coop::puppet_drive::Puppet(slot);
    if (rp.valid() && E::TryGetActorLocation(rp.GetActor(), at)) return true;
    NotMeasured("the host has no body of guest %d to set a module down at", slot);
    return false;
}

bool EnsureEmpty(int slot) {
    if (PD::SlotByte(slot) > 0) PD::PressSlot(slot, Me());
    if (PD::SlotByte(slot) == 0) return true;
    NotMeasured("slot %d could not be emptied", slot);
    return false;
}

bool EnsureFilled(int slot, uint8_t type) {
    ue_wrap::FVector at{};
    if (PD::SlotByte(slot) == 0 && PD::SlotAt(slot, at)) {
        at.Z += kAboveCm;
        PD::PlugModuleInto(PD::MakeModule(type, at), slot, Me());
    }
    if (PD::SlotByte(slot) > 0) return true;
    NotMeasured("slot %d could not be filled", slot);
    return false;
}

// A module of `type` for the guest's hand when it holds none, and the word it is done with once it holds one.
void HandTo(int slot, uint8_t type) {
    ue_wrap::FVector at{};
    if (!g.c[slot].hand) {
        if (!Body(slot, at)) return;
        coop::hand_give::Give(static_cast<uint8_t>(slot), PD::MakeModule(type, at), coop::hand_give::Into::Hand);
    }
    Send(slot, Word::Hand, At(StepSlot(), 0));
}

// A module of `type` set down at guest 1's body, for it to grip.
void SetDown(uint8_t type) {
    ue_wrap::FVector at{};
    if (Body(1, at)) g.module.Set(PD::MakeModule(type, at));
}

// True when the module lies still and no guest holds or syncs it: only what the host knows of who moved it last is left.
bool Lies(void* module) {
    if (coop::prop_hold::WhoHolds(module, 0) != coop::prop_hold::Holder::None) return false;
    const coop::element::ElementId eid = coop::prop_element_tracker::GetPropElementIdForActor(module);
    for (int slot = 1; eid != coop::element::kInvalidId && slot <= 2; ++slot)
        if (coop::prop_syncer_host::AuthorsOrJustDid(static_cast<uint32_t>(eid), static_cast<uint8_t>(slot)))
            return false;
    ue_wrap::FVector at{};
    return E::TryGetActorLocation(module, at) && DG::Stable(g.settle, at, DG::Quiet(module));
}

// The host's own stage: it walks to a stand of its own, the module that fell in is set down at its feet on the side away
// from the desk, so the grip takes it clear of every slot, and it takes the module up as a player does. A hand item would
// be a new actor; the grip keeps the one a guest moved last.
bool StageHostTake() {
    void* const me = Me();
    void* const module = g.module.Get();
    if (!module || PD::SlotByte(PD::kE) != 0) {
        NotMeasured("the module that fell in is gone, or slot E is not empty");
        return false;
    }
    if (g.sub == 0) {
        Arm(kWalkMs);
        g.sub = 1;
    }
    if (g.sub == 1) {
        const auto state = g.walk.Tick(me, PD::kE, kHostStandCm, kHostSideCm);
        if (state == coop::dev::DeskStand::State::Failed) NotMeasured("the host's walk: %s", g.walk.Why());
        if (state != coop::dev::DeskStand::State::There) {
            Waits("the host's walk to its stand");
            return false;
        }
        ue_wrap::FVector at{}, mine{};
        if (!PD::SlotAt(PD::kE, at) || !E::TryGetActorLocation(me, mine)) return false;
        const float dx = mine.X - at.X, dy = mine.Y - at.Y, len = std::sqrt(dx * dx + dy * dy);
        const float turn = kFeetDeg[g.feet] * 0.01745329f, c = std::cos(turn), s = std::sin(turn);
        if (len < 1.f || !E::SetActorLocation(module, ue_wrap::FVector{mine.X + (dx * c - dy * s) / len * kFeetCm,
                                                                       mine.Y + (dx * s + dy * c) / len * kFeetCm,
                                                                       mine.Z})) {
            NotMeasured("the module was not set down at the host's feet");
            return false;
        }
        DG::Restart(g.settle);
        Arm(kActMs);
        g.sub = 2;
        return false;
    }
    if (!g.grab) {
        if (!Lies(module)) {
            Waits("the module at the host's feet to lie still");
            return false;
        }
        if (!coop::director::InSight(me, E::GetCameraLocation(), module)) {
            UE_LOGI("[DESK-BLAST] the module at the host's feet, %.0f degrees round, is under something", kFeetDeg[g.feet]);
            if (++g.feet < std::size(kFeetDeg)) {
                g.sub = 1;
                return false;
            }
            NotMeasured("the module lay in the host's sight at none of %zu places at its feet", std::size(kFeetDeg));
            return false;
        }
        g.grab = std::make_unique<coop::director::AimedGrab>(me, module);
    }
    const coop::director::GrabState state = g.grab->Tick();
    if (state == coop::director::GrabState::Failed) NotMeasured("the host's grab: %s", g.grab->Why());
    if (state != coop::director::GrabState::Grabbed) {
        Waits("the module in the host's grip");
        return false;
    }
    return true;
}

// Each step's stage, run while no guest's word is open: true once its scene stands.
bool Stage() {
    if (g.step == Step::HostTake) return StageHostTake();
    const int sub = g.sub++;
    switch (g.step) {
    case Step::Press:
        if (sub != 0) return true;
        if (!EnsureFilled(PD::kA, PD::Type(0))) return false;
        g.filled = static_cast<uint8_t>(PD::SlotByte(PD::kA));
        Send(1, Word::Stand, At(PD::kA, kNear));
        return false;
    case Step::Use:
    case Step::Drop:
        if (sub != 0) return true;
        if (EnsureEmpty(StepSlot())) HandTo(1, PD::Type(g.step == Step::Use ? 1 : 2));
        return false;
    case Step::Throw:
    case Step::FallIn:
        if (sub == 0) {
            if (EnsureEmpty(StepSlot()))
                Send(1, Word::Stand, At(StepSlot(), g.step == Step::Throw ? kFar : kAway));
            return false;
        }
        SetDown(PD::Type(g.step == Step::Throw ? 3 : 4));
        return true;
    default:
        return true;
    }
}

// ---- the act -------------------------------------------------------------------------------------------------------
// The module put before E by the host: the slot's own touch runs inside the move, or the step says nothing.
void PutToE(void* module) {
    const uint32_t calls = coop::physmods_sync::dev::PlugCalls(PD::kE);
    if (!PD::PutBefore(module, PD::kE) || coop::physmods_sync::dev::PlugCalls(PD::kE) == calls)
        NotMeasured("the host's copy put before E never touched it");
}

void Act() {
    switch (g.step) {
    case Step::Press: Send(1, Word::Press, At(PD::kA, 0)); return;
    case Step::Use: Send(1, Word::Use, At(PD::kB, 0)); return;
    case Step::Drop: Send(1, Word::Drop, At(PD::kC, 0)); return;
    case Step::Throw: Send(1, Word::Throw, At(PD::kD, PD::Type(3))); return;
    case Step::FallIn: Send(1, Word::Grab, At(PD::kE, PD::Type(4))); return;
    case Step::HostTake:
        Arm(kActMs);
        // Ticks have passed since the grip (the guests' words): the host knows the module as its own by now.
        if (!g.module.Get() || PD::Grip(Me()) != g.module.Get())
            return NotMeasured("the module left the host's grip before it was put to E");
        return PutToE(g.module.Get());
    default: return;
    }
}

// What follows the act's word: a module guest 1 let go and the host put before the slot, the host's player on its feet.
bool Acted() {
    if (g.step == Step::HostTake) {
        bool down = false, dead = false;
        if (E::ReadMainPlayerRagdollState(Me(), down, dead) && !down) return true;
        Waits("the host's player to be on its feet");
        return false;
    }
    if (g.step != Step::FallIn) return true;
    void* const module = g.module.Get();
    if (!module) {
        NotMeasured("the module set down for guest 1 is gone");
        return false;
    }
    if (g.sub == 0) {
        if (coop::prop_hold::WhoHolds(module, 0) == coop::prop_hold::Holder::None) {
            Waits("guest 1's hold of the module to reach the host");
            return false;
        }
        DG::Restart(g.settle);
        Send(1, Word::LetGo, At(PD::kE, 0));
        g.sub = 1;
        return false;
    }
    if (!Lies(module)) {
        Waits("the module guest 1 let go to lie still, held and synced by nobody");
        return false;
    }
    PutToE(module);
    return !g.ended;
}

// ---- the check -----------------------------------------------------------------------------------------------------
void JudgeStep(const Tally& t) {
    const int slot = StepSlot();
    const uint32_t asked = g.c[1].asks, other = g.c[2].asks, a = t.accepted, x = t.captured;
    const int want = g.step == Step::Press ? g.filled : 0;
    const int delta = t.modules - g.before;
    const bool slotOk = t.byte == want && t.seenOne == want && t.seenTwo == want;  // a desk that is on takes no module
    const bool shown = t.one == x && t.two == x;
    const bool rest = slotOk && !delta && !other && shown && !t.refused;  // what no red arm breaks
    bool counts = false;
    uint32_t explains = 0;
    switch (g.step) {
    case Step::Press:
    case Step::Use:
    case Step::Drop:
    case Step::Throw:
        counts = (g.step == Step::Drop || g.step == Step::Throw ? asked >= 1 : asked == 1 && a == 1) && x == a;
        explains = (asked == 0 ? kRedBlast : 0) | (x > a ? kRedTouch : 0);
        break;
    case Step::FallIn:
        counts = asked == 0 && a == 0 && x == 0;
        explains = x > a ? kRedTouch : 0;
        break;
    case Step::HostTake:
        // The host's knock-down drops the module at the slot, and each further touch blasts too, as in the game.
        counts = asked == 0 && a == 0 && x >= 1;
        explains = x == 0 ? kRedKeep : 0;
        break;
    default:
        return;
    }
    // The guest's blast: its sender, the desk's class, and its place from where the guest said it stood.
    bool placed = true;
    const auto last = coop::explosion_request::GetCounters().lastAccepted;
    float off = -1.f;
    if (GuestBlasts() && a) {
        ue_wrap::FVector at{};
        if (PD::SlotAt(slot, at))
            off = DG::Dist(ue_wrap::FVector{last.at[0], last.at[1], last.at[2]},
                           ue_wrap::FVector{at.X + g.c[1].at[0], at.Y + g.c[1].at[1], at.Z + g.c[1].at[2]});
        placed = last.slot == 1 && last.srcClass == RC::SrcClassOf(ue_wrap::explosion_source::Kind::Desk) && off >= 0.f &&
                 off <= kPlaceCm;
    }
    char text[320] = {};
    std::snprintf(text, sizeof(text),
                  "guest 1 asked %u (dissolved %u), accepted %u, refused %u (%s), the host ran %u, the guests saw %u and %u, guest "
                  "2 asked %u; slot %d holds %d (want %d, shown %d and %d); modules %+d; the last accepted blast: slot %u class %u, "
                  "%.0f cm from the guest", asked, g.c[1].dissolved, a, t.refused,
                  t.refused ? RefusedFor(ReadHost()) : "none", x, t.one, t.two, other, slot, t.byte, want,
                  t.seenOne, t.seenTwo, delta, last.slot, last.srcClass, off);
    Judge(rest ? explains : 0, counts && rest && placed, text);
}

// ---- the run -------------------------------------------------------------------------------------------------------
void Read() {
    while (g.read < DM::Count(DM::Tag::kDeskBlast)) {
        const uint32_t t = DM::TokenAt(DM::Tag::kDeskBlast, g.read++);
        const uint32_t slot = (t >> 16) & 0xFFu, value = t & 0xFFFFu;
        if (slot < 1 || slot > 2) continue;
        Reported& c = g.c[slot];
        switch (static_cast<Word>(t >> 24)) {
        case Word::Reds: c.redsIn = true; c.reds = value; break;
        case Word::Asks: c.asks = value; break;
        case Word::Dissolved: c.dissolved = value; break;
        case Word::Blasts: c.blasts = value; break;
        case Word::Byte: c.seenSlot = static_cast<uint8_t>(value >> 8); c.seen = static_cast<uint8_t>(value); break;
        case Word::Tally: c.hand = static_cast<uint8_t>(value >> 8); c.carried = static_cast<int>(value & 0xFFu); break;
        case Word::AtX: c.at[0] = static_cast<int16_t>(value); break;
        case Word::AtY: c.at[1] = static_cast<int16_t>(value); break;
        case Word::AtZ: c.at[2] = static_cast<int16_t>(value); break;
        case Word::Done:
            c.flags = value;
            if (c.pending) --c.pending;
            break;
        case Word::Stuck: NotMeasured("guest %u could not go on at word %u; its log names why", slot, value); break;
        default: break;
        }
    }
}

void Next() {
    g.step = static_cast<Step>(static_cast<int>(g.step) + 1);
    g.phase = Phase::Cold;
    g.sub = 0;
    if (g.step != Step::Count) return;
    const uint32_t unseen = g.reds.armed & ~g.reds.seen;
    if (unseen)
        End(RV::Outcome::Invalid, "the red '%s' was not seen", g.reds.List(unseen).c_str());
    else
        End(RV::Outcome::Pass, "every step held and the modules stayed as many as they were");
}

void Join(coop::net::Session& s) {
    if (!s.IsSlotWorldReady(1) || !s.IsSlotWorldReady(2)) return Waits("both guests' worlds to be ready");
    if (!g.c[1].redsIn || !g.c[2].redsIn) return Waits("both guests' first word");
    const bool red = coop::config::ResolveFlag(coop::config_registry::rows::desk_touch_off);
    const bool keep = coop::config::ResolveFlag(coop::config_registry::rows::module_hand_keep);
    g.reds.armed = (red ? kRedTouch : 0) | (keep ? kRedKeep : 0) | g.c[1].reds | g.c[2].reds;
    UE_LOGI("[DESK-BLAST] red arms: %s", g.reds.armed ? g.reds.List(g.reds.armed).c_str() : "none");
    Next();
}

void RunPhase() {
    switch (g.phase) {
    case Phase::Cold:
        if (g.sub == 0) {
            g.cold = true;
            PD::KeepDeskCold();
            SendBoth(Word::Cold, At(StepSlot(), 0));
            g.sub = 1;
            return;
        }
        g.phase = Phase::Stage;
        g.sub = 0;
        return;
    case Phase::Stage:
        if (g.sub == 0) Arm(kActMs);
        if (!Stage() || g.ended) return;
        g.phase = Phase::On;
        g.sub = 0;
        return;
    case Phase::On:
        if (g.sub == 0) {
            g.cold = false;
            TurnDeskOn();
            SendBoth(Word::On, At(StepSlot(), 0));
            g.sub = 1;
            return;
        }
        if (!coop::physmods_panels::DeskHot()) return NotMeasured("the host's desk does not read hot");
        for (int i = 1; i <= 2; ++i)
            if (!(g.c[i].flags & kHot)) return NotMeasured("guest %d's desk does not read hot", i);
        g.phase = Phase::Mark;
        g.sub = 0;
        return;
    case Phase::Mark:
        if (g.sub == 0) {
            SendBoth(Word::Mark, At(StepSlot(), 0));
            g.sub = 1;
            return;
        }
        if (g.step != Step::HostTake && NearDesk(Me()))
            return NotMeasured("the host stands within 400 cm of a desk slot, or its place did not read");
        if (g.c[2].flags & kNearDesk)
            return NotMeasured("guest 2 stands within 400 cm of a desk slot, or its place did not read");
        g.mark = ReadHost();
        g.before = Modules();
        g.last = Tally{};
        Act();
        if (g.ended) return;
        g.phase = Phase::Acted;
        g.sub = 0;
        return;
    case Phase::Acted:
        if (!Acted() || g.ended) return;
        g.phase = Phase::Settle;
        g.sub = 0;
        g.changedAt = 0;
        Arm(kActMs);
        return;
    case Phase::Settle: {
        if (g.sub == 0) {
            if (Now() - g.sentAt < kRoundMs) return;
            SendBoth(Word::Report, At(StepSlot(), 0));
            g.sentAt = Now();
            g.sub = 1;
            return;
        }
        // Both guests' round is in: one tally of it.
        g.sub = 0;
        const Tally t = ReadTally();
        if (!g.changedAt || !(t == g.last)) {
            g.last = t;
            g.changedAt = Now();
        }
        // A refused ask is decided, and no more can change it. A blast the host ran goes to the guests on the lane the
        // rounds go by: one still not shown when the rounds have read the same for 2 s is not on its way.
        if (t.refused && !coop::physmods_panels::DeskHot()) return NotMeasured("the host's desk went off before it judged");
        if (t.refused || (t.accepted == t.asks && Now() - g.changedAt >= kQuietMs)) {
            JudgeStep(t);
            if (!g.ended) Next();
            return;
        }
        Waits(kStill);
        return;
    }
    }
}

void HostTick(coop::net::Session& s) {
    Read();
    if (g.ended) return;
    if (g.step != Step::Join && (!s.IsSlotConnected(1) || !s.IsSlotConnected(2))) return NotMeasured("a guest left");
    if (Now() > g.deadline)
        return NotMeasured("no event in time, waiting for %s (asked %u, accepted %u, the host ran %u, shown %u and %u)",
                           g.waiting, g.last.asks, g.last.accepted, g.last.captured, g.last.one, g.last.two);
    if (g.step == Step::Join) return Join(s);
    if (!Ready())
        return Waits(g.phase == Phase::Settle ? kStill
                     : !g.c[1].pending        ? "guest 2's word"
                     : !g.c[2].pending        ? "guest 1's word"
                                              : "both guests' words");
    RunPhase();
}

}  // namespace

namespace detail {

uint32_t Token(Word word, int senderSlot, uint32_t value) {
    return (static_cast<uint32_t>(word) << 24) | ((static_cast<uint32_t>(senderSlot) & 0xFFu) << 16) | (value & 0xFFFFu);
}

void Say(coop::net::Session& s, Word word, uint32_t value) {
    const int me = s.role() == coop::net::Role::Host ? 0
                       : static_cast<int>(coop::players::Registry::Get().LocalPeerId());
    DM::Send(s, DM::Tag::kDeskBlast, Token(word, me, value));
}

void SayTo(coop::net::Session& s, int slot, Word word, uint32_t value) {
    DM::SendToSlot(s, slot, DM::Tag::kDeskBlast, Token(word, 0, value));
}

bool NearDesk(void* player) {
    constexpr float kClearCm = 400.f;
    ue_wrap::FVector mine{}, at{};
    if (!player || !E::TryGetActorLocation(player, mine)) return true;
    for (int slot = 0; slot < ue_wrap::phys_mods::kSlots; ++slot)
        if (!PD::SlotAt(slot, at) || DG::Dist(at, mine) < kClearCm) return true;
    return false;
}

void TurnDeskOn() {
    namespace R = ue_wrap::reflection;
    ue_wrap::game_rules::Snapshot rules;
    bool on = false, read = false;
    if (ue_wrap::game_rules::ReadLocal(rules) && rules.savedValid)
        for (const auto& rule : rules.saved)
            if (rule.key == "enableColdSwapUpgrades") {
                read = true;
                on = rule.bval;
            }
    if (!read) return UE_LOGW("[DESK-BLAST] the save's cold swap rule did not read: the desk's switch stays as it is");
    void* const desk = ue_wrap::console_desk::Instance();
    int32_t off = -1;
    uint8_t mask = 0;
    if (!desk || !R::FindBoolProperty(R::ClassOf(desk), L"coldswapEnabled", off, mask)) return;
    uint8_t& b = reinterpret_cast<uint8_t*>(desk)[off];
    b = static_cast<uint8_t>(on ? b | mask : b & ~mask);
    UE_LOGI("[DESK-BLAST] the desk's cold swap switch is back at what the save's rule says: %d (hot=%d)", on ? 1 : 0,
            coop::physmods_panels::DeskHot() ? 1 : 0);
}

void Getup::Take(void* player) {
    if (taken || !player || !E::ReadMainPlayerAutoRagdollGetup(player, was)) return;
    taken = E::SetMainPlayerAutoRagdollGetup(player, true);
    UE_LOGI("[DESK-BLAST] this player gets up by itself for the run (was %d, set=%d)", was ? 1 : 0, taken ? 1 : 0);
}

void Getup::Give(void* player) {
    if (taken && player) E::SetMainPlayerAutoRagdollGetup(player, was);
    taken = false;
}

}  // namespace detail

bool IsEnabled() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::desk_blast_drill);
    return s;
}

void Tick(coop::net::Session* session) {
    if (!IsEnabled() || !session || !session->running()) return;
    g_session = session;
    if (session->role() != coop::net::Role::Host) {
        if (!session->connected()) return;
        if (!g.clientStarted) {
            g.clientStarted = true;
            DM::Enable();
            GuestReset(DM::Count(DM::Tag::kDeskBlast));
        }
        GuestTick(*session);
        return;
    }
    if (g.ended) return;
    if (g.cold) PD::KeepDeskCold();
    if (!coop::host_world_settle::Settled()) return Waits("the host's world to settle");
    if (!Me() || !ue_wrap::phys_mods::EnsureResolved() || !ue_wrap::console_desk::Instance())
        return Waits("the host's body and desk");
    if (!g.started) {
        g.started = true;
        DM::Enable();
        g.read = DM::Count(DM::Tag::kDeskBlast);
        g.getup.Take(Me());
        Arm(kJoinMs);
        if (!PD::TakePlatesOff()) return NotMeasured("the desk's back plates did not come off");
    }
    HostTick(*session);
}

void OnDisconnect() {
    if (!IsEnabled()) return;
    GuestReset(0);
    if (g.cold) TurnDeskOn();
    g.walk.Cancel();
    g.getup.Give(Me());
    g = Run{};
    g_session = nullptr;
}

}  // namespace coop::dev::desk_blast_drill

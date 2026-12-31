// coop/dev/physmods_drill.cpp -- see coop/dev/physmods_drill.h. The host's script: its steps, the count of every module
// after each, the red arms and the one verdict. The clients' half is physmods_drill_guest.cpp, the reads and the staging
// physmods_drill_world.cpp.

#include "coop/dev/physmods_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_ground.h"  // Settle, Stable, Quiet
#include "coop/dev/drill_marker.h"
#include "coop/dev/drill_waits.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/puppet_drive.h"
#include "coop/player/remote_player.h"
#include "coop/props/hand_give.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/rig_verdict.h"
#include "physmods_drill_detail.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/desk/console_desk.h"
#include "ue_wrap/desk/phys_mods.h"
#include "ue_wrap/engine/engine.h"

#include <windows.h>

#include <cstdarg>
#include <cstdio>
#include <iterator>
#include <string>

namespace coop::dev::physmods_drill {
namespace {

namespace DM = coop::dev::drill_marker;
namespace DG = coop::dev::drill_ground;
namespace RV = coop::rig_verdict;
namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
using namespace detail;

constexpr const char* kTag = "modules";
constexpr uint64_t kActMs = 60000;      // a client's word or an outcome; INVALID only
constexpr uint64_t kWalkMs = 400000;    // a walk to a stand, by either side of the desk; INVALID only
constexpr uint64_t kJoinMs = 600000;    // the two clients' boot and join, and the rejoin; INVALID only
constexpr uint32_t kNear = 15, kFar = 20;  // a client's stand from a slot, in tenths of a metre
constexpr float kAboveCm = 200.f;       // a module the host plugs itself is made this far above its slot, out of its trigger

constexpr const char* kRedNames[] = {"module_end_off", "module_make_off", "module_birth_touch", "module_ask_off",
                                     "module_guard_off"};

enum class Step : uint8_t { Solo, Join, Stand, Use, Carry, Drop, Throw, TakeOne, UseBoth, TakeBoth, HostUse, HostTake, Radar,
                            Rejoin, Count };
constexpr const char* kSteps[] = {"the host alone", "the clients' join", "the stand at the desk", "use from the hand on A",
                                  "carry into B", "drop onto C", "throw at D", "take A out", "both use on A",
                                  "both take A out", "the host uses on E", "the host takes E out",
                                  "use from the hand on the radar", "F changed and a rejoin"};
static_assert(std::size(kSteps) == static_cast<size_t>(Step::Count), "one name a step");

// A step runs: its stage, the counts before, its act, the outcome's event, the counts after and its one check. One that
// could not be measured is given up: the clients drop their words and empty their hands, and the next step starts.
enum class Phase : uint8_t { Stage, Before, Acted, After, GivenUp };

// What one client last reported.
struct Client {
    int pending = 0;  // words sent that it has not done
    bool giving = false;  // told to give up its words: what it reports until its answer belongs to them
    bool redsIn = false;
    uint32_t reds = 0, sounds = 0, canon = 0, flags = 0;
    uint8_t hand = 0, seenSlot = 0, seen = 0xFF;
    int carried = 0;
};

struct Run {
    bool started = false, ended = false, clientStarted = false;
    uint32_t read = 0;
    Step step = Step::Solo;
    Phase phase = Phase::Stage;
    int sub = 0;
    uint64_t deadline = 0;
    Client c[3];  // the two clients' slots, 1 and 2
    uint32_t armed = 0, seen = 0;
    std::string unmeasured;  // the steps given up, by name
    // the step's own
    int before = 0;                 // modules counted before the act
    uint8_t held[3] = {};           // the types in the peers' hands, the host's at 0
    uint32_t sounds[3] = {};
    int carried[3] = {};
    ue_wrap::CachedObjRef thrown;   // the module set down to be thrown
    DG::Settle settle;
    int gone = 0;                   // the client that left to rejoin
    uint8_t changed = 0;            // the type F was given while it was away
};
Run g;
coop::net::Session* g_session = nullptr;

const char* Name() { return kSteps[static_cast<size_t>(g.step)]; }
void* Me() { return coop::players::Registry::Get().Local(); }

coop::dev::DrillWaits g_waits{"MODULES-DRILL"};

// The host's own waits. A late one says where the run stands.
void Waits(const char* why) {
    if (g_waits.For(why))
        UE_LOGI("[MODULES-DRILL] at '%s', phase %u, sub %d: words open %d and %d, the slots read A %d B %d C %d D %d E %d "
                "F %d R %d", Name(), static_cast<unsigned>(g.phase), g.sub, g.c[1].pending, g.c[2].pending, SlotByte(kA),
                SlotByte(kB), SlotByte(kC), SlotByte(kD), SlotByte(kE), SlotByte(kF), SlotByte(kR));
}

std::string RedList(uint32_t reds) {
    std::string names;
    for (size_t i = 0; i < std::size(kRedNames); ++i)
        if (reds & (1u << i)) names += (names.empty() ? "" : ", ") + std::string(kRedNames[i]);
    return names;
}

// The run's one verdict, and the word that ends the clients.
void End(RV::Outcome o, const char* fmt, ...) {
    if (g.ended) return;
    char text[400] = {};
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(text, sizeof(text), fmt, args);
    va_end(args);
    RV::Say(kTag, o, "%s", text);
    Say(*g_session, Word::Ended, 0);
    g.ended = true;
}

// A step that measured nothing. The run goes on with the next unless `last` (what the steps behind it need is missing),
// nothing stands behind it, or a client is gone; the end's verdict is then INVALID and names every such step.
void NotMeasured(bool last, const char* fmt, ...) {
    if (g.ended) return;
    char text[320] = {};
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(text, sizeof(text), fmt, args);
    va_end(args);
    UE_LOGW("[MODULES-DRILL] %s, not measured: %s", Name(), text);
    g.unmeasured += (g.unmeasured.empty() ? "" : ", ") + std::string(Name());
    if (last || g.phase == Phase::GivenUp || g.step == Step::Rejoin || !g_session->IsSlotConnected(1) ||
        !g_session->IsSlotConnected(2)) {
        End(RV::Outcome::Invalid, "not measured: %s; the last: %s", g.unmeasured.c_str(), text);
        return;
    }
    g_waits.Over();
    for (int i = 1; i <= 2; ++i) {
        g.c[i].giving = true;
        g.c[i].pending = 1;
        SayTo(*g_session, i, Word::Abandon, 0);
    }
    g.phase = Phase::GivenUp;
    g.sub = 0;
    g.deadline = ::GetTickCount64() + kActMs;
}

// A step's one check. `explains`: the reds whose damage a failure like this is. False when the run has ended.
bool Judge(uint32_t explains, bool ok, const char* fmt, ...) {
    if (g.ended) return false;
    char text[320] = {};
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(text, sizeof(text), fmt, args);
    va_end(args);
    UE_LOGI("[MODULES-DRILL] %s, %s: %s", Name(), ok ? "as it must be" : "not as it must be", text);
    if (ok) return true;
    const uint32_t shown = explains & g.armed;
    if (!shown) {
        End(RV::Outcome::Fail, "%s: %s", Name(), text);
        return false;
    }
    g.seen |= shown;
    UE_LOGW("[MODULES-DRILL] FAIL under the red %s, %s: %s", RedList(shown).c_str(), Name(), text);
    if (g.seen != g.armed) return true;
    End(RV::Outcome::Fail, "every red was seen (%s); the last, %s: %s", RedList(g.armed).c_str(), Name(), text);
    return false;
}

void Arm(uint64_t boundMs) { g.deadline = ::GetTickCount64() + boundMs; }
bool Ready() { return !g.c[1].pending && !g.c[2].pending; }

void Send(int slot, Word word, uint32_t value) {
    ++g.c[slot].pending;
    g_waits.Over();
    if (word == Word::Stand) Arm(kWalkMs);
    SayTo(*g_session, slot, word, value);
}

void SendBoth(Word word, uint32_t value) {
    Send(1, word, value);
    Send(2, word, value);
}

uint32_t At(int slot, uint32_t high) { return static_cast<uint32_t>(slot) | (high << 8); }

// Every module there is: the desk's slots, this world's module actors, the host's hand and bag, and each client's.
int Modules() {
    return FilledSlots() + static_cast<int>(WorldModules().size()) + Carried() + g.c[1].carried + g.c[2].carried;
}

// Both clients show `byte` in `slot`, by their last report.
bool Shown(int slot, int byte) {
    for (int i = 1; i <= 2; ++i)
        if (g.c[i].seenSlot != slot || g.c[i].seen != byte) return false;
    return true;
}

// ---- staging -------------------------------------------------------------------------------------------------------
bool Body(int slot, ue_wrap::FVector& at) {
    coop::RemotePlayer& rp = coop::puppet_drive::Puppet(slot);
    if (rp.valid() && E::TryGetActorLocation(rp.GetActor(), at)) return true;
    End(RV::Outcome::Invalid, "%s: the host has no body of client %d to set a module down at", Name(), slot);
    return false;
}

void EnsureEmpty(int slot) {
    if (SlotByte(slot) > 0) PressSlot(slot, Me());
}

void EnsureFilled(int slot, uint8_t type) {
    ue_wrap::FVector at{};
    if (SlotByte(slot) != 0 || !SlotAt(slot, at)) return;
    at.Z += kAboveCm;
    PlugModuleInto(MakeModule(type, at), slot, Me());
}

// A module of `type` for the client's hand when it holds none, and the word it is done with once it holds one.
void HandTo(int slot, uint8_t type) {
    ue_wrap::FVector at{};
    if (!g.c[slot].hand && Body(slot, at))
        coop::hand_give::Give(static_cast<uint8_t>(slot), MakeModule(type, at), coop::hand_give::Into::Hand);
    Send(slot, Word::Hand, 0);
}

void* SetDown(int slot, uint8_t type) {
    ue_wrap::FVector at{};
    return Body(slot, at) ? MakeModule(type, at) : nullptr;
}

// Each step's stage, run while no client's word is open: true once its scene stands.
bool Stage() {
    const int sub = g.sub++;
    switch (g.step) {
    case Step::Stand:
        SendBoth(Word::Stand, At(kA, kNear));
        return true;
    case Step::Use:
        if (sub == 0) { EnsureEmpty(kA); HandTo(1, Type(0)); return false; }
        Send(1, Word::Aim, kA);
        return true;
    case Step::Carry:
        EnsureEmpty(kB);
        SetDown(1, Type(1));
        Send(1, Word::Aim, kB);
        return true;
    case Step::Drop:
        if (sub == 0) { EnsureEmpty(kC); HandTo(1, Type(2)); return false; }
        Send(1, Word::Aim, kC);
        return true;
    case Step::Throw:
        if (sub == 0) { EnsureEmpty(kD); Send(1, Word::Stand, At(kD, kFar)); return false; }
        g.thrown.Set(SetDown(1, Type(3)));
        return true;
    case Step::TakeOne:
        // B is empty: a neighbour the module taken out of A could go into.
        if (sub == 0) { EnsureEmpty(kB); Send(1, Word::Stand, At(kA, kNear)); Send(1, Word::Clear, 0); return false; }
        if (SlotByte(kB) != 0) {
            NotMeasured(false, "B was not empty before A was to be taken");
            return false;
        }
        EnsureFilled(kA, Type(0));
        Send(1, Word::Aim, kA);
        return true;
    case Step::UseBoth:
        if (sub == 0) { EnsureEmpty(kA); HandTo(1, Type(0)); HandTo(2, Type(4)); return false; }
        SendBoth(Word::Aim, kA);
        return true;
    case Step::TakeBoth:
        if (sub == 0) { SendBoth(Word::Clear, 0); return false; }
        EnsureFilled(kA, Type(0));
        SendBoth(Word::Aim, kA);
        return true;
    case Step::HostUse:
        EnsureEmpty(kE);
        if (!HandByte(Me())) {
            EnsureFilled(kF, Type(0));
            PressSlot(kF, Me());
        }
        return true;
    case Step::HostTake:
        EnsureFilled(kE, Type(0));  // the use before may have been given up
        return true;
    case Step::Radar:
        if (sub == 0) {
            if (!RadarType()) {
                NotMeasured(false, "the radar's module types did not read");
                return false;
            }
            EnsureEmpty(kR);
            Send(1, Word::Clear, 0);
            return false;
        }
        if (sub == 1) { Send(1, Word::Stand, At(kR, kNear)); return false; }
        if (sub == 2) { HandTo(1, RadarType()); return false; }
        Send(1, Word::Aim, kR);
        return true;
    case Step::Rejoin:
        EnsureEmpty(kF);
        SendBoth(Word::Clear, 0);
        return true;
    default:
        return true;
    }
}

// The slot a step's reports speak of.
int StepSlot() {
    switch (g.step) {
    case Step::Carry: return kB;
    case Step::Drop: return kC;
    case Step::Throw: return kD;
    case Step::HostUse:
    case Step::HostTake: return kE;
    case Step::Radar: return kR;
    case Step::Rejoin: return kF;
    default: return kA;
    }
}

void Act() {
    switch (g.step) {
    case Step::Use: Send(1, Word::Use, kA); return;
    case Step::Radar: Send(1, Word::Use, kR); return;
    case Step::Carry: Send(1, Word::Carry, At(kB, Type(1))); return;
    case Step::Drop: Send(1, Word::Drop, kC); return;
    case Step::Throw:
        DG::Restart(g.settle);
        Send(1, Word::Throw, At(kD, Type(3)));
        return;
    case Step::TakeOne:
        g.held[1] = static_cast<uint8_t>(SlotByte(kA));
        Send(1, Word::Take, At(kA, 1));  // and touches A with it again
        return;
    case Step::UseBoth: SendBoth(Word::Use, kA); return;
    case Step::TakeBoth: SendBoth(Word::Take, kA); return;
    case Step::HostUse:
        g.held[0] = HandByte(Me());
        if (!g.held[0] || !UseHeld(kE, Me())) NotMeasured(false, "the host's use of its hand's module did not run");
        return;
    case Step::HostTake: PressSlot(kE, Me()); return;
    case Step::Rejoin: UE_LOGI("[MODULES-DRILL] the away client may leave now"); return;
    default: return;
    }
}

// The outcome's event past the clients' own: a thrown module at rest, a client gone and back.
bool Acted() {
    if (g.step == Step::Throw) {
        void* const thrown = g.thrown.Get();
        ue_wrap::FVector at{};
        if (SlotByte(kD) > 0 || !thrown || !E::TryGetActorLocation(thrown, at)) return true;
        return DG::Stable(g.settle, at, DG::Quiet(thrown));
    }
    if (g.step != Step::Rejoin) return true;
    if (!g.gone) {
        for (int i = 1; i <= 2; ++i)
            if (!g_session->IsSlotConnected(i)) g.gone = i;
        if (!g.gone) return false;
        g.c[g.gone].pending = 0;
        g.c[g.gone].redsIn = false;
        g.c[g.gone].canon = 0;
        if (SlotByte(kF) != 0) {
            NotMeasured(true, "F was not empty before it was to change");
            return false;
        }
        EnsureFilled(kF, Type(2));
        g.changed = static_cast<uint8_t>(SlotByte(kF));
        g.before = Modules();
        UE_LOGI("[MODULES-DRILL] F changed while the client is away (slot %d, byte %u)", g.gone, g.changed);
        return false;
    }
    return g_session->IsSlotWorldReady(g.gone) && g.c[g.gone].redsIn;
}

void JudgeStep() {
    const int slot = StepSlot();
    const int byte = SlotByte(slot);
    const int delta = Modules() - g.before;
    const uint32_t flags = g.c[1].flags | g.c[2].flags;
    if (flags & kLate) {
        NotMeasured(false, "a client acted after the slot had changed, not in one step");
        return;
    }
    if (flags & kAstray) {
        NotMeasured(false, "the module never touched the slot meant, or touched another first");
        return;
    }
    // A slot the host's own overlap filled, with no ask answered Ok, says nothing about the ask. A dropped module is
    // the exception: its copy on the host lies in the trigger too, and whichever of the two fills the slot, the player
    // is right with it filled once. An ask that comes second is then refused, the slot being filled or the module gone.
    const bool oneUser = g.step == Step::Use || g.step == Step::Carry || g.step == Step::Radar;
    const uint32_t refused = oneUser ? flags : g.step == Step::UseBoth ? g.c[1].flags & g.c[2].flags : 0;
    if ((refused & kRefused) && byte > 0) {
        NotMeasured(false, "the host's own overlap took it");
        return;
    }
    const uint32_t counted = delta > 0 ? kRedEnd : delta < 0 ? kRedMake : 0;
    const uint32_t explains = counted | ((flags & kEndedNoAsk) ? kRedBirth : 0) | ((flags & kBoundNoAsk) ? kRedAsk : 0);
    const char* const left = (flags & kLeftBehind) ? "; the client's own module is left behind with no id" : "";
    const char* const noAsk = (flags & kBoundNoAsk) ? "; the module got its id and no ask went"
                              : (flags & kEndedNoAsk) ? "; the client's module ended and no ask went" : "";
    switch (g.step) {
    case Step::Use:
    case Step::Drop:
    case Step::Radar:
    case Step::Carry: {
        const int want = g.step == Step::Carry ? Type(1) : g.held[1];
        const uint32_t faults = g.step == Step::Drop ? flags & ~kRefused : flags;
        if (g.step == Step::Drop && (flags & kRefused) && !(flags & kUnfit))
            UE_LOGI("[MODULES-DRILL] the dropped module's ask came second: the host's own copy was in the slot first");
        Judge(explains, byte == want && want && Shown(slot, byte) && !faults && !delta,
              "the slot holds %d (want %d), the clients show %u and %u, modules %+d%s%s", byte, want, g.c[1].seen,
              g.c[2].seen, delta, left, noAsk);
        return;
    }
    case Step::Throw:
        Judge(explains, byte == Type(3) && Shown(kD, byte) && !(flags & ~kRefused) && !delta,
              "D holds %d (want %u), the clients show %u and %u, modules %+d%s", byte, Type(3), g.c[1].seen, g.c[2].seen,
              delta, noAsk);
        return;
    case Step::TakeOne: {
        const int beside = SlotByte(kB);
        const bool held = byte == 0 && beside == 0 && Shown(kA, 0) && g.c[1].hand == g.held[1];
        Judge(counted | (!held && !delta ? kRedGuard : 0), held && !delta,
              "A holds %d and B %d, the taker's hand %u (taken %u), modules %+d", byte, beside, g.c[1].hand, g.held[1],
              delta);
        return;
    }
    case Step::UseBoth:  // one of the two is refused, the slot being filled by then
        Judge(explains, byte > 0 && (byte == g.held[1] || byte == g.held[2]) && Shown(kA, byte) && !g.c[1].hand &&
                            !g.c[2].hand && !(flags & ~(kRefused | kUnfit)) && !delta,
              "A holds %d (used %u and %u), the hands %u and %u, modules %+d%s%s", byte, g.held[1], g.held[2],
              g.c[1].hand, g.c[2].hand, delta, left, noAsk);
        return;
    case Step::TakeBoth: {
        const int one = g.c[1].carried - g.carried[1], two = g.c[2].carried - g.carried[2];
        const bool taken = byte == 0 && Shown(kA, 0) && one + two == 1 && (one == 0 || two == 0);
        Judge(counted | (!taken && !delta ? kRedGuard : 0), taken && !delta,
              "A holds %d, the clients gained %+d and %+d, modules %+d", byte, one, two, delta);
        return;
    }
    case Step::HostUse:
    case Step::HostTake: {
        const int want = g.step == Step::HostUse ? g.held[0] : 0;
        const uint32_t one = g.c[1].sounds - g.sounds[1], two = g.c[2].sounds - g.sounds[2];
        Judge(explains, byte == want && Shown(kE, byte) && one == 1 && two == 1 && !delta,
              "E holds %d (want %d), the sound asked %u and %u times, modules %+d", byte, want, one, two, delta);
        return;
    }
    case Step::Rejoin:
        Judge(explains, byte == g.changed && byte > 0 && Shown(kF, byte) && g.c[g.gone].canon > 0 && !delta,
              "F holds %d (changed to %u), the clients show %u and %u, the rejoined one adopted %u canonicals, modules "
              "%+d", byte, g.changed, g.c[1].seen, g.c[2].seen, g.c[g.gone].canon, delta);
        return;
    default:
        return;
    }
}

// ---- the run -------------------------------------------------------------------------------------------------------
void Read() {
    while (g.read < DM::Count(DM::Tag::kModules)) {
        const uint32_t t = DM::TokenAt(DM::Tag::kModules, g.read++);
        const uint32_t slot = (t >> 16) & 0xFFu, value = t & 0xFFFFu;
        if (slot < 1 || slot > 2) continue;
        Client& c = g.c[slot];
        switch (static_cast<Word>(t >> 24)) {
        case Word::Reds: c.redsIn = true; c.reds = value; break;
        case Word::Tally: c.hand = static_cast<uint8_t>(value >> 8); c.carried = static_cast<int>(value & 0xFFu); break;
        case Word::Seen: c.seenSlot = static_cast<uint8_t>(value >> 8); c.seen = static_cast<uint8_t>(value); break;
        case Word::Sounds: c.sounds = value; break;
        case Word::Canon: c.canon = value; break;
        case Word::Done:
            if (c.giving) {
                if (!(value & kAbandoned)) break;
                c.giving = false;
                c.pending = 0;
                break;
            }
            c.flags |= value;
            if (c.pending) --c.pending;
            break;
        case Word::Stuck:
            if (c.giving) break;
            // A and B are reached from the stand: without it every later step would be refused for the distance.
            NotMeasured((g.step == Step::Stand || g.step == Step::TakeOne) &&
                            value == static_cast<uint32_t>(Word::Stand),
                        "client %u could not go on at word %u", slot, value);
            break;
        default: break;
        }
    }
}

void Next() {
    g.step = static_cast<Step>(static_cast<int>(g.step) + 1);
    g.phase = Phase::Stage;
    g.sub = 0;
    if (g.step != Step::Count) {
        Arm(g.step == Step::Join ? kJoinMs : kActMs);
        return;
    }
    const uint32_t unseen = g.armed & ~g.seen;
    if (!g.unmeasured.empty())
        End(RV::Outcome::Invalid, "not measured: %s%s%s", g.unmeasured.c_str(), unseen ? "; the reds not seen: " : "",
            RedList(unseen).c_str());
    else if (unseen)
        End(RV::Outcome::Invalid, "the red '%s' was not seen%s", RedList(unseen).c_str(),
            (unseen & kRedGuard) ? " (the grip never touched the slot)" : "");
    else
        End(RV::Outcome::Pass, "every step held and the modules stayed as many as they were");
}

// Before any client joins: the host plugs a module into F and takes it out again.
void Solo() {
    for (int i = 1; i <= 2; ++i)
        if (g_session->IsSlotConnected(i)) {
            End(RV::Outcome::Invalid, "a client joined before the host's legs alone");
            return;
        }
    if (g.sub == 0) {
        ue_wrap::FVector at{};
        if (SlotByte(kF) != 0 || !SlotAt(kF, at) || !Type(0)) {
            End(RV::Outcome::Invalid, "slot F is not empty, or the desk or its types did not read, at the start");
            return;
        }
        if (!TakePlatesOff()) {
            End(RV::Outcome::Invalid, "the desk's back plates did not come off");
            return;
        }
        at.Z += kAboveCm;
        void* const module = MakeModule(Type(0), at);
        ue_wrap::CachedObjRef ref;
        ref.Set(module);
        PlugModuleInto(module, kF, Me());
        if (!Judge(0, SlotByte(kF) == Type(0) && !ref.Get(), "F holds %d (plugged %u), the module's actor %s", SlotByte(kF),
                   Type(0), ref.Get() ? "still here" : "gone"))
            return;
        g.carried[0] = Carried();
        PressSlot(kF, Me());
        g.sub = 1;
        Arm(kActMs);
        return;
    }
    if (SlotByte(kF) != 0 || Carried() <= g.carried[0]) return Waits("the module taken out of F, in the host's hand or bag");
    if (Judge(0, true, "F is empty and its module is in the host's hand or bag")) Next();
}

void HostTick(coop::net::Session& s) {
    Read();
    if (g.ended) return;
    if (g.deadline && ::GetTickCount64() > g.deadline) {
        const bool stand = g.step == Step::TakeOne && g.phase == Phase::Stage;
        NotMeasured(stand || g.step <= Step::Stand, "no event in time (phase %u)", static_cast<unsigned>(g.phase));
        return;
    }
    if (g.step == Step::Solo) {
        if (!g.deadline) Arm(kActMs);
        Solo();
        return;
    }
    if (g.step == Step::Join) {
        if (!s.IsSlotWorldReady(1) || !s.IsSlotWorldReady(2)) return Waits("both clients' worlds to be ready");
        if (!g.c[1].redsIn || !g.c[2].redsIn) return Waits("both clients' first word");
        g.armed = LocalReds() | g.c[1].reds | g.c[2].reds;
        UE_LOGI("[MODULES-DRILL] red arms: %s", g.armed ? RedList(g.armed).c_str() : "none");
        Next();
        return;
    }
    if (!Ready()) return Waits(!g.c[1].pending ? "client 2's word" : !g.c[2].pending ? "client 1's word" : "both clients' words");
    switch (g.phase) {
    case Phase::Stage:
        Arm(kActMs);  // the words before are done; a walk sent now takes longer (Send)
        if (!Stage()) return;
        g.phase = Phase::Before;
        g.sub = 0;
        return;
    case Phase::Before:
        if (g.step == Step::HostUse && !HandByte(Me())) return Waits("the module out of F in the host's hand");
        // The stage's words are done; a first Ready asks for the counts, the next one has them.
        if (g.sub++ == 0) {
            SendBoth(Word::Report, static_cast<uint32_t>(StepSlot()));
            Arm(kActMs);
            return;
        }
        g.before = Modules();
        for (int i = 1; i <= 2; ++i) {
            g.held[i] = g.c[i].hand;
            g.sounds[i] = g.c[i].sounds;
            g.carried[i] = g.c[i].carried;
            g.c[i].flags = 0;
        }
        Act();
        if (g.ended || g.phase == Phase::GivenUp) return;
        g.phase = Phase::Acted;
        g.sub = 0;
        Arm(g.step == Step::Rejoin ? kJoinMs : kActMs);
        return;
    case Phase::Acted:
        if (!Acted()) {
            if (!g.ended) Waits(g.step == Step::Throw ? "the thrown module's rest" : "a client to leave and be back");
            return;
        }
        SendBoth(Word::Report, static_cast<uint32_t>(StepSlot()));
        g.phase = Phase::After;
        Arm(kActMs);
        return;
    case Phase::After:
        JudgeStep();
        if (!g.ended && g.phase != Phase::GivenUp) Next();
        return;
    case Phase::GivenUp:
        if (g.sub++ == 0) {
            SendBoth(Word::Clear, 0);
            Arm(kActMs);
            return;
        }
        Next();
        return;
    }
}

}  // namespace

bool IsEnabled() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::physmods_drill);
    return s;
}

void Tick(coop::net::Session* session) {
    if (!IsEnabled() || !session || !session->running()) return;
    g_session = session;
    KeepDeskCold();
    if (session->role() != coop::net::Role::Host) {
        if (!session->connected()) return;
        if (!g.clientStarted) {
            g.clientStarted = true;
            DM::Enable();
            GuestReset(DM::Count(DM::Tag::kModules));
        }
        GuestTick(*session);
        return;
    }
    if (g.ended) return;
    if (!coop::host_world_settle::Settled()) return Waits("the host's world to settle");
    if (!Me() || !ue_wrap::phys_mods::EnsureResolved() || !ue_wrap::console_desk::Instance())
        return Waits("the host's body and desk");
    if (!g.started) {
        g.started = true;
        DM::Enable();
        g.read = DM::Count(DM::Tag::kModules);
    }
    HostTick(*session);
}

void OnDisconnect() {
    if (!IsEnabled()) return;
    GuestReset(0);
    g = Run{};
    g_session = nullptr;
}

}  // namespace coop::dev::physmods_drill

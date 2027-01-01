// coop/dev/physmods_drill_guest.cpp -- see coop/dev/physmods_drill.h. A client does the host's words one at a time, in
// their order: walks, takes in hand what it is given, acts on the desk as a player does, and reports what it reads. Each
// word ends on the client's own event -- the host's answer, the module's id, the slot it shows -- and the host's bound
// says INVALID when none comes.

#include "physmods_drill_detail.h"

#include "coop/dev/director/aimed_grab.h"
#include "coop/dev/director/director.h"
#include "coop/dev/drill_ground.h"  // Settle, Stable, Quiet
#include "coop/dev/drill_hand.h"  // PressFire
#include "coop/dev/drill_marker.h"
#include "coop/dev/drill_waits.h"
#include "coop/element/registry.h"
#include "coop/interactables/physmods_ask.h"
#include "coop/interactables/physmods_panels.h"
#include "coop/interactables/physmods_sync.h"
#include "coop/net/protocol.h"  // ModuleReason
#include "coop/player/players_registry.h"
#include "coop/props/hand_give.h"  // dev::KeepInGrip
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_nav.h"
#include "ue_wrap/engine/engine_pawn.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <memory>

namespace coop::dev::physmods_drill::detail {
namespace {

namespace D   = coop::director;
namespace DG  = coop::dev::drill_ground;
namespace DM  = coop::dev::drill_marker;
namespace E   = ue_wrap::engine;
namespace R   = ue_wrap::reflection;
namespace Ask = coop::physmods_ask::dev;

constexpr uint64_t kAimMs = 700;       // the view turns and the look's trace follows before a press
constexpr uint64_t kBagReadMs = 200;   // the hand and bag are walked this often while waiting on them
constexpr float kGripReachCm = 600.f;  // the module the host set down for this client
constexpr float kStandReachCm = 50.f;
constexpr uint64_t kFlightMs = 100;     // what a throw from the stand to the slot takes
constexpr uint64_t kThrowAimMs = 3000;  // a held body that still sways is thrown all the same
constexpr float kApartCm = 80.f;       // the two clients stand this far apart
constexpr float kOpenCm = 50.f;        // a stand is on a slot's open side when it is at least this far out of the desk

// One word being done.
struct Act {
    int sub = 0;
    uint64_t since = 0, pressed = 0, emptied = 0, filled = 0;
    ue_wrap::CachedObjRef item;  // the module let go, or gripped
    std::shared_ptr<D::BackgroundWalk> walk;
    std::unique_ptr<D::AimedGrab> grab;
    Ask::Asks before;
    int carried = 0;
    uint32_t flags = 0;
    uint32_t calls = 0;       // the slot's plug calls here before the act
    float nearest = 1.e9f;    // the thrown module's nearest to the slot by its own flight, in cm
    bool put = false;         // it was moved before the slot
    DG::Settle settle;
};

struct Guest {
    bool redsSent = false, ended = false, stuck = false;
    uint32_t read = 0, scanned = 0;
    uint32_t abandon = 0;  // the marker behind the host's last Abandon: every word before it is over
    Act act;
};
Guest g;
coop::dev::DrillWaits g_waits{"MODULES-DRILL"};

uint64_t Now() { return ::GetTickCount64(); }
int MySlot() { return static_cast<int>(coop::players::Registry::Get().LocalPeerId()); }

void Stuck(coop::net::Session& s, Word word, const char* why) {
    UE_LOGW("[MODULES-DRILL] this client cannot go on at word %u: %s", static_cast<unsigned>(word), why);
    Say(s, Word::Stuck, static_cast<uint32_t>(word));
    g.stuck = true;
}

void Report(coop::net::Session& s, void* me, int slot, uint32_t flags) {
    const int byte = SlotByte(slot);
    Say(s, Word::Tally, (static_cast<uint32_t>(HandByte(me)) << 8) | static_cast<uint32_t>((std::min)(Carried(), 255)));
    Say(s, Word::Seen, (static_cast<uint32_t>(slot) << 8) | static_cast<uint32_t>(byte < 0 ? 0xFF : byte));
    Say(s, Word::Sounds, static_cast<uint32_t>(coop::physmods_panels::dev::SoundsAsked()));
    Say(s, Word::Canon, static_cast<uint32_t>(coop::physmods_sync::dev::CanonicalsAdopted()));
    Say(s, Word::Done, flags);
}

// A walk to a stand `distCm` from the slot, the second client's beside the first's. A desk's slot opens to the back of the
// desk, so the stand is there, where a drop and a throw can reach it. With no floor or no way there it is on this client's
// side: the desk is then between the player and the slot, and a throw does not reach.
bool Stand(coop::net::Session& s, void* me, int slot, float distCm) {
    Act& a = g.act;
    if (!a.walk) {
        ue_wrap::FVector at{}, mine{}, stand{}, facing{};
        if (!SlotAt(slot, at) || !E::TryGetActorLocation(me, mine)) return false;
        const bool open = a.sub == 0 && SlotFacing(slot, facing);
        float dx = open ? facing.X : mine.X - at.X, dy = open ? facing.Y : mine.Y - at.Y;
        const float len = std::sqrt(dx * dx + dy * dy);
        if (len > 1.e-3f) { dx /= len; dy /= len; } else { dx = 1.f; dy = 0.f; }
        const float side = MySlot() == 2 ? kApartCm : 0.f;
        const ue_wrap::FVector want{at.X + dx * distCm - dy * side, at.Y + dy * distCm + dx * side, at.Z};
        const bool floor = E::ProjectToNav(me, want, ue_wrap::FVector{150.f, 150.f, 250.f}, &stand);
        if (!floor || (open && (stand.X - at.X) * dx + (stand.Y - at.Y) * dy < kOpenCm)) {
            if (open) {
                UE_LOGW("[MODULES-DRILL] no floor on the open side of slot %d: the stand is on this client's side", slot);
                a.sub = 1;
            } else {
                Stuck(s, Word::Stand, "no NavMesh stand before the desk");
            }
            return false;
        }
        UE_LOGI("[MODULES-DRILL] the stand for slot %d at (%.1f, %.1f, %.1f) is (%.1f, %.1f, %.1f), %hs", slot, at.X, at.Y,
                at.Z, stand.X, stand.Y, stand.Z, open ? "on its open side" : "on this client's side");
        a.walk = D::StartBackgroundWalk(stand, kStandReachCm, 180);
        return false;
    }
    const int state = a.walk->state.load();
    if (state != 2) return state == 1;
    ue_wrap::FVector facing{};
    if (a.sub == 0 && SlotFacing(slot, facing)) {
        UE_LOGW("[MODULES-DRILL] no way to the open side of slot %d (%hs): the stand is on this client's side", slot,
                a.walk->goal.failReason);
        a.walk.reset();
        a.sub = 1;
        return false;
    }
    Stuck(s, Word::Stand, a.walk->goal.failReason);
    return false;
}

// The host's set-down module of `type` taken into the grip: false while it is not yet here or the grab still works.
bool Gripped(coop::net::Session& s, void* me, uint8_t type, Word word) {
    Act& a = g.act;
    if (!a.grab) {
        ue_wrap::FVector mine{};
        if (!E::TryGetActorLocation(me, mine)) return false;
        void* const module = NearestModule(type, mine, kGripReachCm);
        if (!module) return false;
        a.item.Set(module);
        a.grab = std::make_unique<D::AimedGrab>(me, module);
        return false;
    }
    const D::GrabState state = a.grab->Tick();
    if (state == D::GrabState::Failed) Stuck(s, word, a.grab->Why());
    return state == D::GrabState::Grabbed;
}

// The player looks at the slot and waits for the look to follow: true once it has. The host has its clients aim before
// they use or take, so two of them act in one step when its word arrives.
bool Aimed(void* me, int slot) {
    Act& a = g.act;
    if (!a.since) {
        ue_wrap::FVector at{};
        if (!SlotAt(slot, at)) return false;
        LookAtPoint(me, at);
        a.since = Now();
    }
    return Now() - a.since >= kAimMs;
}

// The flags of an ask the host refused.
uint32_t Refusal(uint8_t reason) {
    using Why = coop::net::ModuleReason;
    UE_LOGI("[MODULES-DRILL] the host refused this client's ask, reason %u", reason);
    const Why why = static_cast<Why>(reason);
    return why == Why::Filled || why == Why::Gone ? kRefused : kRefused | kUnfit;
}

// A module let go at a slot is done with when the host answered its ask, or when it can no longer be asked for: it got
// its id and no ask went, it ended while it waited for its id, or the slot filled with no ask of this client's.
bool LetGoDone(int slot, bool timed) {
    Act& a = g.act;
    if (!a.filled && SlotByte(slot) > 0) a.filled = Now();
    const Ask::Asks now = Ask::Read();
    void* const item = a.item.Get();
    const bool noId = item && coop::element::Registry::Get().EidForActor(item) == coop::element::kInvalidId;
    if (now.answered > a.before.answered) {
        if (noId) a.flags |= kLeftBehind;
        if (now.reason != 0) a.flags |= Refusal(now.reason);
        if (timed && a.filled && a.emptied && now.reason == 0)
            UE_LOGI("[MODULES-DRILL] use from the hand on slot %d: filled %llu ms after the press; the hand was empty "
                    "%llu ms before it", slot, static_cast<unsigned long long>(a.filled - a.pressed),
                    static_cast<unsigned long long>(a.filled - a.emptied));
        return true;
    }
    if (now.asked != a.before.asked) return false;  // the answer is on its way
    if (item && !noId && now.waited > a.before.waited) {
        a.flags |= kBoundNoAsk;
        return true;
    }
    if (a.item.Raw() && !item && now.waited > a.before.waited) {
        a.flags |= kEndedNoAsk;
        return true;
    }
    if (!a.filled) return false;
    if (noId) a.flags |= kLeftBehind;
    return true;
}

// Where the dropped module stands, how far from its slot, and whether the slot's touch reached the plug. False when it
// never did: the touch is reported inside the move, so it is over once the drop has returned.
bool Touched(int slot, void* item, uint32_t calls, uint32_t waited) {
    ue_wrap::FVector at{}, stands{};
    const bool read = SlotAt(slot, at) && item && E::TryGetActorLocation(item, stands);
    const float dx = stands.X - at.X, dy = stands.Y - at.Y, dz = stands.Z - at.Z;
    UE_LOGI("[MODULES-DRILL] drop onto slot %d at (%.1f, %.1f, %.1f): the module stands at (%.1f, %.1f, %.1f), %.1f cm "
            "from it; the plug ran %u time(s) here, %u wait(s) for an id",
            slot, at.X, at.Y, at.Z, stands.X, stands.Y, stands.Z,
            read ? std::sqrt(dx * dx + dy * dy + dz * dz) : -1.f, calls, waited);
    return calls != 0;
}

// The hand's module used on the slot (`use`), or dropped into the slot's trigger.
bool LetGo(coop::net::Session& s, void* me, int slot, bool use) {
    Act& a = g.act;
    const Word word = use ? Word::Use : Word::Drop;
    if (a.sub == 0) {
        if (!HandByte(me)) {
            Stuck(s, word, "no module in the hand");
            return false;
        }
        if (SlotByte(slot) != 0) {
            a.flags |= kLate;
            return true;
        }
        a.before = Ask::Read();
        a.pressed = Now();
        const uint32_t calls = coop::physmods_sync::dev::PlugCalls(slot);
        if (!(use ? UseHeld(slot, me) : DropInto(me, slot))) {
            Stuck(s, word, "the call did not run");
            return false;
        }
        if (!HandByte(me)) a.emptied = Now();
        a.item.Set(E::ReadMainPlayerDroppedItem(me));
        if (!use && !Touched(slot, a.item.Get(), coop::physmods_sync::dev::PlugCalls(slot) - calls,
                             Ask::Read().waited - a.before.waited)) {
            Stuck(s, word, "the module dropped into the slot never touched it");
            return false;
        }
        a.sub = 1;
        return false;
    }
    return LetGoDone(slot, use);
}

// The grip taken, with what stood before it: the held module can touch a slot by itself from then on.
bool TakenUp(coop::net::Session& s, void* me, int slot, uint8_t type, Word word) {
    Act& a = g.act;
    if (!a.grab) {
        a.before = Ask::Read();
        a.calls = coop::physmods_sync::dev::PlugCalls(slot);
    }
    return Gripped(s, me, type, word);
}

// An ask of this act went for a touch of another slot than the one meant.
bool AskedElsewhere(int slot) {
    return Ask::Read().asked != g.act.before.asked && coop::physmods_sync::dev::PlugCalls(slot) == g.act.calls;
}

// The gripped module put to the slot. On the slot's open side the grip holds it into the trigger, and that touch is the
// act; where it does not, the call the slot's overlap makes for what touches it.
bool Carry(coop::net::Session& s, void* me, int slot, uint8_t type) {
    Act& a = g.act;
    if (a.sub == 0) {
        if (TakenUp(s, me, slot, type, Word::Carry)) a.sub = 1;
        return false;
    }
    if (a.sub == 1) {
        if (Ask::Read().asked != a.before.asked) {
            if (AskedElsewhere(slot)) a.flags |= kAstray;
            UE_LOGI("[MODULES-DRILL] carry into slot %d: the held module touched %hs and asked", slot,
                    (a.flags & kAstray) ? "another slot" : "it by itself");
            a.sub = 2;
            return false;
        }
        if (!Aimed(me, slot)) return false;
        if (!PlugModuleInto(a.item.Get(), slot, me)) {
            Stuck(s, Word::Carry, "the slot's plug did not run on the gripped module");
            return false;
        }
        a.sub = 2;
        return false;
    }
    const Ask::Asks now = Ask::Read();
    if (now.answered <= a.before.answered) return false;
    if (now.reason != 0) a.flags |= Refusal(now.reason);
    if (a.item.Get() && Grip(me) == a.item.Get()) D::CallOnPlayer(me, L"dropGrabObject");
    return true;
}

// The gripped module thrown at the slot by the fire key. The game throws along the view and the held body hangs below
// the eye, so the view is turned along the line from the body to the slot until the body hangs still. From the stand that
// flight bounced off 74 cm short of the slot, so once it has lasted as long as a hit would take, the flying module is
// moved before the slot, as a drop is: the grant is there by then near the host, and not yet on a slow connection. The
// act ends on the host's answer, on a touch no ask went for, or on the module's rest with the slot never touched.
bool Throw(coop::net::Session& s, void* me, int slot, uint8_t type) {
    Act& a = g.act;
    if (a.sub == 0) {
        if (TakenUp(s, me, slot, type, Word::Throw)) a.sub = 1;
        return false;
    }
    void* const item = a.item.Get();
    ue_wrap::FVector at{}, stands{};
    const bool read = item && SlotAt(slot, at) && E::TryGetActorLocation(item, stands);
    if (a.sub == 1) {
        if (!read || Ask::Read().asked != a.before.asked) {
            Stuck(s, Word::Throw, "the module was gone or had touched a slot before it was thrown");
            return false;
        }
        const ue_wrap::FVector eye = E::GetCameraLocation();
        LookAtPoint(me, ue_wrap::FVector{eye.X + at.X - stands.X, eye.Y + at.Y - stands.Y, eye.Z + at.Z - stands.Z});
        if (!a.since) a.since = Now();
        const bool still = DG::Stable(a.settle, stands, /*bodyAtRest=*/true);
        if (Now() - a.since < (still ? kAimMs : kThrowAimMs)) return false;
        if (!coop::dev::drill_hand::PressFire(me) || Grip(me) == item) {
            Stuck(s, Word::Throw, "the fire key did not throw it");
            return false;
        }
        UE_LOGI("[MODULES-DRILL] thrown at slot %d at (%.1f, %.1f, %.1f) from (%.1f, %.1f, %.1f), the body %hs", slot, at.X,
                at.Y, at.Z, stands.X, stands.Y, stands.Z, still ? "hung still" : "still swayed");
        DG::Restart(a.settle);
        a.since = Now();
        a.sub = 2;
        return false;
    }
    if (read && !a.put) {
        const float dx = stands.X - at.X, dy = stands.Y - at.Y, dz = stands.Z - at.Z;
        a.nearest = (std::min)(a.nearest, std::sqrt(dx * dx + dy * dy + dz * dz));
    }
    if (read && !a.put && Now() - a.since >= kFlightMs && Ask::Read().asked == a.before.asked) {
        a.put = true;
        const bool moved = PutBefore(item, slot);
        UE_LOGI("[MODULES-DRILL] the flying module, %.1f cm from slot %d at its nearest, moved before it (ok=%d)", a.nearest,
                slot, moved ? 1 : 0);
    }
    const Ask::Asks now = Ask::Read();
    const uint32_t calls = coop::physmods_sync::dev::PlugCalls(slot) - a.calls;
    const bool asked = now.asked != a.before.asked;
    if (asked && now.answered <= a.before.answered) return false;  // the answer is on its way
    if (AskedElsewhere(slot)) a.flags |= kAstray;
    else if (asked && now.reason != 0) a.flags |= Refusal(now.reason);
    else if (!asked && calls) a.flags |= kBoundNoAsk;
    else if (!asked && read) {
        if (!DG::Stable(a.settle, stands, DG::Quiet(item))) return false;
        a.flags |= kAstray;
    }
    UE_LOGI("[MODULES-DRILL] the module thrown at slot %d came within %.1f cm; the plug ran %u time(s) here, asks %u, "
            "answers %u, the last reason %u", slot, a.nearest, calls, now.asked - a.before.asked,
            now.answered - a.before.answered, now.reason);
    return true;
}

// The module just taken, still in the grip as a full bag or a refused hold leaves it, touches the slot it came out of: the
// slot is held for this player, so nothing is asked and it goes on into the hand.
bool TouchTaken(coop::net::Session& s, void* me, int slot) {
    Act& a = g.act;
    void* const item = Grip(me);
    if (!item) return false;
    coop::hand_give::dev::KeepInGrip(false);
    const uint32_t calls = coop::physmods_sync::dev::PlugCalls(slot), asked = Ask::Read().asked;
    const bool put = PutBefore(item, slot);
    const bool again = Ask::Read().asked != asked;
    UE_LOGI("[MODULES-DRILL] the taken module, in the grip, put back to slot %d: the plug ran %u time(s) here, asked %d",
            slot, coop::physmods_sync::dev::PlugCalls(slot) - calls, again ? 1 : 0);
    if (!put || coop::physmods_sync::dev::PlugCalls(slot) == calls) {
        Stuck(s, Word::Take, "the gripped module did not touch the slot it came out of");
        return false;
    }
    bool took = false;
    if (!again && !E::CallMainPlayerHoldObject(me, item, took)) {
        Stuck(s, Word::Take, "the taken module's hold did not run");
        return false;
    }
    a.sub = 2;
    a.since = Now();
    return false;
}

// This player's E on the slot: the module comes to the hand, or the host refuses and nothing comes. With `touch` the
// module touches the slot again on its way.
bool Take(coop::net::Session& s, void* me, int slot, bool touch) {
    Act& a = g.act;
    if (a.sub == 0) {
        if (SlotByte(slot) == 0) {
            a.flags |= kLate;
            return true;
        }
        a.before = Ask::Read();
        a.carried = Carried();
        coop::hand_give::dev::KeepInGrip(touch);
        if (!PressSlot(slot, me)) {
            Stuck(s, Word::Take, "the press did not run");
            return false;
        }
        a.sub = 1;
        a.since = 0;
        return false;
    }
    const Ask::Asks now = Ask::Read();
    if (a.sub == 1) {
        if (now.answered <= a.before.answered) {
            if (now.asked == a.before.asked) Stuck(s, Word::Take, "the press sent no ask");
            return false;
        }
        a.sub = now.reason == 0 && now.eid ? touch ? 4 : 2 : 3;
        a.since = Now();
        return false;
    }
    if (a.sub == 4) return TouchTaken(s, me, slot);
    if (a.sub == 2) {
        // The give ends with the module in the hand or bag and nothing gripped, with the slot filled again, or with
        // the answer to an ask after the take's own: the module was asked into a slot.
        if (Now() - a.since < kBagReadMs) return false;
        a.since = Now();
        if (!(SlotByte(slot) > 0 || now.answered - a.before.answered > 1 || (Carried() > a.carried && !Grip(me))))
            return false;
        a.sub = 3;
        return false;
    }
    // The take's end: the player has let go, the slot is held no longer and every ask this take sent is answered.
    if (Grip(me)) {
        if (!D::CallOnPlayer(me, L"dropGrabObject")) Stuck(s, Word::Take, "the grip was not let go");
        return false;
    }
    return !Ask::Held(slot) && now.answered - a.before.answered >= now.asked - a.before.asked;
}

// The hand's module dropped on the floor, the player looking down.
bool Clear(coop::net::Session& s, void* me) {
    Act& a = g.act;
    if (a.sub == 0) {
        if (!HandByte(me)) return true;
        void* const controller = E::GetController(me);
        if (!controller) return false;
        ue_wrap::FRotator view = E::GetControlRotation(controller);
        view.Pitch = -80.f;
        E::SetControlRotation(controller, view);
        a.since = Now();
        a.sub = 1;
        return false;
    }
    if (a.sub == 1) {
        if (Now() - a.since < kAimMs) return false;
        if (!DropHeld(me)) {
            Stuck(s, Word::Clear, "the drop did not run");
            return false;
        }
        a.sub = 2;
        return false;
    }
    return !HandByte(me);
}

// The act under way given up: true once its walk is cancelled, nothing is gripped and every ask of this client is
// answered, so a late answer is not taken for the next act's.
bool GivenUp(void* me) {
    if (g.act.walk) D::CancelBackgroundWalk(*g.act.walk);
    g.act.walk.reset();
    g.act.grab.reset();
    coop::hand_give::dev::KeepInGrip(false);
    if (Grip(me)) {
        D::CallOnPlayer(me, L"dropGrabObject");
        return false;
    }
    const Ask::Asks now = Ask::Read();
    return now.answered >= now.asked;
}

// One of the host's words: true once it is done. `slot` is left the wire slot the report speaks of.
bool Do(coop::net::Session& s, void* me, Word word, uint32_t value, int& slot) {
    slot = static_cast<int>(value & 0xFFu);
    const uint32_t high = value >> 8;
    switch (word) {
    case Word::Stand: return Stand(s, me, slot, static_cast<float>(high) * 10.f);
    case Word::Aim: return Aimed(me, slot);
    case Word::Hand: slot = kA; return HandByte(me) != 0;
    case Word::Use: return LetGo(s, me, slot, true);
    case Word::Drop: return LetGo(s, me, slot, false);
    case Word::Carry: return Carry(s, me, slot, static_cast<uint8_t>(high));
    case Word::Throw: return Throw(s, me, slot, static_cast<uint8_t>(high));
    case Word::Take: return Take(s, me, slot, high != 0);
    case Word::Clear: slot = kA; return Clear(s, me);
    default: return true;
    }
}

}  // namespace

void GuestTick(coop::net::Session& s) {
    const uint32_t count = DM::Count(DM::Tag::kModules);
    for (; g.scanned < count; ++g.scanned) {
        const Word word = static_cast<Word>(DM::TokenAt(DM::Tag::kModules, g.scanned) >> 24);
        if (word == Word::Abandon) g.abandon = g.scanned + 1;
        if (word != Word::Ended) continue;
        g.ended = true;  // the run's end wins over the word being done
        if (g.act.walk) D::CancelBackgroundWalk(*g.act.walk);
        return;
    }
    void* const me = coop::players::Registry::Get().Local();
    if (g.ended) return;
    if (!me || !coop::net_pump::HasAnnouncedWorldReady() ||
        coop::join_progress::CurrentPhase() != coop::join_progress::Phase::Idle) {
        g_waits.For("this client's body and world");
        return;
    }
    if (!g.redsSent) {
        g.redsSent = true;
        Say(s, Word::Reds, LocalReds());
    }
    if (g.abandon > g.read) {
        if (!GivenUp(me)) {
            g_waits.For("the end of the act given up");
            return;
        }
        g_waits.Over();
        Report(s, me, kA, kAbandoned);
        g.act = Act{};
        g.stuck = false;
        g.read = g.abandon;
        return;
    }
    if (g.stuck) {
        g_waits.For("the host to give up the step");
        return;
    }
    if (g.read >= count) {
        g_waits.For("the host's next word");
        return;
    }
    const uint32_t token = DM::TokenAt(DM::Tag::kModules, g.read);
    int slot = kA;
    if (!Do(s, me, static_cast<Word>(token >> 24), token & 0xFFFFu, slot)) {
        if (!g.stuck && g_waits.For("the end of the host's word")) {
            const Ask::Asks now = Ask::Read();
            UE_LOGI("[MODULES-DRILL] at word %u (value %u), sub %d: the slot reads %d, the hand %u, the grip %p, asks %u "
                    "sent and %u answered", token >> 24, token & 0xFFFFu, g.act.sub, SlotByte(slot), HandByte(me), Grip(me),
                    static_cast<unsigned>(now.asked), static_cast<unsigned>(now.answered));
        }
        return;
    }
    g_waits.Over();
    Report(s, me, slot, g.act.flags);
    g.act = Act{};
    ++g.read;
}

void GuestReset(uint32_t fromMarker) {
    if (g.act.walk) D::CancelBackgroundWalk(*g.act.walk);
    coop::hand_give::dev::KeepInGrip(false);
    g = Guest{};
    g.read = g.scanned = fromMarker;
}

}  // namespace coop::dev::physmods_drill::detail

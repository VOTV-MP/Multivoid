// coop/dev/physmods_drill_guest.cpp -- see coop/dev/physmods_drill.h. A client does the host's words one at a time, in
// their order: walks, takes in hand what it is given, acts on the desk as a player does, and reports what it reads. Each
// word ends on the client's own event -- the host's answer, the module's id, the slot it shows -- and the host's bound
// says INVALID when none comes.

#include "physmods_drill_detail.h"

#include "coop/dev/director/aimed_grab.h"
#include "coop/dev/director/director.h"
#include "coop/dev/drill_hand.h"  // PressFire
#include "coop/dev/drill_marker.h"
#include "coop/dev/drill_waits.h"
#include "coop/element/registry.h"
#include "coop/interactables/physmods_ask.h"
#include "coop/interactables/physmods_panels.h"
#include "coop/interactables/physmods_sync.h"
#include "coop/player/players_registry.h"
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
namespace DM  = coop::dev::drill_marker;
namespace E   = ue_wrap::engine;
namespace R   = ue_wrap::reflection;
namespace Ask = coop::physmods_ask::dev;

constexpr uint64_t kAimMs = 700;       // the view turns and the look's trace follows before a press
constexpr uint64_t kBagReadMs = 200;   // the hand and bag are walked this often while waiting on them
constexpr float kGripReachCm = 600.f;  // the module the host set down for this client
constexpr float kStandReachCm = 50.f;
constexpr float kApartCm = 80.f;       // the two clients stand this far apart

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
};

struct Guest {
    bool redsSent = false, ended = false, stuck = false;
    uint32_t read = 0, scanned = 0;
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

// A walk to a stand `distCm` from the slot, on this client's side of it; the second client's stands beside the first's.
bool Stand(coop::net::Session& s, void* me, int slot, float distCm) {
    Act& a = g.act;
    if (!a.walk) {
        ue_wrap::FVector at{}, mine{}, stand{};
        if (!SlotAt(slot, at) || !E::TryGetActorLocation(me, mine)) return false;
        float dx = mine.X - at.X, dy = mine.Y - at.Y;
        const float len = std::sqrt(dx * dx + dy * dy);
        if (len > 1.f) { dx /= len; dy /= len; } else { dx = 1.f; dy = 0.f; }
        const float side = MySlot() == 2 ? kApartCm : 0.f;
        const ue_wrap::FVector want{at.X + dx * distCm - dy * side, at.Y + dy * distCm + dx * side, at.Z};
        if (!E::ProjectToNav(me, want, ue_wrap::FVector{150.f, 150.f, 250.f}, &stand)) {
            Stuck(s, Word::Stand, "no NavMesh stand before the desk");
            return false;
        }
        a.walk = D::StartBackgroundWalk(stand, kStandReachCm, 180);
        return false;
    }
    const int state = a.walk->state.load();
    if (state == 2) Stuck(s, Word::Stand, a.walk->goal.failReason);
    return state == 1;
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
        if (now.reason != 0) a.flags |= kRefused;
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

// The hand's module used on the slot (`use`), or dropped by the game's drop with the player looking at it.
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
        if (!(use ? UseHeld(slot, me) : DropHeld(me))) {
            Stuck(s, word, "the call did not run");
            return false;
        }
        if (!HandByte(me)) a.emptied = Now();
        a.item.Set(E::ReadMainPlayerDroppedItem(me));
        a.sub = 1;
        return false;
    }
    return LetGoDone(slot, use);
}

// The gripped module put to the slot: the call the slot's overlap makes for what touches it.
bool Carry(coop::net::Session& s, void* me, int slot, uint8_t type) {
    Act& a = g.act;
    if (a.sub == 0) {
        if (Gripped(s, me, type, Word::Carry)) a.sub = 1;
        return false;
    }
    if (a.sub == 1) {
        if (!Aimed(me, slot)) return false;
        a.before = Ask::Read();
        if (!PlugModuleInto(a.item.Get(), slot, me)) {
            Stuck(s, Word::Carry, "the slot's plug did not run on the gripped module");
            return false;
        }
        a.sub = 2;
        return false;
    }
    const Ask::Asks now = Ask::Read();
    if (now.answered <= a.before.answered) return false;
    if (now.reason != 0) a.flags |= kRefused;
    if (a.item.Get() && Grip(me) == a.item.Get()) D::CallOnPlayer(me, L"dropGrabObject");
    return true;
}

// The gripped module thrown at the slot by the fire key, the player looking at it.
bool Throw(coop::net::Session& s, void* me, int slot, uint8_t type) {
    Act& a = g.act;
    if (a.sub == 0) {
        if (Gripped(s, me, type, Word::Throw)) a.sub = 1;
        return false;
    }
    if (!Aimed(me, slot)) return false;
    if (!coop::dev::drill_hand::PressFire(me) || (a.item.Get() && Grip(me) == a.item.Get())) {
        Stuck(s, Word::Throw, "the fire key did not throw it");
        return false;
    }
    return true;
}

// This player's E on the slot: the module comes to the hand, or the host refuses and nothing comes.
bool Take(coop::net::Session& s, void* me, int slot) {
    Act& a = g.act;
    if (a.sub == 0) {
        if (SlotByte(slot) == 0) {
            a.flags |= kLate;
            return true;
        }
        a.before = Ask::Read();
        a.carried = Carried();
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
        a.sub = now.reason == 0 && now.eid ? 2 : 3;
        a.since = Now();
        return false;
    }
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
    case Word::Take: return Take(s, me, slot);
    case Word::Clear: slot = kA; return Clear(s, me);
    default: return true;
    }
}

}  // namespace

void GuestTick(coop::net::Session& s) {
    const uint32_t count = DM::Count(DM::Tag::kModules);
    for (; g.scanned < count; ++g.scanned) {
        if (static_cast<Word>(DM::TokenAt(DM::Tag::kModules, g.scanned) >> 24) != Word::Ended) continue;
        g.ended = true;  // the run's end wins over the word being done
        if (g.act.walk) D::CancelBackgroundWalk(*g.act.walk);
        return;
    }
    void* const me = coop::players::Registry::Get().Local();
    if (g.ended || g.stuck) return;
    if (!me || !coop::net_pump::HasAnnouncedWorldReady() ||
        coop::join_progress::CurrentPhase() != coop::join_progress::Phase::Idle) {
        g_waits.For("this client's body and world");
        return;
    }
    if (!g.redsSent) {
        g.redsSent = true;
        Say(s, Word::Reds, LocalReds());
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
    g = Guest{};
    g.read = g.scanned = fromMarker;
}

}  // namespace coop::dev::physmods_drill::detail

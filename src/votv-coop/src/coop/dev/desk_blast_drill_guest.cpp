// coop/dev/desk_blast_drill_guest.cpp -- see coop/dev/desk_blast_drill.h. A guest does the host's words one at a time, in
// their order, and answers each with what it counts. After an act at the desk it waits to be on its feet and walks back
// to its stand before the word is done. Where it cannot go on it says so, and the run is INVALID.

#include "desk_blast_drill_detail.h"
#include "physmods_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/desk_stand.h"
#include "coop/dev/director/aimed_grab.h"
#include "coop/dev/drill_ground.h"  // Settle, Stable, Quiet
#include "coop/dev/drill_hand.h"  // PressFire
#include "coop/dev/drill_marker.h"
#include "coop/dev/drill_waits.h"
#include "coop/interactables/physmods_panels.h"  // DeskHot
#include "coop/interactables/physmods_sync.h"    // PlugCalls
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/world/explosion_recipe.h"
#include "coop/world/explosion_request.h"
#include "coop/world/explosion_sync.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_pawn.h"  // GetCameraLocation

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <memory>

namespace coop::dev::desk_blast_drill::detail {
namespace {

namespace D  = coop::director;
namespace DG = coop::dev::drill_ground;
namespace DM = coop::dev::drill_marker;
namespace E  = ue_wrap::engine;
namespace PD = coop::dev::physmods_drill::detail;
namespace RC = coop::explosion_recipe;

constexpr uint64_t kAimMs = 700;        // the view turns and the look's trace follows before an act
constexpr uint64_t kGetUpMs = 60000;    // a knocked-down player's get-up; INVALID only
constexpr uint64_t kFlightMs = 100;     // what a throw from the stand to the slot takes
constexpr uint64_t kThrowAimMs = 3000;  // a held body that still sways is thrown all the same
constexpr float kGripReachCm = 600.f;   // the module the host set down for this guest

// What this guest has counted since the session began.
struct Counts {
    uint64_t asks = 0;  // blasts asked of the host for this player's body
    uint32_t dissolved = 0, blasts = 0;  // its own game's explosions dissolved, the host's shown
};

Counts ReadCounts() {
    constexpr int kSelf = static_cast<int>(RC::RequestKind::Self) - 1;
    const auto sync = coop::explosion_sync::GetCounters();
    return Counts{coop::explosion_request::GetCounters().requestsSent[kSelf], sync.dissolved, sync.applied[0]};
}

// One word being done.
struct Act {
    int sub = 0;
    bool done = false;  // the act at the desk ran: the player is on its way back
    uint64_t since = 0, down = 0;
    ue_wrap::CachedObjRef item;  // the module gripped
    std::unique_ptr<D::AimedGrab> grab;
    uint32_t calls = 0;  // the slot's plug calls here before the throw's grip
    bool put = false;    // the thrown module was moved before the slot
    DG::Settle settle;
};

struct Guest {
    bool redsSent = false, ended = false, stuck = false, cold = false;
    uint32_t read = 0, scanned = 0;
    const char* waiting = "";  // what the word under way waits for
    Act act;
    coop::dev::DeskStand walk{"DESK-BLAST"};
    int placeSlot = -1;  // where this player stands between its acts
    float placeCm = 0.f;
    Counts mark;
    ue_wrap::FVector stood{};  // where this player stood when it last acted, from the step's slot
    Getup getup;
};
Guest g;
coop::dev::DrillWaits g_waits{"DESK-BLAST"};

uint64_t Now() { return ::GetTickCount64(); }
void* Me() { return coop::players::Registry::Get().Local(); }

void Stuck(coop::net::Session& s, Word word, const char* why) {
    UE_LOGW("[DESK-BLAST] this guest cannot go on at word %u: %s", static_cast<unsigned>(word), why);
    Say(s, Word::Stuck, static_cast<uint32_t>(word));
    g.stuck = true;
}

uint32_t Low(uint64_t n) { return static_cast<uint32_t>((std::min<uint64_t>)(n, 0xFFFF)); }

// A distance in cm as the low half of a marker: a signed 16-bit value.
uint32_t Cm(float v) {
    return static_cast<uint16_t>(static_cast<int16_t>(std::lround(std::clamp(v, -32767.f, 32767.f))));
}

void Report(coop::net::Session& s, void* me, int slot, uint32_t flags) {
    const Counts now = ReadCounts();
    const int byte = PD::SlotByte(slot);
    Say(s, Word::Asks, Low(now.asks - g.mark.asks));
    Say(s, Word::Dissolved, Low(now.dissolved - g.mark.dissolved));
    Say(s, Word::Blasts, Low(now.blasts - g.mark.blasts));
    Say(s, Word::Byte, (static_cast<uint32_t>(slot) << 8) | static_cast<uint32_t>(byte < 0 ? 0xFF : byte));
    Say(s, Word::Tally, (static_cast<uint32_t>(PD::HandByte(me)) << 8) | Low((std::min)(PD::Carried(), 255)));
    Say(s, Word::AtX, Cm(g.stood.X));
    Say(s, Word::AtY, Cm(g.stood.Y));
    Say(s, Word::AtZ, Cm(g.stood.Z));
    Say(s, Word::Done, flags);
}

// True once the player is not knocked down. A walk under way ends while it is.
bool OnFeet(coop::net::Session& s, void* me, Word word) {
    Act& a = g.act;
    bool down = false, dead = false;
    if (!E::ReadMainPlayerRagdollState(me, down, dead)) return false;
    if (!down) {
        a.down = 0;
        return true;
    }
    g.walk.Cancel();
    g.waiting = "this player to be on its feet";
    if (!a.down) a.down = Now();
    if (Now() - a.down >= kGetUpMs) Stuck(s, word, "not on its feet within 60 s");
    return false;
}

bool Walk(coop::net::Session& s, void* me, Word word) {
    if (g.placeSlot < 0) return true;
    g.waiting = "this player's walk to its stand";
    const auto state = g.walk.Tick(me, g.placeSlot, g.placeCm, 0.f);
    if (state == coop::dev::DeskStand::State::Failed) Stuck(s, word, g.walk.Why());
    return state == coop::dev::DeskStand::State::There;
}

// The module of `type` the host set down, taken into the grip: false while it is not yet here or the grab still works.
bool Gripped(coop::net::Session& s, void* me, uint8_t type, Word word) {
    Act& a = g.act;
    g.waiting = "the module to be in the grip";
    if (!a.grab) {
        ue_wrap::FVector mine{};
        if (!E::TryGetActorLocation(me, mine)) return false;
        void* const module = PD::NearestModule(type, mine, kGripReachCm);
        if (!module) return false;
        a.item.Set(module);
        a.grab = std::make_unique<D::AimedGrab>(me, module);
        return false;
    }
    const D::GrabState state = a.grab->Tick();
    if (state == D::GrabState::Failed) Stuck(s, word, a.grab->Why());
    return state == D::GrabState::Grabbed;
}

bool LetGo(coop::net::Session& s, void* me) {
    if (!PD::Grip(me)) return true;
    g.waiting = "the grip to be let go";
    if (g.act.sub++ == 0 && !D::CallOnPlayer(me, L"dropGrabObject")) Stuck(s, Word::LetGo, "the grip was not let go");
    return false;
}

// The player looks at the slot and waits for the look to follow.
bool Aimed(void* me, int slot) {
    Act& a = g.act;
    g.waiting = "the look at the slot";
    if (!a.since) {
        ue_wrap::FVector at{};
        if (!PD::SlotAt(slot, at)) return false;
        PD::LookAtPoint(me, at);
        a.since = Now();
    }
    return Now() - a.since >= kAimMs;
}

// The last look before an act that blasts: the desk must read hot here, and where the player stands is noted.
bool StillHot(coop::net::Session& s, void* me, Word word, int slot) {
    ue_wrap::FVector at{}, mine{};
    if (!coop::physmods_panels::DeskHot()) {
        Stuck(s, word, "the desk does not read hot");
        return false;
    }
    if (!PD::SlotAt(slot, at) || !E::TryGetActorLocation(me, mine)) {
        Stuck(s, word, "the slot or this player's place did not read");
        return false;
    }
    g.stood = ue_wrap::FVector{mine.X - at.X, mine.Y - at.Y, mine.Z - at.Z};
    return true;
}

// E on a filled slot, or the hand's module used on an empty one.
bool PressOrUse(coop::net::Session& s, void* me, Word word, int slot) {
    const bool use = word == Word::Use;
    if (use ? PD::SlotByte(slot) != 0 || !PD::HandByte(me) : PD::SlotByte(slot) <= 0) {
        g.waiting = use ? "the slot to read empty and a module in the hand" : "the slot's module on this screen";
        return false;
    }
    if (!Aimed(me, slot) || !StillHot(s, me, word, slot)) return false;
    if (!(use ? PD::UseHeld(slot, me) : PD::PressSlot(slot, me))) {
        Stuck(s, word, "the call did not run");
        return false;
    }
    return true;
}

// The hand's module dropped into the slot's trigger.
bool Drop(coop::net::Session& s, void* me, int slot) {
    if (PD::SlotByte(slot) != 0 || !PD::HandByte(me)) {
        g.waiting = "the slot to read empty and a module in the hand";
        return false;
    }
    if (!Aimed(me, slot) || !StillHot(s, me, Word::Drop, slot)) return false;
    const uint32_t calls = coop::physmods_sync::dev::PlugCalls(slot);
    if (!PD::DropInto(me, slot)) {
        Stuck(s, Word::Drop, "the drop did not run");
        return false;
    }
    if (coop::physmods_sync::dev::PlugCalls(slot) == calls) {
        Stuck(s, Word::Drop, "the dropped module never touched the slot");
        return false;
    }
    return true;
}

// The gripped module thrown at the slot by the fire key, as the module drill throws one: the view is turned along the line
// from the body to the slot until the body hangs still, and a flight that has lasted as long as a hit would take is cut
// short by moving the module before the slot. Done when the slot's plug has run here.
bool Throw(coop::net::Session& s, void* me, int slot, uint8_t type) {
    Act& a = g.act;
    if (a.sub == 0) {
        if (!a.grab) a.calls = coop::physmods_sync::dev::PlugCalls(slot);  // the held module can touch a slot from here on
        if (Gripped(s, me, type, Word::Throw)) a.sub = 1;
        return false;
    }
    void* const item = a.item.Get();
    ue_wrap::FVector at{}, stands{};
    const bool read = item && PD::SlotAt(slot, at) && E::TryGetActorLocation(item, stands);
    const bool touched = coop::physmods_sync::dev::PlugCalls(slot) != a.calls;
    if (a.sub == 1) {
        if (!read || touched) {
            Stuck(s, Word::Throw, "the module was gone or had touched the slot before it was thrown");
            return false;
        }
        const ue_wrap::FVector eye = E::GetCameraLocation();
        PD::LookAtPoint(me, ue_wrap::FVector{eye.X + at.X - stands.X, eye.Y + at.Y - stands.Y, eye.Z + at.Z - stands.Z});
        g.waiting = "the held module to hang still";
        if (!a.since) a.since = Now();
        const bool still = DG::Stable(a.settle, stands, /*bodyAtRest=*/true);
        if (Now() - a.since < (still ? kAimMs : kThrowAimMs)) return false;
        if (!StillHot(s, me, Word::Throw, slot)) return false;
        if (!coop::dev::drill_hand::PressFire(me) || PD::Grip(me) == item) {
            Stuck(s, Word::Throw, "the fire key did not throw it");
            return false;
        }
        DG::Restart(a.settle);
        a.since = Now();
        a.sub = 2;
        return false;
    }
    if (touched) return true;
    if (!read) {
        Stuck(s, Word::Throw, "the thrown module was gone before it touched the slot");
        return false;
    }
    g.waiting = "the thrown module to touch the slot";
    if (!a.put) {
        if (Now() - a.since >= kFlightMs) {
            a.put = true;
            if (!PD::PutBefore(item, slot)) Stuck(s, Word::Throw, "the flying module did not move before the slot");
        }
        return false;
    }
    if (DG::Stable(a.settle, stands, DG::Quiet(item))) Stuck(s, Word::Throw, "the thrown module never touched the slot");
    return false;
}

// An act that blasts this player: the act, then its feet, then its stand again.
bool Blasting(coop::net::Session& s, void* me, Word word, int slot, uint8_t type) {
    Act& a = g.act;
    if (!a.done) {
        a.done = word == Word::Throw  ? Throw(s, me, slot, type)
                 : word == Word::Drop ? Drop(s, me, slot)
                                      : PressOrUse(s, me, word, slot);
        return false;
    }
    return OnFeet(s, me, word) && Walk(s, me, word);
}

// One of the host's words: true once it is done.
bool Do(coop::net::Session& s, void* me, Word word, int slot, uint8_t high) {
    switch (word) {
    case Word::Cold: g.cold = true; PD::KeepDeskCold(); return true;
    case Word::On: g.cold = false; TurnDeskOn(); return true;
    case Word::Stand:
        g.placeSlot = slot;
        g.placeCm = static_cast<float>(high) * 10.f;
        return OnFeet(s, me, word) && Walk(s, me, word);
    case Word::Hand: g.waiting = "a module in the hand"; return PD::HandByte(me) != 0;
    case Word::Mark: g.mark = ReadCounts(); g.stood = ue_wrap::FVector{}; return true;
    case Word::Grab: return Gripped(s, me, high, word);
    case Word::LetGo: return LetGo(s, me);
    case Word::Press:
    case Word::Use:
    case Word::Drop:
    case Word::Throw: return Blasting(s, me, word, slot, high);
    default: return true;  // Report: the answer alone
    }
}

// The run's end: the walk ends, and the desk and the player are as they were.
void Finish() {
    g.ended = true;
    g.walk.Cancel();
    if (PD::Grip(Me())) D::CallOnPlayer(Me(), L"dropGrabObject");
    if (g.cold) TurnDeskOn();
    g.cold = false;
    g.getup.Give(Me());
}

}  // namespace

void GuestTick(coop::net::Session& s) {
    const uint32_t count = DM::Count(DM::Tag::kDeskBlast);
    for (; !g.ended && g.scanned < count; ++g.scanned)
        if (static_cast<Word>(DM::TokenAt(DM::Tag::kDeskBlast, g.scanned) >> 24) == Word::Ended) Finish();
    if (g.ended) return;
    if (g.cold) PD::KeepDeskCold();
    void* const me = Me();
    if (!me || !coop::net_pump::HasAnnouncedWorldReady() ||
        coop::join_progress::CurrentPhase() != coop::join_progress::Phase::Idle) {
        g_waits.For("this guest's body and world");
        return;
    }
    if (!g.redsSent) {
        g.redsSent = true;
        g.getup.Take(me);
        const bool red = coop::config::ResolveFlag(coop::config_registry::rows::desk_blast_off);
        Say(s, Word::Reds, red ? kRedBlast : 0);
    }
    if (g.stuck) {
        g_waits.For("the host to end the run");
        return;
    }
    if (g.read >= count) {
        g_waits.For("the host's next word");
        return;
    }
    const uint32_t token = DM::TokenAt(DM::Tag::kDeskBlast, g.read);
    const Word word = static_cast<Word>(token >> 24);
    const int slot = static_cast<int>(token & 0xFFu);
    g.waiting = "the end of the host's word";
    if (!Do(s, me, word, slot, static_cast<uint8_t>(token >> 8))) {
        if (!g.stuck && g_waits.For(g.waiting))
            UE_LOGI("[DESK-BLAST] at word %u (value %u), sub %d: the slot reads %d, the hand %u, the grip %p",
                    token >> 24, token & 0xFFFFu, g.act.sub, PD::SlotByte(slot), PD::HandByte(me), PD::Grip(me));
        return;
    }
    // The counts' rounds are many and quick: the wait between them is said once.
    if (word != Word::Report) g_waits.Over();
    uint32_t flags = NearDesk(me) ? kNearDesk : 0;
    if (word == Word::On && coop::physmods_panels::DeskHot()) flags |= kHot;
    Report(s, me, slot, flags);
    g.act = Act{};
    g.walk.Cancel();
    ++g.read;
}

void GuestReset(uint32_t fromMarker) {
    g.walk.Cancel();
    if (g.cold) TurnDeskOn();
    g.getup.Give(Me());
    g = Guest{};
    g.read = g.scanned = fromMarker;
}

}  // namespace coop::dev::desk_blast_drill::detail

// coop/dev/carried_drill_take.cpp -- carried_drill=hand: the client takes the filled gem box into its hand and one record
// out of it, and the next profile poll must send, so that the host's stored profile holds one less. The host answers from
// its store. See coop/dev/carried_drill.h.

#include "carried_drill_detail.h"
#include "drive_drill_verbs.h"  // Hold: the player's own verb (co-located private header)

#include "coop/dev/container_fixture.h"
#include "coop/dev/drill_chat.h"
#include "coop/items/inventory_wire.h"
#include "coop/items/player_inventory_sync.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/player_profile_store.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_act_request.h"
#include "coop/session/player_handshake.h"
#include "ue_wrap/actors/container_inventory.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"

#include <windows.h>

#include <cstdlib>
#include <string>
#include <vector>

namespace coop::dev::carried_drill::detail {
namespace {

namespace R  = ue_wrap::reflection;
namespace ci = ue_wrap::container_inventory;
namespace SR = ue_wrap::save_record;
namespace RV = coop::rig_verdict;
namespace DC = coop::dev::drill_chat;
namespace PI = coop::player_inventory_sync;

constexpr const char* kAskHeld = "CARRIED h1 ask held";
constexpr const char* kAskTook = "CARRIED h1 ask took";
constexpr const char* kHeld    = "CARRIED h1 held ";
constexpr const char* kTook    = "CARRIED h1 took ";

enum class Step : uint8_t { Hold, HoldWait, Held, Stored, HeldAnswer, Taken, Poll, Sent, TookAnswer };
Step     g_step = Step::Hold;
uint64_t g_stepMs = 0;
uint32_t g_polls = 0, g_sends = 0;
bool     g_saidHeld = false, g_saidTook = false;   // the host's answers

void Next(Step s) { g_step = s; g_stepMs = ::GetTickCount64(); }
bool Expired() { return ::GetTickCount64() - g_stepMs > kStepBoundMs; }

// The box in the hand and its records; null when the hand holds no box whose records read.
void* HeldBox(std::vector<SR::SaveRecord>& recs) {
    void* held = coop::hand_item::LocalHandActor();
    if (!held || R::ClassNameOf(held) != kBoxClass) return nullptr;
    void* inv = ci::InventoryOf(held);
    int32_t index = -1;
    if (!inv || !ci::StackIndexOf(inv, index) || index < ci::kPersonalSlots) return nullptr;
    return ci::ReadContents(inv, recs, kMaxRecords) ? held : nullptr;
}

// Host: the records the guest's stored profile holds in the held box; -1 when it holds no such box.
int StoredHeld() {
    std::vector<uint8_t> blob;
    if (coop::player_profile_store::Get(coop::player_handshake::GuidForSlot(1), blob) !=
        coop::player_profile_store::Found::Yes)
        return -1;
    coop::player_profile::Profile p;
    if (!coop::inventory_wire::Deserialize(blob, p)) return -1;
    for (const auto& e : p.items.hold)
        if (e.data.className == kBoxClass && e.data.nestedCarried) return static_cast<int>(e.data.nested.size());
    return -1;
}

// The count the host says after `prefix`, false until it does.
bool Heard(const char* prefix, int& count) {
    std::string rest;
    if (!DC::SeenRestOf(prefix, &rest)) return false;
    count = std::atoi(rest.c_str());
    return true;
}

}  // namespace

void TakeClientStart(void* box) {
    DC::SeenHas(kHeld);   // the history records from the first read on: before the host's first answer
    void* player = coop::players::Registry::Get().Local();
    g_step = Step::Hold;
    g_stepMs = ::GetTickCount64();
    if (coop::dev::drive_drill_verbs::Hold(player, box)) { Next(Step::Held); return; }
    // A mirror's hold is asked of the host and ends a round trip after the call.
    if (coop::prop_act_request::dev::PendingId() == 0) {
        End(RV::Outcome::Invalid, "the gem box could not be taken into the hand");
        return;
    }
    Next(Step::HoldWait);
}

void TakeClientTick() {
    switch (g_step) {
    case Step::Hold: return;
    case Step::HoldWait:
        if (coop::prop_act_request::dev::PendingId() == 0) Next(Step::Held);
        else if (Expired()) End(RV::Outcome::Invalid, "the host never answered the hold of the gem box");
        return;
    case Step::Held: {
        std::vector<SR::SaveRecord> recs;
        if (!HeldBox(recs) || !Holds(recs, kPocketFill)) {
            if (Expired()) End(RV::Outcome::Invalid, "the hand never held the gem box with its %d records", kPocketFill.count);
            return;
        }
        g_polls = PI::StreamReadout().polls;
        Next(Step::Stored);
        return;
    }
    case Step::Stored: {
        const PI::StreamState now = PI::StreamReadout();
        if (now.polls > g_polls && now.current) {
            DC::Say(kAskHeld);
            Next(Step::HeldAnswer);
        } else if (Expired()) {
            End(RV::Outcome::Invalid, "the host never applied the profile with the box in the hand");
        }
        return;
    }
    case Step::HeldAnswer: {
        int count = 0;
        if (!Heard(kHeld, count)) {
            if (Expired()) End(RV::Outcome::Invalid, "the host never said what it stores of the box in the hand");
            return;
        }
        if (count != kPocketFill.count) {
            End(RV::Outcome::Invalid, "the host stores %d records in the box in the hand, not %d", count, kPocketFill.count);
            return;
        }
        std::vector<SR::SaveRecord> recs;
        void* held = HeldBox(recs);
        if (!held) { End(RV::Outcome::Invalid, "the box left the hand before the take"); return; }
        const PI::StreamState now = PI::StreamReadout();
        g_polls = now.polls;
        g_sends = now.sends;
        // Not the box's `extract`: that puts the item into the pocket, and the pocket's change alone sends the profile.
        if (!coop::dev::container_fixture::TakeRecord(held)) {
            End(RV::Outcome::Invalid, "the box's own takeObj took nothing");
            return;
        }
        Next(Step::Taken);
        return;
    }
    case Step::Taken: {
        std::vector<SR::SaveRecord> recs;
        if (HeldBox(recs) && static_cast<int>(recs.size()) == kPocketFill.count - 1) Next(Step::Poll);
        else if (Expired()) End(RV::Outcome::Invalid, "the take left the count of the box in the hand");
        return;
    }
    case Step::Poll: {
        const PI::StreamState now = PI::StreamReadout();
        if (now.polls <= g_polls) {
            if (Expired()) End(RV::Outcome::Invalid, "no profile poll ran after the take");
            return;
        }
        if (now.sends == g_sends) {
            End(RV::Outcome::Fail, "the first profile poll after a record left the box in the hand sent nothing");
            return;
        }
        Next(Step::Sent);
        return;
    }
    case Step::Sent:
        if (PI::StreamReadout().current) {
            DC::Say(kAskTook);
            Next(Step::TookAnswer);
        } else if (Expired()) {
            End(RV::Outcome::Invalid, "the host never applied the profile sent after the take");
        }
        return;
    case Step::TookAnswer: {
        int count = 0;
        if (!Heard(kTook, count)) {
            if (Expired()) End(RV::Outcome::Invalid, "the host never said what it stores after the take");
            return;
        }
        End(count == kPocketFill.count - 1 ? RV::Outcome::Pass : RV::Outcome::Fail,
            "after a record left the box in the hand the host stores %d in it (%d before)", count, kPocketFill.count);
        return;
    }
    }
}

void TakeHostTick() {
    if (!g_saidHeld && DC::SeenHas(kAskHeld)) {
        g_saidHeld = true;
        DC::Say(kHeld + std::to_string(StoredHeld()));
    }
    if (!g_saidTook && DC::SeenHas(kAskTook)) {
        g_saidTook = true;
        DC::Say(kTook + std::to_string(StoredHeld()));
    }
}

void TakeReset() {
    g_step = Step::Hold;
    g_stepMs = 0;
    g_polls = g_sends = 0;
    g_saidHeld = g_saidTook = false;
}

}  // namespace coop::dev::carried_drill::detail

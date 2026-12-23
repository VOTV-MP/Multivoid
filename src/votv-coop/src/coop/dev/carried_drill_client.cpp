// coop/dev/carried_drill_client.cpp -- the CLIENT's half of the carried drill, both lives; see coop/dev/carried_drill.h.

#include "carried_drill_detail.h"
#include "drive_drill_verbs.h"  // Pocket: the player's own verb (co-located private header)

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/items/player_inventory_sync.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/props/join_membership_sweep.h"
#include "coop/props/prop_act_request.h"
#include "coop/props/prop_drive_stream.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "harness/session_runtime.h"
#include "ue_wrap/actors/container_inventory.h"
#include "ue_wrap/actors/inventory.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"

#include <windows.h>

#include <cstdarg>
#include <cstdio>
#include <string>
#include <vector>

namespace coop::dev::carried_drill::detail {
namespace {

namespace R  = ue_wrap::reflection;
namespace ci = ue_wrap::container_inventory;
namespace SR = ue_wrap::save_record;
namespace RV = coop::rig_verdict;
namespace DC = coop::dev::drill_chat;


enum class Step : uint8_t { Settle, HandShown, HandGone, Find, Arm, Wear, Pocket, PocketWait, Read, Send, Flush, Back, Done };
Step     g_step = Step::Settle;
uint64_t g_stepMs = 0;
uint64_t g_nextMs = 0;
ue_wrap::CachedObjRef g_worn, g_pocket;   // the mirrors of the two packs, in the first life
bool g_profileEnded = false, g_profileTaken = false;   // the stream of the profile with both records

bool SecondLife() {
    static const bool second = coop::config::ResolveEnum(::coop::config_registry::rows::carried_drill_life) == "2";
    return second;
}

void Next(Step s) { g_step = s; g_stepMs = ::GetTickCount64(); }
bool Expired(uint64_t bound) { return ::GetTickCount64() - g_stepMs > bound; }
bool Due() {
    const uint64_t now = ::GetTickCount64();
    if (now < g_nextMs) return false;
    g_nextMs = now + kCheckEveryMs;
    return true;
}

// The backpack's record in the equipment and the gem box's in the inventory, as ReadAll gave them; null when there is none.
const SR::SaveRecord* WornPack(const ue_wrap::inventory::PlayerInventory& inv) {
    for (const auto& e : inv.equipment)
        if (e.data.className == kPackClass) return &e.data;
    return nullptr;
}
const SR::SaveRecord* PocketedBox(const ue_wrap::inventory::PlayerInventory& inv) {
    for (const auto& r : inv.inventory)
        if (r.className == kBoxClass) return &r;
    return nullptr;
}

// What one pack record names and holds, as the game would read it: its index and that GObjStack slot's records.
struct Read {
    const char* where;          // "worn" / "inventory"
    const Fill* fill;
    bool present = false;       // the record is there
    int32_t index = -1;
    bool fillHeld = false;      // the slot holds exactly its own fill
    bool shared = false;        // a container standing here is bound to the same slot
    std::string holds = "nothing";
    std::string slot = "nothing to read";   // whose slot the index is
};

Read ReadRecord(const char* where, const Fill& fill, const SR::SaveRecord* r, const std::vector<Standing>& standing) {
    Read out{where, &fill};
    if (!r) return out;
    out.present = true;
    if (!ci::ContainerStackIndex(*r, out.index)) {
        out.slot = "unread (the record is no container's)";
        return out;
    }
    std::vector<SR::SaveRecord> recs;
    int32_t length = -1;
    if (ci::ReadStack(out.index, recs, kMaxRecords, length)) {
        out.holds = ClassList(recs);
        out.fillHeld = Holds(recs, fill);
    }
    std::string users;
    int more = 0;
    for (const Standing& c : standing) {
        if (c.own || c.index != out.index) continue;
        out.shared = true;
        if (!users.empty()) { ++more; continue; }
        for (const wchar_t ch : c.cls) users.push_back(static_cast<char>(ch));
        users += " eid=" + std::to_string(c.eid);
    }
    if (out.index == 0) out.slot = "own inventory";
    else if (length < 0) out.slot = "unread (the array does not resolve)";
    else if (out.index < 0) out.slot = "nobody's (no index)";
    else if (out.index >= length) out.slot = "past the end (the array holds " + std::to_string(length) + ")";
    else if (out.shared) out.slot = "slot of " + users + (more ? " +" + std::to_string(more) + " more" : std::string());
    else out.slot = "nobody's";
    return out;
}

// Whether the record names a slot of its own holding its fill.
bool Whole(const Read& r) { return r.present && r.fillHeld && !r.shared && r.index > 0; }

std::string Say(const Read& r) {
    if (!r.present) return std::string(r.where) + ": no record of its container";
    char line[200];
    std::snprintf(line, sizeof(line), "%s: holds %s (want %dx %ls), its index %d is %s", r.where, r.holds.c_str(),
                  r.fill->count, r.fill->cls, r.index, r.slot.c_str());
    return line;
}

void LogRead(const char* life, const Read& r) { UE_LOGI("[CARRIED-DRILL] client %s: %s", life, Say(r).c_str()); }

// The client is a player in a settled world, and the streams and the load's tail are done, so every container here has
// bound its slot.
bool Settled() {
    return coop::net_pump::HasAnnouncedWorldReady() &&
           coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle && coop::net_pump::IsWorldSettled() &&
           coop::join_membership_sweep::HasLoadTailQuiesced();
}

// The two mirrors that hold exactly their fills, at rest of the host's drive.
struct Found {
    void* worn = nullptr;
    void* pocket = nullptr;
};
void FindMirrorsOf(const wchar_t* clsName, Found& found) {
    void* cls = ue_wrap::object_index::ClassByName(clsName);
    if (!cls) return;
    ue_wrap::object_index::ForEachInstance(cls, [](void* c, void* obj, int32_t) {
        auto* f = static_cast<Found*>(c);
        if (!R::IsLive(obj) || R::NameStartsWith(R::NameOf(obj), L"Default__")) return;
        void* inv = ci::InventoryOf(obj);
        std::vector<SR::SaveRecord> recs;
        if (!inv || !ci::IsWorldInventory(inv) || !ci::ReadContents(inv, recs, kMaxRecords) ||
            coop::prop_drive_stream::IsParked(obj))
            return;
        if (Holds(recs, kWornFill)) f->worn = obj;
        else if (Holds(recs, kPocketFill)) f->pocket = obj;
    }, &found);
}
void FindMirrors(Found& found) {
    FindMirrorsOf(kPackClass, found);
    FindMirrorsOf(kBoxClass, found);
}

void LogMirror(const char* name, void* pack) {
    void* inv = ci::InventoryOf(pack);
    int32_t index = -1;
    std::vector<SR::SaveRecord> recs;
    if (inv) {
        ci::StackIndexOf(inv, index);
        ci::ReadContents(inv, recs, kMaxRecords);
    }
    UE_LOGI("[CARRIED-DRILL] client: the mirror of %s: index %d, holds %s", name, index, ClassList(recs).c_str());
}

// drift, display: the display of the gem box the host holds is a container actor of this peer. The game runs its inventory's
// init a frame after the begin play, and an init with no index appends a slot here, unless the display skips it. A skipped
// init leaves the same `obj` as a run one, so the step looks at the display kShownChecks times, each many frames after
// the last, before it says the display has had its frame. The index says nothing: the held item's record, written into
// the display later, sets it back to -1.
constexpr int kShownChecks = 4;
int     g_shownChecks = 0;
int32_t g_lengthBefore = -1;

void StartHandStep() {
    g_shownChecks = 0;
    g_lengthBefore = LogStackLength("client", "before the hand step");
    if (g_lengthBefore < 0) { End(RV::Outcome::Invalid, "the client's GObjStack does not read"); return; }
    DC::Say(kClientBefore);
    Next(Step::HandShown);
}

constexpr uint8_t kHostSlot = 0;

void StepHandShown() {
    void* shown = coop::hand_item::MirrorActorForSlot(kHostSlot);
    const bool box = shown && R::ClassNameOf(shown) == kBoxClass;
    if (!box || !ci::InventoryInitialized(shown)) {
        if (Expired(kStepBoundMs))
            End(RV::Outcome::Invalid, "the display of the host's hand gem box never ran its inventory's init (%s)",
                box ? "the display is there" : "no display of a gem box");
        return;
    }
    if (++g_shownChecks < kShownChecks) return;
    int32_t index = -1;
    if (void* inv = ci::InventoryOf(shown)) ci::StackIndexOf(inv, index);
    UE_LOGI("[CARRIED-DRILL] client: the display of the host's hand gem box has stood %d checks, its index now %d", g_shownChecks, index);
    DC::Say(kClientShown);
    Next(Step::HandGone);
}

void StepHandGone() {
    if (coop::hand_item::MirrorActorForSlot(kHostSlot)) {
        if (Expired(kStepBoundMs)) End(RV::Outcome::Invalid, "the display of the host's hand gem box never went away");
        return;
    }
    const int32_t after = LogStackLength("client", "after the hand step");
    DC::Say(kClientGone);
    if (HandArmOnly()) {
        End(after == g_lengthBefore ? RV::Outcome::Pass : RV::Outcome::Fail,
            "the client's GObjStack held %d before the host's hand took a gem box and %d after it", g_lengthBefore, after);
        return;
    }
    if (after == g_lengthBefore) {
        End(RV::Outcome::Invalid, "the arrays did not part, GObjStack holds %d still: the client needs hand_skip_init_off", after);
        return;
    }
    Next(Step::Find);
}

void StepFind() {
    ue_wrap::inventory::PlayerInventory mine;
    if (!ue_wrap::inventory::ReadAll(mine)) {
        if (Expired(kStepBoundMs)) End(RV::Outcome::Invalid, "the client's inventory never read");
        return;
    }
    if (WornPack(mine) || PocketedBox(mine)) {
        End(RV::Outcome::Invalid, "the client carries a backpack or a gem box before the drill's own");
        return;
    }
    Found found;
    FindMirrors(found);
    if (found.worn && found.pocket) {
        g_worn.Set(found.worn);
        g_pocket.Set(found.pocket);
        LogMirror("the backpack", found.worn);
        LogMirror("the gem box", found.pocket);
        LogStackLength("client", "the two containers filled");
        if (TakeArm()) {
            Next(Step::Arm);
            TakeClientStart(found.pocket);
            return;
        }
        Next(Step::Wear);
        return;
    }
    if (Expired(kStepBoundMs))
        End(RV::Outcome::Invalid, "the mirrors never held their full counts (backpack %s, gem box %s)",
            found.worn ? "found" : "not found", found.pocket ? "found" : "not found");
}

// The pack's own `equip`: getData, the gamemode's AddEquipment, and the actor gone when that took it. All inside the call,
// so the equipment is read right after.
void StepWear() {
    void* pack = g_worn.Get();
    if (!pack) { End(RV::Outcome::Invalid, "the backpack's mirror died before it was worn"); return; }
    if (!ue_wrap::component_calls::CallParamlessNamed(pack, L"equip")) {
        End(RV::Outcome::Invalid, "the pack's own equip did not run");
        return;
    }
    ue_wrap::inventory::PlayerInventory now;
    if (!ue_wrap::inventory::ReadAll(now)) { End(RV::Outcome::Invalid, "the equipment did not read after the equip"); return; }
    if (!WornPack(now)) {
        int empty = 0;
        for (const auto& e : now.equipment)
            if (e.data.className.empty()) ++empty;
        End(RV::Outcome::Invalid, "the equip put no backpack into the equipment (%d of %d slots empty; its hint says why)",
            empty, static_cast<int>(now.equipment.size()));
        return;
    }
    UE_LOGI("[CARRIED-DRILL] client: the backpack is worn");
    Next(Step::Pocket);
}

void StepPocket() {
    void* pack = g_pocket.Get();
    void* player = coop::players::Registry::Get().Local();
    if (!pack) { End(RV::Outcome::Invalid, "the gem box's mirror died before it was pocketed"); return; }
    // A mirror's pocket is cancelled here and asked of the host: the act ends a round trip after the call.
    if (!coop::dev::drive_drill_verbs::Pocket(player, pack) && coop::prop_act_request::dev::PendingId() != 0) {
        Next(Step::PocketWait);
        return;
    }
    Next(Step::Read);
}

void StepRead() {
    ue_wrap::inventory::PlayerInventory now;
    if (!ue_wrap::inventory::ReadAll(now)) { End(RV::Outcome::Invalid, "the inventory did not read after the pocket"); return; }
    if (!PocketedBox(now)) {
        End(RV::Outcome::Invalid, "the pocket of the gem box was refused: the inventory holds none");
        return;
    }
    const std::vector<Standing> standing = StandingContainers();
    const Read worn = ReadRecord("worn", kWornFill, WornPack(now), standing);
    const Read pocket = ReadRecord("inventory", kPocketFill, PocketedBox(now), standing);
    LogRead("before the leave", worn);
    LogRead("before the leave", pocket);
    if (!worn.present) { End(RV::Outcome::Invalid, "the worn backpack's record is gone before the leave"); return; }
    if (!worn.fillHeld || !pocket.fillHeld) {
        End(RV::Outcome::Fail, "before the leave: %s; %s", Say(worn).c_str(), Say(pocket).c_str());
        return;
    }
    Next(Step::Send);
}

void StepSend(coop::net::Session* s) {
    g_profileEnded = g_profileTaken = false;
    const auto ended = [](bool applied) { g_profileEnded = true; g_profileTaken = applied; };
    if (coop::player_inventory_sync::SendProfileNow(s, ended)) { Next(Step::Flush); return; }
    if (Expired(kStepBoundMs)) End(RV::Outcome::Invalid, "the profile with both records was never sent");
}

void StepFlush() {
    if (!g_profileEnded) {
        if (Expired(kStepBoundMs)) End(RV::Outcome::Invalid, "the stream of the profile with both records never ended");
        return;
    }
    if (!g_profileTaken) {
        End(RV::Outcome::Invalid, "the host did not apply the profile with both records");
        return;
    }
    UE_LOGI("[CARRIED-DRILL] CLIENT LIFE DONE: the host has the profile with both records");
    g_step = Step::Done;
    // As a rejoin drill leaves: its own task, since the flee tears the session down under this tick.
    ue_wrap::game_thread::Post([] {
        auto& session = harness::session_runtime::Session();
        if (session.running()) coop::net_pump::FleeAfterNativeMenuTravel(session, "carried drill: life 1 leaves for the rejoin");
    });
}

// The second life: the profile was applied before the world loaded, so the records stand once the world is settled.
void StepBack() {
    ue_wrap::inventory::PlayerInventory now;
    if (!ue_wrap::inventory::ReadAll(now)) {
        if (Expired(kStepBoundMs)) End(RV::Outcome::Invalid, "the rejoined client's inventory never read");
        return;
    }
    const std::vector<Standing> standing = StandingContainers();
    const Read worn = ReadRecord("worn", kWornFill, WornPack(now), standing);
    const Read pocket = ReadRecord("inventory", kPocketFill, PocketedBox(now), standing);
    LogRead("life 2", worn);
    LogRead("life 2", pocket);
    UE_LOGI("[CARRIED-DRILL] client life 2: the game's screen is not opened: the tree's container view (openPropInv) takes a "
            "standing container, and a carried record has no actor; the slots above are read from GObjStack");
    if (!worn.present || !pocket.present) {
        End(RV::Outcome::Invalid, "the pack itself is gone: %s; %s", Say(worn).c_str(), Say(pocket).c_str());
        return;
    }
    if (Whole(worn) && Whole(pocket)) {
        End(RV::Outcome::Pass, "worn index %d holds %s, inventory index %d holds %s, no standing container shares either",
            worn.index, worn.holds.c_str(), pocket.index, pocket.holds.c_str());
        return;
    }
    End(RV::Outcome::Fail, "%s; %s", Say(worn).c_str(), Say(pocket).c_str());
}

}  // namespace

void End(RV::Outcome outcome, const char* fmt, ...) {
    char why[384];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(why, sizeof(why), fmt, args);
    va_end(args);
    RV::Say(kTag, outcome, "%s", why);
    g_step = Step::Done;
}

void ClientTick(coop::net::Session* s) {
    if (g_step == Step::Done || !coop::players::Registry::Get().Local() || !Due()) return;
    switch (g_step) {
    case Step::Settle:
        if (!g_stepMs) g_stepMs = ::GetTickCount64();
        if (!Settled()) {
            if (Expired(kSettleBoundMs)) End(RV::Outcome::Invalid, "this peer's world never settled");
        } else if (SecondLife()) {
            Next(Step::Back);
        } else if (HandArm()) {
            StartHandStep();
        } else {
            Next(Step::Find);
        }
        return;
    case Step::HandShown:  StepHandShown(); return;
    case Step::HandGone:   StepHandGone(); return;
    case Step::Find:       StepFind(); return;
    case Step::Arm:        TakeClientTick(); return;
    case Step::Wear:       StepWear(); return;
    case Step::Pocket:     StepPocket(); return;
    case Step::PocketWait:
        if (coop::prop_act_request::dev::PendingId() == 0) Next(Step::Read);
        else if (Expired(kStepBoundMs)) End(RV::Outcome::Invalid, "the host never answered the pocket of the gem box");
        return;
    case Step::Read:       StepRead(); return;
    case Step::Send:       StepSend(s); return;
    case Step::Flush:      StepFlush(); return;
    case Step::Back:
        if (OldArm()) OldClientTick();
        else StepBack();
        return;
    case Step::Done:       return;
    }
}

void ClientReset() {
    g_step = Step::Settle;
    g_stepMs = g_nextMs = 0;
    g_profileEnded = g_profileTaken = false;
    g_worn.Reset();
    g_pocket.Reset();
    TakeReset();
    OldReset();
}

}  // namespace coop::dev::carried_drill::detail

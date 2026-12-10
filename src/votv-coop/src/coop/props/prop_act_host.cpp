// coop/props/prop_act_host.cpp -- see coop/props/prop_act_host.h.

#include "coop/props/prop_act_host.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/creatures/kerfur_entity.h"
#include "coop/element/registry.h"
#include "coop/net/intent_queue.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/refusal_tally.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster_ledger.h"
#include "coop/props/host_spawn_watcher.h"
#include "coop/props/prop_act_families.h"
#include "coop/props/prop_act_judge.h"
#include "coop/props/prop_act_lines.h"
#include "coop/props/prop_act_request.h"
#include "coop/props/prop_act_state.h"
#include "coop/props/prop_hold.h"
#include "coop/props/prop_sound.h"
#include "coop/props/remote_prop.h"
#include "coop/props/snack_act.h"
#include "coop/requester_feedback/requester_feedback.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/prop_gather.h"
#include "ue_wrap/actors/prop_use.h"
#include "ue_wrap/actors/snack.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>

namespace coop::prop_act_host {
namespace {

namespace R  = ue_wrap::reflection;
using coop::net::PropActFamily;
using coop::net::PropActReason;
using coop::net::ReliableKind;

// Past this many queued requests (or the family's own queueDepth) a sender is refused with QueueFull. Past it for a sender whose world is not ready
// the request is only counted: nothing is sent to a link that cannot take it.
constexpr size_t kCap = 2;
// The pace heads are taken off a slot's queue at: one bucket for the prop verbs and every family that names no pace, and one for each
// family that does (Family::serveBudget).
constexpr coop::net::IntentBudget kBudget{4.0f, 2.0f};
// A HostRun verb's hints and sounds reach its asker through requester_feedback's seams, which settle in the session's first
// ticks: a request waits at its queue head for them this long, and past it is refused.
constexpr uint64_t kHostRunReadyMs = 5000;

struct Queued {
    coop::net::PropActRequestPayload req;
};

constexpr int kWaitCauses = static_cast<int>(WaitCause::kCount);
constexpr int kCommitSteps = 7;

constexpr size_t kEndedRing = 4;   // the props a slot's commits ended that DestroyedFor still answers for

struct Slot {
    coop::net::IntentQueue<Queued> queue;
    uint32_t answered[coop::net::kPropActReasons] = {};
    uint32_t waits[kWaitCauses] = {};
    uint32_t commits[kCommitSteps] = {};
    uint32_t maxDepth = 0;
    coop::net::IntentBucket serve[coop::prop_act_families::kMaxFamilies + 1];   // by the family's place in the table; the last is the shared one
    uint8_t grantedFamily = 0;  // the verb the slot's reservation was granted for; 0 while it holds none
    bool hostRunWaiting = false;   // the head waits for the feedback seams (a HostRun family); the stamp is its own
    uint64_t hostRunSinceMs = 0;
    bool hostRunSaid = false;      // the bound's refusal, said once for the slot
    // The props the slot's own committed uses ended on the host, newest over oldest (DestroyedFor): what a family's verb that
    // follows the commit in the slot's queue names after the prop is gone.
    struct Ended {
        uint32_t eid = 0;
        std::wstring cls;
        ue_wrap::FVector at{};
    };
    Ended ended[kEndedRing];
    uint8_t endedNext = 0;
};

coop::net::Session* g_session = nullptr;
coop::roster_ledger::PerSlotState<Slot> g_slots;
uint32_t g_tally[static_cast<int>(Tally::kCount)] = {};
coop::net::RefusalTally g_refusals{"prop_act"};

bool InRoster(int slot) { return slot >= 1 && slot < coop::net::kMaxPeers; }
// Role only for the departure: a stopped session (a teardown) still owes its reservations their release and their tally, as
// container_act_host's departure does; IsHost also needs the session running.
bool IsHostRole() { return g_session && g_session->role() == coop::net::Role::Host; }
bool IsHost() { return IsHostRole() && g_session->running(); }
coop::net::RefusalTally::Clock::time_point Now() { return coop::net::RefusalTally::Clock::now(); }

// A class by name, re-resolved when the cached one is no longer alive: a world reload can re-create a class.
void* ResolveClass(ue_wrap::CachedObjRef& ref, const wchar_t* name) {
    if (ref.Alive()) return ref.Raw();
    ref.Set(ue_wrap::object_index::ClassByName(name));
    return ref.Raw();
}

// The use family's classes: the ones whose eat the player is offered and whose use this lane carries (a snack's is
// applied by coop/props/snack_act, the others destroyed).
// `foodBody` marks prop_food_C's own row, the one whose `notEdible` the game tests before it eats.
struct UseClass {
    const wchar_t* name;
    bool foodBody;
    ue_wrap::CachedObjRef cls;
};
UseClass g_useClasses[] = {{L"prop_food_C", true, {}}, {L"prop_food_mre_C", false, {}},
                           {L"prop_sleeppills_C", false, {}}, {L"prop_snack_C", false, {}},
                           {L"prop_medkit_pack_C", false, {}}};

// An MRE's open and a first aid kit's unpack roll their contents with the game's own `spawn`, which reads nothing of the
// player. The host runs it on its copy before the destroy, so the contents are host-born and reach every peer; the
// opener only removes its copy. Both play the MRE's opening.
ue_wrap::CachedObjRef g_mreClass, g_kitClass;
uint32_t g_unpacksRolled = 0;
void (*g_onHeldAtDeparture)(uint8_t slot, uint32_t eid) = nullptr;   // dev seam, null by default
void (*g_onHostRun)(uint8_t slot, const coop::net::PropActRequestPayload& req, void* target) = nullptr;   // dev seam, null by default

bool IsUnpackable(void* actor) {
    void* const mre = ResolveClass(g_mreClass, L"prop_food_mre_C");
    void* const kit = ResolveClass(g_kitClass, L"prop_medkit_pack_C");
    void* const cls = R::ClassOf(actor);
    return (mre && ue_wrap::prop::WalksToBase(cls, mre)) || (kit && ue_wrap::prop::WalksToBase(cls, kit));
}

bool IsKit(void* actor) {
    void* const kit = ResolveClass(g_kitClass, L"prop_medkit_pack_C");
    return kit && ue_wrap::prop::WalksToBase(R::ClassOf(actor), kit);
}

// An unpack's `spawn` (an MRE's, a first aid kit's) can end in lib_C::progressAchievement (the MRE's: "jackpot",
// "rippedOff", "robbed"), which progresses the profile of the machine that runs it: here the host's, for an unpack it did
// not do. The watch cancels it for the span of the roll, as player_damage's watch cancels the cremator's for a peer's burn
// (player_damage.cpp, OnAchievementPre). Named residual: the opener earns none, since its copy no longer runs `spawn` and
// nothing carries an award to it.
UE_FACT_FN(kRowAchievement, "prop_act_host", L"lib_C", L"progressAchievement", Declared);
constexpr int kUnpackAchievementTag = 0x4D524541;  // 'MREA'
bool g_rollingUnpack = false;
uint32_t g_unpackAchievementsRefused = 0;

ue_wrap::script_gate::Verdict OnUnpackAchievementPre(const ue_wrap::script_gate::Call&) {
    if (!g_rollingUnpack) return ue_wrap::script_gate::Verdict::Run;
    if (++g_unpackAchievementsRefused <= 3)
        UE_LOGI("prop_act: refused an achievement of an unpack's roll for a client's open (#%u) -- it is the opener's",
                g_unpackAchievementsRefused);
    return ue_wrap::script_gate::Verdict::Cancel;
}

// True when the contents were rolled. A roll that cannot run still lets the destroy proceed, so it is tallied. Each
// class (an MRE, a first aid kit) has its own `spawn`, which the thunk asks of the actor's class.
bool RollUnpack(void* actor, uint8_t slot, uint32_t eid) {
    g_rollingUnpack = true;
    // The births of this call are named exactly: the act drill's unpack steps say their contents from them.
    coop::host_spawn_watcher::dev::CaptureBirths(true);
    const bool rolled = ue_wrap::prop_use::CallUnpackSpawn(actor);
    coop::host_spawn_watcher::dev::CaptureBirths(false);
    g_rollingUnpack = false;
    if (!rolled) {
        ++g_tally[static_cast<int>(Tally::UnpackRollFailed)];
        UE_LOGW("prop_act: the %ls eid %u unpacked for slot %u could not roll its contents",
                R::ToString(R::NameOf(R::ClassOf(actor))).c_str(), static_cast<unsigned>(eid),
                static_cast<unsigned>(slot));
        return false;
    }
    ++g_unpacksRolled;
    return true;
}

// The cooking foods whose own actionOptionIndex turns them into another food on action 4 (a raw patty into a raw
// sausage and back, the burger and hotdog dough into buns) and destroys them, never reaching the food's eat: on a
// client's granted use the host runs that conversion on its copy, so what it makes is host-born and reaches every peer,
// and the client only removes its copy (prop_act_request's kConvert).
// The lantern prank's notepad converts the same way, whatever the action: a plain notebook and the door-bashing Ariral
// (arirSlapper_C, a follower the npc lane mirrors through its spawn source) are the host's. So does the Arirals' bomb box on
// action 4: its explosion is the host's, which the explosion lane sends to every peer (Ghezra/Multivoid issue 64).
constexpr const wchar_t* kConverts[] = {L"prop_cookingFood_rawPatty_C", L"prop_cookingFood_rawSausage_C",
                                        L"prop_cookingFood_doughBurger_C", L"prop_cookingFood_doughHotdog_C",
                                        L"prop_bombbox_C", L"prop_notebook_busterSpawner_C"};
static_assert(std::size(kConverts) == coop::prop_act_request::kConvertCount, "one watch row per convertible class");
// The order is the one of prop_act_request's PreConvert<I> rows (patty, sausage, burger dough, hotdog dough, bomb box, notepad), and the
// notepad, whose row converts on any action, is the last: a reorder of either table fails the build here.
constexpr bool ConvertIs(size_t i, std::wstring_view name) { return std::wstring_view(kConverts[i]) == name; }
static_assert(ConvertIs(0, L"prop_cookingFood_rawPatty_C") && ConvertIs(1, L"prop_cookingFood_rawSausage_C") &&
                  ConvertIs(2, L"prop_cookingFood_doughBurger_C") && ConvertIs(3, L"prop_cookingFood_doughHotdog_C") &&
                  ConvertIs(4, L"prop_bombbox_C") &&
                  ConvertIs(coop::prop_act_request::kBusterNoteIndex, L"prop_notebook_busterSpawner_C"),
              "kConverts is in the order of prop_act_request's conversion rows");
ue_wrap::CachedObjRef g_convertCls[std::size(kConverts)];
uint32_t g_conversionsRun = 0;

bool IsConvertible(void* actor) {
    void* const cls = actor ? R::ClassOf(actor) : nullptr;
    for (size_t i = 0; i < std::size(kConverts); ++i) {
        void* const c = ResolveClass(g_convertCls[i], kConverts[i]);
        if (c && ue_wrap::prop::WalksToBase(cls, c)) return true;
    }
    return false;
}

// The conversion, on the host's copy, for `slot`'s granted use. True when the copy ended in it.
bool Convert(void* actor, uint8_t slot, uint32_t eid) {
    ue_wrap::CachedObjRef before;
    before.Set(actor);
    constexpr uint8_t kConvertAction = 4;   // the action the foods' and the bomb box's bodies switch on; it reads no player
    // The births of this call are named exactly: the act drill's convert steps say what the host made from them.
    coop::host_spawn_watcher::dev::CaptureBirths(true);
    const bool ran = ue_wrap::prop_use::CallActionOptionIndex(actor, coop::players::Registry::Get().Local(), nullptr, {},
                                                             kConvertAction, nullptr);
    coop::host_spawn_watcher::dev::CaptureBirths(false);
    if (!before.Is(actor)) {
        ++g_conversionsRun;
        return true;
    }
    ++g_tally[static_cast<int>(Tally::ConvertFailed)];
    UE_LOGW("prop_act: the %ls eid %u converted for slot %u did not end its copy (ran %d) -- destroyed instead",
            R::ToString(R::NameOf(R::ClassOf(actor))).c_str(), static_cast<unsigned>(eid), static_cast<unsigned>(slot),
            ran ? 1 : 0);
    return false;
}

// Food-body classes that are not offered the use: the plush offers no option (its getActionOptions is empty), and
// the others own their action 4, whose destroy is carried by another request.
constexpr const wchar_t* kUseDenied[] = {L"prop_eriePlush_C", L"prop_food_shrimp_C", L"prop_dingus_C",
                                         L"prop_cookietray_C", L"prop_breadmold_bread_C"};
ue_wrap::CachedObjRef g_useDenied[std::size(kUseDenied)];

// Classes whose act facts could not be read, said once each per session.
std::unordered_set<std::wstring> g_unreadSaid;

void NoteUnread(void* actor) {
    const std::wstring name = R::ToString(R::NameOf(R::ClassOf(actor)));
    if (g_unreadSaid.insert(name).second) UE_LOGW("prop_act: cannot read %ls's act facts -- refusing it", name.c_str());
}

// Reads the facts of the pocket (or hold) verb into the pure traits; `read` says whether they could be read.
void PocketTraits(void* actor, internal::ActTraits& t) {
    ue_wrap::prop_gather::PocketFacts f{};
    t.read = ue_wrap::prop_gather::ReadPocketFacts(actor, f);
    if (!t.read) return;
    t.collectRefused = f.collectRefused;
    t.child = f.child;
    t.frozen = f.frozen;
    t.simulating = f.simulating;
    t.canCollect = f.canCollect;
    t.heavy = f.heavy;
    t.meshRoot = f.meshRoot;
    t.volumeFits = f.volumeFits;
    t.saveClass = f.saveClass;
}

void HoldTraits(void* actor, internal::ActTraits& t) {
    ue_wrap::prop_gather::HoldFacts f{};
    t.read = ue_wrap::prop_gather::ReadHoldFacts(actor, f);
    if (!t.read) return;
    t.pickupRefused = f.pickupRefused;
    t.ignoreSave = f.ignoreSave;
    t.child = f.child;
    t.frozen = f.frozen;
    t.simulating = f.simulating;
    t.canHold = f.canHold;
    t.heavy = f.heavy;
    t.saveClass = f.saveClass;
    t.equipRow = f.equipRow;
}

// The use verb's traits: the class the game offers the eat on, and for food's body whether it is edible. The term that
// refuses the class when it is not offered, none when it is.
std::optional<Tally> UseTraits(void* actor, internal::ActTraits& t) {
    void* const cls = R::ClassOf(actor);
    for (size_t i = 0; i < std::size(kUseDenied); ++i) {
        void* const c = ResolveClass(g_useDenied[i], kUseDenied[i]);
        if (c && ue_wrap::prop::WalksToBase(cls, c)) return Tally::FitDenied;
    }
    // A conversion is offered whatever the food's own edibility: its body never reaches the eat.
    if (IsConvertible(actor)) {
        t.offered = true;
        t.foodBody = false;
        t.read = true;
        return std::nullopt;
    }
    const UseClass* row = nullptr;
    for (UseClass& u : g_useClasses) {
        void* const c = ResolveClass(u.cls, u.name);
        if (c && ue_wrap::prop::WalksToBase(cls, c)) {
            row = &u;
            break;
        }
    }
    if (!row) return Tally::FitNoUseRow;
    t.offered = true;
    t.foodBody = row->foodBody;
    t.read = true;
    if (row->foodBody) {
        int32_t uses = 0;
        t.read = ue_wrap::prop_use::ReadFoodUse(actor, uses, t.notEdible);
    }
    return std::nullopt;
}

// Does the act the request names fit `actor`, by the game's own conditions for that verb? The trash lanes own the
// trash actors, so no verb takes them. Nothing is tallied here: `why` gets the first term that refuses, when one is
// named.
bool FitCensus(void* actor, uint8_t family, std::optional<Tally>& why) {
    why.reset();
    if (!internal::IsPropFamily(family)) {   // a registered family judges itself (prop_act_families)
        why = Tally::FitBadFamily;
        return false;
    }
    if (ue_wrap::prop::IsTrashActor(actor) || ue_wrap::prop::IsTrashBitsPile(actor)) {
        why = Tally::FitTrash;
        return false;
    }
    internal::ActTraits t{};
    const bool use = family == static_cast<uint8_t>(PropActFamily::Use);
    if (use) {
        why = UseTraits(actor, t);
        if (why) return false;
    } else {
        if (!ue_wrap::prop::IsDescendantOfProp(actor)) {
            why = Tally::FitNotProp;
            return false;
        }
        t.driven = coop::remote_prop::IsActorDrivenByOtherThan(actor, -1);
        if (family == static_cast<uint8_t>(PropActFamily::Pocket)) PocketTraits(actor, t);
        else HoldTraits(actor, t);
    }
    if (!t.read) NoteUnread(actor);
    const bool fits = use ? internal::UseFits(t)
                          : family == static_cast<uint8_t>(PropActFamily::Pocket) ? internal::PocketFits(t)
                                                                                 : internal::HoldFits(t);
    if (fits) return true;
    why = internal::FirstRefusal(family, t);
    return false;
}

// The request's verdict on its act: the first term that refuses is tallied; the reply stays WrongFamily. A verb byte
// that names no verb is refused here as a second defence and not tallied: OnRequest tallied it on arrival.
bool FamilyFits(void* actor, uint8_t family) {
    std::optional<Tally> why;
    if (FitCensus(actor, family, why)) return true;
    if (why && *why != Tally::FitBadFamily) ++g_tally[static_cast<int>(*why)];
    return false;
}

// A family's budget refused the request just judged: its reply says so (QueueFull's line) instead of a wrong item.
bool g_fitBudget = false;
// A family's judge asked the request to wait (Tally::FitFamilyWait): ServeHead keeps it at its queue head.
bool g_fitWait = false;
// ... and the wait is for a HostRun family's feedback seams, not for a held item's key.
bool g_waitFeedback = false;

// A HostRun family's verb runs on the host's copy inside the asker's feedback scope, so its seams must stand first. A seam this
// process will never have refuses the request; one not standing yet holds it at its queue head, for the bound the request's own
// stamp measures (set when the head first waits, cleared when it leaves the head).
bool HostRunSeamsStand(uint8_t slot) {
    namespace RF = coop::requester_feedback;
    Slot& sl = g_slots[slot];
    if (!RF::Refused() && RF::Ready()) return true;
    if (!RF::Refused()) {
        const uint64_t now = coop::net::NowMs();
        if (!sl.hostRunWaiting) {
            sl.hostRunWaiting = true;
            sl.hostRunSinceMs = now;
        }
        if (now - sl.hostRunSinceMs < kHostRunReadyMs) {
            g_fitWait = true;
            g_waitFeedback = true;
            return false;
        }
    }
    ++g_tally[static_cast<int>(Tally::FitFamilyUnread)];
    if (!sl.hostRunSaid) {
        sl.hostRunSaid = true;
        UE_LOGW("prop_act: slot %u's host-run verb is refused -- the asker's feedback seams %s", static_cast<unsigned>(slot),
                RF::Refused() ? "will never stand" : "did not stand in time");
    }
    return false;
}

// A registered family's own conditions, judged after the live, hold and reach steps; the term that refused it is tallied.
bool RegisteredFits(const coop::prop_act_families::Family& fam, uint8_t slot, const Queued& q, void* actor) {
    if (fam.apply == coop::prop_act_families::Apply::HostRun && !HostRunSeamsStand(slot)) return false;
    const std::optional<Tally> why = fam.judge(*g_session, slot, q.req, actor);
    g_fitWait = why && *why == Tally::FitFamilyWait;
    if (why && !g_fitWait) ++g_tally[static_cast<int>(*why)];
    g_fitBudget = why && *why == Tally::FitFamilyBudget;
    return !why;
}

// The reply goes to the sender alone: MTA broadcasts its entry confirm because every peer animates the entry
// (CGame.cpp:3196-3197), while here nobody else shows anything before the destroy.
bool Answer(uint8_t slot, const coop::net::PropActReplyPayload& reply) {
    const size_t i = reply.granted ? 0 : reply.reason;
    if (i < coop::net::kPropActReasons) ++g_slots[slot].answered[i];
    return g_session->SendReliableToSlot(slot, ReliableKind::PropActReply, &reply, sizeof(reply));
}

// Reads Decide's inputs in Decide's order and stops at the first that decides, so a request that must wait reads only
// what the wait needs.
void ReadInputs(uint8_t slot, const Queued& q, internal::ActInputs& in, void*& actor, float& dist, float& allowed) {
    g_fitBudget = false;
    g_fitWait = false;
    g_waitFeedback = false;
    in.worldReady = g_session->IsSlotWorldReady(slot);
    if (!in.worldReady) return;
    const coop::prop_act_families::Family* const fam = coop::prop_act_families::Find(q.req.family);
    in.holdsReservation = !(fam && fam->ignoresReservation) && coop::prop_hold::HoldsReservation(slot);
    if (in.holdsReservation) return;
    // A dead sender is refused at once, for every verb: MTA refuses an unspawned player before the enter request (CGame.cpp:3096,
    // :3826). The puppet's life is the host's own read.
    in.askerDead = coop::players::Registry::Get().LifeOf(slot) == coop::players::PuppetLife::Dead;
    if (in.askerDead) return;
    if (!coop::prop_act_judge::ReadTarget(*g_session, slot, q.req, in, actor, dist, allowed)) return;
    // The act's facts are the dear reads, so they come last; MTA's entry tests its cheap conditions first too
    // (trailer, action, occupant, then distance: CGame.cpp:3105-3113).
    in.familyFits = fam ? RegisteredFits(*fam, slot, q, actor) : FamilyFits(actor, q.req.family);
}

// The slot's reservation and the verb it was granted for move together: prop_hold keeps at most one reservation per
// slot, so one grantedFamily per slot mirrors it, set at the grant and cleared at every release.
bool ReserveFor(uint8_t slot, const coop::net::PropActRequestPayload& req, void* actor) {
    if (!coop::prop_hold::Reserve(slot, req.id, req.eid, actor)) return false;
    g_slots[slot].grantedFamily = req.family;
    // The kit's roll is its `drop` list, whose contents a bare kit's dump cannot show: the grant says what this copy holds.
    int32_t drops = 0;
    if (req.family == static_cast<uint8_t>(PropActFamily::Use) && IsKit(actor))
        UE_LOGI("prop_act: first aid kit eid %u granted to slot %u: its drop list holds %d entries (the property `drop`)",
                static_cast<unsigned>(req.eid), static_cast<unsigned>(slot),
                ue_wrap::prop_use::ReadUnpackDropCount(actor, drops) ? drops : -1);
    return true;
}

void ReleaseFor(int slot) {
    coop::prop_hold::Release(slot);
    g_slots[slot].grantedFamily = 0;
    coop::prop_act_families::OnRelease(static_cast<uint8_t>(slot));
}

// One queued request, judged.
coop::net::Served ServeHead(uint8_t slot, const Queued& q) {
    internal::ActInputs in;
    void* actor = nullptr;
    float dist = -1.f, allowed = -1.f;
    ReadInputs(slot, q, in, actor, dist, allowed);
    if (g_fitWait) {   // the family waits for the held item's key: the request stays, and the judge refuses it at the bound
        ++g_slots[slot].waits[static_cast<int>(g_waitFeedback ? WaitCause::Feedback : WaitCause::HeldKey)];
        return coop::net::Served::Wait;
    }

    internal::ActVerdict v = internal::Decide(in);
    if (v == internal::ActVerdict::Wait) {
        // A request waits where MTA answers or drops at once (a sender not joined, CGame.cpp:3025; one with an action in
        // flight, FAIL_ACTION at :3350): a peer joining mid-activity is never refused for it.
        const WaitCause cause = !in.worldReady ? WaitCause::NotReady
                                : in.holdsReservation ? WaitCause::Reservation : WaitCause::NoBody;
        ++g_slots[slot].waits[static_cast<int>(cause)];
        return coop::net::Served::Wait;
    }
    g_slots[slot].hostRunWaiting = false;   // the request leaves the head here: a later one starts its own bound
    const auto* const fam = v == internal::ActVerdict::Grant ? coop::prop_act_families::Find(q.req.family) : nullptr;
    // A family that ignores reservations (a crank beside a pour) reserves and releases nothing: the slot's own reservation, held
    // for another verb, is not its to end.
    const bool keepsNone = fam && fam->ignoresReservation;
    if (v == internal::ActVerdict::Grant && !keepsNone) ReserveFor(slot, q.req, actor);
    // A family with no replay and no commit applies BEFORE its grant is answered, as MTA changes a vehicle's exit state
    // first and answers the failure to the requester (CGame.cpp:3475-3508): a write that fails is a refusal, never a
    // grant that did nothing. A HostRun family's apply is the game's own body run on the host's copy, inside the scope that
    // sends the asker the hints and sounds it makes: the one place such a scope opens.
    const bool atGrant = fam && fam->apply == coop::prop_act_families::Apply::AtGrant;
    const bool hostRun = fam && fam->apply == coop::prop_act_families::Apply::HostRun;
    bool applied = true;
    if (atGrant) {
        applied = fam->applyAtGrant(slot, actor);
    } else if (hostRun) {
        const coop::requester_feedback::Scope feedback(slot, 0);
        applied = fam->applyHostRun(*g_session, slot, q.req, actor);
        if (applied && g_onHostRun) g_onHostRun(slot, q.req, actor);
    }
    if (!applied) {
        if (!keepsNone) ReleaseFor(slot);
        ++g_tally[static_cast<int>(Tally::FitFamilyUnread)];
        v = internal::ActVerdict::WrongFamily;
    }
    const bool budget = v == internal::ActVerdict::WrongFamily && g_fitBudget;
    const coop::net::PropActReplyPayload reply =
        budget ? coop::net::PropActReplyPayload{q.req.id, 0, static_cast<uint8_t>(PropActReason::QueueFull)}
               : *internal::ReplyFor(v, q.req.id);
    if (!reply.granted) {
        coop::prop_act_lines::HostRefuse(*g_session, slot, q.req.id, reply.reason);   // the hint and cue, ahead of the reply
        // A refused ask of a state family is answered with the state the host holds, so a copy that was wrong is put right (MTA's
        // server sends the value back to the source when it refuses a change, CGame.cpp:2745-2752); no state for a target not found.
        const auto* const asked = coop::prop_act_families::Find(q.req.family);
        if (asked && asked->stateKind != 0 && actor) coop::prop_act_state::SendStateTo(slot, actor);
    }
    const bool sent = Answer(slot, reply);
    if (v == internal::ActVerdict::Grant) {
        if (!sent) {
            if (!keepsNone) ReleaseFor(slot);
            ++g_tally[static_cast<int>(Tally::GrantUnsent)];
            UE_LOGW("prop_act: the grant for slot %u id %u was not sent -- released", static_cast<unsigned>(slot),
                    static_cast<unsigned>(q.req.id));
        } else if ((atGrant || hostRun) && !keepsNone) {
            ReleaseFor(slot);
        }
    } else {
        g_refusals.Note(slot, budget ? "over the family's budget" : internal::VerdictName(v), Now());
    }
    UE_LOGI("prop_act: slot %u family %u eid %u -> %s (dist %.0f of %.0f uu)", static_cast<unsigned>(slot),
            static_cast<unsigned>(q.req.family), static_cast<unsigned>(q.req.eid),
            v == internal::ActVerdict::Grant && !sent ? "grant-unsent" : internal::VerdictName(v), dist,
            allowed);
    return coop::net::Served::Done;
}

void LogCommit(uint8_t slot, const coop::net::PropActCommitPayload& p, const char* outcome) {
    UE_LOGI("prop_act: commit slot %u id %u eid %u -> %s", static_cast<unsigned>(slot), static_cast<unsigned>(p.id),
            static_cast<unsigned>(p.eid), outcome);
}

// A committed use is about to end the prop `actor` (element `eid`): its class and place are kept for the slot (a ring of
// kEndedRing), since the family verb the client asks after the use (an eaten food's leftover) arrives behind the commit.
void NoteEnded(uint8_t slot, uint32_t eid, void* actor) {
    ue_wrap::FVector at{};
    if (!actor || !ue_wrap::engine::TryGetActorLocation(actor, at)) return;
    Slot& sl = g_slots[slot];
    Slot::Ended& e = sl.ended[sl.endedNext];
    sl.endedNext = static_cast<uint8_t>((sl.endedNext + 1) % kEndedRing);
    e.eid = eid;
    e.cls = R::ToString(R::NameOf(R::ClassOf(actor)));
    e.at = at;
}

void ClearEnded(uint8_t slot) {
    for (Slot::Ended& e : g_slots[slot].ended) e = Slot::Ended{};
    g_slots[slot].endedNext = 0;
}

}  // namespace

void Install(coop::net::Session* session) {
    g_session = session;
    if (!ue_wrap::script_gate::WatchName(kRowAchievement, kUnpackAchievementTag, &OnUnpackAchievementPre, nullptr))
        UE_LOGE("prop_act: the achievement watch did not register -- the host earns an unpack's achievements for a "
                "client's unpack");
}

void Tick() {
    if (!IsHost()) return;
    UE_ASSERT_GAME_THREAD("prop_act_host::Tick");
    for (uint8_t slot = 1; slot < coop::net::kMaxPeers; ++slot) {
        Slot& sl = g_slots[slot];
        const Queued* const head = sl.queue.Front();
        if (!head) continue;
        // A family that paces itself serves from its own bucket of this slot, at its own budget; every other head, the prop verbs
        // and the families that name none, shares the slot's one (the last).
        const coop::prop_act_families::Family* const fam = coop::prop_act_families::Find(head->req.family);
        const bool paced = fam && (fam->serveBudget.burst > 0.0f || fam->serveBudget.perSecond > 0.0f);
        sl.queue.Serve(sl.serve[paced ? coop::prop_act_families::IndexOf(head->req.family) : coop::prop_act_families::kMaxFamilies],
                       paced ? fam->serveBudget : kBudget, coop::net::NowMs,
                       [&](const Queued& q) { return ServeHead(slot, q); });
    }
    g_refusals.Flush(Now());
}

void OnRequest(const coop::net::PropActRequestPayload& p, uint8_t senderSlot) {
    if (!IsHost()) return;
    UE_ASSERT_GAME_THREAD("prop_act_host::OnRequest");
    if (!InRoster(senderSlot)) return;   // the dispatcher counted it
    // The verb byte is judged before any world read. MTA ends the sender on an unknown action (CGame.cpp:3798-3802);
    // here the byte is refused with a reply, counted and never queued, and only the edge's budget ends a peer. As on
    // a full queue, a sender whose world is not ready is counted and not answered.
    // The bytes an honest client writes zero are refused the same way: `pad`, and the argument of the three prop verbs.
    const bool strayBytes = p.pad != 0 || (internal::IsPropFamily(p.family) &&
                                           std::any_of(std::begin(p.verb), std::end(p.verb), [](char c) { return c != 0; }));
    if (!internal::KnownFamily(p.family) || strayBytes) {
        ++g_tally[static_cast<int>(Tally::FitBadFamily)];
        if (g_session->IsSlotWorldReady(senderSlot)) {
            coop::prop_act_lines::HostRefuse(*g_session, senderSlot, p.id, static_cast<uint8_t>(PropActReason::WrongFamily));
            Answer(senderSlot, *internal::ReplyFor(internal::ActVerdict::WrongFamily, p.id));
            g_refusals.Note(senderSlot, internal::VerdictName(internal::ActVerdict::WrongFamily), Now());
        }
        return;
    }
    Slot& sl = g_slots[senderSlot];
    const coop::prop_act_families::Family* const fam = coop::prop_act_families::Find(p.family);
    const size_t cap = fam && fam->queueDepth != 0 ? fam->queueDepth : kCap;   // a family names how many of its requests may queue
    if (sl.queue.size() >= cap) {
        if (!g_session->IsSlotWorldReady(senderSlot)) {
            ++g_tally[static_cast<int>(Tally::QueueFullUnready)];
            return;
        }
        coop::prop_act_lines::HostRefuse(*g_session, senderSlot, p.id, static_cast<uint8_t>(PropActReason::QueueFull));
        Answer(senderSlot, coop::net::PropActReplyPayload{p.id, 0, static_cast<uint8_t>(PropActReason::QueueFull)});
        g_refusals.Note(senderSlot, "queue full", Now());
        return;
    }
    Queued q;
    q.req = p;
    sl.queue.Push(std::move(q), cap);   // room was checked above
    sl.maxDepth = std::max<uint32_t>(sl.maxDepth, static_cast<uint32_t>(sl.queue.size()));
}

bool DestroyedFor(uint8_t slot, uint32_t eid, std::wstring& cls, ue_wrap::FVector& at) {
    if (!InRoster(slot)) return false;
    for (const Slot::Ended& e : g_slots[slot].ended)
        if (e.eid == eid && eid != 0) {
            cls = e.cls;
            at = e.at;
            return true;
        }
    return false;
}

void OnCommit(const coop::net::PropActCommitPayload& p, uint8_t senderSlot) {
    if (!IsHost()) return;
    UE_ASSERT_GAME_THREAD("prop_act_host::OnCommit");
    if (!InRoster(senderSlot)) return;
    // No act re-judge here: MTA's NOTIFY_IN re-tests only that the reservation stands (CGame.cpp:3376-3383).
    void* actor = nullptr;
    const bool matched = coop::prop_hold::Match(senderSlot, p.id, p.eid, &actor);
    // A registered family is granted on the element type it names; the commit is routed by the grant's family, never to the
    // destroy.
    const coop::prop_act_families::Family* const fam = coop::prop_act_families::Find(g_slots[senderSlot].grantedFamily);
    const bool familyApply = fam && fam->apply == coop::prop_act_families::Apply::AtCommit;
    const bool liveAndSame = actor && actor == (fam ? coop::element::LiveActorOfType(p.eid, fam->target)
                                                     : coop::element::LivePropActor(p.eid));
    // A snack's own commit words are for a USE grant alone: the pocket and the hold of a snack keep the destroy path.
    const bool snackUse = liveAndSame && g_slots[senderSlot].grantedFamily == static_cast<uint8_t>(PropActFamily::Use) &&
                          ue_wrap::snack::IsSnack(actor);
    const internal::CommitStep step = internal::DecideCommit(matched, p.committed, liveAndSame, snackUse, p.flags, familyApply);
    ++g_slots[senderSlot].commits[static_cast<int>(step)];
    if (step == internal::CommitStep::BadCommit) {
        // An unmatched commit owns nothing; a matched one with a bad byte keeps its reservation for the real commit.
        ++g_tally[static_cast<int>(Tally::BadCommit)];
        g_refusals.Note(senderSlot, "bad commit", Now());
        return;
    }
    switch (step) {
    case internal::CommitStep::BadCommit:
        return;
    case internal::CommitStep::Abort:
        // A snack's use that aborted may have run the eater on the client's copy (an unreadable copy aborts): the host's
        // state is published so that copy is put back.
        if (snackUse) coop::snack_act::NoteAborted(actor);
        // A registered family's commit that aborted may have left the client's copy ahead of the host's: it is put back.
        if (familyApply && actor) fam->aborted(senderSlot, actor);
        ReleaseFor(senderSlot);
        LogCommit(senderSlot, p, internal::CommitName(step));
        return;
    case internal::CommitStep::TargetGone:
        ++g_tally[static_cast<int>(Tally::TargetGone)];
        ReleaseFor(senderSlot);
        LogCommit(senderSlot, p, internal::CommitName(step));
        return;
    case internal::CommitStep::SnackEnded:
    case internal::CommitStep::SnackApplied:
        // The reservation is released after the apply, which may end the host's copy; the apply never reads it.
        coop::snack_act::OnCommit(g_session, actor, p, senderSlot);
        ReleaseFor(senderSlot);
        LogCommit(senderSlot, p, internal::CommitName(step));
        return;
    case internal::CommitStep::FamilyApply: {
        // The apply reads the family's record of the judge, which the release then drops; a refused one puts the asker's copy back.
        const auto refused = fam->applyAtCommit(senderSlot, actor);
        if (refused) { ++g_tally[static_cast<int>(*refused)]; coop::prop_act_state::SendStateTo(senderSlot, actor); }
        ReleaseFor(senderSlot);
        LogCommit(senderSlot, p, refused ? "family-refused" : internal::CommitName(step));
        return;
    }
    case internal::CommitStep::Destroy:
        break;
    }
    // A conversion ends the host's copy itself, and the destroy seam sends that end to every peer; one that did not end
    // it is destroyed below, as the client's copy already is. The reservation goes first: the host's own watch on the
    // four bodies refuses a call on a prop another slot holds.
    // The act drill's red arm: the conversion is skipped, so the drill's convert steps must fail.
    static const bool convertOff = coop::config::ResolveFlag(coop::config_registry::rows::prop_act_convert_off);
    if (!convertOff && g_slots[senderSlot].grantedFamily == static_cast<uint8_t>(PropActFamily::Use) &&
        IsConvertible(actor)) {
        ReleaseFor(senderSlot);
        if (Convert(actor, senderSlot, p.eid)) {
            LogCommit(senderSlot, p, "converted");
            return;
        }
    }
    // The act drill's red arm: the open is skipped, so the drill's unpack steps must fail.
    static const bool unpackOff = coop::config::ResolveFlag(coop::config_registry::rows::prop_act_mre_open_off);
    // The roll needs the live actor, so it runs before the destroy; the opening is heard after the destroy's result.
    ue_wrap::FVector unpackAt{};
    bool unpackRolled = false;
    if (!unpackOff && g_slots[senderSlot].grantedFamily == static_cast<uint8_t>(PropActFamily::Use) && IsUnpackable(actor))
        unpackRolled = RollUnpack(actor, senderSlot, p.eid) && ue_wrap::engine::TryGetActorLocation(actor, unpackAt);
    // The eid alone names the prop (no key), so the key fallback can never pick a sibling.
    ue_wrap::CachedObjRef before;
    before.Set(actor);
    NoteEnded(senderSlot, p.eid, actor);
    coop::net::PropDestroyPayload dp{};
    dp.elementId = p.eid;
    coop::remote_prop::DestroyJudged(dp, senderSlot, static_cast<PropActFamily>(g_slots[senderSlot].grantedFamily));
    const bool destroyed = !before.Is(actor);
    if (internal::AfterDestroy(destroyed) == internal::AfterStep::FanOut) {
        coop::kerfur_entity::ReleaseKerfurForEid(p.eid);
        g_session->SendReliable(ReliableKind::PropDestroy, &dp, sizeof(dp), senderSlot);
        if (unpackRolled) coop::prop_sound::PlayMreOpenAt(coop::players::Registry::Get().Local(), unpackAt);
    } else {
        ++g_tally[static_cast<int>(Tally::DestroyFailed)];
        UE_LOGE("prop_act: the host could not destroy eid %u for slot %u -- the client holds the item and the prop "
                "stands on every peer", static_cast<unsigned>(p.eid), static_cast<unsigned>(senderSlot));
    }
    ReleaseFor(senderSlot);
    LogCommit(senderSlot, p, destroyed ? "destroy" : "destroy-failed");
}

// MTA releases a departed ped's vehicle in the element's destructor (CPed.cpp:92-127); the roster's departure is the
// destructor here.
void OnPeerGone(uint8_t slot) {
    if (!IsHostRole() || !InRoster(slot)) return;
    g_slots[slot].hostRunWaiting = false;   // the leaver's head is gone with it, and its bound with the stamp
    g_slots[slot].hostRunSaid = false;
    ClearEnded(slot);
    coop::prop_act_families::OnPeerGone(slot);
    coop::prop_act_judge::ResetBudgetsOf(slot);
    if (!coop::prop_hold::ReservationCount(slot)) return;
    const uint32_t eid = coop::prop_hold::ReservedEid(slot);
    ++g_tally[static_cast<int>(Tally::HeldAtDisconnect)];
    UE_LOGI("prop_act: slot %u left holding a reservation (eid %u) -- released", static_cast<unsigned>(slot),
            static_cast<unsigned>(eid));
    ReleaseFor(slot);
    if (g_onHeldAtDeparture) g_onHeldAtDeparture(slot, eid);
}

const char* TallyName(Tally t) {
    static const char* const kNames[] = {
        "target_gone", "bad_commit", "held_at_disconnect", "destroy_failed", "queue_full_unready", "bad_sender",
        "grant_unsent", "unpack_roll_failed", "convert_failed", "fit_unread", "fit_bad_family", "fit_trash", "fit_not_prop", "fit_denied", "fit_no_use_row",
        "fit_collect_refused", "fit_pickup_refused", "fit_ignore_save", "fit_child", "fit_physics",
        "fit_can_collect", "fit_can_hold", "fit_heavy", "fit_mesh_root", "fit_volume", "fit_save_class",
        "fit_equip_row", "fit_not_edible", "fit_family_arg", "fit_family_rule", "fit_family_hand",
        "fit_family_budget", "fit_family_unread", "fit_family_wait"};
    static_assert(std::size(kNames) == static_cast<size_t>(Tally::kCount), "a name for every tally");
    return t < Tally::kCount ? kNames[static_cast<int>(t)] : "";
}

void OnDisconnect() {
    std::string fits;   // the session's act refusals, said once at its end
    for (int i = static_cast<int>(Tally::FitUnread); i < static_cast<int>(Tally::kCount); ++i) {
        if (!g_tally[i]) continue;
        fits += ' ';
        fits += TallyName(static_cast<Tally>(i));
        fits += '=';
        fits += std::to_string(g_tally[i]);
    }
    if (!fits.empty()) UE_LOGI("prop_act: fit refusals this session:%s", fits.c_str());
    std::string ranShort;   // the acts the host could not run for a client, said once at the session's end
    for (const Tally t : {Tally::UnpackRollFailed, Tally::ConvertFailed}) {
        if (!g_tally[static_cast<int>(t)]) continue;
        ranShort += std::string(" ") + TallyName(t) + "=" + std::to_string(g_tally[static_cast<int>(t)]);
    }
    if (!ranShort.empty()) UE_LOGW("prop_act: acts that did not run this session:%s", ranShort.c_str());
    std::fill(std::begin(g_tally), std::end(g_tally), 0u);
    g_unpacksRolled = 0;
    g_conversionsRun = 0;
    g_unreadSaid.clear();
    g_refusals.Clear();
    for (int slot = 1; slot < coop::net::kMaxPeers; ++slot) {
        ReleaseFor(slot);
        g_slots[slot].hostRunWaiting = false;
        g_slots[slot].hostRunSaid = false;
        ClearEnded(static_cast<uint8_t>(slot));
    }
    coop::prop_act_families::OnDisconnect();
    coop::prop_act_judge::ResetBudgets();
}

void NoteBadSender() { ++g_tally[static_cast<int>(Tally::BadSender)]; }

void NoteShortPayload(uint8_t senderSlot) { g_refusals.Note(senderSlot, "payload not the exact length", Now()); }

uint32_t AnsweredFor(int slot, PropActReason reason) {
    const size_t i = static_cast<size_t>(reason);
    return InRoster(slot) && i < coop::net::kPropActReasons ? g_slots[slot].answered[i] : 0;
}

uint32_t TallyOf(Tally t) { return t < Tally::kCount ? g_tally[static_cast<int>(t)] : 0; }

uint32_t UnpacksRolled() { return g_unpacksRolled; }

uint32_t ConversionsRun() { return g_conversionsRun; }

namespace dev {

void SetOnHeldAtDeparture(void (*fn)(uint8_t slot, uint32_t eid)) { g_onHeldAtDeparture = fn; }

void SetOnHostRun(void (*fn)(uint8_t slot, const coop::net::PropActRequestPayload& req, void* target)) { g_onHostRun = fn; }

bool CensusFits(void* actor, uint8_t family, Tally* first) {
    std::optional<Tally> why;
    const bool fits = FitCensus(actor, family, why);
    if (first) *first = why.value_or(Tally::kCount);
    return fits;
}

}  // namespace dev

uint32_t WaitsOf(int slot, WaitCause c) {
    return InRoster(slot) && c < WaitCause::kCount ? g_slots[slot].waits[static_cast<int>(c)] : 0;
}

uint32_t MaxDepthOf(int slot) { return InRoster(slot) ? g_slots[slot].maxDepth : 0; }

uint32_t AnsweredTotal(int slot) {
    uint32_t total = 0;
    if (!InRoster(slot)) return 0;
    for (const uint32_t n : g_slots[slot].answered) total += n;
    return total;
}

uint32_t CommitsOf(int slot, internal::CommitStep s) {
    const int i = static_cast<int>(s);
    return InRoster(slot) && i >= 0 && i < kCommitSteps ? g_slots[slot].commits[i] : 0;
}

}  // namespace coop::prop_act_host

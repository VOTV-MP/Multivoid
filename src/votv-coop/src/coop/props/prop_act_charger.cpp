// coop/props/prop_act_charger.cpp -- a battery charger's put and take (family 46 of prop_act's registry): one charger for
// everybody.
//
// 0.9.0n prop_batteryCharger_C: four slot energies `b1`..`b4` (-1 empty), `plugged` the batteries in, `lookingAt` the slot
// under the viewer's eye. actionOptionIndex action 4 runs putIn(player) on the slot `lookingAt`: a full one spawns a
// prop_batts_acc with its energy and puts it in the player's inventory (mainPlayer_C::putObjectInventory2, whose answer the
// body does not read), an empty one takes the energy of a held prop_batts_acc and destroys it; both move `plugged` and run
// upd(), which only changes what is seen. The tick, while the cord is in, charges every occupied slot at the same rate on
// every copy (the cord crosses already, coop/interactables/cord_sync), so no level is streamed: the host's is told at a put,
// a take and to a joiner. The body reads the asker's hand and fills its inventory, so the asker's copy replays it
// (AtCommit) and the host judges, reserves, counts the battery through the hand lane and writes the slot at the commit, as
// the butter churn's pour and take do.

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/element.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/hand_spend.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_act_families.h"
#include "coop/props/prop_act_lines.h"
#include "coop/props/prop_act_request.h"
#include "coop/props/prop_act_run.h"
#include "coop/props/prop_act_state.h"
#include "coop/props/prop_record_claims.h"

#include "ue_wrap/actors/miner.h"   // ReadHold: the player's holding_name and holding_actor
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string>

namespace coop::prop_act_charger {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace sg = ue_wrap::script_gate;
namespace RQ = coop::prop_act_request;
namespace PF = coop::prop_act_families;
namespace RU = coop::prop_act_run;
namespace M  = ue_wrap::miner;
using coop::prop_act_host::Tally;

UE_FACT_FN(kRowAction, "prop_act_charger", L"prop_batteryCharger_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowPocket, "prop_act_charger", L"mainPlayer_C", L"putObjectInventory2", Declared);
constexpr int kTagAction = 0x50424301, kTagPocket = 0x50424302;   // "PBC" 1 and 2

constexpr const wchar_t* kCharger = L"prop_batteryCharger_C";
constexpr const wchar_t* kClasses[] = {kCharger, nullptr};
constexpr const wchar_t* kBattery = L"prop_batts_acc_C";
constexpr uint8_t kActPutIn = 4;               // the game's interaction action
constexpr uint8_t kOpPut = 1, kOpTake = 2;     // verb[0]
constexpr int kSlots = 4;
constexpr uint8_t kStateKind = 23;
constexpr uint8_t kStateLen = kSlots * sizeof(float) + sizeof(int32_t);   // b1..b4, then plugged
constexpr const char* kDead = "a client's put into or take from a battery charger runs on its copy alone, unasked: two players could "
                              "each take one battery";
constexpr const char* kPocketDead = "a granted take cannot tell whether its battery fit the client's inventory";

R::InstanceOffset s_slot[kSlots] = {R::InstanceOffset(L"b1"), R::InstanceOffset(L"b2"), R::InstanceOffset(L"b3"),
                                    R::InstanceOffset(L"b4")};
R::InstanceOffset s_plugged(L"plugged");
R::InstanceOffset s_looking(L"lookingAt");
R::InstanceOffset s_energy(L"energy");

// The drill's red arms (off).
bool RedIs(const char* arm) {
    static const std::string red = coop::config::ResolveEnum(::coop::config_registry::rows::charger_red);
    return red == arm;
}

bool InRoster(uint8_t slot) { return slot >= 1 && slot < N::kMaxPeers; }

// ---- the charger's and the battery's fields ----

float* FloatOf(void* obj, R::InstanceOffset& io) {
    const int32_t off = obj ? io.Of(obj) : -1;
    return off >= 0 ? reinterpret_cast<float*>(static_cast<char*>(obj) + off) : nullptr;
}

int32_t* IntOf(void* obj, R::InstanceOffset& io) {
    const int32_t off = obj ? io.Of(obj) : -1;
    return off >= 0 ? reinterpret_cast<int32_t*>(static_cast<char*>(obj) + off) : nullptr;
}

float* SlotOf(void* charger, int i) { return i >= 0 && i < kSlots ? FloatOf(charger, s_slot[i]) : nullptr; }

// The receive bounds of an energy: a battery's, or a slot's -1 for none.
bool EnergyFits(float v) { return std::isfinite(v) && v >= 0.f && v <= 100.f; }
bool SlotFits(float v) { return v == -1.f || EnergyFits(v); }

bool IsBattery(void* actor) { return actor && coop::hand_item::ClassNameIsA(R::ClassNameOf(actor), kBattery); }

// `player`'s hand item, or false for an empty hand.
bool ReadHand(void* player, void*& held) {
    std::wstring name;
    held = nullptr;
    return player && M::ReadHold(player, name, held) && held && R::IsLive(held);
}

void CallUpd(void* charger) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(charger), L"upd"));
    if (f.valid()) ue_wrap::Call(charger, f);
}

uint8_t ActionOf(const sg::Call& c) {
    static R::ParamOffset s_action(L"action");
    const int32_t off = c.function && c.locals ? s_action.Of(c.function) : -1;
    return off >= 0 ? c.locals[off] : 0xFF;
}

void* ParamObject(const sg::Call& c, R::ParamOffset& po) {
    const int32_t off = c.locals ? po.Of(c.function) : -1;
    void* p = nullptr;
    if (off >= 0) std::memcpy(&p, c.locals + off, sizeof(p));
    return p;
}

// The verb: the op, the slot and, for a put, the battery's energy as a float; every byte past that is zero.
struct Act {
    uint8_t op = 0, slot = 0;
    float energy = 0.f;
};

bool Parse(const char (&verb)[N::kPropActVerbBytes], Act& a) {
    a.op = static_cast<uint8_t>(verb[0]);
    a.slot = static_cast<uint8_t>(verb[1]);
    if ((a.op != kOpPut && a.op != kOpTake) || a.slot >= kSlots) return false;
    const size_t end = a.op == kOpPut ? 2 + sizeof(float) : 2;
    for (size_t i = end; i < sizeof(verb); ++i)
        if (verb[i] != 0) return false;
    a.energy = 0.f;
    if (a.op != kOpPut) return true;
    std::memcpy(&a.energy, verb + 2, sizeof(a.energy));
    return EnergyFits(a.energy);
}

// CLIENT: the battery a put was asked with, the one that replays; the take's new battery, which the pocket's input names, and
// whether the pocket took it (-1: the pocket never answered, 0: it did not fit, 1: it did).
ue_wrap::CachedObjRef g_asked;
bool g_takeRunning = false;
ue_wrap::CachedObjRef g_takeActor;
int g_takeResult = -1;
bool g_takePocketed = false;

// What the judge found for a slot, kept from its grant to the commit that applies it.
struct Judged {
    bool valid = false;
    Act act{};
};
Judged g_judged[N::kMaxPeers];

// ---- the watches ----

// CLIENT: a put or take on a shared charger is asked of the host, which judges and reserves; the grant replays this very
// action, which runs. HOST: its own press is cancelled only while a guest holds the reservation.
sg::Verdict PreAction(const sg::Call& c) {
    static R::ParamOffset s_player{L"player"};
    N::Session* const s = RQ::internal::LinkedSession();
    if (!s || !c.object || ActionOf(c) != kActPutIn) return sg::Verdict::Run;
    if (RQ::internal::ReplayingTarget(c.object)) return sg::Verdict::Run;
    if (s->role() == N::Role::Host) return RedIs("nohostpre") ? sg::Verdict::Run : RQ::internal::HostPre(c.object);
    if (RedIs("noask")) return sg::Verdict::Run;
    EL::ElementId eid = EL::kInvalidId;
    if (!PF::SharedTarget(c.object, EL::ElementType::Prop, eid)) {
        if (!PF::NotBoundYet(c.object, c.object)) return sg::Verdict::Run;
        coop::prop_act_lines::ShowNotReady();
        return sg::Verdict::Cancel;
    }
    const int32_t* const looking = IntOf(c.object, s_looking);
    if (!looking) return sg::Verdict::Run;
    const int at = *looking;
    const float* const slot = SlotOf(c.object, at);
    // No slot under the eye: the body's select falls to its default, 0, so it takes that for a filled slot and makes an empty
    // battery out of nothing. The host, never asked, would not know it.
    if (!slot) return sg::Verdict::Cancel;
    RQ::Pending p;
    p.eid = eid;
    p.row = RQ::kFamily;
    p.target.Set(c.object);
    p.verb[1] = static_cast<char>(at);
    void* held = nullptr;
    if (*slot >= 0.f) {
        p.verb[0] = static_cast<char>(kOpTake);
    } else {
        // An empty slot takes a held battery alone; with any other hand the body only says its hint.
        void* const player = ParamObject(c, s_player);
        if (!player || !coop::players::Registry::Get().IsLocal(player) || !ReadHand(player, held) || !IsBattery(held))
            return sg::Verdict::Run;
        const float* const energy = FloatOf(held, s_energy);
        if (!energy) return sg::Verdict::Run;
        p.verb[0] = static_cast<char>(kOpPut);
        std::memcpy(p.verb + 2, energy, sizeof(float));
        // The hold goes on the one ordered lane ahead of the ask, so the host's record of the hand is the item asked about.
        if (coop::hand_item::IsLocalHandViewActor(held)) coop::hand_item::AnnounceHeldNow(*s, player, held);
    }
    if (RQ::Ask(p, N::PropActFamily::Charger) && held) g_asked.Set(held);
    return sg::Verdict::Cancel;
}

// HOST: the host player's own press ran on its copy: every client hears the slots when their occupancy moved.
void PostAction(const sg::Call& c) {
    N::Session* const s = RQ::internal::LinkedSession();
    if (s && s->role() == N::Role::Host && c.object && ActionOf(c) == kActPutIn) coop::prop_act_state::Changed(c.object);
}

// CLIENT: a granted take runs the copy's own action 4; the battery it makes goes through putObjectInventory2, whose input and
// answer are read here.
sg::Verdict PrePocket(const sg::Call& c) {
    if (!g_takeRunning || !c.locals) return sg::Verdict::Run;
    static R::ParamOffset s_pin(L"InputPin");
    g_takeActor.Set(ParamObject(c, s_pin));
    return sg::Verdict::Run;
}

void PostPocket(const sg::Call& c) {
    if (!g_takeRunning || !c.locals) return;
    static R::ParamOffset s_ret(L"return");
    const int32_t off = s_ret.Of(c.function);
    if (off < 0) return;
    const uint8_t* const out = sg::OutParamPtr(c, off);
    g_takeResult = (out ? *out : c.locals[off]) != 0 ? 1 : 0;
}

// ---- the replay ----

// The copy's own action 4 on `slot`: the body reads the member `lookingAt`, written for the call and put back after it.
bool PressSlot(void* charger, void* local, int slot) {
    int32_t* const looking = IntOf(charger, s_looking);
    if (!looking) return false;
    const int32_t was = *looking;
    *looking = slot;
    const bool ran = RU::RunAction(charger, kActPutIn, local);
    *looking = was;
    return ran;
}

// CLIENT, a granted take: a battery that did not fit is destroyed: the host keeps the slot's.
bool RunTake(void* charger, void* local, int slot) {
    g_takeRunning = true;
    g_takeActor.Set(nullptr);
    g_takeResult = -1;
    const bool ran = PressSlot(charger, local, slot);
    g_takeRunning = false;
    g_takePocketed = ran && g_takeResult == 1;
    if (!g_takePocketed) {
        if (void* const battery = g_takeActor.Get()) E::DestroyActor(battery);
    }
    UE_LOGI("prop_act_charger: CLIENT the host granted the take of slot %d -- %s (ran=%d)", slot,
            g_takePocketed ? "pocketed" : "not pocketed, returned", ran ? 1 : 0);
    g_takeActor.Set(nullptr);
    return ran;
}

// Action 4 does whatever the copy's slot says, so the direction is checked first: a put runs only on an empty slot with the
// battery that was asked with still in the hand, a take only on a full one.
bool RunVerb(void* charger, void* local, const PF::Verb& verb) {
    g_takePocketed = false;
    Act a;
    if (!Parse(verb, a)) return false;
    const float* const slot = SlotOf(charger, a.slot);
    if (!slot) return false;
    if (a.op == kOpTake) return *slot >= 0.f && RunTake(charger, local, a.slot);
    void* held = nullptr;
    if (*slot >= 0.f || !ReadHand(local, held) || held != g_asked.Get() || !IsBattery(held)) return false;
    return PressSlot(charger, local, a.slot);
}

// 1 when the game's verb did what the asker's copy was asked for: the battery gone from the hand, or into the inventory.
uint8_t CommitWord(void*, const PF::Verb& verb) {
    Act a;
    if (!Parse(verb, a)) return 0;
    if (a.op == kOpTake) return g_takePocketed ? 1 : 0;
    const uint8_t word = g_asked.Raw() && !g_asked.Alive() ? 1 : 0;
    g_asked.Reset();
    return word;
}

// ---- the host ----

// HOST: a put needs an empty slot and a battery in the asker's recorded hand; a take needs a full slot, and the asker is sent
// the host's charger first, on the same ordered lane as the grant, so its replay pockets the host's energy.
std::optional<Tally> Judge(N::Session& session, uint8_t slot, const N::PropActRequestPayload& req, void* charger) {
    if (!InRoster(slot)) return Tally::FitFamilyArg;
    g_judged[slot] = Judged{};
    Act a;
    if (!Parse(req.verb, a)) return Tally::FitFamilyArg;
    const float* const b = SlotOf(charger, a.slot);
    if (!b || !IntOf(charger, s_plugged)) return Tally::FitFamilyUnread;
    if (a.op == kOpPut) {
        coop::hand_item::ApplyOwedNow(session, slot);
        if (!coop::hand_item::HeldClassIsA(slot, kBattery)) return Tally::FitFamilyHand;
        if (*b >= 0.f) return Tally::FitFamilyRule;
    } else {
        if (*b < 0.f) return Tally::FitFamilyRule;
        coop::prop_act_state::SendStateTo(slot, charger);
    }
    g_judged[slot] = Judged{true, a};
    return std::nullopt;
}

// A commit of 1 on a charger the host's own hand changed inside the round trip: the asker's copy is put back to the host's
// state and the term that refused is returned.
std::optional<Tally> FailedApply(uint8_t slot, void* charger, const char* what, Tally term) {
    coop::prop_act_state::SendStateTo(slot, charger);
    UE_LOGI("prop_act_charger: slot %u's %s found its charger changed -- not applied, the asker's copy is put back",
            static_cast<unsigned>(slot), what);
    return term;
}

// The one use a battery in the hand gives.
bool OneUse(const std::wstring&, uint32_t& uses) {
    uses = 1;
    return true;
}

std::optional<Tally> ApplyAtCommit(uint8_t slot, void* charger) {
    if (!InRoster(slot) || !g_judged[slot].valid) return Tally::FitFamilyArg;
    const Act a = g_judged[slot].act;
    const char* const what = a.op == kOpPut ? "put" : "take";
    float* const b = SlotOf(charger, a.slot);
    int32_t* const plugged = IntOf(charger, s_plugged);
    if (!b || !plugged) return FailedApply(slot, charger, what, Tally::FitFamilyUnread);
    if (a.op == kOpPut) {
        if (*b >= 0.f) return FailedApply(slot, charger, what, Tally::FitFamilyRule);
        bool unread = false;
        if (!coop::hand_spend::SpendA(slot, kBattery, &OneUse, unread))
            return FailedApply(slot, charger, what, Tally::FitFamilyHand);
        *b = a.energy;
        ++*plugged;
    } else {
        if (*b < 0.f) return FailedApply(slot, charger, what, Tally::FitFamilyRule);
        *b = -1.f;
        --*plugged;
    }
    CallUpd(charger);
    UE_LOGI("prop_act_charger: HOST slot %u %s slot %u of a charger", static_cast<unsigned>(slot),
            a.op == kOpPut ? "put a battery into" : "took the battery of", static_cast<unsigned>(a.slot));
    coop::prop_act_state::Changed(charger);
    return std::nullopt;
}

// The asker's replay ran nothing or did not finish and the commit was 0: its copy is put back to the host's state.
void Aborted(uint8_t slot, void* charger) {
    if (!InRoster(slot) || !charger) return;
    coop::prop_act_state::SendStateTo(slot, charger);
    UE_LOGI("prop_act_charger: HOST slot %u's %s did not run on its copy -- the reservation is released, the copy put back",
            static_cast<unsigned>(slot), g_judged[slot].act.op == kOpTake ? "take" : "put");
}

void OnRelease(uint8_t slot) {
    if (InRoster(slot)) g_judged[slot] = Judged{};
}

void OnPeerGone(uint8_t slot) {
    if (InRoster(slot)) g_judged[slot] = Judged{};
}

void OnDisconnect() {
    for (Judged& j : g_judged) j = Judged{};
    g_asked.Reset();
    g_takeActor.Set(nullptr);
    g_takeRunning = false;
    g_takeResult = -1;
    g_takePocketed = false;
}

// ---- the state: b1..b4 and plugged ----

bool Read(void* charger, uint8_t* buf, uint8_t& len) {
    float b[kSlots];
    for (int i = 0; i < kSlots; ++i) {
        const float* const v = SlotOf(charger, i);
        if (!v) return false;
        // Bounded to what the receiver accepts.
        b[i] = *v >= 0.f ? (*v < 100.f ? *v : 100.f) : -1.f;
    }
    const int32_t* const p = IntOf(charger, s_plugged);
    if (!p) return false;
    const int32_t plugged = *p < 0 ? 0 : (*p > kSlots ? kSlots : *p);
    std::memcpy(buf, b, sizeof(b));
    std::memcpy(buf + sizeof(b), &plugged, sizeof(plugged));
    len = kStateLen;
    return true;
}

// CLIENT: the host's slots onto this copy, and what is seen follows by the game's own upd().
bool Write(void* charger, const uint8_t* buf, uint8_t len, bool /*join: the same either way*/) {
    if (len != kStateLen) return false;
    float* b[kSlots];
    for (int i = 0; i < kSlots; ++i) {
        b[i] = SlotOf(charger, i);
        if (!b[i]) return false;
    }
    int32_t* const plugged = IntOf(charger, s_plugged);
    if (!plugged) return false;
    for (int i = 0; i < kSlots; ++i) std::memcpy(b[i], buf + i * sizeof(float), sizeof(float));
    std::memcpy(plugged, buf + kSlots * sizeof(float), sizeof(*plugged));
    CallUpd(charger);
    return true;
}

// No term ties `plugged` to the slots: an old record may load them apart.
bool Valid(const uint8_t* buf, uint8_t len) {
    if (len != kStateLen) return false;
    for (int i = 0; i < kSlots; ++i) {
        float v = 0.f;
        std::memcpy(&v, buf + i * sizeof(float), sizeof(v));
        if (!SlotFits(v)) return false;
    }
    int32_t plugged = 0;
    std::memcpy(&plugged, buf + kSlots * sizeof(float), sizeof(plugged));
    return plugged >= 0 && plugged <= kSlots;
}

// Which slots are occupied, and `plugged`: every copy's own tick charges at the same pace, so the energies travel with these
// changes and to a joiner, and are never resent.
uint64_t SignatureOfState(const uint8_t* buf, uint8_t) {
    uint64_t occupied = 0;
    for (int i = 0; i < kSlots; ++i) {
        float v = 0.f;
        std::memcpy(&v, buf + i * sizeof(float), sizeof(v));
        if (v >= 0.f) occupied |= 1ull << i;
    }
    int32_t plugged = 0;
    std::memcpy(&plugged, buf + kSlots * sizeof(float), sizeof(plugged));
    return (occupied << 32) | static_cast<uint32_t>(plugged);
}

// The fields the charger's state owns of its save record: its own record level (1) holds b1..b4 at floats[1][0..3], and
// ints[0][0] is `plugged`. The host keeps its own against a client's record (HostOnly: a charger a guest sets down keeps
// what it held).
void Install() {
    using ue_wrap::save_record::RecordGroup;
    coop::prop_record_claims::DeclareFieldsOwnedElsewhere(kCharger, {{RecordGroup::Floats, 1, 0, 4}, {RecordGroup::Ints, 0, 0, 1}},
                                                          coop::prop_record_claims::KeepScope::HostOnly);
}

// ---- the registry's entry ----

const PF::WatchDef kWatches[] = {
    {kRowAction, kTagAction, &PreAction, "put or take", kDead, &PostAction},
    {kRowPocket, kTagPocket, &PrePocket, "pocket", kPocketDead, &PostPocket},
};

const PF::Family kFamily = {
    .id = static_cast<uint8_t>(N::PropActFamily::Charger),
    .name = "battery charger put and take",
    .target = EL::ElementType::Prop,
    .apply = PF::Apply::AtCommit,
    .watches = kWatches,
    .watchCount = sizeof(kWatches) / sizeof(kWatches[0]),
    .runVerb = &RunVerb,
    .commitWord = &CommitWord,
    .judge = &Judge,
    .applyAtCommit = &ApplyAtCommit,
    .aborted = &Aborted,
    .onRelease = &OnRelease,
    .onPeerGone = &OnPeerGone,
    .onDisconnect = &OnDisconnect,
    .stateKind = kStateKind,
    .stateClasses = kClasses,
    .read = &Read,
    .write = &Write,
    .valid = &Valid,
    .signature = &SignatureOfState,
    .install = &Install,
};
const PF::Registrar kRegister(kFamily);

}  // namespace
}  // namespace coop::prop_act_charger

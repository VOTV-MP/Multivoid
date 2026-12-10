// coop/props/prop_act_stock.cpp -- the stock (family 23 of prop_act's registry, state kind 12): thirteen props that hold a count, a
// fill, a list or a flag the host keeps, and the two client presses on them the host runs.
//
// 0.9.0n. A scuba mask holds a tank (`fuel`, -1 without); a brick stack its `bricks`, a toilet roll its `sheets` (the host action
// family's, coop/props/prop_act_hostact); a compost bucket builds `level` 0..5 as it eats, and empties at a harvest (the used-on
// family's); a copper wire's `uses` fall as crafts spend it; a Firetank gas tank's `fuel` fills a gas can; a disc box's `discs` list
// its USB sticks; a pumpkin pie's `piecesLeft`, a shrimp bowl's `shrimps`, a gamer yogurt's `uses`, `open` and `cap`, a pizza's
// `open` and `health` (its slices) fall as a player takes or eats; a librarian candle burns 4-5 minutes once lit (`lig`, `secs`);
// a vaccine syringe is `used` once shot (the Consume family's shot).
// Each count was the machine's own. Now the host's copy is the count every peer takes (coop/props/prop_act_state): the verbs that
// move one are the host's (the host action and used-on families' applies, the Consume family's commits) and tell it, as the host's
// own bodies do, watched here; a joiner takes it in the snapshot. A pizza's lid and a librarian's light are a client's presses the
// host runs (Apply::HostRun). A compost bucket's eating and a poo's strike of a toilet roll are the host's alone. The state is six
// bytes (prop_act_kit). Ported from Ghezra/Multivoid's prop verb lane (#312-#349), whose 250 ms host sweep these watches replace.

#include "coop/props/prop_act_stock.h"

#include "prop_act_kit.h"  // co-located private header

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/props/prop_act_families.h"
#include "coop/props/prop_act_judge.h"
#include "coop/props/prop_act_run.h"
#include "coop/props/prop_act_state.h"

#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <optional>

namespace coop::prop_act_stock {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace EL = coop::element;
namespace sg = ue_wrap::script_gate;
namespace PF = coop::prop_act_families;
namespace K  = coop::prop_act_kit;
namespace CC = ue_wrap::component_calls;
namespace RU = coop::prop_act_run;
using coop::prop_act_host::Tally;

UE_FACT_FN(kRowScubaUse, "prop_act_stock", L"prop_equipment_scuba_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowStackUse, "prop_act_stock", L"prop_container_brickstack_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowRollUse, "prop_act_stock", L"prop_toiletPaperRoll_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowRollHit, "prop_act_stock", L"prop_toiletPaperRoll_C",
           L"BndEvt__prop_poo_physicsImpact_K2Node_ComponentBoundEvent_1_hitEvent__DelegateSignature", Declared);
UE_FACT_FN(kRowCompostEat, "prop_act_stock", L"prop_compostBucket_C", L"freezed", Declared);
UE_FACT_FN(kRowCompostUse, "prop_act_stock", L"prop_compostBucket_C", L"playerUsedOn", Declared);
UE_FACT_FN(kRowWireCraft, "prop_act_stock", L"prop_copperwire_C", L"craftDepleted", Declared);
UE_FACT_FN(kRowTankFill, "prop_act_stock", L"prop_firetankGastank_C", L"playerUsedOn", Declared);
UE_FACT_FN(kRowDiscTake, "prop_act_stock", L"prop_discBox_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowDiscPut, "prop_act_stock", L"prop_discBox_C", L"playerUsedOn", Declared);
UE_FACT_FN(kRowPieTake, "prop_act_stock", L"prop_pumpkinpie_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowShrimpTake, "prop_act_stock", L"prop_food_shrimp_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowYogurtUse, "prop_act_stock", L"prop_arirGamerYogur_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowLibrarianLight, "prop_act_stock", L"prop_librarian_C", L"attemptIgnite", Declared);
UE_FACT_FN(kRowPizzaUse, "prop_act_stock", L"prop_pizza_C", L"actionOptionIndex", Declared);
constexpr int kTagBase = 0x504D4F00;   // "PMO" + the watch's place

enum Kind : uint8_t { kScuba, kStack, kRoll, kCompost, kWire, kTank, kDiscs, kPie, kShrimp, kYogurt, kLibrarian, kPizza, kVaccine,
                      kKinds };
constexpr const wchar_t* kClasses[] = {L"prop_equipment_scuba_C", L"prop_container_brickstack_C", L"prop_toiletPaperRoll_C",
                                       L"prop_compostBucket_C", L"prop_copperwire_C", L"prop_firetankGastank_C", L"prop_discBox_C",
                                       L"prop_pumpkinpie_C", L"prop_food_shrimp_C", L"prop_arirGamerYogur_C", L"prop_librarian_C",
                                       L"prop_pizza_C", L"prop_vaccine_C", nullptr};
enum Op : uint8_t { kOpLid = 1, kOpLight, kOpEnd };   // verb[0]; neither takes an argument
constexpr const char* kOpName[] = {"", "pizza lid", "librarian light"};
constexpr uint8_t kActLid = 10;                 // the pizza box's lid (10 or 11 flip `open`)
constexpr uint8_t kHasTank = 1;
constexpr int32_t kFuelMax = 10000000;          // a scuba tank's fuel in hundredths: the used-on family's bound (100000)
constexpr uint8_t kLevelMax = 5;
constexpr int32_t kGatheredMax = 1000000;       // a compost bucket's `accumulate`, in thousandths
constexpr int32_t kCountMax = 65535;            // a stack's bricks, a roll's sheets, a wire's uses, a pie's slices, a bowl's shrimps
constexpr int32_t kMaxDiscs = 20;
constexpr uint8_t kYogurtOpen = 1, kYogurtCap = 2;
constexpr int32_t kMaxUses = 1000;
constexpr uint8_t kLit = 1;
constexpr int32_t kMaxSecs = 600;               // a light burns four to five minutes
constexpr int32_t kSecsStep = 30;               // its seconds as the flags carry them: half-minute steps
constexpr int32_t kMaxHealth = 0x7F;            // a pizza's slices left ride in the flags' upper seven bits
constexpr const char* kDead = "a client's press on a pizza or a librarian candle runs on its own copy alone, unasked";
constexpr const char* kTellDead = "a count's change on the host is told to no client, and a joiner's copy keeps the class default";
constexpr const char* kGateDead = "a client's copy of a compost bucket or a toilet roll runs a body that is the host's";

bool AskOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::prop_act_port_ask_off);
    return s;
}
bool TellOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::prop_act_port_tell_off);
    return s;
}
bool GateOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::prop_act_port_gate_off);
    return s;
}

uint32_t EidOf(void* prop) {
    const EL::ElementId eid = EL::Registry::Get().EidForActor(prop);
    return eid == EL::kInvalidId ? 0u : static_cast<uint32_t>(eid);
}
int KindOf(void* o) { return K::KindIndex(o, kClasses); }
void* g_applying = nullptr;   // CLIENT: the copy a host's state is written onto

// The count a kind keeps as an int32 field, or null for a kind of another shape.
const wchar_t* CountField(int kind) {
    switch (kind) {
    case kStack:  return L"bricks";
    case kRoll:   return L"sheets";
    case kWire:   return L"uses";
    case kPie:    return L"piecesLeft";
    case kShrimp: return L"shrimps";
    default:      return nullptr;
    }
}
// A fuel's coarse step, the change told: 0 empty, then one per 5 fuel, 255 at 1270 and past.
uint8_t FuelStep(float v) { return static_cast<uint8_t>(v <= 0.f ? 0 : v >= 1270.f ? 255 : static_cast<int>(v / 5.f) + 1); }

// A disc box's `discs` (a TArray of int32 kinds, each 0..2).
struct IntArr {
    int32_t* data;
    int32_t num;
    int32_t max;
};

}  // namespace

// ---- the disc box's list (prop_act_stock.h: the Consume family's commit writes it too) ----

bool ReadDiscs(void* box, int32_t* kinds, int32_t& n) {
    const int32_t off = box && R::IsLive(box) ? R::FindPropertyOffset(R::ClassOf(box), L"discs") : -1;
    if (off < 0) return false;
    const IntArr* const a = reinterpret_cast<const IntArr*>(static_cast<const char*>(box) + off);
    n = a->num < 0 ? 0 : a->num > kMaxDiscs ? kMaxDiscs : a->num;
    for (int32_t i = 0; i < n; ++i) kinds[i] = a->data[i] < 0 ? 0 : a->data[i] > kMaxDiscKind ? kMaxDiscKind : a->data[i];
    return true;
}

// The list as `n` kinds, redrawn by its own gen. A list that outgrows its buffer takes a new one of 20 (the old is left, as a
// rewrite of a save record leaves its buffers).
bool WriteDiscs(void* box, const int32_t* kinds, int32_t n) {
    const int32_t off = box && R::IsLive(box) ? R::FindPropertyOffset(R::ClassOf(box), L"discs") : -1;
    if (off < 0 || n < 0 || n > kMaxDiscs) return false;
    IntArr* const a = reinterpret_cast<IntArr*>(static_cast<char*>(box) + off);
    if (n > a->max || !a->data) {
        auto* const buf = static_cast<int32_t*>(R::EngineAlloc(sizeof(int32_t) * kMaxDiscs, alignof(int32_t)));
        if (!buf) return false;
        for (int32_t i = 0; i < a->num && i < kMaxDiscs; ++i) buf[i] = a->data[i];
        a->data = buf;
        a->max = kMaxDiscs;
    }
    for (int32_t i = 0; i < n; ++i) a->data[i] = kinds[i];
    a->num = n;
    CC::CallParamlessNamed(box, L"gen");
    return true;
}

namespace {

// ---- the state ----

bool ReadKv(void* prop, K::Kv& kv) {
    const int kind = KindOf(prop);
    if (kind < 0) return false;
    kv = K::Kv{static_cast<uint8_t>(kind), 0, 0};
    if (const wchar_t* const f = CountField(kind)) {
        // A count: the low byte its change, the count itself its value.
        const int32_t* const n = K::IntAt(prop, f);
        kv.value = n ? *n : 0;
        kv.flags = static_cast<uint8_t>(kv.value & 0xFF);
        return true;
    }
    switch (kind) {
    case kScuba: {
        // Whether it holds a tank, and the tank's fuel in hundredths.
        const float* const f = K::FloatAt(prop, L"fuel");
        const float fuel = f ? *f : -1.f;
        kv.flags = fuel >= 0.f ? kHasTank : 0;
        kv.value = fuel >= 0.f ? static_cast<int32_t>(fuel * 100.f) : -1;
        return true;
    }
    case kCompost: {
        const int32_t* const lv = K::IntAt(prop, L"level");
        const float* const acc = K::FloatAt(prop, L"accumulate");
        kv.flags = static_cast<uint8_t>(lv ? *lv : 0);
        kv.value = acc ? static_cast<int32_t>(*acc * 1000.f) : 0;
        return true;
    }
    case kTank: {
        const float* const f = K::FloatAt(prop, L"fuel");
        const float v = f ? *f : 0.f;
        std::memcpy(&kv.value, &v, sizeof(v));
        kv.flags = FuelStep(v);
        return true;
    }
    case kDiscs: {
        // Its count in the flags, its kinds in base 3 (3^20 fits 32 bits).
        int32_t kinds[kMaxDiscs] = {};
        int32_t n = 0;
        if (!ReadDiscs(prop, kinds, n)) return false;
        uint32_t v = 0;
        for (int32_t i = n - 1; i >= 0; --i) v = v * 3u + static_cast<uint32_t>(kinds[i]);
        kv.flags = static_cast<uint8_t>(n);
        kv.value = static_cast<int32_t>(v);
        return true;
    }
    case kYogurt: {
        const int32_t* const n = K::IntAt(prop, L"uses");
        kv.value = n ? *n : 0;
        kv.flags = static_cast<uint8_t>((K::GetBool(prop, L"open") ? kYogurtOpen : 0) | (K::GetBool(prop, L"cap") ? kYogurtCap : 0) |
                                        ((kv.value & 0x3F) << 2));
        return true;
    }
    case kLibrarian: {
        // Whether it burns, and while it burns its seconds in half-minute steps (its own tick counts them down on every copy; an
        // unlit candle's seconds are each copy's own roll, which its light replaces).
        const int32_t* const secs = K::IntAt(prop, L"secs");
        const bool lit = K::GetBool(prop, L"lig");
        kv.value = lit && secs ? *secs : 0;
        kv.flags = static_cast<uint8_t>((lit ? kLit : 0) | ((kv.value / kSecsStep) << 1));
        return true;
    }
    case kPizza: {
        const int32_t* const h = K::IntAt(prop, L"health");
        kv.value = h ? *h : 0;
        kv.flags = static_cast<uint8_t>((K::GetBool(prop, L"open") ? 1 : 0) | ((kv.value & kMaxHealth) << 1));
        return true;
    }
    case kVaccine:
        // Whether the syringe is spent: its flag, no value.
        kv.flags = K::GetBool(prop, L"used") ? 1 : 0;
        return K::HasBool(prop, L"used");
    default: return false;
    }
}

bool Read(void* prop, uint8_t* buf, uint8_t& len) {
    K::Kv kv;
    if (!ReadKv(prop, kv)) return false;
    K::Pack(kv, buf, len);
    return true;
}

bool Valid(const uint8_t* buf, uint8_t len) {
    K::Kv kv;
    if (!K::Unpack(buf, len, kv) || kv.kind >= kKinds) return false;
    if (CountField(kv.kind))
        return kv.value >= 0 && kv.value <= kCountMax && kv.flags == static_cast<uint8_t>(kv.value & 0xFF);
    switch (kv.kind) {
    case kScuba:   return kv.flags == kHasTank ? kv.value >= 0 && kv.value <= kFuelMax : kv.flags == 0 && kv.value == -1;
    case kCompost: return kv.flags <= kLevelMax && kv.value >= 0 && kv.value <= kGatheredMax;
    case kTank: {
        float v = 0.f;
        std::memcpy(&v, &kv.value, sizeof(v));
        return std::isfinite(v) && v >= 0.f && kv.flags == FuelStep(v);
    }
    case kDiscs: {
        if (kv.flags > kMaxDiscs) return false;
        uint64_t limit = 1;
        for (int i = 0; i < kv.flags; ++i) limit *= 3u;
        return static_cast<uint64_t>(static_cast<uint32_t>(kv.value)) < limit;
    }
    case kYogurt:    return kv.value >= 0 && kv.value <= kMaxUses && (kv.flags >> 2) == (kv.value & 0x3F);
    case kLibrarian: return kv.value >= 0 && kv.value <= kMaxSecs && (kv.flags >> 1) == kv.value / kSecsStep;
    case kPizza:     return kv.value >= 0 && kv.value <= kMaxHealth && (kv.flags >> 1) == kv.value;
    case kVaccine:   return kv.flags <= 1 && kv.value == 0;
    default:         return false;
    }
}

// The change told: the flags, which carry a fuel's step, a count's low byte, a level; a disc box's list is its value.
uint64_t Signature(const uint8_t* buf, uint8_t len) { return K::Signature(buf, len, len >= 1 && buf[0] != kDiscs); }

bool Write(void* prop, const uint8_t* buf, uint8_t len, bool /*join: each is its look either way*/) {
    K::Kv kv;
    if (!K::Unpack(buf, len, kv) || static_cast<int>(kv.kind) != KindOf(prop)) return false;
    g_applying = prop;
    if (const wchar_t* const f = CountField(kv.kind)) {
        if (int32_t* const n = K::IntAt(prop, f); n && *n != kv.value) {
            *n = kv.value;
            if (kv.kind == kPie || kv.kind == kShrimp) CC::CallParamlessNamed(prop, L"upd");
        }
        g_applying = nullptr;
        return true;
    }
    switch (kv.kind) {
    case kScuba: {
        float* const f = K::FloatAt(prop, L"fuel");
        const float fuel = (kv.flags & kHasTank) != 0 ? static_cast<float>(kv.value) / 100.f : -1.f;
        if (f && *f != fuel) {
            *f = fuel;
            CC::CallParamlessNamed(prop, L"init");
        }
        break;
    }
    case kCompost: {
        if (float* const acc = K::FloatAt(prop, L"accumulate")) *acc = static_cast<float>(kv.value) / 1000.f;
        if (int32_t* const lv = K::IntAt(prop, L"level"); lv && *lv != kv.flags) {
            *lv = kv.flags;
            CC::CallParamlessNamed(prop, L"upd");
        }
        break;
    }
    case kTank: {
        float v = 0.f;
        std::memcpy(&v, &kv.value, sizeof(v));
        if (float* const f = K::FloatAt(prop, L"fuel"); f && std::isfinite(v) && v >= 0.f) *f = v;
        break;
    }
    case kDiscs: {
        int32_t want[kMaxDiscs] = {}, have[kMaxDiscs] = {};
        int32_t n = 0;
        uint32_t v = static_cast<uint32_t>(kv.value);
        for (int32_t i = 0; i < kv.flags; ++i, v /= 3u) want[i] = static_cast<int32_t>(v % 3u);
        bool same = ReadDiscs(prop, have, n) && n == kv.flags;
        for (int32_t i = 0; same && i < n; ++i) same = have[i] == want[i];
        if (!same) WriteDiscs(prop, want, kv.flags);
        break;
    }
    case kYogurt: {
        int32_t* const n = K::IntAt(prop, L"uses");
        const bool o1 = (kv.flags & kYogurtOpen) != 0, c1 = (kv.flags & kYogurtCap) != 0;
        if (K::GetBool(prop, L"open") != o1 || K::GetBool(prop, L"cap") != c1 || (n && *n != kv.value)) {
            K::SetBool(prop, L"open", o1);
            K::SetBool(prop, L"cap", c1);
            if (n) *n = kv.value;
            CC::CallParamlessNamed(prop, L"set");
        }
        break;
    }
    case kLibrarian: {
        // Its light and its seconds: its own upd draws the light (and rolls seconds of its own, put back after).
        const bool lit = (kv.flags & kLit) != 0;
        if (K::HasBool(prop, L"lig") && K::GetBool(prop, L"lig") != lit) {
            K::SetBool(prop, L"lig", lit);
            CC::CallParamlessNamed(prop, L"upd");
        }
        if (int32_t* const secs = K::IntAt(prop, L"secs"); secs && lit) *secs = kv.value;
        break;
    }
    case kPizza: {
        const bool open = (kv.flags & 1) != 0;
        if (K::HasBool(prop, L"open") && K::GetBool(prop, L"open") != open) {
            K::SetBool(prop, L"open", open);
            CC::CallParamlessNamed(prop, L"openAnim");
        }
        if (int32_t* const h = K::IntAt(prop, L"health"); h && *h != kv.value) {
            *h = kv.value;
            CC::CallParamlessNamed(prop, L"updSlices");
        }
        break;
    }
    case kVaccine: {
        // Its own init redraws the syringe (the item's name follows `used`).
        const bool used = (kv.flags & 1) != 0;
        if (K::HasBool(prop, L"used") && K::GetBool(prop, L"used") != used) {
            K::SetBool(prop, L"used", used);
            CC::CallParamlessNamed(prop, L"init");
        }
        break;
    }
    default: break;
    }
    g_applying = nullptr;
    return true;
}

// ---- the client's half ----

bool ClientOwn(const sg::Call& c) {
    EL::ElementId eid = EL::kInvalidId;
    return K::IsClient() && c.object && c.object != g_applying && PF::SharedTarget(c.object, EL::ElementType::Prop, eid);
}

sg::Verdict AskHost(void* prop, uint8_t op) {
    if (AskOff()) return sg::Verdict::Run;
    const bool ok = K::Ask(prop, EL::ElementType::Prop, N::PropActFamily::Stock, op);
    UE_LOGI("prop_act_stock: CLIENT %s of eid %u asked of the host (ok=%d)", kOpName[op], EidOf(prop), ok ? 1 : 0);
    // ClientOwn said the copy is the host's: its body never runs here, whatever the ask came to (a refused ask is answered with the
    // host's state).
    return sg::Verdict::Cancel;
}

// A pizza box's lid (action 10 or 11); its bite is the Consume family's.
sg::Verdict PrePizza(const sg::Call& c) {
    const uint8_t a = K::ActionOf(c);
    return ClientOwn(c) && (a == kActLid || a == kActLid + 1) ? AskHost(c.object, kOpLid) : sg::Verdict::Run;
}
sg::Verdict PreLight(const sg::Call& c) {
    return ClientOwn(c) && !K::GetBool(c.object, L"lig") ? AskHost(c.object, kOpLight) : sg::Verdict::Run;
}
// A compost bucket's eating and a poo's strike of a toilet roll are the host's (the foods' ends, the roll's and the poo's cross).
sg::Verdict PreHostOnly(const sg::Call& c) { return ClientOwn(c) && !GateOff() ? sg::Verdict::Cancel : sg::Verdict::Run; }

// ---- the host's watches: a body that moved a count tells it ----

void PostTell(const sg::Call& c) {
    if (K::IsHost() && c.object && !TellOff()) coop::prop_act_state::Changed(c.object);
}

// ---- the host's half ----

std::optional<Tally> Judge(N::Session&, uint8_t slot, const N::PropActRequestPayload& req, void* prop) {
    const uint8_t op = static_cast<uint8_t>(req.verb[0]);
    if (op == 0 || op >= kOpEnd || !K::ZeroFrom(req.verb, 1)) return Tally::FitFamilyArg;
    if (KindOf(prop) != (op == kOpLid ? kPizza : kLibrarian)) return Tally::FitFamilyArg;
    if (op == kOpLight && K::GetBool(prop, L"lig")) return Tally::FitFamilyRule;   // burning already
    if (!coop::prop_act_judge::TakeBudget(static_cast<uint8_t>(N::PropActFamily::Stock), slot)) return Tally::FitFamilyBudget;
    return std::nullopt;
}

bool ApplyHostRun(N::Session&, uint8_t slot, const N::PropActRequestPayload& req, void* prop) {
    const K::HostRunScope running;
    const uint8_t op = static_cast<uint8_t>(req.verb[0]);
    if (op == kOpLid) {
        // The box's own lid verb, as that player's press: `open` flips and the lid plays.
        if (!RU::RunAction(prop, kActLid, RU::BodyOf(slot))) return false;
    } else {
        CC::CallParamlessNamed(prop, L"attemptIgnite");   // its own light on the host's copy
        if (!K::GetBool(prop, L"lig")) return false;       // the flag the call raises is read after it, as the crate's alarm is
    }
    UE_LOGI("prop_act_stock: HOST slot %u's %s of eid %u ran", static_cast<unsigned>(slot), kOpName[op], EidOf(prop));
    coop::prop_act_state::Changed(prop);
    return true;
}

void OnDisconnect() { g_applying = nullptr; }

// ---- the registry's entry ----

const PF::WatchDef kWatches[] = {
    {kRowScubaUse, kTagBase + 0, nullptr, "scuba mask's tank", kTellDead, &PostTell},
    {kRowStackUse, kTagBase + 1, nullptr, "brick stack's bricks", kTellDead, &PostTell},
    {kRowRollUse, kTagBase + 2, nullptr, "toilet roll's sheets", kTellDead, &PostTell},
    {kRowRollHit, kTagBase + 3, &PreHostOnly, "a poo's strike of a toilet roll", kGateDead},
    {kRowCompostEat, kTagBase + 4, &PreHostOnly, "compost bucket's eating", kGateDead, &PostTell},
    {kRowCompostUse, kTagBase + 5, nullptr, "compost bucket's harvest", kTellDead, &PostTell},
    {kRowWireCraft, kTagBase + 6, nullptr, "copper wire's uses", kTellDead, &PostTell},
    {kRowTankFill, kTagBase + 7, nullptr, "gas tank's fuel", kTellDead, &PostTell},
    {kRowDiscTake, kTagBase + 8, nullptr, "disc box's take", kTellDead, &PostTell},
    {kRowDiscPut, kTagBase + 9, nullptr, "disc box's put", kTellDead, &PostTell},
    {kRowPieTake, kTagBase + 10, nullptr, "pumpkin pie's slices", kTellDead, &PostTell},
    {kRowShrimpTake, kTagBase + 11, nullptr, "shrimp bowl's shrimps", kTellDead, &PostTell},
    {kRowYogurtUse, kTagBase + 12, nullptr, "gamer yogurt's uses", kTellDead, &PostTell},
    {kRowLibrarianLight, kTagBase + 13, &PreLight, "librarian candle light", kDead, &PostTell},
    {kRowPizzaUse, kTagBase + 14, &PrePizza, "pizza lid", kDead, &PostTell},
};

const PF::Family kFamily = {
    .id = static_cast<uint8_t>(N::PropActFamily::Stock),
    .name = "stock",
    .target = EL::ElementType::Prop,
    .apply = PF::Apply::HostRun,
    .watches = kWatches,
    .watchCount = sizeof(kWatches) / sizeof(kWatches[0]),
    .judge = &Judge,
    .onDisconnect = &OnDisconnect,
    .budget = {4.0f, 2.0f},
    .applyHostRun = &ApplyHostRun,
    .reachUU = 400.0f,     // a press at the use trace's length past the prop's bounds
    .ignoresHold = true,   // a lid or a light does not move its prop
    .onReply = &K::OnReply,
    .stateKind = kStateKind,
    .stateClasses = kClasses,
    .read = &Read,
    .write = &Write,
    .valid = &Valid,
    .signature = &Signature,
};
const PF::Registrar kRegister(kFamily);

}  // namespace
}  // namespace coop::prop_act_stock

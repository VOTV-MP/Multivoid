// coop/props/prop_act_usedon.cpp -- the used-on family (12): a client's held item used on a world prop that turns it into
// another, done by the host so the result is the host's and every player has it.
//
// 0.9.0n: a baking tray's playerUsedOn with `cookiedough` held runs lib.replaceProp(self, "bakingtray_raw", delete) and destroys
// the held dough; a bread mold's with `doughball` held spawns the `bmold_0` prop at its own transform and destroys the held dough
// and itself; a meatball's with a held prop named `french_sl` destroys the held fries and spawns `streamerbait` 50 cm above its
// centre of mass, and stays. On a client each result was born there alone (no player spawn verb authored it), while the tray's
// and the mold's destroy crossed: everyone else lost the item. Now a client's use is cancelled and asked of the host
// (coop/props/prop_act_families); granted, the client's replay destroys its own held item, as the game's verb does, and commits.

#include "coop/config/config.h"

// At the commit the host spends the hold (coop/player/hand_spend) and makes the result on its copy, the gamemode's own spawn by
// row name or the library's replace, so the result and the old prop's end reach every player. Flour's left click on a water
// bucket of 30 or more (its water to 5, a dough ball 25 cm above) and a scuba tank's on a mask with no tank (the fuel the host reads off
// its copy of the tank goes into the mask, its init) act on what the player looks at; the host writes the bucket (bucket_sync) or the mask (prop_act_stock). A
// torch in a holder and a camcorder on its tripod are mounted by the host's putTorch and putCamOn on its mirror of the asker's
// hand (a new item when it is gone); scrap paper on a compost bucket at level 5 empties it and gives fertilizer, at the asker.
// A bunk bed takes a held mattress on the level looked at (kinds 10 and 11): the bed's own putMattressOn runs on the host.
// An empty bottle's gascanFuel takes 15 of a held gas can and becomes a gas bottle where it stood: the can stays in the hand, 15
// lighter by the host's own count of it (coop/items/item_contents), and the host makes the gas bottle. A hit of a held rolling pin
// (damageByPlayer) turns a dough ball into a pizza base, and the pin stays too.

#include "coop/config/config_registry.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/hand_spend.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_act_families.h"
#include "coop/props/prop_act_request.h"
#include "coop/props/prop_act_state.h"

#include "prop_act_kit.h"  // co-located private header: the families' ask and the gamemode's spawn of a row

#include "coop/items/item_contents.h"
#include "coop/props/bucket_sync.h"

#include "ue_wrap/actors/bucket.h"
#include "ue_wrap/actors/gas_can.h"
#include "ue_wrap/actors/item_spawn.h"
#include "ue_wrap/engine/hit_result.h"
#include "ue_wrap/actors/miner.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/world_instances.h"

#include <cstring>
#include <iterator>
#include <optional>
#include <string>
#include <unordered_set>

#include <wchar.h>

namespace coop::prop_act_usedon {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace sg = ue_wrap::script_gate;
namespace RQ = coop::prop_act_request;
namespace PF = coop::prop_act_families;
using coop::prop_act_host::Tally;

UE_FACT_FN(kRowTray, "prop_act_usedon", L"prop_bakingtray_C", L"playerUsedOn", Declared);
UE_FACT_FN(kRowMold, "prop_act_usedon", L"prop_breadmold_C", L"playerUsedOn", Declared);
UE_FACT_FN(kRowMeatball, "prop_act_usedon", L"prop_meatball_C", L"playerUsedOn", Declared);
UE_FACT_FN(kRowFlour, "prop_act_usedon", L"prop_flour_C", L"playerHandUse_LMB", Declared);
UE_FACT_FN(kRowTank, "prop_act_usedon", L"prop_scubaTank_C", L"playerHandUse_LMB", Declared);
UE_FACT_FN(kRowTorchHolder, "prop_act_usedon", L"prop_torchHolder_C", L"playerUsedOn", Declared);
UE_FACT_FN(kRowTripod, "prop_act_usedon", L"prop_vidcamTripod_C", L"playerUsedOn", Declared);
UE_FACT_FN(kRowCompost, "prop_act_usedon", L"prop_compostBucket_C", L"playerUsedOn", Declared);
UE_FACT_FN(kRowBottle, "prop_act_usedon", L"prop_emptyBottle_C", L"gascanFuel", Declared);
UE_FACT_FN(kRowBunk, "prop_act_usedon", L"prop_bunkbedSleepable_C", L"playerUsedOn", Declared);
UE_FACT_FN(kRowRolled, "prop_act_usedon", L"prop_doughball_C", L"damageByPlayer", Declared);
constexpr int kTagTray = 0x50555330, kTagMold = 0x50555331, kTagMeatball = 0x50555332, kTagFlour = 0x50555333,
              kTagTank = 0x50555334, kTagTorchHolder = 0x50555335, kTagTripod = 0x50555336,
              kTagCompost = 0x50555337, kTagBottle = 0x50555338, kTagBunk = 0x50555339,
              kTagRolled = 0x5055533A;   // "PUS0".."PUS:"
constexpr const char* kDead =
    "a client's held item used on a tray, a mold, a meatball, a bucket or a scuba mask makes its result on that client alone";
constexpr float kFlourWater = 30.f, kFlourLeaves = 5.f, kFlourInterp = 10.f, kDoughLift = 25.f;
constexpr float kBottleGas = 15.f;          // what a gas bottle takes of the can
constexpr float kTankFuelMax = 100000.f;   // a bound on the fuel the host reads off the asker's tank

// The conversions, by the verb's kind byte: the target's class, the held item's name the game asks for, and what the host makes.
enum Kind : uint8_t { kTray = 1, kMold = 2, kMeatball = 3, kFlour = 4, kTank = 5, kTorch = 6, kCam = 7, kCompost = 8, kBottle = 9,
                      kBunkTop = 10, kBunkBottom = 11, kRolled = 12 };
constexpr uint8_t kLastKind = kRolled;
bool KeepsItem(uint8_t kind) { return kind == kBottle || kind == kRolled; }   // the can and the rolling pin stay in the hand
constexpr const wchar_t* kMattress = L"prop_sleepingbag_mattress_C";
constexpr const wchar_t* kLaidMattress = L"bed_bunkMattress_C";
constexpr float kLevelCm = 60.f;           // a mattress lying this near a level's place takes it
struct Conversion {
    const wchar_t* targetClass;
    const wchar_t* heldName;
    const char* what;
};
const Conversion kConversions[] = {
    {nullptr, nullptr, ""},
    {L"prop_bakingtray_C", L"cookiedough", "a baking tray filled with cookie dough"},
    {L"prop_breadmold_C", L"doughball", "a bread mold filled with dough"},
    {L"prop_meatball_C", L"french_sl", "a meatball with fries"},
    {L"prop_bucket_C", nullptr, "a dough ball from flour and a water bucket"},
    {L"prop_equipment_scuba_C", nullptr, "a scuba mask filled from a tank"},
    {L"prop_torchHolder_C", nullptr, "a torch put in a torch holder"},
    {L"prop_vidcamTripod_C", nullptr, "a camcorder put on its tripod"},
    {L"prop_compostBucket_C", L"scrap_paper", "a compost bucket's fertilizer"},
    {L"prop_emptyBottle_C", nullptr, "a gas bottle from a gas can"},
    {L"prop_bunkbedSleepable_C", nullptr, "a mattress on a bunk bed's top"},
    {L"prop_bunkbedSleepable_C", nullptr, "a mattress on a bunk bed's bottom"},
    {L"prop_doughball_C", L"rollingpin", "a pizza base rolled of dough"},
};
// The held item of a kind that acts on what the player looks at, by class.
const wchar_t* HeldClassOf(uint8_t kind) {
    switch (kind) {
    case kFlour: return L"prop_flour_C";
    case kTank: return L"prop_scubaTank_C";
    case kTorch: return L"prop_torch_C";
    case kCam: return L"prop_vidcam_C";
    case kBottle: return L"prop_gascan_C";
    case kBunkTop:
    case kBunkBottom: return kMattress;
    default: return nullptr;
    }
}
bool IsKindOf(void* o, const wchar_t* base) {
    if (!o || !R::IsLive(o)) return false;
    for (void* c = R::ClassOf(o); c; c = R::SuperStructOf(c))
        if (R::NameEquals(R::NameOf(c), base)) return true;
    return false;
}

bool SameName(const std::wstring& a, const wchar_t* b) { return ::_wcsicmp(a.c_str(), b) == 0; }
bool InRoster(uint8_t slot) { return slot >= 1 && slot < N::kMaxPeers; }
// A target class or one of its kinds (the mop bucket is a water bucket, as the flour's own cast takes it).
bool IsClass(void* o, const wchar_t* cls) {
    if (!o || !R::IsLive(o)) return false;
    for (void* c = R::ClassOf(o); c; c = R::SuperStructOf(c))
        if (R::NameEquals(R::NameOf(c), cls)) return true;
    return false;
}
uint8_t KindOf(void* target) {
    for (uint8_t k = kTray; k <= kLastKind; ++k)
        if (IsClass(target, kConversions[k].targetClass)) return k;
    return 0;
}
bool Fits(void* target, uint8_t kind) { return IsClass(target, kConversions[kind].targetClass); }
bool IsBunk(uint8_t kind) { return kind == kBunkTop || kind == kBunkBottom; }
void* LevelOf(void* bed, uint8_t kind) { return coop::prop_act_kit::Comp(bed, kind == kBunkTop ? L"mattressTop" : L"mattressBottom"); }
struct LevelLook {
    ue_wrap::FVector at;
    bool taken = false;
};
void MattressAt(void* ctx, void* mattress) {
    LevelLook& l = *static_cast<LevelLook*>(ctx);
    ue_wrap::FVector p{};
    if (!E::TryGetActorLocation(mattress, p)) return;
    const float x = p.X - l.at.X, y = p.Y - l.at.Y, z = p.Z - l.at.Z;
    l.taken = l.taken || x * x + y * y + z * z < kLevelCm * kLevelCm;
}
// The verb: the kind's byte; every other byte zero. What a tank holds is the host's read of the hand, never a client's number.
bool KindByte(const PF::Verb& v, uint8_t& out) {
    for (size_t i = 1; i < sizeof(PF::Verb); ++i)
        if (v[i] != 0) return false;
    out = static_cast<uint8_t>(v[0]);
    return out >= kTray && out <= kLastKind;
}
float FloatField(void* o, const wchar_t* name, float fallback) {
    const int32_t off = o ? R::FindPropertyOffset(R::ClassOf(o), name) : -1;
    return off >= 0 ? *reinterpret_cast<float*>(static_cast<char*>(o) + off) : fallback;
}
void SetFloatField(void* o, const wchar_t* name, float v) {
    const int32_t off = o ? R::FindPropertyOffset(R::ClassOf(o), name) : -1;
    if (off >= 0) *reinterpret_cast<float*>(static_cast<char*>(o) + off) = v;
}
// Whether `target` takes kind `kind` now: a bucket with water enough for flour, a mask with no tank.
bool Takes(uint8_t kind, void* target) {
    if (kind == kFlour) {
        ue_wrap::bucket::Plain p;
        return ue_wrap::bucket::KindOf(target) == ue_wrap::bucket::Kind::Plain && ue_wrap::bucket::ReadPlain(target, p) &&
               p.height >= kFlourWater;
    }
    if (kind == kTank) return IsClass(target, L"prop_equipment_scuba_C") && FloatField(target, L"fuel", 0.f) < 0.f;
    if (IsBunk(kind)) {
        LevelLook l;
        void* const level = LevelOf(target, kind);
        if (!level || !E::TryGetComponentLocation(level, l.at)) return false;
        ue_wrap::world_instances::ForEach(kLaidMattress, &MattressAt, &l);
        return !l.taken;
    }
    if (kind == kCompost) {
        const int32_t off = R::FindPropertyOffset(R::ClassOf(target), L"level");
        return off >= 0 && *reinterpret_cast<int32_t*>(static_cast<char*>(target) + off) >= 5;
    }
    return true;
}

// ---- the client's half ----

// The drill's red (prop_act_port_ask_off): a client's press is not asked, and its copy runs it alone as before the port.
bool AskOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::prop_act_port_ask_off);
    return s;
}

// Why a PRE refused a client's press on a shared copy, said once each per (element, reason) per session. The copy is the host's:
// its body never runs here, so a press that cannot be asked does nothing.
std::unordered_set<uint64_t> g_refusedSaid;
sg::Verdict RefuseUnasked(uint32_t eid, int why) {
    static const char* const kText[] = {"the player's hold cannot be read", "the hold is not the hand view's actor",
                                        "the target's kind is not known"};
    if (g_refusedSaid.insert((static_cast<uint64_t>(eid) << 8) | static_cast<uint64_t>(why)).second)
        UE_LOGW("prop_act: a client's held item on a shared prop (eid %u) was not asked of the host and its use is cancelled (%s)",
                static_cast<unsigned>(eid), kText[why]);
    return sg::Verdict::Cancel;
}

sg::Verdict PreUsedOn(const sg::Call& c) {
    N::Session* const s = RQ::internal::LinkedSession();
    if (!s) return sg::Verdict::Run;
    if (s->role() == N::Role::Host) return RQ::internal::HostPre(c.object);
    if (RQ::internal::ReplayInProgress()) return sg::Verdict::Cancel;
    if (AskOff()) return sg::Verdict::Run;
    EL::ElementId eid = EL::kInvalidId;
    if (!PF::SharedTarget(c.object, EL::ElementType::Prop, eid)) return sg::Verdict::Run;
    uint8_t kind = KindOf(c.object);
    if (!kind) return RefuseUnasked(static_cast<uint32_t>(eid), 2);
    if (IsBunk(kind)) {   // the level is the part looked at; any other part takes no mattress
        void* const part = coop::prop_act_kit::ObjectParam(c, L"lookAtComponent");
        if (part != LevelOf(c.object, kBunkTop) && part != LevelOf(c.object, kBunkBottom)) return sg::Verdict::Run;
        kind = part == LevelOf(c.object, kBunkTop) ? kBunkTop : kBunkBottom;
    }
    void* const local = coop::players::Registry::Get().Local();
    std::wstring name;
    void* held = nullptr;
    if (!local || !ue_wrap::miner::ReadHold(local, name, held)) return RefuseUnasked(static_cast<uint32_t>(eid), 0);
    if (kind == kBottle && !held) return RefuseUnasked(static_cast<uint32_t>(eid), 1);   // a carried can: no hold to pay from
    // Another held item does nothing in the game's verb: it runs as it would (nothing happens).
    if (!held || (HeldClassOf(kind) ? !IsKindOf(held, HeldClassOf(kind)) : !SameName(name, kConversions[kind].heldName)))
        return sg::Verdict::Run;
    float gas = 0.f;
    if (kind == kBottle && (!ue_wrap::gas_can::ReadAmount(held, gas) || gas < kBottleGas)) return sg::Verdict::Run;   // the game's own no
    if (!coop::hand_item::IsLocalHandViewActor(held)) return RefuseUnasked(static_cast<uint32_t>(eid), 1);
    coop::hand_item::AnnounceHeldNow(*s, local, held);   // the hold goes ahead of the ask on the one ordered lane
    coop::prop_act_kit::Ask(c.object, EL::ElementType::Prop, N::PropActFamily::UsedOn, kind);
    if (kind == kBottle) {   // the can's graph hints "use it on a tank" at a pour that says it did not run
        static R::ParamOffset sFueled{L"fueled"};
        const int32_t off = sFueled.Of(c.function);
        if (uint8_t* const out = off >= 0 ? sg::OutParamPtr(c, off) : nullptr) *out = 1;
    }
    return sg::Verdict::Cancel;
}

// A held flour's or scuba tank's left click: its target is what the player looks at (the flour reads lookAtActor, the tank its
// hit). A target that would not take it runs the game's own verb (nothing happens, or its hint).
sg::Verdict PreHandLmb(const sg::Call& c) {
    static const int32_t kNone = -1;
    N::Session* const s = RQ::internal::LinkedSession();
    if (!s || s->role() == N::Role::Host) return sg::Verdict::Run;
    if (RQ::internal::ReplayInProgress()) return sg::Verdict::Cancel;
    if (AskOff()) return sg::Verdict::Run;
    const uint8_t kind = IsClass(c.object, L"prop_flour_C") ? kFlour : IsClass(c.object, L"prop_scubaTank_C") ? kTank : 0;
    void* const local = coop::players::Registry::Get().Local();
    if (!kind || !local || c.object != coop::hand_item::LocalHandActor()) return sg::Verdict::Run;
    void* target = nullptr;
    if (kind == kFlour) {
        const int32_t off = R::FindPropertyOffset(R::ClassOf(local), L"lookAtActor");
        target = off != kNone ? *reinterpret_cast<void**>(static_cast<char*>(local) + off) : nullptr;
    } else {
        ue_wrap::hit_result::Hit hit;
        if (ue_wrap::hit_result::ReadField(local, L"hitresult", &hit) && hit.blocking) target = hit.actor;
    }
    EL::ElementId eid = EL::kInvalidId;
    if (!target || KindOf(target) != kind || !Takes(kind, target) || !PF::SharedTarget(target, EL::ElementType::Prop, eid))
        return sg::Verdict::Run;
    coop::hand_item::AnnounceHeldNow(*s, local, c.object);
    coop::prop_act_kit::Ask(target, EL::ElementType::Prop, N::PropActFamily::UsedOn, kind);
    return sg::Verdict::Cancel;
}

// The held item the replay destroyed, kept to its commit word.
ue_wrap::CachedObjRef g_replayHeld;
bool g_replayPoured = false;   // the replay took a bottle's gas off its can, which stays; or rolled dough with the pin

// The client's replay: its own held item destroyed, as the game's verb ends; the result is the host's to make.
bool RunUsedOn(void* target, void* local, const PF::Verb& verb) {
    uint8_t kind = 0;
    std::wstring name;
    void* held = nullptr;
    if (!KindByte(verb, kind) || !Fits(target, kind) || !ue_wrap::miner::ReadHold(local, name, held) || !held)
        return false;
    if (HeldClassOf(kind) ? !IsKindOf(held, HeldClassOf(kind)) : !SameName(name, kConversions[kind].heldName)) return false;
    g_replayPoured = kind == kRolled;
    g_replayHeld.Set(held);
    if (kind == kRolled) return true;   // the dough ends at the host's word
    if (kind == kBottle) {
        float gas = 0.f;
        g_replayPoured = ue_wrap::gas_can::ReadAmount(held, gas) && gas >= kBottleGas &&
                         ue_wrap::gas_can::WriteAmount(held, gas - kBottleGas);
        if (g_replayPoured) coop::prop_act_kit::Play2D(local, L"fuel1", 1.f, 1.f);
        return g_replayPoured;
    }
    return E::DestroyActor(held);
}

uint8_t SpentCommit(void*, const PF::Verb&) { return g_replayPoured || !g_replayHeld.Alive() ? 1 : 0; }

// ---- the host's half ----

struct Judged {
    bool valid = false;
    uint8_t kind = 0;
    float fuel = 0.f;
    std::wstring cls;
};
Judged g_judged[N::kMaxPeers];

// What the host counts in the gas can `slot` holds: its ledger's number, or its copy's of the hand while the ledger has none.
bool HeldGas(uint8_t slot, float& gas) {
    return coop::item_contents::PeekHeld(slot, gas) || ue_wrap::gas_can::ReadAmount(coop::hand_item::MirrorActorForSlot(slot), gas);
}
bool SpendGas(uint8_t slot) {
    float gas = 0.f;
    if (coop::item_contents::PeekHeld(slot, gas)) return coop::item_contents::SpendAllHeld(slot, kBottleGas);
    void* const can = coop::hand_item::MirrorActorForSlot(slot);
    return ue_wrap::gas_can::ReadAmount(can, gas) && gas >= kBottleGas && ue_wrap::gas_can::WriteAmount(can, gas - kBottleGas);
}

std::optional<Tally> Judge(N::Session& session, uint8_t slot, const N::PropActRequestPayload& req, void* target) {
    if (!InRoster(slot)) return Tally::FitFamilyArg;
    g_judged[slot] = Judged{};
    uint8_t kind = 0;
    float fuel = 0.f;
    if (!KindByte(req.verb, kind) || !Fits(target, kind)) return Tally::FitFamilyArg;
    if (!Takes(kind, target)) return Tally::FitFamilyRule;
    coop::hand_item::ApplyOwedNow(session, slot);
    const std::wstring item = coop::hand_item::HeldItem(slot);
    const std::wstring cls = coop::hand_item::HeldClass(slot);
    const bool holds = HeldClassOf(kind) ? coop::hand_item::HeldClassIsA(slot, HeldClassOf(kind))
                                         : SameName(item, kConversions[kind].heldName);
    if (cls.empty() || !holds) return Tally::FitFamilyHand;
    if (kind == kTank) {
        // The mask takes what the host's copy of the asker's tank holds, not a number the client says.
        void* const tank = coop::hand_item::MirrorActorForSlot(slot);
        const float* const f = IsKindOf(tank, HeldClassOf(kTank)) ? coop::prop_act_kit::FloatAt(tank, L"fuel") : nullptr;
        if (!f || !(*f >= 0.f && *f <= kTankFuelMax)) return Tally::FitFamilyHand;
        fuel = *f;
    }
    if (kind == kBottle && (!HeldGas(slot, fuel) || fuel < kBottleGas)) return Tally::FitFamilyHand;
    g_judged[slot] = Judged{true, kind, fuel, cls};
    return std::nullopt;
}

using coop::prop_act_kit::SpawnRow;

// A commit of 1: everything the result reads is read first, the hold is spent, and the result is made on the host's copy and the old
// prop ended where the game ends it. No read can refuse after the spend; a call of the game's that fails after it is the
// residual (the asker's own copy of the item is gone already, the replay destroyed it).
std::optional<Tally> Apply(uint8_t slot, void* target) {
    if (!InRoster(slot) || !g_judged[slot].valid) return Tally::FitFamilyArg;
    const Judged j = g_judged[slot];
    if (!Fits(target, j.kind) || !Takes(j.kind, target)) return Tally::FitFamilyRule;
    ue_wrap::FVector at{};
    E::TryGetActorLocation(target, at);
    ue_wrap::bucket::Plain plain;
    int32_t levelOff = -1;
    void* item = nullptr;
    void* itemClass = nullptr;
    void* putFn = nullptr;
    switch (j.kind) {
    case kFlour:
        if (!ue_wrap::bucket::ReadPlain(target, plain)) return Tally::FitFamilyUnread;
        break;
    case kCompost:
        levelOff = R::FindPropertyOffset(R::ClassOf(target), L"level");
        if (levelOff < 0) return Tally::FitFamilyUnread;
        break;
    case kTorch:
    case kCam:
        // The host's mirror of the asker's hand carries the item's record; when it is gone already, a new item of the class.
        item = coop::hand_item::MirrorActorForSlot(slot);
        if (!IsKindOf(item, HeldClassOf(j.kind))) {
            item = nullptr;
            itemClass = ue_wrap::object_index::ClassByName(HeldClassOf(j.kind));
            if (!itemClass) return Tally::FitFamilyUnread;
        }
        putFn = R::FindDispatchFunctionCached(R::ClassOf(target), j.kind == kTorch ? L"putTorch" : L"putCamOn");
        if (!putFn) return Tally::FitFamilyUnread;
        break;
    case kBottle:
        itemClass = ue_wrap::item_spawn::LoadedClass(L"prop_gasBottle_C");
        if (!itemClass) return Tally::FitFamilyUnread;
        break;
    case kBunkTop:
    case kBunkBottom:
        putFn = R::FindDispatchFunctionCached(R::ClassOf(target), L"putMattressOn");
        itemClass = ue_wrap::object_index::ClassByName(kMattress);
        if (!putFn || !itemClass) return Tally::FitFamilyUnread;
        break;
    default: break;
    }
    // A can is not used up: what it held is. A rolling pin loses nothing.
    if (KeepsItem(j.kind) ? j.kind == kBottle && !SpendGas(slot) : !coop::hand_spend::Spend(slot, j.cls.c_str(), 1)) return Tally::FitFamilyHand;
    void* made = nullptr;
    switch (j.kind) {
    case kTray:
        made = ue_wrap::bucket::ReplaceProp(target, L"bakingtray_raw", target);
        if (made) E::DestroyActor(target);
        break;
    case kMold:
        made = SpawnRow(L"bmold_0", at);
        if (made) E::DestroyActor(target);
        break;
    case kRolled:
        made = SpawnRow(L"pizzad_0", at);
        if (made) E::DestroyActor(target);
        break;
    case kMeatball:
        made = SpawnRow(L"streamerbait", ue_wrap::FVector{at.X, at.Y, at.Z + 50.f});
        break;
    case kBottle: {
        ue_wrap::FRotator turn{};
        E::TryGetActorRotation(target, turn);
        made = E::BeginDeferredSpawn(itemClass, at, turn);
        if (made && !E::FinishDeferredSpawn(made, at, turn)) made = nullptr;
        if (made) E::DestroyActor(target);
        break;
    }
    case kBunkTop:
    case kBunkBottom: {
        // The verb asks only the class of the mattress, and ends the hand's own when it has a player: it is given neither.
        ue_wrap::ParamFrame f(putFn);
        if (f.valid() && f.Set<void*>(L"component", LevelOf(target, j.kind)) &&
            f.Set<void*>(L"sleepingBag", R::DefaultObjectOf(itemClass)) && ue_wrap::Call(target, f) && !Takes(j.kind, target))
            made = target;
        break;
    }
    case kFlour:
        SetFloatField(target, L"height_interp", kFlourInterp);
        ue_wrap::bucket::WritePlain(target, kFlourLeaves, plain.soap, plain.alcoholP, plain.alcohol, plain.alcReady);
        coop::bucket_sync::MarkDirty(target);
        made = SpawnRow(L"doughball", ue_wrap::FVector{at.X, at.Y, at.Z + kDoughLift});
        break;
    case kTorch:
    case kCam: {
        if (!item) item = E::SpawnActor(itemClass, at);
        ue_wrap::ParamFrame f(item ? putFn : nullptr);
        if (f.valid() && f.Set<void*>(j.kind == kTorch ? L"InputPin" : L"cam", item) && ue_wrap::Call(target, f)) made = target;
        break;
    }
    case kCompost: {
        coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(slot);
        ue_wrap::FVector by = at;
        if (rp && rp->valid()) E::TryGetActorLocation(rp->GetActor(), by);
        *reinterpret_cast<int32_t*>(static_cast<char*>(target) + levelOff) = 0;
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(target), L"upd"));
        if (f.valid()) ue_wrap::Call(target, f);
        made = SpawnRow(L"fertilizer", by);   // at the asker: the host cannot put it in a client's inventory
        break;
    }
    case kTank: {
        SetFloatField(target, L"fuel", j.fuel);
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(target), L"init"));
        if (f.valid()) ue_wrap::Call(target, f);
        made = target;   // the mask's fuel is the stock family's state, told below
        break;
    }
    default: break;
    }
    UE_LOGI("prop_act: slot %u's use made %s on the host (ok=%d)", static_cast<unsigned>(slot), kConversions[j.kind].what,
            made ? 1 : 0);
    if (made && R::IsLive(target)) coop::prop_act_state::Changed(target);   // a mask's tank, a compost bucket's level, a tripod's
    return made ? std::nullopt : std::optional<Tally>(Tally::FitFamilyUnread);
}

// An abort: the asker's replay did not run on its copy. A target with a state of its own (a mask's tank, a compost bucket's level) is
// sent to the asker as the host holds it, so a copy the replay moved is put back.
void NoteAborted(uint8_t slot, void* target) {
    if (InRoster(slot) && target) coop::prop_act_state::SendStateTo(slot, target);
}

void OnRelease(uint8_t slot) {
    if (InRoster(slot)) g_judged[slot] = Judged{};
}
void OnPeerGone(uint8_t slot) { OnRelease(slot); }
void OnDisconnect() {
    for (Judged& j : g_judged) j = Judged{};
    g_refusedSaid.clear();
    g_replayHeld.Set(nullptr);
    g_replayPoured = false;
}

// ---- the registry's entry ----

const PF::WatchDef kWatches[] = {{kRowTray, kTagTray, &PreUsedOn, "dough on a baking tray", kDead},
                                 {kRowMold, kTagMold, &PreUsedOn, "dough on a bread mold", kDead},
                                 {kRowMeatball, kTagMeatball, &PreUsedOn, "fries on a meatball", kDead},
                                 {kRowFlour, kTagFlour, &PreHandLmb, "flour on a water bucket", kDead},
                                 {kRowTank, kTagTank, &PreHandLmb, "a tank on a scuba mask", kDead},
                                 {kRowTorchHolder, kTagTorchHolder, &PreUsedOn, "a torch in a torch holder", kDead},
                                 {kRowTripod, kTagTripod, &PreUsedOn, "a camcorder on its tripod", kDead},
                                 {kRowCompost, kTagCompost, &PreUsedOn, "scrap paper on a compost bucket", kDead},
                                 {kRowBottle, kTagBottle, &PreUsedOn, "a gas can on an empty bottle", kDead},
                                 {kRowBunk, kTagBunk, &PreUsedOn, "a mattress on a bunk bed", kDead},
                                 {kRowRolled, kTagRolled, &PreUsedOn, "a rolling pin on dough", kDead}};
const PF::Family kUsedOn = {
    static_cast<uint8_t>(N::PropActFamily::UsedOn), "used on", EL::ElementType::Prop, PF::Apply::AtCommit, kWatches, std::size(kWatches),
    &RunUsedOn, &SpentCommit, &Judge, nullptr, &Apply, &NoteAborted, &OnRelease, &OnPeerGone, &OnDisconnect};
const PF::Registrar kRegister(kUsedOn);

}  // namespace
}  // namespace coop::prop_act_usedon

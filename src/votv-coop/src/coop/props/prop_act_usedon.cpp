// coop/props/prop_act_usedon.cpp -- the used-on family (12): a client's held item used on a world prop that turns it into
// another, done by the host so the result is the host's and every player has it.
//
// 0.9.0n: a baking tray's playerUsedOn with `cookiedough` held runs lib.replaceProp(self, "bakingtray_raw", delete) and destroys
// the held dough; a bread mold's with `doughball` held spawns the `bmold_0` prop at its own transform and destroys the held dough
// and itself; a meatball's with a held prop named `french_sl` destroys the held fries and spawns `streamerbait` 50 cm above its
// centre of mass, and stays. On a client each result was born there alone (no player spawn verb authored it), while the tray's
// and the mold's destroy crossed: everyone else lost the item. Now a client's use is cancelled and asked of the host
// (coop/props/prop_act_families); granted, the client's replay destroys its own held item, as the game's verb does, and commits;
// at the commit the host spends the hold (coop/player/hand_spend) and makes the result on its copy, the gamemode's own spawn by
// row name or the library's replace, so the result and the old prop's end reach every player. Flour's left click on a water
// bucket of 30 or more (its water to 5, a dough ball 25 cm above) and a scuba tank's on a mask with no tank (the fuel into the
// mask, its init) act on what the player looks at; the host writes the bucket (bucket_sync) or the mask (prop_verb_sync). A
// torch in a holder and a camcorder on its tripod are mounted by the host's putTorch and putCamOn on its mirror of the asker's
// hand (a new item when it is gone); scrap paper on a compost bucket at level 5 empties it and gives fertilizer, at the asker.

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

#include "coop/props/bucket_sync.h"

#include "ue_wrap/actors/bucket.h"
#include "ue_wrap/engine/hit_result.h"
#include "ue_wrap/actors/miner.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/world_singleton.h"

#include <cstring>
#include <optional>
#include <string>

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
constexpr int kTagTray = 0x50555330, kTagMold = 0x50555331, kTagMeatball = 0x50555332, kTagFlour = 0x50555333,
              kTagTank = 0x50555334, kTagTorchHolder = 0x50555335, kTagTripod = 0x50555336,
              kTagCompost = 0x50555337;   // "PUS0".."PUS7"
constexpr const char* kDead =
    "a client's held item used on a tray, a mold, a meatball, a bucket or a scuba mask makes its result on that client alone";
constexpr float kFlourWater = 30.f, kFlourLeaves = 5.f, kFlourInterp = 10.f, kDoughLift = 25.f;
constexpr float kTankFuelMax = 100000.f;   // a bound on the fuel a client says its tank holds

// The conversions, by the verb's kind byte: the target's class, the held item's name the game asks for, and what the host makes.
enum Kind : uint8_t { kTray = 1, kMold = 2, kMeatball = 3, kFlour = 4, kTank = 5, kTorch = 6, kCam = 7, kCompost = 8 };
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
};
// The held item of a kind that acts on what the player looks at, by class.
const wchar_t* HeldClassOf(uint8_t kind) {
    switch (kind) {
    case kFlour: return L"prop_flour_C";
    case kTank: return L"prop_scubaTank_C";
    case kTorch: return L"prop_torch_C";
    case kCam: return L"prop_vidcam_C";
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
    for (uint8_t k = kTray; k <= kCompost; ++k)
        if (IsClass(target, kConversions[k].targetClass)) return k;
    return 0;
}
// The verb: the kind's byte, and for a tank its fuel (a float after it); every other byte zero.
bool KindByte(const PF::Verb& v, uint8_t& out, float* fuel = nullptr) {
    const size_t from = v[0] == kTank ? 5 : 1;
    for (size_t i = from; i < sizeof(PF::Verb); ++i)
        if (v[i] != 0) return false;
    out = static_cast<uint8_t>(v[0]);
    if (out == kTank) {
        float f = 0.f;
        std::memcpy(&f, v + 1, sizeof(f));
        if (!(f >= 0.f && f <= kTankFuelMax)) return false;
        if (fuel) *fuel = f;
    }
    return out >= kTray && out <= kCompost;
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
    if (kind == kCompost) {
        const int32_t off = R::FindPropertyOffset(R::ClassOf(target), L"level");
        return off >= 0 && *reinterpret_cast<int32_t*>(static_cast<char*>(target) + off) >= 5;
    }
    return true;
}

// ---- the client's half ----

// Why a PRE let the game's own verb run on a shared copy, said once each per session.
bool g_unaskedSaid[3] = {};
sg::Verdict RunUnasked(int why) {
    static const char* const kText[] = {"the player's hold cannot be read", "the hold is not the hand view's actor",
                                        "the target's kind is not known"};
    if (!g_unaskedSaid[why]) {
        g_unaskedSaid[why] = true;
        UE_LOGW("prop_act: a client's held item on a shared tray, mold or meatball ran the game's own verb, unasked (%s)", kText[why]);
    }
    return sg::Verdict::Run;
}

sg::Verdict PreUsedOn(const sg::Call& c) {
    N::Session* const s = RQ::internal::LinkedSession();
    if (!s) return sg::Verdict::Run;
    if (s->role() == N::Role::Host) return RQ::internal::HostPre(c.object);
    if (RQ::internal::ReplayInProgress()) return sg::Verdict::Cancel;
    EL::ElementId eid = EL::kInvalidId;
    if (!PF::SharedTarget(c.object, EL::ElementType::Prop, eid)) return sg::Verdict::Run;
    const uint8_t kind = KindOf(c.object);
    if (!kind) return RunUnasked(2);
    void* const local = coop::players::Registry::Get().Local();
    std::wstring name;
    void* held = nullptr;
    if (!local || !ue_wrap::miner::ReadHold(local, name, held)) return RunUnasked(0);
    // Another held item does nothing in the game's verb: it runs as it would (nothing happens).
    if (!held || (HeldClassOf(kind) ? !IsKindOf(held, HeldClassOf(kind)) : !SameName(name, kConversions[kind].heldName)))
        return sg::Verdict::Run;
    if (!coop::hand_item::IsLocalHandViewActor(held)) return RunUnasked(1);
    RQ::Pending p;
    p.eid = eid;
    p.row = RQ::kFamily;
    p.target.Set(c.object);
    std::memset(p.verb, 0, sizeof(p.verb));
    p.verb[0] = static_cast<char>(kind);
    coop::hand_item::AnnounceHeldNow(*s, local, held);   // the hold goes ahead of the ask on the one ordered lane
    RQ::Ask(p, N::PropActFamily::UsedOn);
    return sg::Verdict::Cancel;
}

// A held flour's or scuba tank's left click: its target is what the player looks at (the flour reads lookAtActor, the tank its
// hit). A target that would not take it runs the game's own verb (nothing happens, or its hint).
sg::Verdict PreHandLmb(const sg::Call& c) {
    static const int32_t kNone = -1;
    N::Session* const s = RQ::internal::LinkedSession();
    if (!s || s->role() == N::Role::Host) return sg::Verdict::Run;
    if (RQ::internal::ReplayInProgress()) return sg::Verdict::Cancel;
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
    RQ::Pending p;
    p.eid = eid;
    p.row = RQ::kFamily;
    p.target.Set(target);
    std::memset(p.verb, 0, sizeof(p.verb));
    p.verb[0] = static_cast<char>(kind);
    if (kind == kTank) {
        const float fuel = FloatField(c.object, L"fuel", 0.f);
        std::memcpy(p.verb + 1, &fuel, sizeof(fuel));
    }
    coop::hand_item::AnnounceHeldNow(*s, local, c.object);
    RQ::Ask(p, N::PropActFamily::UsedOn);
    return sg::Verdict::Cancel;
}

// The held item the replay destroyed, kept to its commit word.
ue_wrap::CachedObjRef g_replayHeld;

// The client's replay: its own held item destroyed, as the game's verb ends; the result is the host's to make.
bool RunUsedOn(void* target, void* local, const PF::Verb& verb) {
    uint8_t kind = 0;
    std::wstring name;
    void* held = nullptr;
    if (!KindByte(verb, kind) || KindOf(target) != kind || !ue_wrap::miner::ReadHold(local, name, held) || !held)
        return false;
    if (HeldClassOf(kind) ? !IsKindOf(held, HeldClassOf(kind)) : !SameName(name, kConversions[kind].heldName)) return false;
    g_replayHeld.Set(held);
    return E::DestroyActor(held);
}

uint8_t SpentCommit(void*, const PF::Verb&) { return g_replayHeld.Alive() ? 0 : 1; }

// ---- the host's half ----

struct Judged {
    bool valid = false;
    uint8_t kind = 0;
    float fuel = 0.f;
    std::wstring cls;
};
Judged g_judged[N::kMaxPeers];

std::optional<Tally> Judge(N::Session& session, uint8_t slot, const N::PropActRequestPayload& req, void* target) {
    if (!InRoster(slot)) return Tally::FitFamilyArg;
    g_judged[slot] = Judged{};
    uint8_t kind = 0;
    float fuel = 0.f;
    if (!KindByte(req.verb, kind, &fuel) || KindOf(target) != kind) return Tally::FitFamilyArg;
    if (!Takes(kind, target)) return Tally::FitFamilyRule;
    coop::hand_item::ApplyOwedNow(session, slot);
    const std::wstring item = coop::hand_item::HeldItem(slot);
    const std::wstring cls = coop::hand_item::HeldClass(slot);
    const bool holds = HeldClassOf(kind) ? coop::hand_item::HeldClassIsA(slot, HeldClassOf(kind))
                                         : SameName(item, kConversions[kind].heldName);
    if (cls.empty() || !holds) return Tally::FitFamilyHand;
    g_judged[slot] = Judged{true, kind, fuel, cls};
    return std::nullopt;
}

// The gamemode's own spawn of a prop row at `at`, as the spawn menu makes one: the host's, so it reaches every player.
void* SpawnRow(const wchar_t* row, const ue_wrap::FVector& at) {
    void* const gamemode = ue_wrap::world_singleton::Gamemode();
    void* const fn = gamemode ? R::FindFunction(R::ClassOf(gamemode), L"spawnPropThroughGamemode") : nullptr;
    ue_wrap::ParamFrame f(fn);
    const R::FName name = ue_wrap::fname_utils::StringToFName(row);
    const ue_wrap::FTransform xform = ue_wrap::MakeTransform(at);
    if (!f.valid() || !f.SetRaw(L"prop", &name, sizeof(name)) || !f.SetRaw(L"InputPin", &xform, sizeof(xform)) ||
        !f.Set<int32_t>(L"Amount", 1) || !ue_wrap::Call(gamemode, f))
        return nullptr;
    return f.Get<void*>(L"actor ");
}

// A commit of 1: the hold spent, the result made on the host's copy and the old prop ended where the game ends it.
std::optional<Tally> Apply(uint8_t slot, void* target) {
    if (!InRoster(slot) || !g_judged[slot].valid) return Tally::FitFamilyArg;
    const Judged j = g_judged[slot];
    if (KindOf(target) != j.kind || !Takes(j.kind, target)) return Tally::FitFamilyRule;
    if (!coop::hand_spend::Spend(slot, j.cls.c_str(), 1)) return Tally::FitFamilyHand;
    ue_wrap::FVector at{};
    E::TryGetActorLocation(target, at);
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
    case kMeatball:
        made = SpawnRow(L"streamerbait", ue_wrap::FVector{at.X, at.Y, at.Z + 50.f});
        break;
    case kFlour: {
        ue_wrap::bucket::Plain p;
        if (!ue_wrap::bucket::ReadPlain(target, p)) break;
        SetFloatField(target, L"height_interp", kFlourInterp);
        ue_wrap::bucket::WritePlain(target, kFlourLeaves, p.soap, p.alcoholP, p.alcohol, p.alcReady);
        coop::bucket_sync::MarkDirty(target);
        made = SpawnRow(L"doughball", ue_wrap::FVector{at.X, at.Y, at.Z + kDoughLift});
        break;
    }
    case kTorch:
    case kCam: {
        // The host's mirror of the asker's hand carries the item's record; when it is gone already, a new item of the class.
        void* item = coop::hand_item::MirrorActorForSlot(slot);
        if (!IsKindOf(item, HeldClassOf(j.kind))) {
            void* const cls = ue_wrap::object_index::ClassByName(HeldClassOf(j.kind));
            item = cls ? E::SpawnActor(cls, at) : nullptr;
        }
        ue_wrap::ParamFrame f(item ? R::FindDispatchFunctionCached(R::ClassOf(target), j.kind == kTorch ? L"putTorch" : L"putCamOn")
                                   : nullptr);
        if (f.valid() && f.Set<void*>(j.kind == kTorch ? L"InputPin" : L"cam", item) && ue_wrap::Call(target, f)) made = target;
        break;
    }
    case kCompost: {
        const int32_t off = R::FindPropertyOffset(R::ClassOf(target), L"level");
        coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(slot);
        ue_wrap::FVector by = at;
        if (rp && rp->valid()) E::TryGetActorLocation(rp->GetActor(), by);
        if (off < 0) break;
        *reinterpret_cast<int32_t*>(static_cast<char*>(target) + off) = 0;
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(target), L"upd"));
        if (f.valid()) ue_wrap::Call(target, f);
        made = SpawnRow(L"fertilizer", by);   // at the asker: the host cannot put it in a client's inventory
        break;
    }
    case kTank: {
        SetFloatField(target, L"fuel", j.fuel);
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(target), L"init"));
        if (f.valid()) ue_wrap::Call(target, f);
        made = target;   // the mask's fuel goes out on prop_verb_sync's sweep
        break;
    }
    default: break;
    }
    UE_LOGI("prop_act: slot %u's use made %s on the host (ok=%d)", static_cast<unsigned>(slot), kConversions[j.kind].what,
            made ? 1 : 0);
    return made ? std::nullopt : std::optional<Tally>(Tally::FitFamilyUnread);
}

// An abort changed nothing on the asker's copy: its target stands as the host's does.
void NoteAborted(uint8_t, void*) {}

void OnRelease(uint8_t slot) {
    if (InRoster(slot)) g_judged[slot] = Judged{};
}
void OnPeerGone(uint8_t slot) { OnRelease(slot); }
void OnDisconnect() {
    for (Judged& j : g_judged) j = Judged{};
    for (bool& b : g_unaskedSaid) b = false;
    g_replayHeld.Set(nullptr);
}

// ---- the registry's entry ----

const PF::WatchDef kWatches[] = {{kRowTray, kTagTray, &PreUsedOn, "dough on a baking tray", kDead},
                                 {kRowMold, kTagMold, &PreUsedOn, "dough on a bread mold", kDead},
                                 {kRowMeatball, kTagMeatball, &PreUsedOn, "fries on a meatball", kDead},
                                 {kRowFlour, kTagFlour, &PreHandLmb, "flour on a water bucket", kDead},
                                 {kRowTank, kTagTank, &PreHandLmb, "a tank on a scuba mask", kDead},
                                 {kRowTorchHolder, kTagTorchHolder, &PreUsedOn, "a torch in a torch holder", kDead},
                                 {kRowTripod, kTagTripod, &PreUsedOn, "a camcorder on its tripod", kDead},
                                 {kRowCompost, kTagCompost, &PreUsedOn, "scrap paper on a compost bucket", kDead}};
const PF::Family kUsedOn = {
    static_cast<uint8_t>(N::PropActFamily::UsedOn), "used on", EL::ElementType::Prop, PF::Apply::AtCommit, kWatches, 8,
    &RunUsedOn, &SpentCommit, &Judge, nullptr, &Apply, &NoteAborted, &OnRelease, &OnPeerGone, &OnDisconnect};
const PF::Registrar kRegister(kUsedOn);

}  // namespace
}  // namespace coop::prop_act_usedon

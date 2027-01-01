// coop/building/build_place.cpp -- see coop/building/build_place.h.
//
// 0.9.0n. prop_wallbuilder_C::addWall spawns `actorbuild` at its `rot` component's world transform; an unfinished wall gets the
// tool's `shape` and `material` before its spawn finishes, and a tool with `cheat` runs its buildWall(true). Every nail of a
// player's ends in the new nail's own nailNail(false) or attach(false), which trace from the nail's transform for its ends: the
// hand nail (prop_nail_C, attach), the pin (prop_pin_C, nail_pin_C and nailNail), the nailgun's projectile (nailProjectile_C,
// `length` 30, nailNail) and the hammer's swing (mainPlayer_C, nailNail).

#include "coop/building/build_place.h"

#include "coop/building/building_inert.h"  // ClientMustCancel
#include "coop/building/building_join.h"   // DestroyPiece, NailDropScope: a nail gone with no loose nail left
#include "coop/building/building_state.h"  // kNailClasses
#include "coop/building/laid_stars.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/intent_authority.h"
#include "coop/element/registry.h"
#include "coop/net/intent_queue.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/refusal_tally.h"
#include "coop/net/session.h"
#include "coop/notice/hint_feed.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster_ledger.h"
#include "coop/props/item_give.h"        // the refused nail back
#include "coop/props/prop_drive_host.h"  // InAHand, ClientSyncerOf
#include "l10n/l10n.h"

#include "ue_wrap/actors/nail.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/hit_result.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/votv_lib.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace coop::build_place {
namespace {

namespace BS = coop::building_state;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace HI = coop::hand_item;
namespace N  = coop::net;
namespace OI = ue_wrap::object_index;
namespace R  = ue_wrap::reflection;
namespace SG = ue_wrap::script_gate;
using N::BuildPlaceReason;
using N::BuildPlaceVerb;
using ue_wrap::FRotator;
using ue_wrap::FVector;

UE_FACT_FN(kRowAddWall, "build_place", L"prop_wallbuilder_C", L"addWall", Declared);
UE_FACT_FN(kRowNailNail, "build_place", L"nail_C", L"nailNail", Declared);
UE_FACT_FN(kRowAttach, "build_place", L"nail_C", L"attach", Declared);
UE_FACT_FN(kRowStars, "build_place", L"prop_ceilingstarsSpawn_C", L"playerHandUse_LMB", Declared);
constexpr int kTagAddWall = 0x42504C31;  // 'BPL1'
constexpr int kTagNailNail = 0x42504C32;
constexpr int kTagAttach = 0x42504C33;
constexpr int kTagStars = 0x42504C34;

// Each verb's own reach: a wall is aimed by the player's look, whose far end a held run keeps at any distance it had, and a
// nailgun's projectile flies until it lands; the hand's own verbs are the hand's.
constexpr float kFarCm = 6000.f;
constexpr float kNearCm = 800.f;
constexpr float kGunNailLength = 30.f;          // what nailProjectile_C writes into its nail
constexpr float kMaxScale = 100.f;              // a wall's record is refused past it (building_state)
constexpr int   kShapes = 4;                    // the tool's editShape goes round 0..3
constexpr uint64_t kToolMemoryMs = 10000;       // a tool put away this long ago may still have a nail in flight
constexpr size_t   kMaxTools = 8;
constexpr N::IntentBudget kBudget{8.0f, 4.0f};  // a burst of nails, then four a second
constexpr size_t kMaxPending = 16;

struct ToolRow {
    const wchar_t* base;
    BuildPlaceVerb verb;
};
constexpr ToolRow kTools[] = {{L"prop_wallbuilder_C", BuildPlaceVerb::Wall}, {L"prop_nail_C", BuildPlaceVerb::HandNail},
                              {L"prop_pin_C", BuildPlaceVerb::Pin},          {L"prop_nailgun_C", BuildPlaceVerb::GunNail},
                              {L"prop_hammer_C", BuildPlaceVerb::HammerNail}, {L"prop_hammertool_C", BuildPlaceVerb::HammerNail},
                              {coop::laid_stars::kToolClass, BuildPlaceVerb::Stars}};
constexpr uint8_t kPinNail = 6;  // nail_pin_C's place in kNailClasses
constexpr const wchar_t* kStrokeTool = L"prop_wallfixer_C";  // makes no piece: remembered for HeldLately alone

// A building tool a slot's hand held: `leftMs` 0 while it is in the hand.
struct Tool {
    std::wstring cls;
    uint64_t     leftMs = 0;
};
struct Slot {
    N::IntentQueue<N::BuildPlaceAskPayload> queue;
    std::vector<Tool> tools;
    bool waitSaid = false;
};

N::Session* g_session = nullptr;
bool g_installed = false;
coop::roster_ledger::PerSlotState<Slot> g_slots;
N::RefusalTally g_tally{"build_place"};
dev::Counts g_counts;

bool Is(N::Role role) { return g_session && g_session->running() && g_session->role() == role; }

bool IsA(void* obj, const wchar_t* base) {
    void* const cls = obj ? OI::ClassByName(base) : nullptr;
    return cls && R::IsDescendantOfAny(R::ClassOf(obj), &cls, 1);
}

// The object an object or class property of `obj` names, or null.
void* Ref(void* obj, const wchar_t* name) {
    const int32_t off = obj ? R::FindPropertyOffset(R::ClassOf(obj), name) : -1;
    void* v = nullptr;
    if (off >= 0) std::memcpy(&v, static_cast<const uint8_t*>(obj) + off, sizeof(v));
    return v && R::IsLive(v) ? v : nullptr;
}

template <class T>
bool GetNum(void* obj, const wchar_t* name, T& out) {
    const int32_t off = obj ? R::FindPropertyOffset(R::ClassOf(obj), name) : -1;
    if (off < 0) return false;
    std::memcpy(&out, static_cast<const uint8_t*>(obj) + off, sizeof(out));
    return true;
}
template <class T>
bool PutNum(void* obj, const wchar_t* name, T v) {
    const int32_t off = obj ? R::FindPropertyOffset(R::ClassOf(obj), name) : -1;
    if (off < 0) return false;
    std::memcpy(static_cast<uint8_t*>(obj) + off, &v, sizeof(v));
    return true;
}

bool IsNail(BuildPlaceVerb v) { return v != BuildPlaceVerb::Wall && v != BuildPlaceVerb::Stars; }

const char* Name(BuildPlaceVerb v) { return IsNail(v) ? "nail" : v == BuildPlaceVerb::Stars ? "ceiling stars" : "wall"; }

// A verb and a nail that go together, the two bytes an ask names and its refusal echoes.
bool KnownPiece(uint8_t verb, uint8_t nail) {
    if (verb < static_cast<uint8_t>(BuildPlaceVerb::Wall) || verb > static_cast<uint8_t>(BuildPlaceVerb::Stars) ||
        nail >= std::size(BS::kNailClasses))
        return false;
    const auto v = static_cast<BuildPlaceVerb>(verb);
    return IsNail(v) ? (nail == kPinNail) == (v == BuildPlaceVerb::Pin) : nail == 0;
}

// ---- GUEST ----

void Fill(float (&to)[3], float a, float b, float c) {
    to[0] = a;
    to[1] = b;
    to[2] = c;
}

void Ask(const N::BuildPlaceAskPayload& p, const char* what) {
    if (!g_session || !g_session->SendReliable(N::ReliableKind::BuildPlaceAsk, &p, sizeof(p))) {
        UE_LOGW("build_place: CLIENT the ask for %s was not sent", what);
        return;
    }
    ++g_counts.asked;
    UE_LOGI("build_place: CLIENT asked the host for %s at (%.0f,%.0f,%.0f)", what, p.loc[0], p.loc[1], p.loc[2]);
}

bool MustAsk() { return coop::building_inert::ClientMustCancel() && !dev::RedIs(dev::Red::AskOff); }

// The refused nail's item back to this player.
void GiveNailBack(uint8_t nail) {
    const std::wstring cls = std::wstring(L"prop_") + BS::kNailClasses[nail];
    const coop::item_give::Given given = coop::item_give::ToLocalPlayer(cls.c_str());
    if (given == coop::item_give::Given::NotMade) {
        UE_LOGW("build_place: CLIENT the refused nail's %ls could not be made -- it is lost", cls.c_str());
        return;
    }
    UE_LOGI("build_place: CLIENT the refused nail is back, %ls %s", cls.c_str(),
            given == coop::item_give::Given::Pocketed ? "in the inventory" : "at the feet");
}

// The release's own body goes on after the cancelled call: it hides the preview and ends the tool's `editing`.
SG::Verdict OnAddWallPre(const SG::Call& c) {
    if (!c.object || !MustAsk()) return SG::Verdict::Run;
    FVector size{};
    void* const cube = Ref(c.object, L"cube");
    // A wall of no size is the tool's own refusal: its body says so and spawns nothing.
    if (cube && E::TryGetComponentWorldScale(cube, size) && (std::min)({size.X, size.Y, size.Z}) <= 0.f) return SG::Verdict::Run;
    void* const rot = Ref(c.object, L"rot");
    FVector at{}, scale{};
    FRotator turn{};
    int32_t shape = 0;
    if (!rot || !E::TryGetComponentLocation(rot, at) || !E::TryGetComponentWorldRotation(rot, turn) ||
        !E::TryGetComponentWorldScale(rot, scale) || !GetNum(c.object, L"shape", shape)) {
        UE_LOGW("build_place: CLIENT the wall builder's place or shape did not read -- no wall is asked for");
        return SG::Verdict::Cancel;
    }
    N::BuildPlaceAskPayload p{};
    p.verb = static_cast<uint8_t>(BuildPlaceVerb::Wall);
    p.shape = static_cast<uint8_t>(shape);
    Fill(p.loc, at.X, at.Y, at.Z);
    Fill(p.rot, turn.Pitch, turn.Yaw, turn.Roll);
    Fill(p.scale, scale.X, scale.Y, scale.Z);
    Ask(p, "a wall");
    return SG::Verdict::Cancel;
}

// The verb of the guest's own tool that makes a nail, by the object whose graph calls the new nail's body; false for any
// other maker.
bool MakerVerb(void* caller, BuildPlaceVerb& out) {
    if (!caller) return false;
    if (caller == coop::players::Registry::Get().Local()) out = BuildPlaceVerb::HammerNail;
    else if (IsA(caller, L"nailProjectile_C")) out = BuildPlaceVerb::GunNail;
    else if (IsA(caller, L"prop_nail_C")) out = BuildPlaceVerb::HandNail;
    else if (IsA(caller, L"prop_pin_C")) out = BuildPlaceVerb::Pin;
    else return false;
    return true;
}

R::ParamOffset g_failOff{L"fail"};
SG::Verdict OnNailPre(const SG::Call& c) {
    if (!c.object || !MustAsk() || EL::Registry::Get().EidForActor(c.object) != EL::kInvalidId) return SG::Verdict::Run;
    BuildPlaceVerb verb{};
    if (!MakerVerb(c.callerObject, verb)) return SG::Verdict::Run;
    const std::wstring cls = R::ClassNameOf(c.object);
    size_t nail = 0;
    while (nail < std::size(BS::kNailClasses) && !BS::SameClassName(cls, BS::kNailClasses[nail])) ++nail;
    FVector at{};
    FRotator turn{};
    if (nail == std::size(BS::kNailClasses) || !E::TryGetActorLocation(c.object, at) || !E::TryGetActorRotation(c.object, turn))
        return SG::Verdict::Run;
    N::BuildPlaceAskPayload p{};
    p.verb = static_cast<uint8_t>(verb);
    p.nail = static_cast<uint8_t>(nail);
    Fill(p.loc, at.X, at.Y, at.Z);
    Fill(p.rot, turn.Pitch, turn.Yaw, turn.Roll);
    Fill(p.scale, 1.f, 1.f, 1.f);
    Ask(p, "a nail");
    // The tool's graph reads `fail` after the call, and still names the nail: it ends once that graph is done.
    const int32_t off = g_failOff.Of(c.function);
    if (uint8_t* out = off >= 0 ? SG::OutParamPtr(c, off) : nullptr) *out = 0;
    ue_wrap::CachedObjRef ref;
    ref.Set(c.object);
    ue_wrap::game_thread::Post([ref]() mutable {
        void* const mine = ref.Get();
        if (mine && coop::building_join::DestroyPiece(mine) != coop::building_join::Destroy::Done) E::DestroyActor(mine);
    });
    return SG::Verdict::Cancel;
}

// A click that would stick nothing is left to the game, which does nothing either.
SG::Verdict OnStarsPre(const SG::Call& c) {
    if (!c.object || !MustAsk()) return SG::Verdict::Run;
    void* const local = coop::players::Registry::Get().Local();
    ue_wrap::hit_result::Hit hit;
    FVector at{};
    FRotator turn{};
    if (!local || !ue_wrap::hit_result::ReadField(local, L"hitResult", &hit)) {
        UE_LOGW("build_place: CLIENT the player's look did not read -- no stars are asked for");
        return SG::Verdict::Cancel;
    }
    if (!coop::laid_stars::PlaceOf(hit, at, turn)) return SG::Verdict::Run;
    N::BuildPlaceAskPayload p{};
    p.verb = static_cast<uint8_t>(BuildPlaceVerb::Stars);
    Fill(p.loc, at.X, at.Y, at.Z);
    Fill(p.rot, turn.Pitch, turn.Yaw, turn.Roll);
    Fill(p.scale, 1.f, 1.f, 1.f);
    Ask(p, "ceiling stars");
    return SG::Verdict::Cancel;
}

// ---- HOST: the hands ----

void NoteHand(uint8_t slot) {
    if (!Is(N::Role::Host) || slot == 0 || slot >= N::kMaxPeers) return;
    std::vector<Tool>& tools = g_slots[slot].tools;
    const std::wstring held = HI::HeldClass(slot);
    const uint64_t now = N::NowMs();
    for (Tool& t : tools)
        if (t.leftMs == 0 && t.cls != held) t.leftMs = now;
    if (!HI::ClassNameIsA(held, kStrokeTool) &&
        std::none_of(std::begin(kTools), std::end(kTools), [&](const ToolRow& r) { return HI::ClassNameIsA(held, r.base); }))
        return;
    tools.erase(std::remove_if(tools.begin(), tools.end(), [&](const Tool& t) { return t.cls == held; }), tools.end());
    if (tools.size() >= kMaxTools) tools.erase(tools.begin());
    tools.push_back(Tool{held, 0});
}

// In the hand now, or put away no longer ago than an ask made with it may take.
bool InWindow(const Tool& t, uint64_t now) {
    return t.leftMs == 0 || (!dev::RedIs(dev::Red::MemoryOff) && now - t.leftMs <= kToolMemoryMs);
}

// The default object of the tool class `slot` used for this ask, or null when it held none that makes it. A hand nail's tool is
// the one whose own `nailclass` the ask names. A nailgun's or a hammer's nail class stays the guest's word, its pockets being
// its own, bounded by the six nail classes those verbs may name and by the asks' budget.
void* ToolOf(uint8_t slot, const N::BuildPlaceAskPayload& p) {
    const auto verb = static_cast<BuildPlaceVerb>(p.verb);
    const uint64_t now = N::NowMs();
    const std::vector<Tool>& tools = g_slots[slot].tools;
    for (size_t i = tools.size(); i-- > 0;) {
        const Tool& t = tools[i];
        if (!InWindow(t, now)) continue;
        if (std::none_of(std::begin(kTools), std::end(kTools),
                         [&](const ToolRow& r) { return r.verb == verb && HI::ClassNameIsA(t.cls, r.base); }))
            continue;
        void* const cls = OI::ClassByName(t.cls.c_str());
        void* const tool = cls ? R::DefaultObjectOf(cls) : nullptr;
        if (!tool) continue;
        if (verb == BuildPlaceVerb::HandNail) {
            void* const made = Ref(tool, L"nailclass");
            if (!made || !BS::SameClassName(R::ToString(R::NameOf(made)), BS::kNailClasses[p.nail])) continue;
        }
        return tool;
    }
    return nullptr;
}

// ---- HOST: the acts ----

const char* Text(BuildPlaceReason r) {
    switch (r) {
    case BuildPlaceReason::Tool:   return "no tool of the sender's makes it";
    case BuildPlaceReason::Reach:  return "out of the sender's reach";
    case BuildPlaceReason::Rule:   return "Custom Content is off";
    case BuildPlaceReason::Held:   return "an end is held";
    case BuildPlaceReason::Full:   return "queue full";
    case BuildPlaceReason::Failed: return "the piece could not be made";
    case BuildPlaceReason::Dead:   return "the sender is dead";
    case BuildPlaceReason::Missed: return "the nail struck nothing";
    case BuildPlaceReason::Count:  break;
    }
    return "?";
}

void Refuse(uint8_t slot, const N::BuildPlaceAskPayload& ask, BuildPlaceReason reason) {
    ++g_counts.refused;
    g_counts.reason = static_cast<uint8_t>(reason);
    g_tally.Note(slot, Text(reason), N::RefusalTally::Clock::now());
    const N::BuildPlaceRefusedPayload p{g_counts.reason, ask.verb, ask.nail};
    g_session->SendReliableToSlot(slot, N::ReliableKind::BuildPlaceRefused, &p, sizeof(p));
}

bool CallWithFlag(void* obj, const wchar_t* name, const wchar_t* param, bool value) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(obj), name));
    return f.valid() && f.Set<bool>(param, value) && ue_wrap::Call(obj, f);
}

bool MakeWall(void* tool, const N::BuildPlaceAskPayload& p, const FVector& at, const FRotator& turn) {
    const FVector scale{p.scale[0], p.scale[1], p.scale[2]};
    void* const cls = Ref(tool, L"actorbuild");
    int32_t material = 0;
    void* const unfinished = OI::ClassByName(L"customWall_unfinished_C");
    const bool plain = !cls || !unfinished || !R::IsDescendantOfAny(cls, &unfinished, 1);
    if (!cls || (!plain && !GetNum(tool, L"material", material))) return false;
    void* const wall = E::BeginDeferredSpawn(cls, at, turn, 1, &scale);
    if (!wall) return false;
    const bool set = plain || (PutNum<int32_t>(wall, L"shape", p.shape) && PutNum(wall, L"material", material));
    if (!set || !E::FinishDeferredSpawn(wall, at, turn, &scale)) {
        E::DestroyActor(wall);
        return false;
    }
    static R::BoolOffset sCheat{L"cheat"};
    int32_t off = -1;
    uint8_t mask = 0;
    const bool cheat = sCheat.Of(tool, off, mask) && (static_cast<const uint8_t*>(tool)[off] & mask) != 0;
    if (!plain && cheat && !CallWithFlag(wall, L"buildWall", L"cheat", true))
        UE_LOGW("build_place: HOST the cheat builder's buildWall did not run -- the wall stays unfinished");
    return true;
}

// An end in a hand: a nail tied to it fights the hold and flings the other end.
bool Held(void* end) {
    if (!end || !R::IsLive(end) || dev::RedIs(dev::Red::HeldOff)) return false;
    if (dev::RedIs(dev::Red::PushOff) && coop::prop_drive_host::ClientSyncerOf(EL::Registry::Get().EidForActor(end)) != 0) return true;
    return coop::prop_drive_host::InAHand(end);
}

// The nail as the guest's tool made it, ended by the same body, whose traces find the ends in the host's world. A nail that
// struck nothing destroys itself (`missed`), and one tied to a thing in a hand is ended here (`held`): both asks are refused,
// and the refusal is the one way the nail goes back, so no loose nail drops at either. One that found no second end stays.
bool MakeNail(const N::BuildPlaceAskPayload& p, const FVector& at, const FRotator& turn, bool& held, bool& missed) {
    const auto verb = static_cast<BuildPlaceVerb>(p.verb);
    std::optional<coop::building_join::NailDropScope> noDrop;
    if (!dev::RedIs(dev::Red::DropScopeOff)) {
        noDrop.emplace();
        if (!noDrop->Holds()) return false;   // a nail that could not go back exactly once is not made
    }
    void* const cls = OI::ClassByName(BS::kNailClasses[p.nail]);
    void* const nail = cls ? E::BeginDeferredSpawn(cls, at, turn) : nullptr;
    if (!nail) return false;
    const bool set = verb != BuildPlaceVerb::GunNail || PutNum(nail, L"length", kGunNailLength);
    if (!set || !E::FinishDeferredSpawn(nail, at, turn) ||
        !CallWithFlag(nail, verb == BuildPlaceVerb::HandNail ? L"attach" : L"nailNail", L"a", false)) {
        if (R::IsLive(nail)) E::DestroyActor(nail);
        return false;
    }
    void* a = nullptr;
    void* b = nullptr;
    missed = !R::IsLive(nail);
    if (missed || !ue_wrap::nail::EndActors(nail, a, b)) return true;
    held = Held(a) || Held(b);
    if (held) {
        E::DestroyActor(nail);
        return true;
    }
    // A thing a guest set moving, as the nailgun's own shot does, is the host's from here: the tie is the host's body.
    for (void* const end : {a, b})
        if (end && R::IsLive(end)) coop::prop_drive_host::OverrideClientSyncer(end, "nailed");
    return true;
}

N::Served Serve(uint8_t slot, const N::BuildPlaceAskPayload& p) {
    const auto refuse = [&](BuildPlaceReason why) {
        Refuse(slot, p, why);
        return N::Served::Done;
    };
    if (!g_session->IsSlotWorldReady(slot)) return N::Served::Wait;
    if (coop::players::Registry::Get().LifeOf(slot) == coop::players::PuppetLife::Dead) return refuse(BuildPlaceReason::Dead);
    const auto verb = static_cast<BuildPlaceVerb>(p.verb);
    const FVector at{p.loc[0], p.loc[1], p.loc[2]};
    const FRotator turn{p.rot[0], p.rot[1], p.rot[2]};
    const float reach = verb == BuildPlaceVerb::Wall || verb == BuildPlaceVerb::GunNail ? kFarCm : kNearCm;
    const EL::IntentSubject subject = EL::IntentTarget::ForClientIntent(*g_session, slot, reach).AuthorizeSegment(at, at);
    if (subject.outcome == EL::IntentOutcome::NoBody) return N::Served::Wait;
    if (!subject && !dev::RedIs(dev::Red::ReachOff)) return refuse(BuildPlaceReason::Reach);
    void* tool = ToolOf(slot, p);
    if (!tool && dev::RedIs(dev::Red::ToolOff)) {
        void* const cls = OI::ClassByName(kTools[0].base);
        tool = cls ? R::DefaultObjectOf(cls) : nullptr;
    }
    if (!tool) return refuse(BuildPlaceReason::Tool);
    bool held = false, missed = false;
    if (verb == BuildPlaceVerb::Stars) {
        if (!dev::RedIs(dev::Red::SurfaceOff) && !coop::laid_stars::Surface(at, turn)) return refuse(BuildPlaceReason::Failed);
        if (!coop::laid_stars::Stick(at, turn)) return refuse(BuildPlaceReason::Failed);
    } else if (!IsNail(verb)) {
        if (!ue_wrap::votv_lib::CustomContent(coop::players::Registry::Get().Local(), false)) return refuse(BuildPlaceReason::Rule);
        if (!MakeWall(tool, p, at, turn)) return refuse(BuildPlaceReason::Failed);
    } else if (!MakeNail(p, at, turn, held, missed)) {
        return refuse(BuildPlaceReason::Failed);
    }
    if (held) return refuse(BuildPlaceReason::Held);
    if (missed) return refuse(BuildPlaceReason::Missed);
    ++g_counts.made;
    UE_LOGI("build_place: HOST slot %u's %s made at (%.0f,%.0f,%.0f)", static_cast<unsigned>(slot), Name(verb),
            at.X, at.Y, at.Z);
    return N::Served::Done;
}

// A side of the builder's cube, in its scales of 100 cm: its two pivots stand on a 12.5 cm grid, and a side of no length
// takes one of the tool's three thin floors. The tool has no greatest length.
bool GridSide(float s) {
    constexpr float kSlack = 0.002f;
    for (const float thin : {0.04f, 0.05f, 0.06f})
        if (std::fabs(s - thin) <= kSlack) return true;
    return s >= 0.125f - kSlack && std::fabs(s - std::round(s / 0.125f) * 0.125f) <= kSlack;
}

// An axis of the wall as the builder turns it: a direction of components -1, 0 or 1, made from the struck face's rounded normal.
bool GridAxis(float x, float y, float z) {
    constexpr float kCosSlack = 0.99939f;   // two degrees
    const float half = 0.5f * (std::max)({std::fabs(x), std::fabs(y), std::fabs(z)});
    const auto side = [half](float c) { return std::fabs(c) < half ? 0.f : (c < 0.f ? -1.f : 1.f); };
    const float gx = side(x), gy = side(y), gz = side(z);
    const float len = std::sqrt(gx * gx + gy * gy + gz * gz);
    return len > 0.f && x * gx + y * gy + z * gz >= kCosSlack * len;
}

// The wall's sides and turn are ones the builder's own run makes: its forward and up axes, from the rotator's degrees.
bool WallShaped(const N::BuildPlaceAskPayload& p) {
    if (!std::all_of(std::begin(p.scale), std::end(p.scale), &GridSide)) return false;
    constexpr float kDegToRad = 0.017453292f;
    const float sp = std::sin(p.rot[0] * kDegToRad), cp = std::cos(p.rot[0] * kDegToRad);
    const float sy = std::sin(p.rot[1] * kDegToRad), cy = std::cos(p.rot[1] * kDegToRad);
    const float sr = std::sin(p.rot[2] * kDegToRad), cr = std::cos(p.rot[2] * kDegToRad);
    return GridAxis(cp * cy, cp * sy, sp) && GridAxis(-(cr * sp * cy + sr * sy), cy * sr - cr * sp * sy, cr * cp);
}

bool WellFormed(const N::BuildPlaceAskPayload& p) {
    const auto within = [](const float (&v)[3], float most) {
        return std::all_of(std::begin(v), std::end(v), [&](float f) { return std::isfinite(f) && std::fabs(f) <= most; });
    };
    if (!KnownPiece(p.verb, p.nail) || p._pad != 0 || p.shape >= kShapes) return false;
    if (!within(p.loc, N::kMaxCoord) || !within(p.rot, 360.f) || !within(p.scale, kMaxScale)) return false;
    if (std::any_of(std::begin(p.scale), std::end(p.scale), [](float f) { return f <= 0.f; })) return false;
    const auto verb = static_cast<BuildPlaceVerb>(p.verb);
    return verb == BuildPlaceVerb::Wall ? WallShaped(p) : p.shape == 0;
}

}  // namespace

bool HeldLately(uint8_t slot, const wchar_t* base) {
    if (slot >= N::kMaxPeers) return false;
    const uint64_t now = N::NowMs();
    const std::vector<Tool>& tools = g_slots[slot].tools;
    return std::any_of(tools.begin(), tools.end(), [&](const Tool& t) { return InWindow(t, now) && HI::ClassNameIsA(t.cls, base); });
}

void Install(N::Session* session) {
    g_session = session;
    if (g_installed) return;
    g_installed = true;
    HI::SubscribeHandApplied(&NoteHand);
    const bool wall = SG::WatchName(kRowAddWall, kTagAddWall, &OnAddWallPre, nullptr);
    const bool nail = SG::WatchName(kRowNailNail, kTagNailNail, &OnNailPre, nullptr);
    const bool hand = SG::WatchName(kRowAttach, kTagAttach, &OnNailPre, nullptr);
    const bool stars = SG::WatchName(kRowStars, kTagStars, &OnStarsPre, nullptr);
    if (!wall || !nail || !hand || !stars)
        UE_LOGE("build_place: a watch did not register (addWall=%d nailNail=%d attach=%d stars=%d) -- that piece of a guest's is "
                "made on its machine alone", wall ? 1 : 0, nail ? 1 : 0, hand ? 1 : 0, stars ? 1 : 0);
}

void Tick() {
    if (!Is(N::Role::Host)) return;
    for (int slot = 1; slot < N::kMaxPeers; ++slot) {
        Slot& s = g_slots[slot];
        s.queue.Serve(kBudget, N::NowMs, [&](const N::BuildPlaceAskPayload& p) {
            const N::Served v = Serve(static_cast<uint8_t>(slot), p);
            if (v == N::Served::Wait && !s.waitSaid)
                UE_LOGI("build_place: HOST slot %d's asks wait for its world or its body", slot);
            s.waitSaid = v == N::Served::Wait;
            return v;
        });
    }
    if (g_tally.Open()) g_tally.Flush(N::RefusalTally::Clock::now());
}

void OnAsk(int senderSlot, const N::BuildPlaceAskPayload& p) {
    if (!Is(N::Role::Host) || senderSlot < 1 || senderSlot >= N::kMaxPeers) return;
    const uint8_t slot = static_cast<uint8_t>(senderSlot);
    if (!WellFormed(p)) {   // no guest of ours sends one: counted, unanswered
        ++g_counts.refused;
        g_tally.Note(slot, "a malformed ask", N::RefusalTally::Clock::now());
        return;
    }
    // The hold the ask was sent from is ahead of it on the one ordered lane, and may still wait for its pacing.
    HI::ApplyOwedNow(*g_session, slot);
    N::BuildPlaceAskPayload q = p;
    if (!g_slots[senderSlot].queue.Push(std::move(q), kMaxPending)) Refuse(slot, p, BuildPlaceReason::Full);
}

void OnRefused(const N::BuildPlaceRefusedPayload& p) {
    if (!Is(N::Role::Client) || p.reason >= static_cast<uint8_t>(BuildPlaceReason::Count) || !KnownPiece(p.verb, p.nail)) return;
    // The refusal is the host's word, and what it gives is this guest's own: one item of the nail its ask named, for the verbs
    // whose tool spends the nail before the ask. The wall builder, the pin and the star spawner spend nothing.
    const auto verb = static_cast<BuildPlaceVerb>(p.verb);
    if (verb == BuildPlaceVerb::HandNail || verb == BuildPlaceVerb::GunNail || verb == BuildPlaceVerb::HammerNail)
        GiveNailBack(p.nail);
    g_counts.reason = p.reason;
    ++g_counts.refused;
    const char* line = l10n::T("The host could not build that.");
    switch (static_cast<BuildPlaceReason>(p.reason)) {
    case BuildPlaceReason::Reach:  line = l10n::T("That is too far away to build."); break;
    case BuildPlaceReason::Held:   line = l10n::T("You can't nail something that is being held."); break;
    case BuildPlaceReason::Full:   line = l10n::T("Too many actions at once, try again."); break;
    case BuildPlaceReason::Dead:   line = l10n::T("You can't do that while you are down."); break;
    case BuildPlaceReason::Missed: line = l10n::T("The nail struck nothing."); break;
    default: break;
    }
    coop::hint_feed::Say(std::string(line), coop::hint_feed::Kind::Refusal);
}

void OnSessionEnd() {
    if (g_counts.asked || g_counts.made || g_counts.refused)
        UE_LOGI("build_place: session end -- asked %u, made %u, refused %u", g_counts.asked, g_counts.made, g_counts.refused);
    g_counts = dev::Counts{};
    g_tally.Clear();
}

namespace dev {

Counts Read() { return g_counts; }

bool RedIs(Red red) {
    static const Red armed = [] {
        constexpr const char* kArms[] = {"off",      "ask_off",  "tool_off",   "reach_off",      "held_off",
                                         "push_off", "memory_off", "drop_scope_off", "dismantle_off", "surface_off"};
        const std::string value = coop::config::ResolveEnum(::coop::config_registry::rows::build_place_red);
        for (size_t i = 0; i < std::size(kArms); ++i)
            if (value == kArms[i]) return static_cast<Red>(i);
        return Red::Off;
    }();
    return armed == red;
}

}  // namespace dev

}  // namespace coop::build_place

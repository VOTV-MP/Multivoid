// coop/props/prop_act_hostact.cpp -- the host action family (13): a client's action 4 on a world prop that makes props and
// keeps state of its own, run by the host so what it makes and the state are the host's and every player has them.
//
// 0.9.0n, each one's actionOptionIndex on action 4: a bandage bag replaces itself with its opened bag (lib.replaceProp) and
// spawns a bandage where it stood; a scuba mask with a tank (`fuel` 0 or more) spawns the tank with that fuel and empties itself
// (`fuel` -1, init); a toilet paper roll spawns a paper sheet and takes one from `sheets`, at none spawning the empty roll and
// destroying itself; a brick stack takes one from `bricks`, spawns a `brick` at its socket `a` and puts it in the player's
// hands (pickupObjectDirect), destroying itself at none. None reads its player beyond that. On a client each made its props on
// that client alone (no player spawn verb authored them), its own copy's state moved alone, and a brick stack or a mask could
// give the same brick or tank twice. Now a client's action 4 is cancelled and asked of the host (coop/props/prop_act_families,
// applied at the grant): the host runs the prop's own action 4 with the asker's body as its player, or, for the brick stack,
// counts the brick off, spawns it at the socket and ends the stack at none (the brick is the host's, and the asker picks it up:
// the host cannot put an item in a client's hands). prop_verb_sync's sweep names each one's state. Game thread.

#include "coop/element/element.h"
#include "coop/net/intent_bucket.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_act_families.h"
#include "coop/props/prop_act_request.h"

#include "ue_wrap/actors/prop_use.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/world_singleton.h"

#include <cstring>
#include <optional>

namespace coop::prop_act_hostact {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace sg = ue_wrap::script_gate;
namespace RQ = coop::prop_act_request;
namespace PF = coop::prop_act_families;
using coop::prop_act_host::Tally;

UE_FACT_FN(kRowBag, "prop_act_hostact", L"prop_bandageBag_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowMask, "prop_act_hostact", L"prop_equipment_scuba_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowRoll, "prop_act_hostact", L"prop_toiletPaperRoll_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowStack, "prop_act_hostact", L"prop_container_brickstack_C", L"actionOptionIndex", Declared);
constexpr int kTagBag = 0x50484130, kTagMask = 0x50484131, kTagRoll = 0x50484132, kTagStack = 0x50484133;   // "PHA0".."PHA3"
constexpr const char* kDead = "a client's action 4 on a bandage bag, scuba mask, toilet roll or brick stack runs on its copy alone";
constexpr uint8_t kAction = 4;
constexpr N::IntentBudget kBudget{4.0f, 2.0f};

enum Kind : uint8_t { kBag = 1, kMask = 2, kRoll = 3, kStack = 4 };
const wchar_t* const kClasses[] = {nullptr, L"prop_bandageBag_C", L"prop_equipment_scuba_C", L"prop_toiletPaperRoll_C",
                                   L"prop_container_brickstack_C"};
const char* const kWhat[] = {"", "a bandage bag opened", "a scuba mask's tank taken off", "a sheet torn off a toilet roll",
                             "a brick taken off a brick stack"};

bool InRoster(uint8_t slot) { return slot >= 1 && slot < N::kMaxPeers; }
bool IsClass(void* o, const wchar_t* cls) { return o && R::IsLive(o) && R::NameEquals(R::NameOf(R::ClassOf(o)), cls); }
uint8_t KindOf(void* o) {
    for (uint8_t k = kBag; k <= kStack; ++k)
        if (IsClass(o, kClasses[k])) return k;
    return 0;
}
template <class T>
T* Field(void* o, const wchar_t* name) {
    const int32_t off = o ? R::FindPropertyOffset(R::ClassOf(o), name) : -1;
    return off >= 0 ? reinterpret_cast<T*>(static_cast<char*>(o) + off) : nullptr;
}
// Whether the prop's action 4 does anything now: a mask with a tank, a roll with sheets, a stack with bricks.
bool Gives(uint8_t kind, void* o) {
    switch (kind) {
    case kMask: { const float* f = Field<float>(o, L"fuel"); return f && *f >= 0.f; }
    case kRoll: { const int32_t* n = Field<int32_t>(o, L"sheets"); return n && *n > 0; }
    case kStack: { const int32_t* n = Field<int32_t>(o, L"bricks"); return n && *n > 0; }
    default: return kind == kBag;
    }
}
bool KindByte(const PF::Verb& v, uint8_t& out) {
    for (size_t i = 1; i < sizeof(PF::Verb); ++i)
        if (v[i] != 0) return false;
    out = static_cast<uint8_t>(v[0]);
    return out >= kBag && out <= kStack;
}

// ---- the client's half ----

bool g_applying = false;   // HOST: its own apply's call of the prop's verb, which the reservation's cancel must let through

sg::Verdict PreAction(const sg::Call& c) {
    static R::ParamOffset sAction{L"action"};
    N::Session* const s = RQ::internal::LinkedSession();
    if (!s) return sg::Verdict::Run;
    if (s->role() == N::Role::Host) return g_applying ? sg::Verdict::Run : RQ::internal::HostPre(c.object);
    if (RQ::internal::ReplayInProgress()) return sg::Verdict::Cancel;
    const int32_t off = c.locals ? sAction.Of(c.function) : -1;
    if (off < 0 || c.locals[off] != kAction) return sg::Verdict::Run;
    const uint8_t kind = KindOf(c.object);
    EL::ElementId eid = EL::kInvalidId;
    // Nothing to give: the game's own verb does nothing (or shows its hint) and runs.
    if (!kind || !Gives(kind, c.object) || !PF::SharedTarget(c.object, EL::ElementType::Prop, eid)) return sg::Verdict::Run;
    RQ::Pending p;
    p.eid = eid;
    p.row = RQ::kFamily;
    p.target.Set(c.object);
    std::memset(p.verb, 0, sizeof(p.verb));
    p.verb[0] = static_cast<char>(kind);
    RQ::Ask(p, N::PropActFamily::HostAction);
    return sg::Verdict::Cancel;
}

// ---- the host's half ----

N::IntentBucket g_budget[N::kMaxPeers];

std::optional<Tally> Judge(N::Session&, uint8_t slot, const N::PropActRequestPayload& req, void* target) {
    if (!InRoster(slot)) return Tally::FitFamilyArg;
    uint8_t kind = 0;
    if (!KindByte(req.verb, kind) || KindOf(target) != kind) return Tally::FitFamilyArg;
    if (!Gives(kind, target)) return Tally::FitFamilyRule;
    if (!g_budget[slot].Take(kBudget, N::NowMs())) return Tally::FitFamilyBudget;
    return std::nullopt;
}

// The gamemode's own spawn of a prop row at `at`: the host's, so it reaches every player.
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

bool Apply(uint8_t slot, void* target) {
    const uint8_t kind = KindOf(target);
    if (!kind || !Gives(kind, target)) return false;
    bool ok = false;
    if (kind == kStack) {
        int32_t* const bricks = Field<int32_t>(target, L"bricks");
        void* const socket = Field<void*>(target, L"a") ? *Field<void*>(target, L"a") : nullptr;
        ue_wrap::FVector at{};
        if (!socket || !E::TryGetComponentLocation(socket, at)) E::TryGetActorLocation(target, at);
        ok = SpawnRow(L"brick", at) != nullptr;
        if (ok && --*bricks <= 0) E::DestroyActor(target);
    } else {
        coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(slot);
        void* const body = rp && rp->valid() ? rp->GetActor() : nullptr;
        g_applying = true;
        ok = ue_wrap::prop_use::CallActionOptionIndex(target, body, nullptr, {}, kAction, nullptr);
        g_applying = false;
        ok = ok && (kind != kRoll || !R::IsLive(target) || *Field<int32_t>(target, L"sheets") >= 0);
    }
    UE_LOGI("prop_act: slot %u's action on the host: %s (ok=%d)", static_cast<unsigned>(slot), kWhat[kind], ok ? 1 : 0);
    return ok;
}

void OnPeerGone(uint8_t slot) {
    if (InRoster(slot)) g_budget[slot].Reset();
}
void OnDisconnect() {
    for (N::IntentBucket& b : g_budget) b.Reset();
}

// ---- the registry's entry ----

const PF::WatchDef kWatches[] = {{kRowBag, kTagBag, &PreAction, "a bandage bag opened", kDead},
                                 {kRowMask, kTagMask, &PreAction, "a scuba mask's tank taken off", kDead},
                                 {kRowRoll, kTagRoll, &PreAction, "a sheet torn off a toilet roll", kDead},
                                 {kRowStack, kTagStack, &PreAction, "a brick taken off a stack", kDead}};
const PF::Family kHostAction = {
    static_cast<uint8_t>(N::PropActFamily::HostAction), "host action", EL::ElementType::Prop, PF::Apply::AtGrant, kWatches, 4,
    nullptr, nullptr, &Judge, &Apply, nullptr, nullptr, nullptr, &OnPeerGone, &OnDisconnect};
const PF::Registrar kRegister(kHostAction);

}  // namespace
}  // namespace coop::prop_act_hostact

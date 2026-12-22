// coop/props/prop_act_torch.cpp -- the torch take family (14): a client's take of the torch a torch holder holds, asked of
// the host, which ends the mounted torch and empties the holder for every player.
//
// 0.9.0n prop_torchHolder_C: its put (playerUsedOn with a torch in hand, `putTorch`) destroys the hand's torch and spawns a
// static prop_torch_C attached at its `hold`, remembered as `torch` and `torch_key`; the put is the host's
// (coop/props/prop_act_usedon), so the mounted torch is the host's birth and every player has it. Its take (actionOptionIndex,
// action 7) reads the mounted torch's save data, destroys it, spawns a torch at the player with that data, makes it a plain
// prop (setPropProps false) and puts it in the player's hands (Hold Object), then empties `torch` and `torch_key`. A
// client's copy of the holder never learns the host's torch (its `torch` stays empty), so a client's take only showed
// "No torch". Now a client's take on a holder whose torch is a shared prop is cancelled and asked of the host, naming the
// mounted torch. Once granted, the replay hands this copy's holder that torch and runs its own take: the torch's data
// goes into the client's hands as its own hand item (a hand item is every holder's own), and the mounted torch's
// destroy is the replay's (the host destroys it at the commit). At the commit of 1 the host empties its holder and
// destroys its mounted torch, and the destroy reaches every player. Game thread.

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/element.h"
#include "coop/net/intent_bucket.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_act_families.h"
#include "coop/props/prop_act_request.h"
#include "coop/props/prop_synth_key.h"

#include "prop_act_kit.h"  // co-located private header: the families' ask

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/prop_use.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/facts/function_row.h"

#include <cmath>
#include <cstring>
#include <optional>
#include <string>

namespace coop::prop_act_torch {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace sg = ue_wrap::script_gate;
namespace RQ = coop::prop_act_request;
namespace PF = coop::prop_act_families;
using coop::prop_act_host::Tally;

UE_FACT_FN(kRowTake, "prop_act_torch", L"prop_torchHolder_C", L"actionOptionIndex", Declared);
constexpr int kTagTake = 0x50544B30;   // "PTK0"
UE_FACT_FN(kRowBegin, "prop_act_torch", L"prop_torchHolder_C", L"ReceiveBeginPlay", Declared);
constexpr int kTagBegin = 0x50544B31;  // "PTK1"
constexpr const char* kDeadBegin = "a client's copy of a torch holder makes a torch of its own beside the host's";
constexpr const char* kDead = "a client's take of a torch from a torch holder finds no torch on its copy and does nothing";
constexpr uint8_t kTake = 7;
constexpr float kMountedUU = 40.f;   // the mounted torch stands at the holder's `hold`
constexpr N::IntentBudget kBudget{4.0f, 2.0f};
constexpr const wchar_t* kHolderClass = L"prop_torchHolder_C";
constexpr const wchar_t* kTorchClass = L"prop_torch_C";

bool InRoster(uint8_t slot) { return slot >= 1 && slot < N::kMaxPeers; }
bool IsClass(void* o, const wchar_t* cls) { return o && R::IsLive(o) && R::NameEquals(R::NameOf(R::ClassOf(o)), cls); }
template <class T>
T* Field(void* o, const wchar_t* name) {
    const int32_t off = o ? R::FindPropertyOffset(R::ClassOf(o), name) : -1;
    return off >= 0 ? reinterpret_cast<T*>(static_cast<char*>(o) + off) : nullptr;
}

// Where a holder holds its torch: its `hold` component, else the holder itself.
bool HoldAt(void* holder, ue_wrap::FVector& at) {
    void* const* const hold = Field<void*>(holder, L"hold");
    return (hold && *hold && E::TryGetComponentLocation(*hold, at)) || E::TryGetActorLocation(holder, at);
}
float DistSq(const ue_wrap::FVector& a, const ue_wrap::FVector& b) {
    const float dx = a.X - b.X, dy = a.Y - b.Y, dz = a.Z - b.Z;
    return dx * dx + dy * dy + dz * dz;
}

// The torch `holder` holds: its own `torch`, else (a client's copy, which never learns the host's) the torch standing at
// its `hold`.
void* MountedTorch(void* holder) {
    void* const* const own = Field<void*>(holder, L"torch");
    if (own && IsClass(*own, kTorchClass)) return *own;
    ue_wrap::FVector at{};
    if (!HoldAt(holder, at)) return nullptr;
    void* best = nullptr;
    float bestSq = kMountedUU * kMountedUU;
    for (void* t : ue_wrap::object_index::InstancesOf(kTorchClass)) {
        ue_wrap::FVector q{};
        if (!IsClass(t, kTorchClass) || !E::TryGetActorLocation(t, q)) continue;
        const float d = DistSq(q, at);
        if (d <= bestSq) bestSq = d, best = t;
    }
    return best;
}

// The holder that holds `torch`: the one whose `torch` it is, else (a client's copy) the one at whose `hold` it stands.
void* HolderOf(void* torch, bool ownOnly) {
    ue_wrap::FVector q{};
    if (!IsClass(torch, kTorchClass) || !E::TryGetActorLocation(torch, q)) return nullptr;
    void* best = nullptr;
    float bestSq = kMountedUU * kMountedUU;
    for (void* h : ue_wrap::object_index::InstancesOf(kHolderClass)) {
        if (!IsClass(h, kHolderClass)) continue;
        void* const* const own = Field<void*>(h, L"torch");
        if (own && *own == torch) return h;
        ue_wrap::FVector at{};
        if (ownOnly || !HoldAt(h, at)) continue;
        const float d = DistSq(q, at);
        if (d <= bestSq) bestSq = d, best = h;
    }
    return best;
}

// ---- the client's half ----

// The drill's red (prop_act_port_ask_off): a client's press is not asked, and its copy runs it alone as before the port.
bool AskOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::prop_act_port_ask_off);
    return s;
}

void* g_replaying = nullptr;   // CLIENT: the holder whose take the replay runs

sg::Verdict PreTake(const sg::Call& c) {
    static R::ParamOffset sAction{L"action"};
    N::Session* const s = RQ::internal::LinkedSession();
    if (!s) return sg::Verdict::Run;
    const int32_t off = c.locals ? sAction.Of(c.function) : -1;
    if (off < 0 || c.locals[off] != kTake) return sg::Verdict::Run;
    if (s->role() == N::Role::Host) {
        void* const torch = MountedTorch(c.object);
        return torch ? RQ::internal::HostPre(torch) : sg::Verdict::Run;
    }
    if (c.object == g_replaying) return sg::Verdict::Run;
    if (RQ::internal::ReplayInProgress()) return sg::Verdict::Cancel;
    if (AskOff()) return sg::Verdict::Run;
    void* const torch = MountedTorch(c.object);
    EL::ElementId eid = EL::kInvalidId;
    // No torch here (the game's own "No torch"), or a torch that is this copy's own: the game's take runs.
    if (!torch || !PF::SharedTarget(torch, EL::ElementType::Prop, eid)) return sg::Verdict::Run;
    coop::prop_act_kit::Ask(torch, EL::ElementType::Prop, N::PropActFamily::TorchTake, 0);
    return sg::Verdict::Cancel;
}

// A holder's begin play, while its `spawnTorch` is set (the class default: the map's holders and a new one), spawns a burning
// torch at its `hold` and puts it in. Every copy ran it, so each client's copy of a holder held a torch of its own beside the
// host's. On a client the flag is cleared before the body runs: the host's torch is the one.
sg::Verdict PreBegin(const sg::Call& c) {
    N::Session* const s = RQ::internal::LinkedSession();
    if (!s || s->role() != N::Role::Client) return sg::Verdict::Run;
    int32_t off = -1;
    uint8_t mask = 0;
    if (c.object && R::FindBoolProperty(R::ClassOf(c.object), L"spawnTorch", off, mask) && off >= 0)
        static_cast<uint8_t*>(c.object)[off] &= static_cast<uint8_t>(~mask);
    return sg::Verdict::Run;
}

// The granted take: this copy's holder is handed the mounted torch and runs its own take, under the replay's latch on
// the torch (its destroy is the replay's). The take spawns the hand's torch from the mounted one's save data, key and
// all, and that torch's own end on going into the hand is sent as a destroy of its key: with the host's key it ended the
// host's mounted torch ahead of the commit. The copy is re-keyed first, so the hand's torch carries a key of its own.
// What the replay changed on the copy before the take, kept to put back when the copy stands after it (the take bailed, or could
// not run): the copy's own key, the holder and what its `torch` held. A copy the take ended needs none of it, and the commit of 1
// is the host's.
ue_wrap::CachedObjRef g_rekeyed, g_rekeyedHolder;
std::wstring g_keyBefore;
void* g_slotBefore = nullptr;

// The copy stands with the host's key and the holder with its own `torch` again, so a destroy of the host's torch by key finds the
// copy (a copy left with the key of its own is a ghost no destroy reaches).
void PutBack() {
    void* const torch = g_rekeyed.Get();
    void* const holder = g_rekeyedHolder.Get();
    if (torch && g_keyBefore.empty()) {
        // The copy had no key to give back: it stays as it is, in its holder, rather than the holder alone being put back.
        UE_LOGW("prop_act: a client's copy of a mounted torch had no key before its take -- left as it is");
        g_rekeyed.Set(nullptr);
        g_rekeyedHolder.Set(nullptr);
        return;
    }
    if (torch && !coop::prop_synth_key::SetKey(torch, g_keyBefore))
        UE_LOGW("prop_act: a client's copy of a mounted torch could not be given its key back");
    void** const slot = holder ? Field<void*>(holder, L"torch") : nullptr;
    if (slot && *slot == torch) *slot = g_slotBefore;
    g_rekeyed.Set(nullptr);
    g_rekeyedHolder.Set(nullptr);
}

// The distance from `torch` to the nearest live holder's hold in uu, -1 with none: said when no holder matched the torch.
float NearestHoldUU(void* torch) {
    ue_wrap::FVector q{};
    if (!E::TryGetActorLocation(torch, q)) return -1.f;
    float best = -1.f;
    for (void* h : ue_wrap::object_index::InstancesOf(kHolderClass)) {
        ue_wrap::FVector at{};
        if (!IsClass(h, kHolderClass) || !HoldAt(h, at)) continue;
        const float d = std::sqrt(DistSq(q, at));
        if (best < 0.f || d < best) best = d;
    }
    return best;
}

bool g_noRunSaid = false;   // the replay's first guard said once a session

bool RunTake(void* torch, void* local, const PF::Verb&) {
    void* const holder = HolderOf(torch, false);
    void** const slot = Field<void*>(holder, L"torch");
    if (!holder || !slot || !local) {
        if (!g_noRunSaid) {
            g_noRunSaid = true;
            if (!holder)
                UE_LOGW("prop_act: a client's torch take could not run: no holder matches the torch (the nearest hold is %.0f uu from it, "
                        "the match is %.0f)", NearestHoldUU(torch), kMountedUU);
            else
                UE_LOGW("prop_act: a client's torch take could not run: %s", !slot ? "the holder has no torch field" : "no local player");
        }
        return false;
    }
    g_keyBefore = ue_wrap::prop::GetInteractableKeyString(torch);
    if (coop::prop_synth_key::MintFreshKeyForDuplicate(torch).empty()) {
        UE_LOGW("prop_act: a client's copy of a mounted torch could not be re-keyed -- its take is not run");
        return false;
    }
    g_slotBefore = *slot;
    g_rekeyed.Set(torch);
    g_rekeyedHolder.Set(holder);
    *slot = torch;
    g_replaying = holder;
    const bool ran = ue_wrap::prop_use::CallActionOptionIndex(holder, local, nullptr, {}, kTake, nullptr);
    g_replaying = nullptr;
    UE_LOGI("prop_act: CLIENT took the torch from a torch holder (ran=%d)", ran ? 1 : 0);
    if (!ran) PutBack();   // no commit word follows a take that did not run
    return ran;
}

// The take left the torch standing: nothing was taken, and the copy is put back as it was. (A take that ended the copy commits 1
// without this word; the host then ends its own mounted torch.)
uint8_t TakeCommit(void*, const PF::Verb&) {
    PutBack();
    return 0;
}

// ---- the host's half ----

N::IntentBucket g_budget[N::kMaxPeers];

std::optional<Tally> Judge(N::Session&, uint8_t slot, const N::PropActRequestPayload& req, void* torch) {
    if (!InRoster(slot)) return Tally::FitFamilyArg;
    for (char b : req.verb)
        if (b != 0) return Tally::FitFamilyArg;
    if (!IsClass(torch, kTorchClass)) return Tally::FitFamilyArg;
    if (!HolderOf(torch, true)) return Tally::FitFamilyRule;   // no holder holds it: a torch, not a mounted one
    if (!g_budget[slot].Take(kBudget, N::NowMs())) return Tally::FitFamilyBudget;
    return std::nullopt;
}

// The client's take ran: the host's holder is emptied and its mounted torch ends, for every player.
std::optional<Tally> Apply(uint8_t slot, void* torch) {
    void* const holder = HolderOf(torch, true);
    if (!holder) return Tally::FitFamilyRule;
    if (void** const own = Field<void*>(holder, L"torch")) *own = nullptr;
    if (R::FName* const key = Field<R::FName>(holder, L"torch_key")) *key = R::FName{};
    const bool ok = E::DestroyActor(torch);
    UE_LOGI("prop_act: slot %u took the torch from a torch holder; the host's mounted torch ends (ok=%d)",
            static_cast<unsigned>(slot), ok ? 1 : 0);
    return std::nullopt;
}

// An aborted take changed nothing on either copy.
void Aborted(uint8_t, void*) {}

void OnPeerGone(uint8_t slot) {
    if (InRoster(slot)) g_budget[slot].Reset();
}
void OnDisconnect() {
    for (N::IntentBucket& b : g_budget) b.Reset();
    g_replaying = nullptr;
    g_noRunSaid = false;
    g_rekeyed.Set(nullptr);
    g_rekeyedHolder.Set(nullptr);
}

// ---- the registry's entry ----

const PF::WatchDef kWatches[] = {{kRowTake, kTagTake, &PreTake, "a torch taken from a torch holder", kDead},
                                 {kRowBegin, kTagBegin, &PreBegin, "a torch holder's own torch", kDeadBegin}};
const PF::Family kTorchTake = {
    static_cast<uint8_t>(N::PropActFamily::TorchTake), "torch take", EL::ElementType::Prop, PF::Apply::AtCommit, kWatches, 2,
    &RunTake, &TakeCommit, &Judge, nullptr, &Apply, &Aborted, nullptr, &OnPeerGone, &OnDisconnect};
const PF::Registrar kRegister(kTorchTake);

}  // namespace
}  // namespace coop::prop_act_torch

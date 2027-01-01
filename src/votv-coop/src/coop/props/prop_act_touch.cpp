// coop/props/prop_act_touch.cpp -- the Touch family (family 30 of prop_act's registry): a client's press on a prop of no state family,
// run by the host; and the bodies of the host's alone that a client's copy never runs.
//
// 0.9.0n. A spatula's right use adds (0, 0, 300) cm/s and a spin of its player's facing times 300 deg/s to what its trace hits; a
// spooky pumpkin's take (action 4) counts it on the gamemode's Halloween master and ends it; a food's `slice` (the kitchen knife's
// left use) spawns its pieces and destroys it; a safe cracked or hacked unlocks and `opened` spawns its loot. Each ran on the
// machine that did it: the flip moved one copy the host's drive put back, the pieces and the loot stood there alone. Now a client's
// press is cancelled and asked (Apply::HostRun): the host runs it on its copy for the asker's body, inside its feedback scope, and
// what it makes is its birth. A client's swing at a Tio is the hit lane's (coop/player/hit_intent), not asked here. A client's
// copy of a shared prop also runs none of the host's bodies below (a dirty jar's wash, a soft physgun's tick and charge, an
// IGP's and a gravity gun's microwave, a gray boar's drive and punch, a popcorn bag's pops): what the host's makes crosses by
// itself, and a copy of the client's own keeps its body. The host asks of a press what the game's own body asks of its caller:
// a spatula in the hand for a flip, a safe's `password` for a typed code, a hacksaw for a hack. One
// machine counts an explosive's fuse: its holder's while it is held, the host's once it stands in the world; every other copy
// counts down and is held one step short (a client's throw not yet answered ends untold). Ported from Ghezra/Multivoid.

#include "prop_act_kit.h"  // co-located private header

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/hand_blast_red.h"  // [dev] a held explosive's red
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/props/prop_act_families.h"
#include "coop/props/prop_act_judge.h"
#include "coop/props/prop_act_request.h"
#include "coop/props/prop_act_run.h"
#include "coop/props/prop_act_state.h"
#include "coop/props/prop_drop_intent.h"
#include "coop/props/prop_echo_suppress.h"

#include "ue_wrap/actors/prop_use.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/hit_result.h"
#include "ue_wrap/facts/function_row.h"

#include <optional>
#include <string>
#include <unordered_set>

namespace coop::prop_act_touch {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace sg = ue_wrap::script_gate;
namespace PF = coop::prop_act_families;
namespace K  = coop::prop_act_kit;
namespace RU = coop::prop_act_run;
namespace CC = ue_wrap::component_calls;
using coop::prop_act_host::Tally;

UE_FACT_FN(kRowSpatula, "prop_act_touch", L"prop_spatula_C", L"playerHandUse_RMB", Declared);
UE_FACT_FN(kRowPumpkin, "prop_act_touch", L"prop_spookyPumpkin_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowSliceFood, "prop_act_touch", L"prop_cookingFood_C", L"slice", Declared);
UE_FACT_FN(kRowSliceSteak, "prop_act_touch", L"prop_cookingFood_rawSteak_C", L"slice", Declared);
UE_FACT_FN(kRowSliceCarrot, "prop_act_touch", L"prop_carrot_C", L"slice", Declared);
UE_FACT_FN(kRowSliceFish, "prop_act_touch", L"prop_fish_C", L"slice", Declared);
UE_FACT_FN(kRowSliceCheese, "prop_act_touch", L"prop_food_cheese_c_C", L"slice", Declared);
UE_FACT_FN(kRowSlicePotato, "prop_act_touch", L"prop_food_potatoCooked_C", L"slice", Declared);
UE_FACT_FN(kRowSlicePotatoH, "prop_act_touch", L"prop_food_potatoCooked_h_C", L"slice", Declared);
UE_FACT_FN(kRowSliceGib, "prop_act_touch", L"prop_bloodGib_C", L"slice", Declared);
UE_FACT_FN(kRowSafeOpened, "prop_act_touch", L"prop_safe_C", L"opened", Declared);
// The bodies of the host's alone.
UE_FACT_FN(kRowJarWater, "prop_act_touch", L"prop_dirtyjar_C", L"enteredTheWater", Declared);
UE_FACT_FN(kRowJarWaterOrigin, "prop_act_touch", L"prop_dirtyjar_C", L"enterWaterOrigin", Declared);
UE_FACT_FN(kRowSoftTick, "prop_act_touch", L"prop_physgun_soft_C", L"ReceiveTick", Declared);
UE_FACT_FN(kRowSoftCharge, "prop_act_touch", L"prop_physgun_soft_C", L"microwaveElec", Declared);
UE_FACT_FN(kRowIgpMicrowave, "prop_act_touch", L"prop_igp_C", L"microwave", Declared);
UE_FACT_FN(kRowGravgunCharge, "prop_act_touch", L"prop_gravgun_C", L"microwaveElec", Declared);
UE_FACT_FN(kRowBoarTick, "prop_act_touch", L"prop_boarGray_C", L"ReceiveTick", Declared);
UE_FACT_FN(kRowBoarTouch, "prop_act_touch", L"prop_boarGray_C",
           L"BndEvt__prop_boarGray_Sphere_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature", Declared);
UE_FACT_FN(kRowPopcorn, "prop_act_touch", L"prop_popcorn_C", L"microwave", Declared);
// The fuses: the graph or tick that counts each one down (a poop or soap grenade runs the grenade's graph).
UE_FACT_FN(kRowFuseGrenade, "prop_act_touch", L"prop_grenade_C", L"ExecuteUbergraph_prop_grenade", Declared);
UE_FACT_FN(kRowFuseGrenadeA, "prop_act_touch", L"prop_grenade_a_C", L"ExecuteUbergraph_prop_grenade_a", Declared);
UE_FACT_FN(kRowFuseLemonade, "prop_act_touch", L"prop_lemonade_C", L"ExecuteUbergraph_prop_lemonade", Declared);
UE_FACT_FN(kRowFusePipe, "prop_act_touch", L"prop_pipebomb_C", L"ReceiveTick", Declared);
constexpr int kTagBase = 0x504D5400;   // "PMT" + the watch's place

// The ops (verb[0]); none takes an argument.
enum Op : uint8_t { kOpFlip = 1, kOpPumpkin, kOpSlice, kOpSafe, kOpEnd };
constexpr const char* kOpName[] = {"", "spatula flip", "spooky pumpkin take", "food slice", "safe opening"};
constexpr const wchar_t* kPumpkin = L"prop_spookyPumpkin_C";
constexpr const wchar_t* kSafe = L"prop_safe_C";
// The classes that declare a `slice` of their own; a class beneath one runs its parent's.
constexpr const wchar_t* kSliceable[] = {L"prop_cookingFood_C", L"prop_carrot_C", L"prop_fish_C", L"prop_food_cheese_c_C",
                                         L"prop_food_potatoCooked_C", L"prop_bloodGib_C", nullptr};
constexpr const wchar_t* kSpatula = L"prop_spatula_C";   // the held item whose right use flips
constexpr const wchar_t* kHacksaw = L"prop_hacksaw_C";   // the held item whose sawing hacks a safe open
constexpr size_t kMaxCode = 26;   // a safe's code, in the ask's bytes after the op and the code's length
constexpr uint8_t kActTake = 4;
constexpr float kFlipUp = 300.f;     // cm/s added up
constexpr float kFlipSpin = 300.f;   // deg/s added about the asker's facing
constexpr const char* kDead = "a client's press on a prop runs on its own copy alone, unasked, and what it makes stands there alone";
constexpr const char* kGateDead = "a client's copy runs a body that is the host's, and makes or moves what the host's copy made";
constexpr const char* kFuseDead = "a copy of an explosive that another machine counts ends by its own fuse, and blasts a second time or takes the host's copy first";

bool AskOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::prop_act_port_ask_off);
    return s;
}
bool ProofOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::prop_act_touch_proof_off);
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

// ---- a safe's lock and code: the state every copy takes ----

// A safe's `locked` and `password` are the host's: a copy's own door unlocks it on the code typed there, and its password is a
// random one each copy rolls at its birth. The six bytes: the kind 0 (one class), flags bit 0 `locked` and bits 1..4 the password's
// digit count (0..8), the int32 the digits (zero-padded back to that count on a copy).
constexpr int kMaxDigits = 8;
constexpr uint8_t kLockedBit = 1, kDigitsShift = 1, kDigitsMask = 0xF;
constexpr int32_t kPow10[kMaxDigits + 1] = {1, 10, 100, 1000, 10000, 100000, 1000000, 10000000, 100000000};
constexpr const wchar_t* kSafeClasses[] = {kSafe, nullptr};

std::unordered_set<void*> g_passSaid;   // the safe classes whose odd code was said this session

// A code of other characters, or past eight digits, is no state to carry: the safe keeps its own on every copy. Said once per class.
bool UnsendableCode(void* safe, const std::wstring& pass) {
    if (g_passSaid.insert(R::ClassOf(safe)).second)
        UE_LOGW("prop_act_touch: a %ls's password is not 1..%d digits (%zu characters) -- its lock and code are not carried to the other peers",
                R::ClassNameOf(safe).c_str(), kMaxDigits, pass.size());
    return false;
}

bool ReadSafe(void* safe, uint8_t* buf, uint8_t& len) {
    const std::wstring pass = K::StringAt(safe, L"password");
    if (!K::HasBool(safe, L"locked")) return false;
    if (pass.size() > static_cast<size_t>(kMaxDigits)) return UnsendableCode(safe, pass);
    int32_t value = 0;
    for (const wchar_t ch : pass) {
        if (ch < L'0' || ch > L'9') return UnsendableCode(safe, pass);
        value = value * 10 + (ch - L'0');
    }
    K::Kv kv{0, static_cast<uint8_t>((K::GetBool(safe, L"locked") ? kLockedBit : 0) | (pass.size() << kDigitsShift)), value};
    K::Pack(kv, buf, len);
    return true;
}

bool ValidSafe(const uint8_t* buf, uint8_t len) {
    K::Kv kv;
    if (!K::Unpack(buf, len, kv) || kv.kind != 0 || (kv.flags >> 5) != 0) return false;
    const int digits = (kv.flags >> kDigitsShift) & kDigitsMask;
    return digits <= kMaxDigits && kv.value >= 0 && kv.value < kPow10[digits];
}

bool WriteSafe(void* safe, const uint8_t* buf, uint8_t len, bool /*join: a lock and a code are the same either way*/) {
    K::Kv kv;
    if (!K::Unpack(buf, len, kv)) return false;
    const int digits = (kv.flags >> kDigitsShift) & kDigitsMask;
    std::wstring pass = digits ? std::to_wstring(kv.value) : std::wstring();
    if (pass.size() < static_cast<size_t>(digits)) pass.insert(0, static_cast<size_t>(digits) - pass.size(), L'0');
    if (K::StringAt(safe, L"password") != pass) K::SetString(safe, L"password", pass);
    const bool locked = (kv.flags & kLockedBit) != 0;
    if (K::HasBool(safe, L"locked") && K::GetBool(safe, L"locked") != locked) {
        K::SetBool(safe, L"locked", locked);
        CC::CallParamlessNamed(safe, L"updLock");   // its door takes the lock as the game's own entry gives it
    }
    return true;
}

// HOST: a safe's `opened` ran (its lock was just released, by the typed code or the hack): the state is told when it moved.
void PostSafe(const sg::Call& c) {
    if (K::IsHost() && c.object) coop::prop_act_state::Changed(c.object);
}

// ---- the client's half ----

// CLIENT: the press asked of the host and cancelled; a prop with no shared element id is this client's own and runs here.
// `send` false: the press is cancelled and nothing is asked (a proof it cannot carry).
sg::Verdict AskHost(void* prop, uint8_t op, const void* arg = nullptr, size_t argLen = 0, bool send = true) {
    EL::ElementId eid = EL::kInvalidId;
    if (!K::IsClient() || AskOff() || !PF::SharedTarget(prop, EL::ElementType::Prop, eid)) return sg::Verdict::Run;
    const bool ok = send && K::Ask(prop, EL::ElementType::Prop, N::PropActFamily::Touch, op, arg, argLen);
    UE_LOGI("prop_act_touch: CLIENT %s of eid %u asked of the host (ok=%d)", kOpName[op], static_cast<unsigned>(eid), ok ? 1 : 0);
    return sg::Verdict::Cancel;
}

// A spatula's flip of what its player's trace hits.
sg::Verdict PreSpatula(const sg::Call& c) {
    if (!K::IsClient() || !c.locals) return sg::Verdict::Run;
    void* const player = K::ObjectParam(c, L"player");
    ue_wrap::hit_result::Hit hit;
    if (!player || !ue_wrap::hit_result::ReadField(player, L"hitresult", &hit) || !hit.blocking || !hit.actor) return sg::Verdict::Run;
    return AskHost(hit.actor, kOpFlip);
}

sg::Verdict PrePumpkin(const sg::Call& c) {
    return K::ActionOf(c) == kActTake ? AskHost(c.object, kOpPumpkin) : sg::Verdict::Run;
}
sg::Verdict PreSlice(const sg::Call& c) { return AskHost(c.object, kOpSlice); }

// A safe's `opened` has two callers: its door's code entry (checkPass), whose typed code the door holds in `pass`, and its hack
// (hacked), which types none. The ask's byte 1 is the code's length (0 for the hack), the code's characters follow.
sg::Verdict PreSafe(const sg::Call& c) {
    if (!K::IsClient()) return sg::Verdict::Run;
    uint8_t arg[1 + kMaxCode] = {};
    size_t len = 1;
    bool send = true;
    if (c.callerFunction && R::NameEquals(R::NameOf(c.callerFunction), L"checkPass")) {
        const std::wstring code = K::StringAt(K::Comp(c.object, L"doorObj"), L"pass");
        send = !code.empty() && code.size() <= kMaxCode;
        for (const wchar_t ch : code) send = send && ch > 0 && ch < 128;
        if (send) {
            arg[0] = static_cast<uint8_t>(code.size());
            for (size_t i = 0; i < code.size(); ++i) arg[1 + i] = static_cast<uint8_t>(code[i]);
            len = 1 + code.size();
        } else {
            UE_LOGW("prop_act_touch: CLIENT a safe's typed code is empty, past %zu characters or not plain text -- not asked", kMaxCode);
        }
    }
    return AskHost(c.object, kOpSafe, arg, len, send);
}

// CLIENT: a body of the host's alone, on a copy of the host's prop; a copy with no shared element id is this client's own and keeps
// its body (a soft physgun in this player's own hand, its gravity gun that player's birth).
sg::Verdict PreHostOnly(const sg::Call& c) {
    EL::ElementId eid = EL::kInvalidId;
    if (!K::IsClient() || GateOff() || !PF::SharedTarget(c.object, EL::ElementType::Prop, eid)) return sg::Verdict::Run;
    return sg::Verdict::Cancel;
}

// ---- a fuse ----

constexpr float kFuseNear = 1.0f;                 // s: the world's step is asked only for a counter under this
constexpr float kFrameFallback = 1.0f / 30.0f;    // s: the step taken when the world's cannot be read

// Before the step that would end a copy. A copy in another player's hand is that player's to end: it is held one step short, on
// the host and on every other client. On the host nothing else is held. A client's own hand item takes the step (its blast
// crosses as a request); a shared prop's copy and a throw still queued here are held for the host to end. The step is refilled,
// not cancelled, so the countdown goes on and asks again. A throw sent and not yet answered takes the step without telling the
// host, since a held copy would stay armed for ever if the host refused the throw.
void LastStep(void* prop, float& counter, float step) {
    using coop::prop_drop_intent::ThrowState;
    if (coop::hand_item::SlotOfHandActor(prop) >= 0) {
        // [dev] red copy: the host lets the copy in another player's hand run its fuse out.
        if (K::IsClient() || !coop::dev::hand_blast_red::Is(coop::dev::hand_blast_red::Red::Copy)) counter = 2.f * step;
        return;
    }
    if (!K::IsClient() || coop::hand_item::IsLocalHandViewActor(prop)) return;
    EL::ElementId eid = EL::kInvalidId;
    const bool shared = PF::SharedTarget(prop, EL::ElementType::Prop, eid);
    const ThrowState state = shared ? ThrowState::None : coop::prop_drop_intent::StateOf(prop);
    if (shared || state == ThrowState::Queued) {
        counter = 2.f * step;   // one step is left after this one
    } else if (state == ThrowState::Sent) {
        coop::prop_echo_suppress::MarkIncomingDestroy(prop);   // its own destroy, which the host must not hear
        UE_LOGI("prop_act_touch: CLIENT a throw the host has not answered reached its fuse's end; the host is not told");
    }
}

// The step of a grenade's or a lemonade's fuse that would end the copy. Their graphs take the world's delta off `timer` and
// blast at zero. Their other entries run on into that step, see a timer of zero or more than a step, or are a press of the item
// in hand. GateOff is a client's red: it never switches off the host's hold.
sg::Verdict PreFuse(const sg::Call& c) {
    if (K::IsClient() && GateOff()) return sg::Verdict::Run;
    float* const timer = K::FloatAt(c.object, L"timer");
    if (!timer || !(*timer > 0.f && *timer < kFuseNear)) return sg::Verdict::Run;
    float step = 0.f;
    if (!E::TryGetWorldDeltaSeconds(step)) step = kFrameFallback;
    if (*timer - step <= 0.f) LastStep(c.object, *timer, step);
    return sg::Verdict::Run;
}

// The same for the pipe bomb, whose tick takes its own DeltaSeconds off `time`.
sg::Verdict PreFusePipe(const sg::Call& c) {
    if ((K::IsClient() && GateOff()) || !c.locals) return sg::Verdict::Run;
    static R::ParamOffset s_delta(L"DeltaSeconds");
    const int32_t at = s_delta.Of(c.function);
    float* const time = K::FloatAt(c.object, L"time");
    if (at < 0 || !time || !(*time > 0.f)) return sg::Verdict::Run;
    const float step = *reinterpret_cast<const float*>(c.locals + at);
    if (*time - step <= 0.f) LastStep(c.object, *time, step);
    return sg::Verdict::Run;
}

// ---- the host's half ----

// The proof of a safe's opening, which the game's own body takes of its caller: the door's code entry compares the typed code
// with the safe's `password`; the hack is the hacksaw's sawing, which types nothing. A wrong code costs a budget token as a right
// one does.
std::optional<Tally> SafeProof(N::Session& session, uint8_t slot, const N::PropActRequestPayload& req, void* safe, size_t code) {
    if (ProofOff()) return std::nullopt;   // the red: the proof is not asked
    if (code == 0) {
        coop::hand_item::ApplyOwedNow(session, slot);
        return coop::hand_item::HeldClassIsA(slot, kHacksaw) ? std::nullopt : std::optional<Tally>(Tally::FitFamilyHand);
    }
    const std::wstring password = K::StringAt(safe, L"password");
    if (password.size() != code) return Tally::FitFamilyRule;
    for (size_t i = 0; i < code; ++i)
        if (static_cast<wchar_t>(static_cast<uint8_t>(req.verb[2 + i])) != password[i]) return Tally::FitFamilyRule;
    return std::nullopt;
}

std::optional<Tally> Judge(N::Session& session, uint8_t slot, const N::PropActRequestPayload& req, void* prop) {
    const uint8_t op = static_cast<uint8_t>(req.verb[0]);
    if (op == 0 || op >= kOpEnd) return Tally::FitFamilyArg;
    const size_t code = op == kOpSafe ? static_cast<uint8_t>(req.verb[1]) : 0;
    if (code > kMaxCode || !K::ZeroFrom(req.verb, op == kOpSafe ? 2 + code : 1)) return Tally::FitFamilyArg;
    const bool fits = op == kOpFlip      ? prop != nullptr
                    : op == kOpPumpkin   ? K::IsKind(prop, kPumpkin)
                    : op == kOpSlice     ? K::KindIndex(prop, kSliceable) >= 0
                                         : K::IsKind(prop, kSafe);
    if (!fits) return Tally::FitFamilyArg;
    // The safe's own opening, by its code or hacked, runs only on a safe still locked, and unlocks it as it opens: the host's copy
    // says whether it is, however it was opened last (a client's ask, the host's own player).
    if (op == kOpSafe && !(K::HasBool(prop, L"locked") && K::GetBool(prop, L"locked"))) return Tally::FitFamilyRule;
    // The spatula's flip is its right use: the asker holds one.
    if (op == kOpFlip) {
        coop::hand_item::ApplyOwedNow(session, slot);
        if (!coop::hand_item::HeldClassIsA(slot, kSpatula)) return Tally::FitFamilyHand;
    }
    if (!coop::prop_act_judge::TakeBudget(static_cast<uint8_t>(N::PropActFamily::Touch), slot)) return Tally::FitFamilyBudget;
    return op == kOpSafe ? SafeProof(session, slot, req, prop, code) : std::nullopt;
}

// The spatula's own flip on the host's copy, about the asker's facing: the host's drive carries the flight to every player.
bool Flip(void* prop, void* body) {
    void* const mesh = K::Comp(prop, L"StaticMesh");
    void* const comp = mesh ? mesh : E::RootComponentOf(prop);
    if (!body || !comp) return false;
    const ue_wrap::FVector fwd = E::GetActorForwardVector(body);
    ue_wrap::ParamFrame lin(R::FindDispatchFunctionCached(R::ClassOf(comp), L"SetPhysicsLinearVelocity"));
    const bool a = lin.valid() && lin.Set<ue_wrap::FVector>(L"NewVel", ue_wrap::FVector{0.f, 0.f, kFlipUp}) &&
                   lin.Set<bool>(L"bAddToCurrent", true) && ue_wrap::Call(comp, lin);
    ue_wrap::ParamFrame ang(R::FindDispatchFunctionCached(R::ClassOf(comp), L"SetPhysicsAngularVelocityInDegrees"));
    const bool b = ang.valid() &&
                   ang.Set<ue_wrap::FVector>(L"NewAngVel", ue_wrap::FVector{fwd.X * kFlipSpin, fwd.Y * kFlipSpin, fwd.Z * kFlipSpin}) &&
                   ang.Set<bool>(L"bAddToCurrent", true) && ue_wrap::Call(comp, ang);
    return a || b;
}

bool ApplyHostRun(N::Session&, uint8_t slot, const N::PropActRequestPayload& req, void* prop) {
    const K::HostRunScope running;
    const uint8_t op = static_cast<uint8_t>(req.verb[0]);
    void* const body = RU::BodyOf(slot);
    bool ok = false;
    switch (op) {
    case kOpFlip: ok = Flip(prop, body); break;
    case kOpPumpkin:
        // Its own take, as that player's: the Halloween master counts it and the pumpkin ends (its destroy crosses).
        ok = ue_wrap::prop_use::CallActionOptionIndex(prop, body, nullptr, {}, kActTake, nullptr);
        break;
    case kOpSlice: CC::CallParamlessNamed(prop, L"slice"); ok = true; break;   // its pieces host-born, its end the host's destroy
    case kOpSafe:
        // Unlocked and opened once: the loot is the host's births.
        K::SetBool(prop, L"locked", false);
        CC::CallParamlessNamed(prop, L"opened");
        CC::CallParamlessNamed(prop, L"updLock");
        ok = true;
        break;
    default: break;
    }
    UE_LOGI("prop_act_touch: HOST slot %u's %s of eid %u ran (ok=%d)", static_cast<unsigned>(slot), op < kOpEnd ? kOpName[op] : "?",
            EidOf(prop), ok ? 1 : 0);
    return ok;
}

void OnDisconnect() { g_passSaid.clear(); }

// ---- the registry's entry ----

const PF::WatchDef kWatches[] = {
    {kRowSpatula, kTagBase + 0, &PreSpatula, "spatula flip", kDead},
    {kRowPumpkin, kTagBase + 2, &PrePumpkin, "spooky pumpkin take", kDead},
    {kRowSliceFood, kTagBase + 3, &PreSlice, "food slice", kDead},
    {kRowSliceSteak, kTagBase + 4, &PreSlice, "raw steak slice", kDead},
    {kRowSliceCarrot, kTagBase + 5, &PreSlice, "carrot slice", kDead},
    {kRowSliceFish, kTagBase + 6, &PreSlice, "fish slice", kDead},
    {kRowSliceCheese, kTagBase + 7, &PreSlice, "cheese slice", kDead},
    {kRowSlicePotato, kTagBase + 8, &PreSlice, "potato slice", kDead},
    {kRowSlicePotatoH, kTagBase + 9, &PreSlice, "potato slice", kDead},
    {kRowSliceGib, kTagBase + 10, &PreSlice, "blood gib slice", kDead},
    {kRowSafeOpened, kTagBase + 11, &PreSafe, "safe opening", kDead, &PostSafe},
    {kRowJarWater, kTagBase + 12, &PreHostOnly, "dirty jar wash", kGateDead},
    {kRowJarWaterOrigin, kTagBase + 20, &PreHostOnly, "dirty jar wash (its origin in water)", kGateDead},
    {kRowSoftTick, kTagBase + 13, &PreHostOnly, "soft physgun tick", kGateDead},
    {kRowSoftCharge, kTagBase + 14, &PreHostOnly, "soft physgun charge", kGateDead},
    {kRowIgpMicrowave, kTagBase + 15, &PreHostOnly, "IGP blast", kGateDead},
    {kRowGravgunCharge, kTagBase + 16, &PreHostOnly, "gravity gun charge", kGateDead},
    {kRowBoarTick, kTagBase + 17, &PreHostOnly, "gray boar drive", kGateDead},
    {kRowBoarTouch, kTagBase + 18, &PreHostOnly, "gray boar punch", kGateDead},
    {kRowPopcorn, kTagBase + 19, &PreHostOnly, "popcorn pops", kGateDead},
    {kRowFuseGrenade, kTagBase + 20, &PreFuse, "grenade fuse", kFuseDead},
    {kRowFuseGrenadeA, kTagBase + 21, &PreFuse, "grenade_a fuse", kFuseDead},
    {kRowFuseLemonade, kTagBase + 22, &PreFuse, "lemonade fuse", kFuseDead},
    {kRowFusePipe, kTagBase + 23, &PreFusePipe, "pipe bomb fuse", kFuseDead},
};

const PF::Family kFamily = {
    .id = static_cast<uint8_t>(N::PropActFamily::Touch),
    .name = "touch",
    .target = EL::ElementType::Prop,
    .apply = PF::Apply::HostRun,
    .watches = kWatches,
    .watchCount = sizeof(kWatches) / sizeof(kWatches[0]),
    .judge = &Judge,
    .onDisconnect = &OnDisconnect,
    .budget = {4.0f, 2.0f},
    .applyHostRun = &ApplyHostRun,
    .reachUU = 400.0f,   // a held tool's or a knife's press lands at the use trace's length past a prop's bounds
    .onReply = &K::OnReply,
};
const PF::Registrar kRegister(kFamily);

// The safe's lock and code, state only (no verb names it: the safe's opening is Touch's), as the wasp nest's and the
// dodecahedron's are.
const PF::Family kSafeFamily = {
    .id = static_cast<uint8_t>(N::PropActFamily::SafeLock),
    .name = "safe lock",
    .target = EL::ElementType::Prop,
    .apply = PF::Apply::None,
    .stateKind = 15,
    .stateClasses = kSafeClasses,
    .read = &ReadSafe,
    .write = &WriteSafe,
    .valid = &ValidSafe,
};
const PF::Registrar kRegisterSafe(kSafeFamily);

}  // namespace
}  // namespace coop::prop_act_touch

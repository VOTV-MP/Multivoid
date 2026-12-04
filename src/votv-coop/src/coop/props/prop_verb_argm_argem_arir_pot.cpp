// coop/props/prop_verb_argm_argem_arir_pot.cpp -- the prop verb lane's argm, radiant argem, unwise arir and fillable pot.
//
// 0.9.0n prop_argm_C: any use (actionOptionIndex) sets its saved `taken`. prop_radArgem_C: a shrimp's hit eats it (raises
// `i`, ten eat sounds, a pulse of light `s`, an achievement at 69). prop_unwiseArir_C: a shrimp's hit eats it (`i` up, a
// `shrimp_e` born, and by `i`'s odds a slap: `i` to none, sound `s`, a punch of the main player within 2 m); a varg's hit
// ends the game. prop_emptyFillablePot_C (and its two smaller kinds, which add no script of theirs): a dirt clump's touch
// fills `dirtlevel` (at 5 it turns to `replacepotwith`), and its break drops its clumps.
//
// An argm's use is a client's ask; the host sets `taken`, which is named. The argem's, the arir's and the pot's hits and
// touches are the host's, whose copy alone sees them: a client refuses them, the births, the destroys and the swap cross
// on the prop lanes, and the core's sweep names the host's `i`, its counts and `dirtlevel` to every client. The arir's
// feeds and slaps are counted here on the host (its `i` falls back to none on a slap); a client's copy plays its eat, and
// on a slap its sound and a punch of its own player when within 2 m, as the host's copy punches the host's. A joiner's
// snapshot takes the counts without playing them. A varg's hit still ends the host's game, and with it the session.

#include "prop_verb_internal.h"  // co-located private header

#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <cmath>
#include <cstdint>
#include <iterator>
#include <unordered_map>

namespace coop::prop_verb_sync::internal {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowArgmUse, "prop_verb_sync", L"prop_argm_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowRadHit, "prop_verb_sync", L"prop_radArgem_C",
           L"BndEvt__StaticMesh_K2Node_ComponentBoundEvent_0_ComponentHitSignature__DelegateSignature", Declared);
UE_FACT_FN(kRowUnwiseHit, "prop_verb_sync", L"prop_unwiseArir_C",
           L"BndEvt__StaticMesh_K2Node_ComponentBoundEvent_0_ComponentHitSignature__DelegateSignature", Declared);
UE_FACT_FN(kRowPotDirt, "prop_verb_sync", L"prop_emptyFillablePot_C",
           L"BndEvt__prop_emptyFillablePot_dirtCollide_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowPotBroken, "prop_verb_sync", L"prop_emptyFillablePot_C", L"broken", Declared);
UE_FACT_FN(kRowPotFire, "prop_verb_sync", L"prop_emptyFillablePot_C", L"broken_fire", Declared);
constexpr int kTagArgmUse = 0x50565318, kTagRadHit = 0x50565319, kTagUnwiseHit = 0x5056531A, kTagPotDirt = 0x5056531B,
              kTagPotBroken = 0x5056531C, kTagPotFire = 0x5056531D;

constexpr const wchar_t* kArgm = L"prop_argm_C";
constexpr const wchar_t* kRad = L"prop_radArgem_C";
constexpr const wchar_t* kUnwise = L"prop_unwiseArir_C";
constexpr const wchar_t* kPot = L"prop_emptyFillablePot_C";  // and its two smaller kinds, which add no script of theirs
constexpr const wchar_t* kClasses[] = {kArgm, kRad, kUnwise, kPot, nullptr};
constexpr uint8_t kKindArgm = 17, kKindRad = 18, kKindUnwise = 19, kKindPot = 20;
constexpr int32_t kRadShown = 1 << 30;  // a hidden argem's reveal, in the radiant argem's value
constexpr uint8_t kOpArgm = 18;
constexpr uint8_t kPotFull = 5;     // the dirt level at which a pot turns into its full kind
constexpr float kSlapCm = 200.f;    // an unwise arir's slap reaches a body this near
constexpr float kReachCm = 400.f;

std::unordered_map<uint32_t, uint8_t> g_shots;   // HOST: an unwise arir's feeds; CLIENT: as last shown
std::unordered_map<uint32_t, int32_t> g_slaps;   // HOST: an unwise arir's slaps; CLIENT: as last shown
int32_t g_unwiseBefore = 0;                      // HOST: an unwise arir's `i` before the hit it is running
bool g_installed = false;
bool g_settled = false;

// CLIENT: an unwise arir's slap of this player, as the host's copy punches the host's: its own body within 2 m.
void SlapMe(void* o) {
    void* const me = coop::players::Registry::Get().Local();
    void* const s = Comp(o, L"s");
    ue_wrap::FVector from{}, to{};
    if (!me || !s || !E::TryGetActorLocation(me, to)) return;
    if (!E::TryGetComponentLocation(s, from)) return;
    const float dx = to.X - from.X, dy = to.Y - from.Y, dz = to.Z - from.Z;
    const float len = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (len <= 0.f || len >= kSlapCm) return;
    const ue_wrap::FVector push{dx / len * 500.f, dy / len * 500.f, dz / len * 500.f};
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(me), L"punch"));
    if (!f.valid()) return;
    f.Set<ue_wrap::FVector>(L"fullBody", push);
    f.Set<ue_wrap::FVector>(L"boneImp", push);
    f.Set<R::FName>(L"bn1", ue_wrap::fname_utils::StringToFName(L"chest"));
    ue_wrap::Call(me, f);
}

// ---- the family's table entries ----

uint8_t KindOf(void* prop) {
    // The argem and the arir first: a class beneath the argm that is one of them is theirs.
    return IsKind(prop, kRad) ? kKindRad : IsKind(prop, kUnwise) ? kKindUnwise : IsKind(prop, kPot) ? kKindPot
           : IsKind(prop, kArgm) ? kKindArgm : 0;
}
bool OwnsKind(uint8_t kind) { return kind >= kKindArgm && kind <= kKindPot; }

bool Read(void* prop, N::PropVerbStatePayload& p) {
    switch (KindOf(prop)) {
    case kKindArgm:
        p.flags = GetBool(prop, L"taken") ? 1 : 0;
        p.value = 0;
        return true;
    case kKindRad: {
        const int32_t* const i = IntAt(prop, L"i");
        // A hidden argem (prop_radArgem_3_C) shows once a hit reveals it (`b`, its `set`): bit 30 of the value, and the
        // top bit of the flags so the reveal is a change.
        const bool revealed = GetBool(prop, L"b");
        p.value = (i ? *i : 0) | (revealed ? kRadShown : 0);
        p.flags = static_cast<uint8_t>(((i ? *i : 0) & 0x7F) | (revealed ? 0x80 : 0));
        return true;
    }
    case kKindUnwise: {
        // Its feeds (a count kept here, its `i` falling back to none on a slap), then its slaps and its `i` packed.
        const uint32_t eid = EidOf(prop);
        const auto it = g_shots.find(eid);
        p.flags = it == g_shots.end() ? 0 : it->second;
        const auto sl = g_slaps.find(eid);
        const int32_t* const i = IntAt(prop, L"i");
        p.value = ((sl == g_slaps.end() ? 0 : sl->second) << 16) | ((i ? *i : 0) & 0xFFFF);
        return true;
    }
    case kKindPot: {
        const uint8_t* const d = ByteAt(prop, L"dirtlevel");
        p.flags = d ? *d : 0;
        p.value = 0;
        return true;
    }
    default:
        return false;
    }
}

void Write(void* prop, const N::PropVerbStatePayload& p, bool join) {
    if (p.kind == kKindArgm) {
        if (bool* const b = BoolAt(prop, L"taken")) *b = (p.flags & 1) != 0;
    } else if (p.kind == kKindRad) {
        // A hidden argem the host's hit revealed shows here by its own `set`.
        if (p.value & kRadShown)
            if (bool* const shown = BoolAt(prop, L"b"); shown && !*shown) {
                *shown = true;
                Run0(prop, L"set");
            }
        const int32_t count = p.value & ~kRadShown;
        // The host's feed: its count, a pulse of its light and its eat (once, where the host's plays ten).
        int32_t* const i = IntAt(prop, L"i");
        if (!i || count <= *i) {
            if (i) *i = count;
            return;
        }
        *i = count;
        if (join) return;
        if (void* const a = Comp(prop, L"a")) Run0(a, L"PlayFromStart");
        PlayAt(prop, L"eat");
    } else if (p.kind == kKindUnwise) {
        // The host's feeds and slaps: its eat, its slap's sound and this player's punch when near.
        const auto it = g_shots.find(p.eid);
        const bool fed = !join && (it == g_shots.end() ? p.flags != 0 : it->second != p.flags);
        const auto sl = g_slaps.find(p.eid);
        const int32_t slaps = p.value >> 16;
        const bool slapped = !join && (sl == g_slaps.end() ? slaps != 0 : sl->second != slaps);
        g_shots[p.eid] = p.flags;
        g_slaps[p.eid] = slaps;
        if (int32_t* const i = IntAt(prop, L"i")) *i = p.value & 0xFFFF;
        if (fed) PlayAt(prop, L"eat");
        if (slapped) {
            Sound(prop, L"s", true);
            SlapMe(prop);
        }
    } else if (p.kind == kKindPot) {
        uint8_t* const d = ByteAt(prop, L"dirtlevel");
        if (!d || *d == p.flags) return;
        *d = p.flags;
        Run0(prop, L"updateDirt");
    }
}

// An argm's one flag; an argem's count, its low byte its flags; an arir's feeds and its slaps and `i` packed; a pot's
// dirt level up to its turn.
bool Valid(const N::PropVerbStatePayload& p) {
    if (p.granted != 0) return false;
    switch (p.kind) {
    case kKindArgm:   return p.flags <= 1 && p.value == 0;
    case kKindRad:
        return p.value >= 0 && p.flags == static_cast<uint8_t>((p.value & 0x7F) | ((p.value & kRadShown) ? 0x80 : 0));
    case kKindUnwise: return p.value >= 0;
    case kKindPot:    return p.flags <= kPotFull && p.value == 0;
    default:          return false;
    }
}

bool OwnsVerb(uint8_t op) { return op == kOpArgm; }
float ReachOf(uint8_t) { return kReachCm; }

// HOST: an argm's take, its sender in reach of it. It takes no argument.
bool Judge(N::Session& s, uint8_t slot, void* prop, const N::PropVerbAskPayload& p) {
    const uint32_t eid = EidOf(prop);
    if (p.op != kOpArgm || p.arg[0] || p.arg[1] || p.arg[2] || !IsKind(prop, kArgm)) {
        Refuse(s, slot, eid, Why::BadOp, prop);
        return true;
    }
    if (GetBool(prop, L"taken")) {
        Refuse(s, slot, eid, Why::NotNow, prop);
        return true;
    }
    if (bool* const b = BoolAt(prop, L"taken")) *b = true;
    ++CountsRef().ran;
    UE_LOGI("prop_verb: HOST slot %u's take of argm eid %u ran", static_cast<unsigned>(slot), eid);
    Changed(prop);
    return true;
}

// ---- the watches ----

// prop_argm_C: any use sets its saved `taken`. CLIENT: an ask the host sets.
sg::Verdict OnArgmPre(const sg::Call& c) {
    if (!Live() || !IsKind(c.object, kArgm) || GetBool(c.object, L"taken")) return sg::Verdict::Run;
    return AskOrRun(c.object, kOpArgm) ? sg::Verdict::Cancel : sg::Verdict::Run;
}

// The argem's hit and the pot's dirt touch and breaks. CLIENT: each is the host's, whose copy alone sees the hit or the
// touch; the births, the destroys and the swap cross on the prop lanes.
sg::Verdict OnRefusePre(const sg::Call&) {
    if (!Live()) return sg::Verdict::Run;
    ++CountsRef().refusedHere;
    return sg::Verdict::Cancel;
}

// The arir's hit. HOST: its `i` noted before the hit runs; CLIENT: refused, as the argem's.
sg::Verdict OnUnwiseHitPre(const sg::Call& c) {
    if (IsHost() && IsKind(c.object, kUnwise)) {
        const int32_t* const i = IntAt(c.object, L"i");
        g_unwiseBefore = i ? *i : 0;
        return sg::Verdict::Run;
    }
    return OnRefusePre(c);
}
// HOST: the hit's eat and slap, as `i` moved: up one an eat, back to none an eat and a slap.
void OnUnwiseHitPost(const sg::Call& c) {
    if (!IsHost() || !IsKind(c.object, kUnwise)) return;
    const int32_t* const i = IntAt(c.object, L"i");
    const int32_t now = i ? *i : 0;
    const uint32_t eid = EidOf(c.object);
    if (!eid || now == g_unwiseBefore) return;
    ++g_shots[eid];
    if (now == 0) ++g_slaps[eid];
}

const Watch kWatches[] = {
    {&kRowArgmUse, kTagArgmUse, &OnArgmPre, nullptr},
    {&kRowRadHit, kTagRadHit, &OnRefusePre, nullptr},
    {&kRowUnwiseHit, kTagUnwiseHit, &OnUnwiseHitPre, &OnUnwiseHitPost},
    {&kRowPotDirt, kTagPotDirt, &OnRefusePre, nullptr},
    {&kRowPotBroken, kTagPotBroken, &OnRefusePre, nullptr},
    {&kRowPotFire, kTagPotFire, &OnRefusePre, nullptr},
};
constexpr const wchar_t* kName = L"the argm, the radiant argem, the unwise arir and the fillable pot";

void Install() {
    if (g_installed) return;
    g_installed = true;
    InstallWatches(kWatches, std::size(kWatches), kName);
}

bool Settle() {
    if (!g_settled) g_settled = SettleWatches(kWatches, std::size(kWatches), kName);
    return g_settled;
}

void Reset() {
    g_shots.clear();
    g_slaps.clear();
    g_unwiseBefore = 0;
}

}  // namespace

const Family kArgmArgemArirPot{.name = kName,
                               .classes = kClasses,
                               .kindOf = &KindOf,
                               .ownsKind = &OwnsKind,
                               .read = &Read,
                               .write = &Write,
                               .valid = &Valid,
                               .swept = true,
                               .flagsOnly = true,
                               .judge = &Judge,
                               .ownsVerb = &OwnsVerb,
                               .reachOf = &ReachOf,
                               .install = &Install,
                               .settle = &Settle,
                               .reset = &Reset};

}  // namespace coop::prop_verb_sync::internal

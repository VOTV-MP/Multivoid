// coop/props/prop_verb_knife_altars.cpp -- the prop verb lane's ritual knife, rune altar and furfur altar.
//
// 0.9.0n prop_ritualKnife_C: its stab out (montageEvent `stabout`) bloodies it (`bloody`, upd's material); its stab in
// checks the `altar_C` beside its player (`check`: four runes of their kinds there mint a lambert). prop_furfurPAltar_C:
// its two slots take their pieces as they touch them aligned (`has_1`, `has_2`, the piece attached), and its tick, both
// in, upright and a burning blood gib in `sphere`, wakes it (`activated`, its light, a sound, a furfur plush).
//
// A client's knife blood is told to the host, which bloodies its copy, and `bloody` is named, every client's copy
// bloodied too; its gib crosses on the prop lanes and its hurt is its user's. A rune altar's check (the level's altar_C,
// of no family) is the host's: a client's is refused and asked with no prop, and the host runs the check of its own altar
// nearest that player's body (within 30 m), so only the host's runes count and its lambert crosses on the prop lanes. A
// furfur altar's slots and waking are the host's: a client refuses its slots' touches and its tick, and the host's
// `has_1`, `has_2` and `activated` are named, every client shutting each slot to its piece (the pieces' places cross as
// props) and, as it wakes, flashing its light and playing its sound; its furfur plush crosses on the prop lanes.

#include "prop_verb_internal.h"  // co-located private header

#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <cstddef>
#include <cstdint>
#include <iterator>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace coop::prop_verb_sync::internal {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowKnifeUpd, "prop_verb_sync", L"prop_ritualKnife_C", L"upd", Declared);
UE_FACT_FN(kRowAltarCheck, "prop_verb_sync", L"altar_C", L"check", Declared);
UE_FACT_FN(kRowFurSlot1, "prop_verb_sync", L"prop_furfurPAltar_C",
           L"BndEvt__prop_furfurPaltar_1_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowFurSlot2, "prop_verb_sync", L"prop_furfurPAltar_C",
           L"BndEvt__prop_furfurPaltar_2_K2Node_ComponentBoundEvent_1_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowFurTick, "prop_verb_sync", L"prop_furfurPAltar_C", L"ReceiveTick", Declared);
constexpr int kTagKnifeUpd = 0x5056531E, kTagAltarCheck = 0x5056531F, kTagFurSlot1 = 0x50565320, kTagFurSlot2 = 0x50565321,
              kTagFurTick = 0x50565322;

constexpr const wchar_t* kKnife = L"prop_ritualKnife_C";
constexpr const wchar_t* kFur = L"prop_furfurPAltar_C";
constexpr const wchar_t* kAltar = L"altar_C";
constexpr const wchar_t* kClasses[] = {kKnife, kFur, nullptr};
constexpr uint8_t kKindKnife = 21, kKindFur = 22;
constexpr uint8_t kOpBloody = 19, kOpAltar = 20;
constexpr uint8_t kFurHas1 = 1, kFurHas2 = 2, kFurActive = 4;
constexpr float kReachCm = 400.f;
constexpr float kKnifeReachCm = 1000.f;   // a held knife's copy lags its holder
constexpr float kAltarReachCm = 3000.f;   // a rune altar a client's knife checks lies this near its player
constexpr uint64_t kFlashMs = 2000;       // a woken furfur altar's light shows this long

struct Flash {
    void* altar;
    uint64_t until;
};
std::vector<Flash> g_flashes;                 // CLIENT: a woken furfur altar's light, while it shows
std::unordered_set<uint32_t> g_bloodAsked;    // CLIENT: knives whose blood it told the host
bool g_installed = false;
bool g_settled = false;

// A sound asset by name (a cue, else a wave), found once and kept.
void* SoundAsset(const wchar_t* name) {
    static std::unordered_map<std::wstring, void*> cache;
    const auto it = cache.find(name);
    if (it != cache.end() && it->second && R::IsLive(it->second)) return it->second;
    void* found = nullptr;
    for (const wchar_t* cls : {L"SoundCue", L"SoundWave"}) {
        for (void* o : R::FindObjectsByClass(cls))
            if (o && R::IsLive(o) && R::NameEquals(R::NameOf(o), name)) {
                found = o;
                break;
            }
        if (found) break;
    }
    cache[name] = found;
    return found;
}

// HOST: the rune altar nearest the asking player's body, within reach.
void* AltarNear(void* body) {
    ue_wrap::FVector by{};
    if (!body || !E::TryGetActorLocation(body, by)) return nullptr;
    static std::vector<void*> found;
    void* best = nullptr;
    float bestD = kAltarReachCm * kAltarReachCm;
    for (void* a : InstancesOf(kAltar, false, found)) {
        ue_wrap::FVector at{};
        if (!a || !R::IsLive(a) || !E::TryGetActorLocation(a, at)) continue;
        const float d = (at.X - by.X) * (at.X - by.X) + (at.Y - by.Y) * (at.Y - by.Y) + (at.Z - by.Z) * (at.Z - by.Z);
        if (d < bestD) {
            bestD = d;
            best = a;
        }
    }
    return best;
}

// ---- the family's table entries ----

uint8_t KindOf(void* prop) { return IsKind(prop, kKnife) ? kKindKnife : IsKind(prop, kFur) ? kKindFur : 0; }
bool OwnsKind(uint8_t kind) { return kind == kKindKnife || kind == kKindFur; }

bool Read(void* prop, N::PropVerbStatePayload& p) {
    if (IsKind(prop, kKnife)) {
        p.flags = GetBool(prop, L"bloody") ? 1 : 0;
        p.value = 0;
        return true;
    }
    if (IsKind(prop, kFur)) {
        p.flags = static_cast<uint8_t>((GetBool(prop, L"has_1") ? kFurHas1 : 0) | (GetBool(prop, L"has_2") ? kFurHas2 : 0) |
                                       (GetBool(prop, L"activated") ? kFurActive : 0));
        p.value = 0;
        return true;
    }
    return false;
}

void Write(void* prop, const N::PropVerbStatePayload& p, bool join) {
    if (p.kind == kKindKnife) {
        const bool bloody = (p.flags & 1) != 0;
        bool* const b = BoolAt(prop, L"bloody");
        if (!b || *b == bloody) return;
        *b = bloody;
        g_bloodAsked.insert(p.eid);  // the host's word: its upd here asks nothing back
        Run0(prop, L"upd");
        return;
    }
    // The host's slots (each shut to its piece once taken) and its waking: a flash of its light and its sound.
    const bool was = GetBool(prop, L"activated");
    for (int k = 0; k < 2; ++k) {
        const bool on = (p.flags & (1 << k)) != 0;
        bool* const has = BoolAt(prop, k ? L"has_2" : L"has_1");
        if (!has || *has == on) continue;
        *has = on;
        if (void* const slot = Comp(prop, k ? L"2" : L"1")) {
            ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(slot), L"SetCollisionEnabled"));
            if (f.valid() && f.Set<uint8_t>(L"NewType", 1)) ue_wrap::Call(slot, f);
        }
    }
    if (bool* const a = BoolAt(prop, L"activated")) *a = (p.flags & kFurActive) != 0;
    if ((p.flags & kFurActive) && !was && !join) {
        SetVisible(prop, L"pointlight", true);
        g_flashes.push_back({prop, N::NowMs() + kFlashMs});
        if (void* const snd = SoundAsset(L"halloweenAmb_8")) E::PlaySound2D(prop, snd, 2.f, 0.9f, 0.f, false);
    }
}

// A knife's one flag; a furfur altar's two slots and its waking. Neither has a value.
bool Valid(const N::PropVerbStatePayload& p) {
    if (p.granted != 0 || p.value != 0) return false;
    return p.kind == kKindKnife ? p.flags <= 1 : p.flags <= (kFurHas1 | kFurHas2 | kFurActive);
}

bool OwnsVerb(uint8_t op) { return op == kOpBloody || op == kOpAltar; }
bool Targetless(uint8_t op) { return op == kOpAltar; }
float ReachOf(uint8_t op) { return op == kOpBloody ? kKnifeReachCm : kReachCm; }

// HOST: a knife's blood (its sender in reach of the knife), or a rune altar's check (of no prop: the altar nearest the
// sender's body). Neither takes an argument.
bool Judge(N::Session& s, uint8_t slot, void* prop, const N::PropVerbAskPayload& p) {
    const uint32_t eid = prop ? EidOf(prop) : 0u;
    if (p.arg[0] || p.arg[1] || p.arg[2]) {
        Refuse(s, slot, eid, Why::BadOp, prop);
        return true;
    }
    if (p.op == kOpAltar) {
        void* const altar = AltarNear(BodyOf(slot));
        if (!altar) {
            Refuse(s, slot, 0, Why::NotNow, nullptr);  // no rune altar near
            return true;
        }
        Run0(altar, L"check");
        ++CountsRef().ran;
        UE_LOGI("prop_verb: HOST ran slot %u's rune altar check", static_cast<unsigned>(slot));
        return true;
    }
    if (!IsKind(prop, kKnife)) {
        Refuse(s, slot, eid, Why::BadOp, prop);
        return true;
    }
    if (bool* const b = BoolAt(prop, L"bloody")) *b = true;
    Run0(prop, L"upd");
    ++CountsRef().ran;
    UE_LOGI("prop_verb: HOST slot %u's blood of ritual knife eid %u ran", static_cast<unsigned>(slot), eid);
    Changed(prop);
    return true;
}

// CLIENT: a woken furfur altar's light put out once its flash has shown.
void Tick(uint64_t nowMs) {
    if (!IsClient()) return;
    for (size_t i = 0; i < g_flashes.size();) {
        if (nowMs < g_flashes[i].until) {
            ++i;
            continue;
        }
        if (R::IsLive(g_flashes[i].altar)) SetVisible(g_flashes[i].altar, L"pointlight", false);
        g_flashes.erase(g_flashes.begin() + static_cast<std::ptrdiff_t>(i));
    }
}

void Reset() {
    g_flashes.clear();
    g_bloodAsked.clear();
}

// ---- the watches ----

// CLIENT: a knife's blood is told to the host, once a knife, after its own upd bloodied this copy.
void OnKnifeUpdPost(const sg::Call& c) {
    if (!Live() || !IsKind(c.object, kKnife) || !GetBool(c.object, L"bloody")) return;
    if (const uint32_t eid = EidOf(c.object); eid && g_bloodAsked.insert(eid).second) Ask(c.object, kOpBloody);
}
// CLIENT: a rune altar's check is the host's, of its own altar.
sg::Verdict OnAltarCheckPre(const sg::Call&) {
    if (!Live()) return sg::Verdict::Run;
    Ask(nullptr, kOpAltar);
    return sg::Verdict::Cancel;
}
// CLIENT: a furfur altar's slots and waking are the host's (its pieces' places and its plush cross on the prop lanes).
sg::Verdict OnFurPre(const sg::Call&) {
    if (!Live()) return sg::Verdict::Run;
    ++CountsRef().refusedHere;
    return sg::Verdict::Cancel;
}

const Watch kWatches[] = {
    {&kRowKnifeUpd, kTagKnifeUpd, nullptr, &OnKnifeUpdPost},
    {&kRowAltarCheck, kTagAltarCheck, &OnAltarCheckPre, nullptr},
    {&kRowFurSlot1, kTagFurSlot1, &OnFurPre, nullptr},
    {&kRowFurSlot2, kTagFurSlot2, &OnFurPre, nullptr},
    {&kRowFurTick, kTagFurTick, &OnFurPre, nullptr},
};
constexpr const wchar_t* kName = L"the ritual knife, the rune altar and the furfur altar";

void Install() {
    if (g_installed) return;
    g_installed = true;
    InstallWatches(kWatches, std::size(kWatches), kName);
}

bool Settle() {
    if (!g_settled) g_settled = SettleWatches(kWatches, std::size(kWatches), kName);
    return g_settled;
}

}  // namespace

const Family kKnifeAltars{.name = kName,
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
                          .targetless = &Targetless,
                          .reachOf = &ReachOf,
                          .install = &Install,
                          .settle = &Settle,
                          .tick = &Tick,
                          .reset = &Reset};

}  // namespace coop::prop_verb_sync::internal

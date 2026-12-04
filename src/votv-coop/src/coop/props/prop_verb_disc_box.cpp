// coop/props/prop_verb_disc_box.cpp -- the prop verb lane's disc box (prop_discBox_C, and its subclasses).
//
// 0.9.0n prop_discBox_C: a box of USB sticks, its `discs` a list of their kinds (at most 20), drawn by its own `gen`.
// Action 7 takes the last into the hand (the stick crosses as the player's birth); a held stick used on it goes in. A
// client's take and put run on its copy and the list's change is asked of the host after; the sweep names the whole list
// (kind 39), its kinds part of what changes.

#include "prop_verb_internal.h"  // co-located private header

#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <cstdint>
#include <iterator>

namespace coop::prop_verb_sync::internal {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowDiscTake, "prop_verb_sync", L"prop_discBox_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowDiscPut, "prop_verb_sync", L"prop_discBox_C", L"playerUsedOn", Declared);
constexpr int kTagDiscTake = 0x5056534C, kTagDiscPut = 0x5056534D;  // 'PVS'

constexpr const wchar_t* kBox = L"prop_discBox_C";
constexpr const wchar_t* kClasses[] = {kBox, nullptr};
constexpr uint8_t kKindDiscs = 39;
constexpr uint8_t kOpDiscTake = 40, kOpDiscPut = 41;
constexpr int32_t kMaxDiscs = 20;
constexpr int32_t kMaxDiscKind = 2;  // each stick's kind is 0..2
constexpr float kReachCm = 400.f;

bool g_installed = false;
bool g_settled = false;
int32_t g_discsBefore = -1;  // CLIENT: the list's count before its own take or put

// A disc box's `discs` (a TArray of int32 kinds).
struct IntArr {
    int32_t* data;
    int32_t num;
    int32_t max;
};
IntArr* Discs(void* o) {
    const int32_t off = o && R::IsLive(o) ? R::FindPropertyOffset(R::ClassOf(o), L"discs") : -1;
    return off >= 0 ? reinterpret_cast<IntArr*>(static_cast<char*>(o) + off) : nullptr;
}
// Its list as `n` kinds; a list that outgrows its buffer takes a new one of 20 (the old is left, as a rewrite of a save
// record leaves its buffers).
bool SetDiscs(void* o, const int32_t* kinds, int32_t n) {
    IntArr* const a = Discs(o);
    if (!a || n < 0 || n > kMaxDiscs) return false;
    if (n > a->max || !a->data) {
        auto* const buf = static_cast<int32_t*>(R::EngineAlloc(sizeof(int32_t) * kMaxDiscs, alignof(int32_t)));
        if (!buf) return false;
        for (int32_t i = 0; i < a->num && i < kMaxDiscs; ++i) buf[i] = a->data[i];
        a->data = buf;
        a->max = kMaxDiscs;
    }
    for (int32_t i = 0; i < n; ++i) a->data[i] = kinds[i];
    a->num = n;
    return true;
}
// The list in base 3 (each kind 0..2; 3^20 fits 32 bits), its count apart.
uint32_t PackDiscs(const IntArr* a) {
    uint32_t v = 0;
    for (int32_t i = (a ? a->num : 0) - 1; i >= 0; --i) {
        const int32_t k = a->data[i] < 0 ? 0 : a->data[i] > kMaxDiscKind ? kMaxDiscKind : a->data[i];
        v = v * 3u + static_cast<uint32_t>(k);
    }
    return v;
}

// ---- the family's table entries ----

uint8_t KindOf(void* prop) { return IsKind(prop, kBox) ? kKindDiscs : 0; }
bool OwnsKind(uint8_t kind) { return kind == kKindDiscs; }

bool Read(void* prop, N::PropVerbStatePayload& p) {
    const IntArr* const a = Discs(prop);
    if (!a) return false;
    p.flags = static_cast<uint8_t>(a->num > kMaxDiscs ? kMaxDiscs : a->num < 0 ? 0 : a->num);
    p.value = static_cast<int32_t>(a->num <= kMaxDiscs ? PackDiscs(a) : 0u);
    return true;
}

void Write(void* prop, const N::PropVerbStatePayload& p, bool /*join: the list is its look either way*/) {
    const IntArr* const a = Discs(prop);
    const int32_t n = p.flags;
    int32_t kinds[kMaxDiscs] = {};
    uint32_t v = static_cast<uint32_t>(p.value);
    for (int32_t i = 0; i < n; ++i, v /= 3u) kinds[i] = static_cast<int32_t>(v % 3u);
    bool same = a && a->num == n;
    for (int32_t i = 0; same && i < n; ++i) same = a->data[i] == kinds[i];
    if (!same && SetDiscs(prop, kinds, n)) Run0(prop, L"gen");
}

// Its count (0..20) in the flags, and its kinds in base 3 below 3^count.
bool Valid(const N::PropVerbStatePayload& p) {
    if (p.granted != 0 || p.flags > kMaxDiscs) return false;
    uint64_t limit = 1;
    for (int i = 0; i < p.flags; ++i) limit *= 3u;
    return static_cast<uint64_t>(static_cast<uint32_t>(p.value)) < limit;
}

bool OwnsVerb(uint8_t op) { return op == kOpDiscTake || op == kOpDiscPut; }
float ReachOf(uint8_t op) { return OwnsVerb(op) ? kReachCm : 0.f; }

// HOST: the asker's stick left the box (no argument) or went in (its kind in arg[0]): the host's list follows, redrawn by
// its own gen.
bool Judge(N::Session& s, uint8_t slot, void* prop, const N::PropVerbAskPayload& p) {
    const uint32_t eid = EidOf(prop);
    const bool put = p.op == kOpDiscPut;
    const bool argsOk = put ? p.arg[0] <= kMaxDiscKind && !p.arg[1] && !p.arg[2] : !p.arg[0] && !p.arg[1] && !p.arg[2];
    const IntArr* const a = Discs(prop);
    if (!argsOk || !a) { Refuse(s, slot, eid, Why::BadOp, prop); return true; }
    if (put ? a->num >= kMaxDiscs : a->num <= 0) { Refuse(s, slot, eid, Why::NotNow, prop); return true; }  // full, or empty
    int32_t kinds[kMaxDiscs] = {};
    int32_t n = a->num > kMaxDiscs ? kMaxDiscs : a->num;
    for (int32_t i = 0; i < n; ++i) kinds[i] = a->data[i];
    if (put) kinds[n++] = p.arg[0];
    else --n;
    if (SetDiscs(prop, kinds, n)) Run0(prop, L"gen");
    ++CountsRef().ran;
    UE_LOGI("prop_verb: HOST slot %u's disc box %hs at eid %u ran (%d sticks)", static_cast<unsigned>(slot),
            put ? "put" : "take", eid, n);
    Changed(prop);
    return true;
}

// ---- the watches ----

// CLIENT: a disc box's take or put runs on its copy; the list's change is asked of the host after.
sg::Verdict OnDiscPre(const sg::Call& c) {
    g_discsBefore = -1;
    if (!Live() || c.object == Applying() || !IsKind(c.object, kBox)) return sg::Verdict::Run;
    if (const IntArr* const a = Discs(c.object)) g_discsBefore = a->num;
    return sg::Verdict::Run;
}
void OnDiscPost(const sg::Call& c) {
    if (g_discsBefore < 0 || !Live() || !IsKind(c.object, kBox)) return;
    const IntArr* const a = Discs(c.object);
    const int32_t before = g_discsBefore;
    g_discsBefore = -1;
    if (!a || a->num == before) return;
    if (a->num < before) Ask(c.object, kOpDiscTake);
    else Ask(c.object, kOpDiscPut, a->num > 0 ? static_cast<uint8_t>(a->data[a->num - 1] & 0xFF) : 0);
}

const Watch kWatches[] = {
    {&kRowDiscTake, kTagDiscTake, &OnDiscPre, &OnDiscPost},
    {&kRowDiscPut, kTagDiscPut, &OnDiscPre, &OnDiscPost},
};
constexpr const wchar_t* kName = L"the disc box";

void Install() {
    if (g_installed) return;
    g_installed = true;
    InstallWatches(kWatches, std::size(kWatches), kName);
}

bool Settle() {
    if (!g_settled) g_settled = SettleWatches(kWatches, std::size(kWatches), kName);
    return g_settled;
}

void Reset() { g_discsBefore = -1; }

}  // namespace

const Family kDiscBox{.name = kName,
                      .classes = kClasses,
                      .kindOf = &KindOf,
                      .ownsKind = &OwnsKind,
                      .read = &Read,
                      .write = &Write,
                      .valid = &Valid,
                      .swept = true,
                      .flagsOnly = false,
                      .judge = &Judge,
                      .ownsVerb = &OwnsVerb,
                      .reachOf = &ReachOf,
                      .install = &Install,
                      .settle = &Settle,
                      .reset = &Reset};

}  // namespace coop::prop_verb_sync::internal

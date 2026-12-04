// coop/props/prop_verb_balloon_goose.cpp -- the prop verb lane's tied balloons (prop_balloon_C, prop_balloon_b_C,
// prop_balloon_h_C) and goose plush (prop_goose_C).
//
// 0.9.0n prop_balloonPack_C: its left use on a nail spawns a balloon tied to it (`setNail`, which writes `nailKey`). A
// client's tied balloon goes to the host as a torn sheet does (coop/props/prop_drop_intent), its record carrying the key;
// on every peer a balloon with a key and no nail is tied to the nail of that key by its own `setNail`, as the game's
// restore (processKeys) does on load: a client's copy of the host's nail is not in its gamemode's key map, where the
// game's own processKeys looks.
// prop_goose_C: broken, it mints 100 Rufus (rufus_C, AI characters) in a ring 150 m out, which run in, each setting the
// game's event while it lives; it was minted on the machine that broke the goose. A client's break is asked of the host,
// whose copy runs its own `broken`; the host's Rufus are NPC mirrors on every peer (coop/creatures/npc_world_enum's source
// row). A goose breaks however it was struck (a throw, a blast): its break is asked from wherever the asker stands, once.
// No state of the lane's: neither class has a kind.

#include "prop_verb_internal.h"  // co-located private header

#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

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
namespace sg = ue_wrap::script_gate;
namespace EL = coop::element;

UE_FACT_FN(kRowGooseBroken, "prop_verb_sync", L"prop_goose_C", L"broken", Declared);
constexpr int kTagGooseBroken = 0x50565335;  // 'PVS'

constexpr const wchar_t* kGoose = L"prop_goose_C";
constexpr const wchar_t* kBalloons[] = {L"prop_balloon_C", L"prop_balloon_b_C", L"prop_balloon_h_C"};
constexpr const wchar_t* kNail = L"nail_C";
constexpr uint8_t kOpGooseBreak = 28;
constexpr uint64_t kTiePollMs = 1000;
constexpr int kTieTries = 10;

bool g_installed = false;
bool g_settled = false;
// HOST: the geese whose break a client asked, so a second ask mints no second hundred.
std::unordered_set<uint32_t> g_broken;
// EVERY PEER: the next tie poll, and each untied balloon's tries.
uint64_t g_tieAt = 0;
std::unordered_map<void*, int> g_tries;

// An FName property of `o` as a string; false when the class has none.
bool NameField(void* o, const wchar_t* field, std::wstring& out) {
    const int32_t off = o && R::IsLive(o) ? R::FindPropertyOffset(R::ClassOf(o), field) : -1;
    if (off < 0) return false;
    out = R::ToString(*reinterpret_cast<const R::FName*>(static_cast<const char*>(o) + off));
    return true;
}

// The balloon's `nail` property, or null when its class has none.
void* const* NailOf(void* b) {
    const int32_t off = R::FindPropertyOffset(R::ClassOf(b), L"nail");
    return off >= 0 ? reinterpret_cast<void* const*>(static_cast<const char*>(b) + off) : nullptr;
}

// The nail by its key among this world's nails, or null.
void* NailByKey(const std::wstring& key) {
    static std::vector<void*> nails;
    void* found = nullptr;
    for (void* n : InstancesOf(kNail, false, nails)) {
        std::wstring k;
        if (n && R::IsLive(n) && NameField(n, L"Key", k) && k == key) found = n;
    }
    return found;
}

// EVERY PEER: a balloon with a nail's key and no nail is tied to the nail of that key by its own setNail: the host's copy
// of a client's tied balloon, and every client's copy of a host's. A nail not here yet is tried again, up to ten times a
// balloon.
void TieBalloons() {
    static std::vector<void*> found;
    for (const wchar_t* cls : kBalloons)
        for (void* b : InstancesOf(cls, false, found)) {
            if (!b || !R::IsLive(b) || R::NameStartsWith(R::NameOf(b), L"Default__")) continue;
            void* const* const nail = NailOf(b);
            std::wstring key;
            if (!nail || *nail || !NameField(b, L"nailKey", key) || key == L"None") continue;
            int& tries = g_tries[b];
            if (tries >= kTieTries) continue;
            ++tries;
            void* const at = NailByKey(key);
            ue_wrap::ParamFrame f(at ? R::FindDispatchFunctionCached(R::ClassOf(b), L"setNail") : nullptr);
            const bool ran = f.valid() && f.Set<void*>(L"nail", at) && ue_wrap::Call(b, f);
            if (*nail) UE_LOGI("prop_verb: a balloon tied to its nail here (try %d)", tries);
            else if (!ran || tries == kTieTries)
                UE_LOGW("prop_verb: a balloon's nail is not here (try %d, ran=%d)", tries, ran ? 1 : 0);
        }
}

bool OwnsVerb(uint8_t op) { return op == kOpGooseBreak; }
bool Targetless(uint8_t op) { return op == kOpGooseBreak; }

// HOST: a client's goose break, from wherever it stands: the goose by its element id, broken here once. It takes no
// argument.
bool Judge(N::Session& s, uint8_t slot, void* /*prop: none, the op is targetless*/, const N::PropVerbAskPayload& p) {
    void* const goose = EL::LiveActorOfType(static_cast<EL::ElementId>(p.eid), EL::ElementType::Prop);
    if (p.op != kOpGooseBreak || p.arg[0] || p.arg[1] || p.arg[2]) {
        Refuse(s, slot, p.eid, Why::BadOp, nullptr);
        return true;
    }
    if (!IsKind(goose, kGoose)) {
        Refuse(s, slot, p.eid, Why::NoProp, nullptr);
        return true;
    }
    if (!g_broken.insert(p.eid).second) {
        Refuse(s, slot, p.eid, Why::NotNow, nullptr);
        return true;
    }
    // Its own break: the 100 Rufus are host births, mirrored on every peer. The goose's end is the asker's destroy.
    Run0(goose, L"broken");
    ++CountsRef().ran;
    UE_LOGI("prop_verb: HOST slot %u's break of goose eid %u ran", static_cast<unsigned>(slot), p.eid);
    return true;
}

// CLIENT: a goose's break is the host's: its copy runs `broken`, and the Rufus it mints reach every player.
sg::Verdict OnGooseBrokenPre(const sg::Call& c) {
    if (!Live() || !IsKind(c.object, kGoose)) return sg::Verdict::Run;
    return AskOrRun(c.object, kOpGooseBreak) ? sg::Verdict::Cancel : sg::Verdict::Run;
}

const Watch kWatches[] = {{&kRowGooseBroken, kTagGooseBroken, &OnGooseBrokenPre, nullptr}};

void Install() {
    if (g_installed) return;
    g_installed = true;
    InstallWatches(kWatches, std::size(kWatches), L"the goose plush");
}

bool Settle() {
    if (!g_settled) g_settled = SettleWatches(kWatches, std::size(kWatches), L"the goose plush");
    return g_settled;
}

void Tick(uint64_t nowMs) {
    if (nowMs < g_tieAt) return;
    g_tieAt = nowMs + kTiePollMs;
    TieBalloons();
}

void Reset() {
    g_broken.clear();
    g_tries.clear();
    g_tieAt = 0;
}

}  // namespace

const Family kBalloonGoose{.name = L"the tied balloons and the goose plush",
                           .judge = &Judge,
                           .ownsVerb = &OwnsVerb,
                           .targetless = &Targetless,
                           .install = &Install,
                           .settle = &Settle,
                           .tick = &Tick,
                           .reset = &Reset};

}  // namespace coop::prop_verb_sync::internal

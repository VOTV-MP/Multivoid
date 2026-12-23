// coop/props/prop_act_tape.cpp -- see coop/props/prop_act_tape.h.

#include "coop/props/prop_act_tape.h"

#include "prop_act_kit.h"  // co-located private header: the families' ask, a component, a field by name

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/element.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/notice/hint_feed.h"
#include "coop/player/hand_item.h"
#include "coop/player/hand_spend.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_act_families.h"
#include "coop/props/prop_act_health.h"
#include "coop/props/prop_act_host.h"
#include "coop/props/prop_act_judge.h"
#include "coop/props/prop_act_request.h"

#include "ue_wrap/actors/prop_fire.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/facts/function_row.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <optional>

namespace coop::prop_act_tape {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace K  = coop::prop_act_kit;
namespace sg = ue_wrap::script_gate;
namespace PF = coop::prop_act_families;
namespace RQ = coop::prop_act_request;
using coop::prop_act_host::Tally;

UE_FACT_FN(kRowTape, "prop_act_tape", L"prop_officetape_C", L"playerHandUse_LMB", Declared);
constexpr int kTagTape = 0x50545031;   // "PTP1"
constexpr const char* kDead = "a client's office tape repairs a prop's health on its copy alone, and the host's prop stays damaged";
constexpr const wchar_t* kTapeClass = L"prop_officetape_C";
constexpr uint8_t kOpRepair = 1;
constexpr uint32_t kUsesMax = 255;   // the answer's count is a byte

Counts g_counts;
uint32_t g_totalOverride = 0;        // the drill's seed (dev::SetUsesTotal); 0 is the class's own
uint32_t g_classUses = 0;            // the class's default `uses`, read once from its default object
ue_wrap::CachedObjRef g_tape;        // CLIENT: the tape whose left click was asked last: the answer writes its `uses`
bool g_notInHandSaid = false;

struct Outcome {
    uint8_t detail = 0, count = 0;
};
Outcome g_outcome[N::kMaxPeers];   // HOST: the answer's two bytes, set by the apply and taken by replyBytes

bool InRoster(uint8_t slot) { return slot >= 1 && slot < N::kMaxPeers; }

// The drill's red (tape_verb_off): a client's left click is not asked, and the game's body runs on its copy alone.
bool VerbOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::tape_verb_off);
    return s;
}

// The uses a hold is seeded with: the drill's seed, else the tape class's own `uses` (32), read off its default object once. Zero when
// the class does not read: the host refuses the ask then.
uint32_t Total() {
    if (g_totalOverride) return std::min(g_totalOverride, kUsesMax);
    if (!g_classUses) {
        void* const cdo = R::FindClassDefaultObject(kTapeClass);
        const int32_t* const u = cdo ? K::IntAt(cdo, L"uses") : nullptr;
        if (u && *u > 0) g_classUses = static_cast<uint32_t>(*u);
    }
    return std::min(g_classUses, kUsesMax);
}

// The prop the tape looks at: its own `prop`, which its ReceiveTick keeps as the hit prop. Null when it names none.
void* TargetOf(void* tape) {
    static R::InstanceOffset s_prop(L"prop");
    const int32_t off = tape ? s_prop.Of(tape) : -1;
    void* target = nullptr;
    if (off >= 0) std::memcpy(&target, static_cast<const uint8_t*>(tape) + off, sizeof(target));
    return target && R::IsLive(target) ? target : nullptr;
}

// ---- the client's half ----

sg::Verdict PreTape(const sg::Call& c) {
    // The host's own tape runs the game's body on its own tape (its uses, its hint, its sound); the health aspect's watch on the
    // same function marks the prop it wrote.
    if (!K::IsClient()) return sg::Verdict::Run;
    if (RQ::internal::ReplayInProgress()) return sg::Verdict::Cancel;
    if (VerbOff()) {
        ++g_counts.ranAlone;
        return sg::Verdict::Run;
    }
    if (c.object != coop::hand_item::LocalHandActor()) return sg::Verdict::Run;
    // No prop looked at: the game's own body shows "No prop". A prop the host does not own is the game's own, on this copy.
    void* const target = TargetOf(c.object);
    EL::ElementId eid = EL::kInvalidId;
    if (!target || !PF::SharedTarget(target, EL::ElementType::Prop, eid)) return sg::Verdict::Run;
    void* const local = coop::players::Registry::Get().Local();
    if (!local) return sg::Verdict::Run;
    coop::hand_item::AnnounceHeldNow(*K::Linked(), local, c.object);   // the hold goes ahead of the ask on the one ordered lane
    g_tape.Set(c.object);
    const bool ok = K::Ask(target, EL::ElementType::Prop, N::PropActFamily::PropTape, kOpRepair);
    if (ok) ++g_counts.asked;
    UE_LOGI("prop_act_tape: CLIENT a tape's repair of eid %u asked of the host (ok=%d)", static_cast<unsigned>(eid), ok ? 1 : 0);
    return sg::Verdict::Cancel;
}

void Hint(const char* text) {
    if (coop::hint_feed::Say(text, coop::hint_feed::Kind::Refusal)) ++g_counts.hintsTold;
}

// CLIENT: the host's answer. The tape's `uses` takes the host's count, a repair plays the tape's own Audio and the game's own "Uses
// left" message (the body that would have done it was cancelled), a tape at none is destroyed as the game destroys it, and the
// outcomes 1 and 2 show the game's own hint.
void OnReplyBytes(uint32_t eid, const PF::Verb&, bool granted, uint8_t detail, uint8_t count) {
    ++g_counts.replies;
    g_counts.lastEid = eid;
    g_counts.lastDetail = granted ? detail : 0;
    g_counts.lastCount = granted ? count : 0;
    if (!granted) return;
    void* const tape = g_tape.Get();
    switch (detail) {
    case kRepaired:
    case kOutOfUses:
        if (tape) {
            if (int32_t* const uses = K::IntAt(tape, L"uses")) {
                *uses = count;
                ++g_counts.usesWritten;
            }
            if (detail == kRepaired && E::PlayAudioComponent(K::Comp(tape, L"Audio"))) ++g_counts.sounds;
            if (count == 0) {
                // Its own item only: a tape the player dropped, stowed or swapped since the ask is a prop the host holds an element
                // of (or an item of the hand lane's), and destroying it here would leave a copy on the other peers.
                if (tape != coop::hand_item::LocalHandActor()) {
                    ++g_counts.destroySkipped;
                    if (!g_notInHandSaid) {
                        g_notInHandSaid = true;
                        UE_LOGW("prop_act_tape: CLIENT the host's answer says the tape has no uses left, but it is no longer the hand item "
                                "-- it is left alone (said once)");
                    }
                } else if (E::DestroyActor(tape)) {
                    ++g_counts.destroyed;
                }
            } else if (detail == kRepaired) {
                ue_wrap::component_calls::CallParamlessNamed(tape, L"usesMessage");
            }
        }
        break;
    case kFine: Hint("The object is fine"); break;
    case kNoProp: Hint("No prop"); break;
    default:
        UE_LOGW("prop_act_tape: CLIENT the host's answer for eid %u carries outcome %u, which this build does not know", eid,
                static_cast<unsigned>(detail));
        break;
    }
    UE_LOGI("prop_act_tape: CLIENT the host's answer for eid %u: outcome %u, %u uses left (tape %s)", eid, static_cast<unsigned>(detail),
            static_cast<unsigned>(count), tape ? "alive" : "gone");
}

// ---- the host's half ----

std::optional<Tally> Judge(N::Session& session, uint8_t slot, const N::PropActRequestPayload& req, void*) {
    if (!InRoster(slot) || req.verb[0] != static_cast<char>(kOpRepair) || !K::ZeroFrom(req.verb, 1)) return Tally::FitFamilyArg;
    coop::hand_item::ApplyOwedNow(session, slot);
    if (!coop::hand_item::HeldClassIs(slot, kTapeClass)) return Tally::FitFamilyHand;
    if (!coop::prop_act_judge::TakeBudget(static_cast<uint8_t>(N::PropActFamily::PropTape), slot)) return Tally::FitFamilyBudget;
    return std::nullopt;
}

// The outcome in the game's own order: a prop whose health is its damageData figure is fine (the game compares with `!=`, so a prop
// above it is repaired down to it), then no uses left, else the repair. The prop's health is the component's own field; the aspect
// carries the figure to every peer from the mark. The use is charged after the write landed, and given back with the figure when the
// hold's record refuses it.
bool ApplyHostRun(N::Session&, uint8_t slot, const N::PropActRequestPayload&, void* target) {
    if (!InRoster(slot)) return false;
    const uint32_t total = Total();
    if (!total) return false;
    Outcome& out = g_outcome[slot];
    float health = 0.f, full = 0.f;
    if (!ue_wrap::prop::ReadImpactHealth(target, health) || !ue_wrap::prop::ReadImpactMaxHealth(target, full) || !std::isfinite(health) ||
        !std::isfinite(full)) {
        out.detail = kNoProp;
        ++g_counts.hostNoProp;
    } else if (health == full) {
        out.detail = kFine;
        ++g_counts.hostFine;
    } else if (coop::hand_spend::Left(slot, total) == 0) {
        out.detail = kOutOfUses;
        ++g_counts.hostOutOfUses;
    } else if (!ue_wrap::prop::WriteImpactHealth(target, full)) {
        return false;
    } else if (!coop::hand_spend::Spend(slot, kTapeClass, total)) {
        ue_wrap::prop::WriteImpactHealth(target, health);
        out.detail = kOutOfUses;
        ++g_counts.hostOutOfUses;
    } else {
        out.detail = kRepaired;
        coop::prop_act_health::MarkProp(target);
        ++g_counts.hostRepaired;
    }
    out.count = static_cast<uint8_t>(coop::hand_spend::Left(slot, total));
    UE_LOGI("prop_act_tape: HOST slot %u's tape: outcome %u (health %.1f of %.1f), %u of %u uses left", static_cast<unsigned>(slot),
            static_cast<unsigned>(out.detail), health, full, static_cast<unsigned>(out.count), static_cast<unsigned>(total));
    return true;
}

void ReplyBytes(uint8_t slot, uint8_t& detail, uint8_t& count) {
    if (!InRoster(slot)) return;
    detail = g_outcome[slot].detail;
    count = g_outcome[slot].count;
    g_outcome[slot] = Outcome{};
}

void OnPeerGone(uint8_t slot) {
    if (InRoster(slot)) g_outcome[slot] = Outcome{};
}

void OnDisconnect() {
    if (g_counts.asked || g_counts.hostRepaired || g_counts.hostFine || g_counts.hostNoProp || g_counts.hostOutOfUses)
        UE_LOGI("prop_act_tape: session end -- asked %u, answers %u (hints told %u, sounds %u, uses written %u, destroyed %u); host: repaired %u, "
                "fine %u, no prop %u, out of uses %u", g_counts.asked, g_counts.replies, g_counts.hintsTold, g_counts.sounds,
                g_counts.usesWritten, g_counts.destroyed, g_counts.hostRepaired, g_counts.hostFine, g_counts.hostNoProp,
                g_counts.hostOutOfUses);
    g_counts = Counts{};
    for (Outcome& o : g_outcome) o = Outcome{};
    g_tape.Set(nullptr);
    g_notInHandSaid = false;
}

// ---- the registry's entry ----

const PF::WatchDef kWatches[] = {{kRowTape, kTagTape, &PreTape, "an office tape's repair", kDead}};
const PF::Family kFamily = {
    .id = static_cast<uint8_t>(N::PropActFamily::PropTape),
    .name = "office tape",
    .target = EL::ElementType::Prop,
    .apply = PF::Apply::HostRun,
    .watches = kWatches,
    .watchCount = sizeof(kWatches) / sizeof(kWatches[0]),
    .judge = &Judge,
    .onPeerGone = &OnPeerGone,
    .onDisconnect = &OnDisconnect,
    .budget = {4.0f, 2.0f},
    .serveBudget = {4.0f, 2.0f},   // the judge's own pace: a faster press waits in the queue and is not refused
    .applyHostRun = &ApplyHostRun,
    .reachUU = 400.0f,   // a press at the use trace's length past the prop's bounds
    .ignoresReservation = true,   // a repair writes the health only: it moves nothing a reservation holds
    .ignoresHold = true,          // a prop in a hand, on a hook or driven is repaired as one on the floor
    .replyBytes = &ReplyBytes,
    .onReplyBytes = &OnReplyBytes,
};
const PF::Registrar kRegister(kFamily);

}  // namespace

Counts Read() { return g_counts; }

namespace dev {
void SetUsesTotal(uint32_t total) { g_totalOverride = total; }
}  // namespace dev

}  // namespace coop::prop_act_tape

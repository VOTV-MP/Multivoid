// coop/props/prop_act_wheel.cpp -- a loose ATV wheel's dirt, on the prop-verb lane (family 61, HostRun).
//
// 0.9.0n. prop_atvWheel_C::cleanSponge (a sponge's stroke, a pressure washer's drop) lowers the wheel's own `dirt` and shows it by
// updDirt; it ran on the washing player's copy alone. A client's body still runs at once, and what it took off is asked of the host,
// summed to a step and one ask at a time: the host judges the tool in the sender's hand and its reach, lowers its own wheel, and the
// dirt is the prop's state, told to every client, a joiner included. A refused asker is told the host's. The dirt of a wheel on an ATV
// is the ATV's (atv_condition_sync, atv_part_intent). Game thread.

#include "prop_act_kit.h"  // co-located private header

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/element.h"
#include "coop/element/intent_authority.h"
#include "coop/element/registry.h"
#include "coop/interactables/washer_reach.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/props/prop_act_families.h"
#include "coop/props/prop_act_host.h"
#include "coop/props/prop_act_judge.h"
#include "coop/props/prop_act_request.h"
#include "coop/props/prop_act_state.h"

#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <optional>
#include <unordered_map>

namespace coop::prop_act_wheel {
namespace {

namespace N  = coop::net;
namespace EL = coop::element;
namespace sg = ue_wrap::script_gate;
namespace PF = coop::prop_act_families;
namespace K  = coop::prop_act_kit;
namespace HI = coop::hand_item;
using coop::prop_act_host::Tally;

UE_FACT_FN(kRowWash, "prop_act_wheel", L"prop_atvWheel_C", L"cleanSponge", Declared);
constexpr int kTag = 0x57484C01;   // 'WHL'
constexpr uint8_t kOpWash = 1;
constexpr uint8_t kFamilyId = static_cast<uint8_t>(N::PropActFamily::Wheel);
constexpr float kSendStep = 0.01f;          // a smaller fall does not show
constexpr float kSpongeReachUU = 400.0f;    // as the ATV's own wash (coop/interactables/atv_wash)
constexpr const wchar_t* kSpongeCls = L"prop_sponge_C";
constexpr const wchar_t* kSprayCls = L"prop_waterShooter_C";
constexpr const wchar_t* kClasses[] = {L"prop_atvWheel_C", nullptr};

void* g_washing = nullptr;   // the wheel whose cleanSponge runs, and its dirt before it
float g_before = 0.f;
std::unordered_map<uint32_t, float> g_owed;   // CLIENT, by eid: what its strokes took off and the host was not asked yet

// The wash drill's red arms.
enum class Red : uint8_t { Off, Send, Judge, Host };
Red RedArm() {
    static const Red red = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::wheel_wash_red);
        return v == "send" ? Red::Send : v == "judge" ? Red::Judge : v == "host" ? Red::Host : Red::Off;
    }();
    return red;
}

float* DirtOf(void* wheel) { return K::FloatAt(wheel, L"dirt"); }

void WriteDirt(void* wheel, float& dirt, float to) {
    dirt = to;
    ue_wrap::component_calls::CallParamlessNamed(wheel, L"updDirt");
}

// CLIENT: what is owed of this wheel, once it passes the step or the wheel is clean here; one ask in flight for all wheels, the
// rest at its answer.
void AskOwed(void* wheel, uint32_t eid) {
    const auto it = g_owed.find(eid);
    const float* const dirt = DirtOf(wheel);
    if (it == g_owed.end() || !dirt || it->second <= 0.f || (it->second < kSendStep && *dirt > 0.f)) return;
    if (coop::prop_act_request::InFlight(kFamilyId)) return;
    const float fall = (std::min)(it->second, 1.f);
    if (K::Ask(wheel, EL::ElementType::Prop, N::PropActFamily::Wheel, kOpWash, &fall, sizeof(fall))) g_owed.erase(it);
}

sg::Verdict PreWash(const sg::Call& c) {
    g_washing = nullptr;
    if (K::IsClient() && coop::washer_reach::IsHostsDrop(c)) return sg::Verdict::Cancel;
    const float* const dirt = K::Linked() && c.object ? DirtOf(c.object) : nullptr;
    if (dirt) {
        g_before = *dirt;
        g_washing = c.object;
    }
    return sg::Verdict::Run;
}

void PostWash(const sg::Call& c) {
    if (!g_washing || c.object != g_washing) return;
    g_washing = nullptr;
    const float* const dirt = DirtOf(c.object);
    if (!dirt || *dirt >= g_before || RedArm() == (K::IsHost() ? Red::Host : Red::Send)) return;
    if (K::IsHost()) {
        coop::prop_act_state::Changed(c.object);
        return;
    }
    EL::ElementId eid = EL::kInvalidId;
    if (!K::IsClient() || !PF::SharedTarget(c.object, EL::ElementType::Prop, eid)) return;
    g_owed[static_cast<uint32_t>(eid)] += g_before - *dirt;
    AskOwed(c.object, static_cast<uint32_t>(eid));
}

// The one ask is free again: an owed wheel takes it, whichever wheel the reply was about.
void AskAnyOwed() {
    for (auto it = g_owed.begin(); it != g_owed.end() && !coop::prop_act_request::InFlight(kFamilyId);) {
        const uint32_t eid = (it++)->first;   // AskOwed erases only the entry it sends
        EL::Element* const e = EL::Registry::Get().Get(static_cast<EL::ElementId>(eid));
        if (e && e->GetActor()) AskOwed(e->GetActor(), eid);
    }
}

void OnReply(uint32_t eid, const PF::Verb& verb, bool granted) {
    K::OnReply(eid, verb, granted);
    if (!granted) g_owed.erase(eid);   // its copy takes the host's dirt back
    AskAnyOwed();
}

bool FallOf(const N::PropActRequestPayload& req, float& fall) {
    std::memcpy(&fall, req.verb + 1, sizeof(fall));
    return req.verb[0] == kOpWash && K::ZeroFrom(req.verb, 1 + sizeof(fall)) && std::isfinite(fall) && fall > 0.f && fall <= 1.f;
}

std::optional<Tally> Judge(N::Session& session, uint8_t slot, const N::PropActRequestPayload& req, void* wheel) {
    float fall = 0.f;
    if (!FallOf(req, fall)) return Tally::FitFamilyArg;
    if (!DirtOf(wheel)) return Tally::FitFamilyRule;
    const std::wstring& hand = coop::prop_act_host::HandAtArrival().cls;   // the hand the wash was made with
    if (HI::ClassNameIsA(hand, kSpongeCls)) {
        if (!EL::IntentTarget::ForClientIntent(session, slot, kSpongeReachUU).Authorize(wheel)) return Tally::FitFamilyRule;
    } else if (!HI::ClassNameIsA(hand, kSprayCls) && RedArm() != Red::Judge) {
        return Tally::FitFamilyHand;
    }
    return coop::prop_act_judge::TakeBudget(kFamilyId, slot) ? std::nullopt : std::optional<Tally>(Tally::FitFamilyBudget);
}

bool ApplyHostRun(N::Session&, uint8_t slot, const N::PropActRequestPayload& req, void* wheel) {
    float fall = 0.f;
    float* const dirt = DirtOf(wheel);
    if (!dirt || !FallOf(req, fall)) return false;
    const float left = *dirt - fall;
    WriteDirt(wheel, *dirt, left > 0.0005f ? left : 0.f);
    static uint32_t s_ran = 0;
    if (++s_ran == 1 || *dirt <= 0.f)
        UE_LOGI("prop_act_wheel: HOST slot %u's wash of wheel eid %u applied, dirt now %.3f", static_cast<unsigned>(slot),
                static_cast<unsigned>(EL::Registry::Get().EidForActor(wheel)), *dirt);
    coop::prop_act_state::Changed(wheel);
    return true;
}

// ---- the state: the dirt, told in steps ----

bool Read(void* wheel, uint8_t* buf, uint8_t& len) {
    const float* const dirt = DirtOf(wheel);
    if (!dirt || !std::isfinite(*dirt)) return false;
    const float v = std::clamp(*dirt, 0.f, 1.f);
    std::memcpy(buf, &v, sizeof(v));
    len = sizeof(v);
    return true;
}

bool Valid(const uint8_t* buf, uint8_t len) {
    float v = -1.f;
    if (len != sizeof(v)) return false;
    std::memcpy(&v, buf, sizeof(v));
    return std::isfinite(v) && v >= 0.f && v <= 1.f;
}

bool Write(void* wheel, const uint8_t* buf, uint8_t, bool) {
    float* const dirt = DirtOf(wheel);
    if (!dirt) return false;
    float v = 0.f;
    std::memcpy(&v, buf, sizeof(v));
    if (*dirt != v) WriteDirt(wheel, *dirt, v);
    return true;
}

// A hundredth at a time, and the last of it.
uint64_t Signature(const uint8_t* buf, uint8_t) {
    float v = 0.f;
    std::memcpy(&v, buf, sizeof(v));
    return static_cast<uint64_t>(std::ceil(v / kSendStep));
}

void OnDisconnect() {
    g_washing = nullptr;
    g_owed.clear();
}

const PF::WatchDef kWatches[] = {{kRowWash, kTag, &PreWash, "a wash of a loose ATV wheel",
                                  "a player's wash of a loose wheel stays on its own copy", &PostWash}};

const PF::Family kFamily = {
    .id = kFamilyId,
    .name = "wheel",
    .target = EL::ElementType::Prop,
    .apply = PF::Apply::HostRun,
    .watches = kWatches,
    .watchCount = 1,
    .judge = &Judge,
    .onDisconnect = &OnDisconnect,
    .budget = {30.0f, 30.0f},
    .applyHostRun = &ApplyHostRun,
    .reachUU = coop::washer_reach::kDropReachCm,
    .ignoresReservation = true,
    .ignoresHold = true,
    .onReply = &OnReply,
    .notesHand = true,
    .stateKind = kFamilyId,
    .stateClasses = kClasses,
    .read = &Read,
    .write = &Write,
    .valid = &Valid,
    .signature = &Signature,
    .onWorldReady = &OnDisconnect,
};
const PF::Registrar kRegister(kFamily);

}  // namespace
}  // namespace coop::prop_act_wheel

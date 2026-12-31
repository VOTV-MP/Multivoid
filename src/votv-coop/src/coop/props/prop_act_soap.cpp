// coop/props/prop_act_soap.cpp -- the Soap family (family 62 of prop_act's registry): a soap bar's uses are the host's.
//
// 0.9.0n, prop_food_soap_C::playerUsedOn: a bar used on a held dry sponge takes one of its `soapAmount` (int32), soaks the sponge
// and, at none left, destroys the bar. A client's use of a shared bar is cancelled and asked (op 1): the host reserves the bar, the
// asker's copy replays the game's own use under prop_act's latch, so the sponge in ITS hand gets the soap, the bubbles and the
// sound play, and commits whether the count moved. At the commit the host takes one from its own bar; at none the bar is destroyed,
// which travels as any host destroy; otherwise the count, the family's state, goes to every player, a joiner included. A refusal
// or an abort sends the asker the host's count, which puts the copy back. The host's own use runs the game's body and the count is
// told after it. A bar that is not shared, and a hand that holds no dry sponge, run as the game has them. Game thread.

#include "prop_act_kit.h"  // co-located private header

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_act_families.h"
#include "coop/props/prop_act_judge.h"
#include "coop/props/prop_act_lines.h"
#include "coop/props/prop_act_request.h"
#include "coop/props/prop_act_state.h"

#include "ue_wrap/actors/prop_use.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/facts/function_row.h"

#include <cstdint>
#include <cstring>
#include <optional>
#include <string>

namespace coop::prop_act_soap {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace PU = ue_wrap::prop_use;
namespace sg = ue_wrap::script_gate;
namespace RQ = coop::prop_act_request;
namespace PF = coop::prop_act_families;
namespace K  = coop::prop_act_kit;
using coop::prop_act_host::Tally;

UE_FACT_FN(kRowUsedOn, "prop_act_soap", L"prop_food_soap_C", L"playerUsedOn", Declared);
constexpr int kTag = 0x534F5001;   // 'SOP'
constexpr uint8_t kOpUse = 1;
constexpr uint8_t kFamilyId = static_cast<uint8_t>(N::PropActFamily::Soap);
constexpr const wchar_t* kSponge = L"prop_sponge_C";
constexpr const wchar_t* kClasses[] = {L"prop_food_soap_C", nullptr};
constexpr int32_t kMaxUses = 0xFFFF;   // a state past it is no soap bar's

int32_t g_before = 0;   // CLIENT: the copy's amount before the replay

// The soap drill's red arm (soap_red=ask): a client's use runs on its copy alone, unasked.
bool AskOff() {
    static const bool off = coop::config::ResolveEnum(::coop::config_registry::rows::soap_red) == "ask";
    return off;
}

sg::Verdict PreUse(const sg::Call& c) {
    N::Session* const s = K::Linked();
    if (!s || !c.object) return sg::Verdict::Run;
    // The host's own use of a bar a client has reserved is cancelled; a ported family's run for a client is let through.
    if (s->role() == N::Role::Host) return K::InHostRun() ? sg::Verdict::Run : RQ::internal::HostPre(c.object);
    if (RQ::internal::ReplayingTarget(c.object)) return sg::Verdict::Run;   // the granted use, replayed
    // The body's own refusals: no sponge in the hand, a sponge that already has soap, an empty bar.
    void* const held = K::ObjectParam(c, L"holdObject");
    if (!held || !K::IsKind(held, kSponge)) return sg::Verdict::Run;
    float soaped = 0.0f;
    if (PU::ReadSpongeSoap(held, soaped) && soaped > 0.0f) return sg::Verdict::Run;
    int32_t left = 0;
    if (!PU::ReadSoapAmount(c.object, left) || left <= 0) return sg::Verdict::Run;
    EL::ElementId eid = EL::kInvalidId;
    if (!PF::SharedTarget(c.object, EL::ElementType::Prop, eid)) {
        if (!PF::NotBoundYet(c.object, c.object)) return sg::Verdict::Run;   // a bar of this player's own
        coop::prop_act_lines::ShowNotReady();
        return sg::Verdict::Cancel;
    }
    void* const local = coop::players::Registry::Get().Local();
    if (!local || AskOff()) return sg::Verdict::Run;
    coop::hand_item::AnnounceHeldNow(*s, local, held);   // the hold goes ahead of the ask
    const bool ok = K::Ask(c.object, EL::ElementType::Prop, N::PropActFamily::Soap, kOpUse);
    UE_LOGI("prop_act_soap: CLIENT a use of the soap bar eid %u asked of the host (ok=%d)", static_cast<unsigned>(eid), ok ? 1 : 0);
    return sg::Verdict::Cancel;
}

// CLIENT: the granted use on this copy, as the player's own press ran it, on the sponge the player holds now.
bool RunVerb(void* bar, void* local, const PF::Verb&) {
    E::MainPlayerGrabState g{};
    static R::InstanceOffset s_holdName(L"holding_name");
    const int32_t off = s_holdName.Of(local);
    if (!E::ReadMainPlayerGrabState(local, g) || !g.holdingActor || off < 0) return false;
    R::FName holdName;
    std::memcpy(&holdName, static_cast<const char*>(local) + off, sizeof(holdName));
    ue_wrap::FVector at{};
    E::TryGetActorLocation(bar, at);
    g_before = 0;
    PU::ReadSoapAmount(bar, g_before);
    return PU::CallPlayerUsedOn(bar, local, nullptr, at, nullptr, g.holdingActor, holdName);
}

// 1 when the replay took one; a replay that destroyed the copy commits 1 without this.
uint8_t CommitWord(void* bar, const PF::Verb&) {
    int32_t left = 0;
    return PU::ReadSoapAmount(bar, left) && left < g_before ? 1 : 0;
}

// ---- the host's half ----

std::optional<Tally> Judge(N::Session& session, uint8_t slot, const N::PropActRequestPayload& req, void* bar) {
    if (static_cast<uint8_t>(req.verb[0]) != kOpUse || !K::ZeroFrom(req.verb, 1) || !K::IsKind(bar, kClasses[0]))
        return Tally::FitFamilyArg;
    int32_t left = 0;
    if (!PU::ReadSoapAmount(bar, left) || left < 1) return Tally::FitFamilyRule;
    coop::hand_item::ApplyOwedNow(session, slot);
    if (!coop::hand_item::HeldClassIsA(slot, kSponge)) return Tally::FitFamilyHand;
    return coop::prop_act_judge::TakeBudget(kFamilyId, slot) ? std::nullopt : std::optional<Tally>(Tally::FitFamilyBudget);
}

// A commit of 1: the asker's copy took one; the host takes one from its bar, which ends at none as the game's use ends it.
std::optional<Tally> Apply(uint8_t slot, void* bar) {
    int32_t* const left = K::IntAt(bar, L"soapAmount");
    if (!left || *left < 1) return Tally::FitFamilyRule;
    --*left;
    UE_LOGI("prop_act_soap: slot %u's use taken from the host's eid %u, %d left", static_cast<unsigned>(slot),
            static_cast<unsigned>(EL::Registry::Get().EidForActor(bar)), *left);
    if (*left <= 0) E::DestroyActor(bar);
    if (R::IsLive(bar)) coop::prop_act_state::Changed(bar);
    return std::nullopt;
}

// An abort: the asker's copy is put back to the host's amount.
void Aborted(uint8_t slot, void* bar) {
    if (bar) coop::prop_act_state::SendStateTo(slot, bar);
}

void OnDisconnect() { g_before = 0; }

// HOST: its own player's use ran the game's body: the count is told after it.
void PostUse(const sg::Call& c) {
    if (K::IsHost() && c.object && R::IsLive(c.object)) coop::prop_act_state::Changed(c.object);
}

// ---- the state: the amount left ----

bool Read(void* bar, uint8_t* buf, uint8_t& len) {
    int32_t left = 0;
    if (!PU::ReadSoapAmount(bar, left)) return false;
    K::Pack(K::Kv{0, 0, left}, buf, len);
    return true;
}

bool Valid(const uint8_t* buf, uint8_t len) {
    K::Kv kv;
    return K::Unpack(buf, len, kv) && kv.kind == 0 && kv.flags == 0 && kv.value >= 0 && kv.value <= kMaxUses;
}

bool Write(void* bar, const uint8_t* buf, uint8_t len, bool /*join: the count alone either way*/) {
    K::Kv kv;
    int32_t* const left = K::IntAt(bar, L"soapAmount");
    if (!left || !K::Unpack(buf, len, kv)) return false;
    *left = kv.value;
    return true;
}

uint64_t Signature(const uint8_t* buf, uint8_t len) { return K::Signature(buf, len, false); }

// ---- the registry's entry ----

const PF::WatchDef kWatches[] = {{kRowUsedOn, kTag, &PreUse, "a use of a soap bar",
                                  "a player's use of a soap bar spends it on their copy alone", &PostUse}};

const PF::Family kFamily = {
    .id = kFamilyId,
    .name = "soap",
    .target = EL::ElementType::Prop,
    .apply = PF::Apply::AtCommit,
    .watches = kWatches,
    .watchCount = 1,
    .runVerb = &RunVerb,
    .commitWord = &CommitWord,
    .judge = &Judge,
    .applyAtCommit = &Apply,
    .aborted = &Aborted,
    .onDisconnect = &OnDisconnect,
    .budget = {4.0f, 2.0f},
    .stateKind = kFamilyId,
    .stateClasses = kClasses,
    .read = &Read,
    .write = &Write,
    .valid = &Valid,
    .signature = &Signature,
};
const PF::Registrar kRegister(kFamily);

}  // namespace
}  // namespace coop::prop_act_soap

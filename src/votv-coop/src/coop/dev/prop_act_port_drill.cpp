// coop/dev/prop_act_port_drill.cpp -- see coop/dev/prop_act_port_drill.h. The arm, its steps, the words, the verdict and the tick;
// the halves are prop_act_port_drill_host.cpp and prop_act_port_drill_peers.cpp.
//
// Every verdict is decided by an event: the host's own run of a step's verb (prop_act_host's dev hook) or its commit, a word the
// asker sent behind its ask's answer on the one ordered stream, or the witness's read of its copy behind the host's state. A bound
// only says INVALID.

#include "coop/dev/prop_act_port_drill.h"

#include "prop_act_port_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_act_families.h"
#include "coop/props/prop_act_state.h"

#include "ue_wrap/actors/prop_use.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"

#include <windows.h>

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace coop::dev::prop_act_port_drill::detail {

namespace RV = coop::rig_verdict;
namespace DM = coop::dev::drill_marker;
namespace PF = coop::prop_act_families;

namespace {

coop::net::Session* g_session = nullptr;
bool g_ended = false, g_started = false;
uint32_t g_markBase = 0, g_read = 0;
// A batch: the running arm of the row's comma list and the sync between arms. After an arm's verdict every peer moves
// on: a client says it is ready (kArmReady), and the host starts the next arm (kArmStart) once its clients are; the words of the
// old arm that cross are dropped (a client's before its ready word, the host's before its start word).
size_t g_armIdx = 0;
bool g_syncing = false;              // between an arm's verdict and the next arm's start
bool g_readyFrom[3] = {};            // HOST: the clients ready for the arm g_armIdx names
bool g_batchDone = false;
uint64_t g_armAt = 0;                // when the running arm started

// Every family's registered arms, in load order. A function-local static, so a registrar of another unit finds it built.
std::vector<ArmDef>& Registry() {
    static std::vector<ArmDef> arms;
    return arms;
}

// The batch: the arms of the row's comma list, resolved by name (an unknown name is no arm), each with its verdict tag. The join
// arms of every family are merged into one, its steps in registration order, at most kMaxSteps.
struct Resolved {
    ArmDef def;
    std::string tag;
};
Step g_joinSteps[kMaxSteps];

char Mark() {
    switch (WhoAmI()) {
    case Who::Host:  return 'H';
    case Who::Asker: return 'A';
    default:         return 'W';
    }
}

const std::vector<Resolved>& Arms() {
    static const std::vector<Resolved> arms = [] {
        std::vector<Resolved> out;
        const std::string v = coop::config::ResolveString(::coop::config_registry::rows::prop_act_port_drill);
        size_t at = 0;
        while (at <= v.size() && out.size() < kMaxArms) {   // a batch index rides the low byte of the ready word
            const size_t comma = v.find(',', at);
            const std::string name = v.substr(at, comma == std::string::npos ? std::string::npos : comma - at);
            if (name == "join") {
                size_t n = 0;
                for (const ArmDef& d : Registry())
                    for (size_t i = 0; d.kind == Kind::Join && i < d.n; ++i)
                        if (n < kMaxSteps) g_joinSteps[n++] = d.steps[i];
                        else UE_LOGW("[ACTPORT-DRILL] the join arm takes %zu steps at most: %s is left out", kMaxSteps, d.steps[i].what);
                if (n) out.push_back({ArmDef{"join", Kind::Join, g_joinSteps, n}, "actport-join"});
            } else {
                for (const ArmDef& d : Registry())
                    if (d.kind != Kind::Join && name == d.name) out.push_back({d, std::string("actport-") + d.name});
            }
            if (comma == std::string::npos) break;
            at = comma + 1;
        }
        return out;
    }();
    return arms;
}

const Resolved* Current() {
    const std::vector<Resolved>& arms = Arms();
    return g_armIdx < arms.size() ? &arms[g_armIdx] : nullptr;
}

}  // namespace

ArmRegistrar::ArmRegistrar(const ArmDef& arm) { Registry().push_back(arm); }

Kind CurrentKind() {
    const Resolved* const r = Current();
    return r ? r->def.kind : Kind::Off;
}

size_t ArmIndex() { return g_armIdx; }

const Step* Steps(size_t& n) {
    const Resolved* const r = Current();
    n = r ? r->def.n : 0;
    return r ? r->def.steps : nullptr;
}

// The role is the SESSION's; a client's slot tells the asker (slot 1) from the witness (slot 2).
Who WhoAmI() {
    if (g_session && g_session->role() == coop::net::Role::Host) return Who::Host;
    return coop::players::Registry::Get().LocalPeerId() == kWitnessSlot ? Who::Witness : Who::Asker;
}

uint64_t Now() { return ::GetTickCount64(); }

void Fact(const char* fmt, ...) {
    char buf[500];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    UE_LOGI("[ACTPORT-DRILL] [%c] %s", Mark(), buf);
}

void Finish(RV::Outcome outcome, const char* fmt, ...) {
    char buf[500];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (g_ended) return;
    const Resolved* const r = Current();
    RV::Say(r ? r->tag.c_str() : "actport", outcome, "%s", buf);
    if (g_session) DM::Send(*g_session, DM::Tag::kPropActPort, kEnded | static_cast<uint32_t>(g_armIdx));
    g_ended = true;
}

bool Ended() { return g_ended || g_syncing; }

namespace {

// The arm's verdict is said (here or by another peer): every peer moves on to the next arm, or the batch is done.
void NextArm() {
    if (g_syncing) return;
    ++g_armIdx;
    g_syncing = true;
    for (bool& r : g_readyFrom) r = false;
    const bool host = WhoAmI() == Who::Host;
    if (g_armIdx >= Arms().size()) {
        g_batchDone = true;
        if (host) UE_LOGI("rig: VERDICT actport-batch DONE n=%zu", Arms().size());
        return;
    }
    if (host) {
        HostArmReset();
    } else {
        PeerArmReset();
        // The ready word names the arm (the low byte) and the client's slot (three bits from kReadySlotShift).
        const uint32_t slot = coop::players::Registry::Get().LocalPeerId() == kWitnessSlot ? kWitnessSlot : kAskerSlot;
        if (g_session) DM::Send(*g_session, DM::Tag::kPropActPort, kArmReady | static_cast<uint32_t>(g_armIdx) | (slot << kReadySlotShift));
    }
    Fact("the batch moves on to arm %zu of %zu", g_armIdx + 1, Arms().size());
}

// The arm g_armIdx starts: its words count from here, its peers' steps from the start.
void StartArm() {
    g_syncing = false;
    g_ended = false;
    g_armAt = Now();
}

}  // namespace

// The next word of the running arm, the batch's own words taken here: an arm's end (kEnded), a client's ready word and the
// host's start word. While the peers move between arms every other word is the old arm's and is dropped.
bool NextWord(uint32_t& word) {
    for (;;) {
        const uint32_t n = DM::Count(DM::Tag::kPropActPort) - g_markBase;
        if (g_read >= n) return false;
        word = DM::TokenAt(DM::Tag::kPropActPort, g_markBase + g_read);
        ++g_read;
        const bool host = WhoAmI() == Who::Host;
        const uint32_t c = IsData(word) ? 0u : ControlOf(word), arm = word & 0xFFu;
        if (c == kEnded) {
            if (arm != g_armIdx || g_syncing) continue;   // an end already taken (the asker's own, the host's relay)
            Fact("another peer said its verdict -- this one stops");
            // A client's verdict reaches the host alone: the host tells every client, so no step runs after a FAIL anywhere.
            if (host && g_session) DM::Send(*g_session, DM::Tag::kPropActPort, word);
            g_ended = true;
            NextArm();
            continue;
        }
        if (c == kArmReady && host) {
            const uint32_t slot = (word >> kReadySlotShift) & 0x7u;
            if (g_syncing && arm == g_armIdx && slot < 3) g_readyFrom[slot] = true;
            continue;
        }
        if (c == kArmStart && !host) {
            if (g_syncing && arm == g_armIdx) StartArm();
            continue;
        }
        if (g_syncing || g_ended) continue;   // the old arm's word
        return true;
    }
}

void SendWord(coop::net::Session& s, uint32_t word) { DM::Send(s, DM::Tag::kPropActPort, word); }
void SendWordTo(coop::net::Session& s, int slot, uint32_t word) { DM::SendToSlot(s, slot, DM::Tag::kPropActPort, word); }

uint32_t EidOf(void* prop) {
    const coop::element::ElementId eid = coop::element::Registry::Get().EidForActor(prop);
    return eid == coop::element::kInvalidId ? 0u : static_cast<uint32_t>(eid);
}

bool ReadState(void* prop, uint8_t& flags, int32_t& value) {
    const PF::Family* const fam = prop ? PF::StateFamilyOf(prop) : nullptr;
    uint8_t bytes[PF::kMaxStateBytes] = {}, len = 0;
    if (!fam || !fam->read(prop, bytes, len)) return false;
    flags = len >= 2 ? bytes[1] : len >= 1 ? bytes[0] : 0;
    value = 0;
    if (len >= 6) std::memcpy(&value, bytes + 2, sizeof(value));   // the Kv's value; a longer state (the kitchen's) follows it
    return true;
}

bool SeedState(void* prop, uint8_t flags, int32_t value) {
    const PF::Family* const fam = prop ? PF::StateFamilyOf(prop) : nullptr;
    uint8_t bytes[PF::kMaxStateBytes] = {}, len = 0;
    if (fam && fam->read(prop, bytes, len) && len >= 6) {
        bytes[1] = flags;
        std::memcpy(bytes + 2, &value, sizeof(value));
        if (coop::prop_act_state::dev::Seed(prop, bytes, len)) return true;
    }
    // A seed that did not land leaves the drill measuring the class default: its verdict is Invalid, said at once.
    Finish(RV::Outcome::Invalid, "the host could not seed the state of a prop (flags %u value %d)", static_cast<unsigned>(flags), value);
    return false;
}

bool SetBoolField(void* o, const wchar_t* name, bool v) {
    namespace R = ue_wrap::reflection;
    int32_t off = -1;
    uint8_t mask = 0;
    if (!o || !R::IsLive(o) || !R::FindBoolProperty(R::ClassOf(o), name, off, mask) || off < 0 || !mask) return false;
    uint8_t* const b = static_cast<uint8_t*>(o) + off;
    *b = v ? static_cast<uint8_t>(*b | mask) : static_cast<uint8_t>(*b & ~mask);
    return true;
}

bool CallNoArgs(void* o, const wchar_t* fn) {
    namespace R = ue_wrap::reflection;
    ue_wrap::ParamFrame f(o && R::IsLive(o) ? R::FindDispatchFunctionCached(R::ClassOf(o), fn) : nullptr);
    return f.valid() && ue_wrap::Call(o, f);
}

bool PressStep(const Step& st, void* copy, uint32_t eid) {
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::FVector at{};
    if (copy) ue_wrap::engine::TryGetActorLocation(copy, at);
    switch (st.press) {
    case Press::Action:
        if (copy && st.fn) SetBoolField(copy, st.fn, true);
        return me && copy && ue_wrap::prop_use::CallActionOptionIndex(copy, me, nullptr, at, st.action, nullptr);
    case Press::Call:   return copy && CallNoArgs(copy, st.fn);
    case Press::Custom: return st.custom && st.custom(copy, eid);
    }
    return false;
}

}  // namespace coop::dev::prop_act_port_drill::detail

namespace coop::dev::prop_act_port_drill {

void Tick(coop::net::Session* session) {
    namespace D = detail;
    if (!session || D::CurrentKind() == D::Kind::Off) return;
    D::g_session = session;
    if (!D::g_started) {
        D::g_started = true;
        D::DM::Enable();
        D::g_markBase = D::DM::Count(D::DM::Tag::kPropActPort);
        D::g_read = 0;
        // The reds this peer runs with, so a run's log says what it measured.
        const bool askOff = coop::config::ResolveFlag(::coop::config_registry::rows::prop_act_port_ask_off);
        const bool tellOff = coop::config::ResolveFlag(::coop::config_registry::rows::prop_act_port_tell_off);
        const bool gateOff = coop::config::ResolveFlag(::coop::config_registry::rows::prop_act_port_gate_off);
        D::Fact("reds: ask_off=%d tell_off=%d gate_off=%d", askOff ? 1 : 0, tellOff ? 1 : 0, gateOff ? 1 : 0);
    }
    const D::Who who = D::WhoAmI();
    if (D::g_batchDone) return;
    if (D::g_ended && !D::g_syncing) D::NextArm();   // this peer's own verdict: the batch moves on
    if (D::g_syncing) {
        uint32_t w = 0;
        while (D::NextWord(w)) {}   // the sync words; the old arm's are dropped
        // HOST: the next arm starts once its clients moved on: both, or the asker alone where no witness runs.
        if (who == D::Who::Host && !D::g_batchDone && D::g_syncing) {
            const bool two = session->IsSlotWorldReady(D::kWitnessSlot);
            const int ready = (D::g_readyFrom[1] ? 1 : 0) + (D::g_readyFrom[2] ? 1 : 0);
            if (ready >= (two ? 2 : 1)) {
                D::StartArm();
                D::DM::Send(*session, D::DM::Tag::kPropActPort, D::kArmStart | static_cast<uint32_t>(D::g_armIdx));
            }
        }
        return;
    }
    if (D::g_armAt == 0) D::g_armAt = D::Now();
    // An arm of a batch that runs past its limit says INVALID; the next arm starts (the host decides it, its clients follow).
    if (who == D::Who::Host && D::Arms().size() > 1 && D::Now() - D::g_armAt > D::kArmLimitMs)
        return D::Finish(D::RV::Outcome::Invalid, "the arm ran past its %llu s limit in the batch",
                         static_cast<unsigned long long>(D::kArmLimitMs / 1000));
    if (who == D::Who::Host) D::HostTick(*session);
    else D::PeerTick(*session, who);
}

void OnDisconnect() {
    namespace D = detail;
    if (D::CurrentKind() == D::Kind::Off) return;
    if (D::WhoAmI() == D::Who::Host) D::HostReset();
    else D::PeerReset();
    D::g_ended = false;
    D::g_syncing = false;
    D::g_markBase = D::DM::Count(D::DM::Tag::kPropActPort);
    D::g_read = 0;
}

}  // namespace coop::dev::prop_act_port_drill

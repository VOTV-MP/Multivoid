// coop/dev/prop_act_verb_drill.cpp -- see coop/dev/prop_act_verb_drill.h. The arm, the words, the verdict and the tick; the halves
// are prop_act_verb_drill_host.cpp and prop_act_verb_drill_peers.cpp.
//
// Every verdict is decided by an event: a marker the host sent behind the lane's own message (one ordered stream), the host's own
// event at the moment its verb ran or its commit was taken, or a write the state engine made onto a copy. A bound only says INVALID.

#include "coop/dev/prop_act_verb_drill.h"

#include "prop_act_verb_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_act_families.h"
#include "coop/props/prop_act_request.h"
#include "coop/props/prop_act_state.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

#include <windows.h>

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace coop::dev::prop_act_verb_drill::detail {

namespace RV = coop::rig_verdict;
namespace DM = coop::dev::drill_marker;
namespace PF = coop::prop_act_families;

namespace {

coop::net::Session* g_session = nullptr;
bool g_ended = false, g_started = false;
uint32_t g_markBase = 0, g_read = 0;

char Mark() {
    switch (WhoAmI()) {
    case Who::Host:    return 'H';
    case Who::Asker:   return 'A';
    default:           return 'W';
    }
}

const char* TagOf(Arm arm) {
    switch (arm) {
    case Arm::Chest:  return "actverb-chest";
    case Arm::Hive:   return "actverb-hive";
    case Arm::Race:   return "actverb-race";
    case Arm::Far:    return "actverb-far";
    case Arm::Census: return "actverb-census";
    case Arm::Join:   return "actverb-join";
    case Arm::Nest:   return "actverb-nest";
    case Arm::Dodec:  return "actverb-dodec";
    case Arm::Rune:   return "actverb-rune";
    case Arm::Crate:  return "actverb-crate";
    case Arm::HiveOwn: return "actverb-hiveown";
    default:          return "actverb";
    }
}

}  // namespace

Arm CurrentArm() {
    static const Arm arm = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::prop_act_verb_drill);
        return v == "chest" ? Arm::Chest : v == "hive" ? Arm::Hive : v == "race" ? Arm::Race : v == "far" ? Arm::Far
             : v == "census" ? Arm::Census : v == "join" ? Arm::Join : v == "nest" ? Arm::Nest : v == "dodec" ? Arm::Dodec
             : v == "rune" ? Arm::Rune : v == "crate" ? Arm::Crate : v == "hiveown" ? Arm::HiveOwn : Arm::Off;
    }();
    return arm;
}

bool IsSingleArm(Arm arm) { return arm == Arm::Nest || arm == Arm::Dodec || arm == Arm::Rune; }

size_t PropsOf(Arm arm, Prop (&out)[kPropCount]) {
    size_t n = 0;
    switch (arm) {
    case Arm::Nest:  out[n++] = Prop::Nest; break;
    case Arm::Dodec: out[n++] = Prop::Dodec; break;
    case Arm::Rune:  out[n++] = Prop::Rune; break;
    case Arm::Crate: break;   // its one crate is its own file's: the Prop table and the join arm's loop stay as they were
    case Arm::Join:
        out[n++] = Prop::Chest;
        out[n++] = Prop::Hive;
        out[n++] = Prop::Nest;
        out[n++] = Prop::Dodec;
        out[n++] = Prop::Rune;
        out[n++] = Prop::Crate;
        break;
    default:
        out[n++] = Prop::Chest;
        out[n++] = Prop::Hive;
        break;
    }
    return n;
}

// The role is the SESSION's: its role() is known as soon as the session exists, where the roster's own-host flag is false on the host's first
// ticks. A client's slot tells the asker (slot 1) from the witness (slot 2).
Who WhoAmI() {
    if (g_session && g_session->role() == coop::net::Role::Host) return Who::Host;
    return coop::players::Registry::Get().LocalPeerId() == kWitnessSlot ? Who::Witness : Who::Asker;
}

// The arms with a second client: the witness's copy is what they judge. The far arm has the asker alone; the join arm's joiner is the
// first client; the nest, dodecahedron and rune arms have the asker alone, who judges at the host's data word, and so has the crate arm.
bool NeedsWitness() {
    const Arm a = CurrentArm();
    return a != Arm::Far && a != Arm::Join && a != Arm::Crate && !IsSingleArm(a);
}

uint64_t Now() { return ::GetTickCount64(); }

void Fact(const char* fmt, ...) {
    char buf[500];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    UE_LOGI("[ACTVERB-DRILL] [%c] %s", Mark(), buf);
}

void Finish(RV::Outcome outcome, const char* fmt, ...) {
    char buf[500];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (g_ended) return;
    RV::Say(TagOf(CurrentArm()), outcome, "%s", buf);
    if (g_session) DM::Send(*g_session, DM::Tag::kPropActVerb, kEnded);
    g_ended = true;
}

bool Ended() { return g_ended; }

bool NextWord(uint32_t& word) {
    const uint32_t n = DM::Count(DM::Tag::kPropActVerb) - g_markBase;
    if (g_read >= n) return false;
    word = DM::TokenAt(DM::Tag::kPropActVerb, g_markBase + g_read);
    Fact("word %u taken: 0x%X", g_read, word);
    ++g_read;
    if (word == kEnded) {
        Fact("the other peer said its verdict -- this one stops");
        // A client's verdict reaches the host alone: the host tells every client, so no leg runs after a FAIL anywhere.
        if (WhoAmI() == Who::Host && g_session) DM::Send(*g_session, DM::Tag::kPropActVerb, kEnded);
        g_ended = true;
    }
    return true;
}

void SendWord(coop::net::Session& s, uint32_t word) { DM::Send(s, DM::Tag::kPropActVerb, word); }
void SendWordTo(coop::net::Session& s, int slot, uint32_t word) { DM::SendToSlot(s, slot, DM::Tag::kPropActVerb, word); }

uint32_t EidOf(void* prop) {
    const coop::element::ElementId eid = coop::element::Registry::Get().EidForActor(prop);
    return eid == coop::element::kInvalidId ? 0u : static_cast<uint32_t>(eid);
}

void Decode(const uint8_t* bytes, uint8_t len, uint8_t& flags, int32_t& value) {
    flags = len >= 1 ? bytes[0] : 0;
    value = 0;
    if (len >= 1 + sizeof(value)) std::memcpy(&value, bytes + 1, sizeof(value));
}

std::vector<std::pair<void*, int32_t>> g_swarmsSeen;   // each swarm by its address and object index
int g_swarmsNear = 0;

bool SwarmSeen(void* w) {
    const std::pair<void*, int32_t> key{w, ue_wrap::reflection::InternalIndexOf(w)};
    for (const auto& k : g_swarmsSeen)
        if (k == key) return true;
    g_swarmsSeen.push_back(key);
    return false;
}

std::vector<void*> SwarmsLive() {
    std::vector<void*> out;
    for (void* w : ue_wrap::reflection::FindObjectsByClass(L"waspSwarm_C"))
        if (w && ue_wrap::reflection::IsLive(w) && !ue_wrap::reflection::NameStartsWith(ue_wrap::reflection::NameOf(w), L"Default__"))
            out.push_back(w);
    return out;
}

int LiveSwarms() { return static_cast<int>(SwarmsLive().size()); }

void SwarmsBaseline() {
    g_swarmsSeen.clear();
    g_swarmsNear = 0;
    for (void* w : SwarmsLive()) SwarmSeen(w);
}

int SwarmsBornAt(void* prop) {
    constexpr float kNearCm = 500.f;
    ue_wrap::FVector at{}, p{};
    if (!prop || !ue_wrap::engine::TryGetActorLocation(prop, at)) return g_swarmsNear;
    for (void* w : SwarmsLive()) {
        if (SwarmSeen(w) || !ue_wrap::engine::TryGetActorLocation(w, p)) continue;
        const float dx = p.X - at.X, dy = p.Y - at.Y, dz = p.Z - at.Z;
        if (dx * dx + dy * dy + dz * dz <= kNearCm * kNearCm) ++g_swarmsNear;
    }
    return g_swarmsNear;
}

bool ReadState(void* prop, uint8_t& flags, int32_t& value) {
    const PF::Family* const fam = prop ? PF::StateFamilyOf(prop) : nullptr;
    uint8_t bytes[PF::kMaxStateBytes] = {}, len = 0;
    if (!fam || !fam->read(prop, bytes, len)) return false;
    Decode(bytes, len, flags, value);
    return true;
}

bool SeedState(void* prop, uint8_t flags, int32_t value) {
    const PF::Family* const fam = prop ? PF::StateFamilyOf(prop) : nullptr;
    uint8_t bytes[1 + sizeof(value)] = {flags};
    uint8_t len = 1;   // the chest's state is its flags alone, the hive's the flags and its honey
    if (fam && fam->stateKind == kHiveState) {
        std::memcpy(bytes + 1, &value, sizeof(value));
        len = sizeof(bytes);
    }
    // A seed that did not land leaves the drill measuring the class default: its verdict is Invalid, said at once.
    if (fam && coop::prop_act_state::dev::Seed(prop, bytes, len)) return true;
    Finish(coop::rig_verdict::Outcome::Invalid, "the host could not seed the state of a prop (flags %u)", static_cast<unsigned>(flags));
    return false;
}

bool AskDone() { return coop::prop_act_request::dev::PendingId() == 0; }

void Tick(coop::net::Session* session) {
    if (!session || CurrentArm() == Arm::Off) return;
    g_session = session;
    if (!g_started) {
        g_started = true;
        DM::Enable();
        g_markBase = DM::Count(DM::Tag::kPropActVerb);
        g_read = 0;
    }
    if (g_ended) return;
    const Who who = WhoAmI();
    if (who == Who::Host) HostTick(*session);
    else PeerTick(*session, who);
}

void Reset() {
    g_ended = false;
    g_markBase = DM::Count(DM::Tag::kPropActVerb);
    g_read = 0;
}

}  // namespace coop::dev::prop_act_verb_drill::detail

namespace coop::dev::prop_act_verb_drill {

void Tick(coop::net::Session* session) { detail::Tick(session); }

void OnDisconnect() {
    if (detail::CurrentArm() == detail::Arm::Off) return;
    if (detail::WhoAmI() == detail::Who::Host) detail::HostReset();
    else detail::PeerReset();
    detail::CrateReset();
    detail::Reset();
}

}  // namespace coop::dev::prop_act_verb_drill

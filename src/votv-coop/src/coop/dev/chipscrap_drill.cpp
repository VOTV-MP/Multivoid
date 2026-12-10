// coop/dev/chipscrap_drill.cpp -- see coop/dev/chipscrap_drill.h. The arm, the counts both peers take round the pile, the
// peer words and the verdict; the halves are chipscrap_drill_host.cpp and chipscrap_drill_client.cpp.

#include "coop/dev/chipscrap_drill.h"
#include "coop/dev/chipscrap_kind_drill.h"

#include "chipscrap_drill_detail.h"  // co-located private header (src tree, not include/)

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/roster.h"
#include "coop/props/pile_spawn_bind.h"
#include "coop/session/rig_verdict.h"
#include "harness/autotest/peer_signal.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

#include <windows.h>

#include <algorithm>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace coop::dev::chipscrap_drill {
namespace detail {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace PR = ue_wrap::prop;
namespace PS = harness::autotest::peer_signal;

bool g_endSaid = false;

float Dist2(const ue_wrap::FVector& a, const ue_wrap::FVector& b) {
    const float dx = a.X - b.X, dy = a.Y - b.Y, dz = a.Z - b.Z;
    return dx * dx + dy * dy + dz * dz;
}

}  // namespace

Arm ArmOf() {
    static const Arm a = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::chipscrap_drill);
        return v == "scoop" ? Arm::Scoop : v == "joiner" ? Arm::Joiner : v == "forge_tool" ? Arm::ForgeTool
             : v == "forge_gone" ? Arm::ForgeGone : v == "forge_far" ? Arm::ForgeFar : Arm::Off;
    }();
    return a;
}

uint64_t Now() { return ::GetTickCount64(); }

const char* TagOf(Arm a) {
    return a == Arm::ForgeTool ? "chipscrap-tool" : a == Arm::ForgeGone ? "chipscrap-gone" : a == Arm::ForgeFar ? "chipscrap-far"
                                                                                                             : kTag;
}

Hood TakeHood(const ue_wrap::FVector& spot) {
    Hood h;
    const float r2 = kHoodCm * kHoodCm;
    std::vector<void*> piles;
    // The registered props, which carry the host's element ids on every peer: the piles among them and the scrap.
    static std::vector<EL::Registry::ActorIdPair> pairs;
    EL::Registry::Get().SnapshotActorsByType(EL::ElementType::Prop, pairs);
    for (const auto& a : pairs) {
        ue_wrap::FVector at{};
        if (!a.actor || !R::IsLiveByIndex(a.actor, a.internalIdx) || !E::TryGetActorLocation(a.actor, at) ||
            Dist2(at, spot) > r2)
            continue;
        if (PR::IsChipPile(a.actor)) {
            piles.push_back(a.actor);
            continue;
        }
        if (coop::hand_item::IsHandAxisActor(a.actor)) continue;   // a held item is a player's, not the world's
        ++h.props;
        h.sum += static_cast<uint64_t>(a.id);
    }
    // The save-loaded piles no element owns: the ones a joiner's sweep must have removed.
    std::vector<void*> natives;
    coop::pile_spawn_bind::CollectLiveTrashNatives(natives);
    for (void* n : natives) {
        ue_wrap::FVector at{};
        if (PR::IsChipPile(n) && E::TryGetActorLocation(n, at) && Dist2(at, spot) <= r2) piles.push_back(n);
    }
    std::sort(piles.begin(), piles.end());
    piles.erase(std::unique(piles.begin(), piles.end()), piles.end());
    h.piles = static_cast<uint32_t>(piles.size());
    return h;
}

std::string HoodText(const Hood& h) {
    char b[96];
    std::snprintf(b, sizeof(b), "%u %u %llu", h.piles, h.props, static_cast<unsigned long long>(h.sum));
    return b;
}

std::string HoodWords(const Hood& h) {
    char b[64];
    std::snprintf(b, sizeof(b), "piles=%u props=%u", h.piles, h.props);
    return b;
}

std::vector<std::string> Words(const std::string& text) {
    std::vector<std::string> out;
    for (size_t from = 0; from < text.size();) {
        const size_t sp = text.find(' ', from);
        out.push_back(text.substr(from, sp == std::string::npos ? std::string::npos : sp - from));
        from = sp == std::string::npos ? text.size() : sp + 1;
    }
    return out;
}

bool ParseHood(const std::vector<std::string>& w, size_t from, Hood& out) {
    if (w.size() < from + 3) return false;
    out.piles = static_cast<uint32_t>(std::strtoul(w[from].c_str(), nullptr, 10));
    out.props = static_cast<uint32_t>(std::strtoul(w[from + 1].c_str(), nullptr, 10));
    out.sum = std::strtoull(w[from + 2].c_str(), nullptr, 10);
    return true;
}

int ChipTypeOf(void* pile) {
    const int32_t off = pile ? R::FindPropertyOffset(R::ClassOf(pile), L"chipType") : -1;
    return off < 0 ? -1 : static_cast<int>(static_cast<const uint8_t*>(pile)[off]);
}

bool Begun() {
    static int state = 0;   // 1 begun, 2 refused (Begin said INVALID itself)
    if (!state) state = PS::Begin(Tag()) ? 1 : 2;
    return state == 1;
}

void Decide(const char* tag, int outcome, const char* fmt, ...) {
    char text[352] = {};
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(text, sizeof(text), fmt, args);
    va_end(args);
    using O = coop::rig_verdict::Outcome;
    const O o = outcome == kPass ? O::Pass : outcome == kFail ? O::Fail : O::Invalid;
    if (std::string(tag) != kJoinTag) {
        g_endSaid = true;   // our own word is not the other peer's
        PS::Mark(kSigEnd, std::string(1, outcome == kPass ? 'P' : outcome == kFail ? 'F' : 'I') + " " + text);
    }
    coop::rig_verdict::Say(tag, o, "%s", text);
}

bool EndedByPeer() {
    if (g_endSaid) return false;
    std::string text;
    if (!PS::Peek(kSigEnd, text)) return false;
    g_endSaid = true;
    UE_LOGI("[CHIPSCRAP] the run was ended by the other peer: %s", text.c_str());
    return true;
}

}  // namespace detail

void Tick(coop::net::Session* session) {
    // `kind`, `kind_exact` and `kind_all` are the host's one-actor arm (coop/dev/chipscrap_kind_drill), not the scoop drill's.
    static const std::string s_row = coop::config::ResolveEnum(::coop::config_registry::rows::chipscrap_drill);
    if (s_row == "kind" || s_row == "kind_exact" || s_row == "kind_all") {
        coop::dev::chipscrap_kind_drill::Tick(session, s_row.c_str());
        return;
    }
    if (detail::ArmOf() == detail::Arm::Off || !session || !session->running() || !session->connected()) return;
    if (!detail::Begun()) return;
    if (coop::roster::LocalIsHost()) detail::HostTick(*session);
    else detail::ClientTick(*session);
}

void OnDisconnect() {
    detail::HostOnDisconnect();
    detail::ClientOnDisconnect();
}

}  // namespace coop::dev::chipscrap_drill

// coop/dev/craft_drill.cpp -- see coop/dev/craft_drill.h. The arm, the log, the verdict, the marker reads and the tick; the
// halves are craft_drill_host.cpp and craft_drill_client.cpp.
//
// Every verdict is decided by an event: the lane's own state after a marker the other peer sent behind its message (one ordered
// stream), or the world's own props. A bound only says INVALID, and a verdict is said where it is decided with nothing after it.

#include "coop/dev/craft_drill.h"

#include "craft_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/roster.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/world/economy.h"

#include <windows.h>

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <string>

namespace coop::dev::craft_drill::detail {

namespace RV = coop::rig_verdict;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace OI = ue_wrap::object_index;
namespace DM = coop::dev::drill_marker;

namespace {

coop::net::Session* g_session = nullptr;
bool g_ended = false, g_started = false, g_isHost = false;
uint32_t g_markBase = 0;

char Who() { return coop::roster::LocalIsHost() ? 'H' : 'C'; }

std::string Format(const char* fmt, va_list ap) {
    char buf[500];
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    return buf;
}

// The verdict said, the other peer told, nothing after it.
void End(RV::Outcome outcome, const std::string& text) {
    RV::Say(kTag, outcome, "%s", text.c_str());
    if (g_session) DM::Send(*g_session, DM::Tag::kCraft, kEnded);
    g_ended = true;
}

}  // namespace

namespace {
const std::string& Mode() {
    static const std::string s = coop::config::ResolveEnum(::coop::config_registry::rows::craft_drill);
    return s;
}
}  // namespace

bool On() { return Mode() == "craft" || Mode() == "join" || Mode() == "kind"; }
bool JoinMode() { return Mode() == "join"; }
bool KindMode() { return Mode() == "kind"; }

void Fact(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    const std::string text = Format(fmt, ap);
    va_end(ap);
    UE_LOGI("[CRAFT-DRILL] [%c] %s", Who(), text.c_str());
}

void Invalid(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    const std::string text = Format(fmt, ap);
    va_end(ap);
    End(RV::Outcome::Invalid, text);
}

void Fail(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    const std::string text = Format(fmt, ap);
    va_end(ap);
    End(RV::Outcome::Fail, text);
}

void Pass(const char* why) {
    RV::Say(kTag, RV::Outcome::Pass, "%s", why);
    g_ended = true;
}

void EndedByPeer() {
    Fact("the other peer said its verdict -- this one stops");
    g_ended = true;
}

bool Ended() { return g_ended; }

void MarkBase() { g_markBase = DM::Count(DM::Tag::kCraft); }
uint32_t MarkersSince() { return DM::Count(DM::Tag::kCraft) - g_markBase; }
uint32_t LastToken() { return DM::Last(DM::Tag::kCraft); }
uint32_t MarkerToken(uint32_t k) { return k < MarkersSince() ? DM::TokenAt(DM::Tag::kCraft, g_markBase + k) : 0u; }
bool PeerEnded() { return MarkersSince() > 0 && LastToken() == kEnded; }

uint64_t Now() { return ::GetTickCount64(); }

// ---- what a peer reads ----------------------------------------------------------------------------------------------------

bool BoxCentre(void* bench, ue_wrap::FVector& out) {
    const int32_t off = bench ? R::FindPropertyOffset(R::ClassOf(bench), L"overlapBox") : -1;
    void* const box = off >= 0 ? *reinterpret_cast<void* const*>(static_cast<const char*>(bench) + off) : nullptr;
    return box && E::TryGetComponentLocation(box, out);
}

namespace {

struct TallyCtx {
    ue_wrap::FVector centre;
    int32_t nameOff;
    Tally t;
};

void CountProp(void* c, void* obj, int32_t) {
    TallyCtx* const x = static_cast<TallyCtx*>(c);
    if (!obj || !R::IsLive(obj) || R::NameStartsWith(R::NameOf(obj), L"Default__")) return;
    if (coop::element::Registry::Get().EidForActor(obj) == coop::element::kInvalidId) return;
    const R::FName& name = *reinterpret_cast<const R::FName*>(static_cast<const char*>(obj) + x->nameOff);
    const bool ingot = R::NameEquals(name, kIngot), scrap = !ingot && R::NameEquals(name, kScrap);
    const bool cement = !ingot && !scrap && R::NameEquals(name, kCement);
    if (!ingot && !scrap && !cement) return;
    ue_wrap::FVector at{};
    if (!E::TryGetActorLocation(obj, at)) return;
    const float dx = at.X - x->centre.X, dy = at.Y - x->centre.Y, dz = at.Z - x->centre.Z;
    if (dx * dx + dy * dy + dz * dz > kNearCm * kNearCm) return;
    if (ingot) ++x->t.ingots;
    else if (scrap) ++x->t.scraps;
    else ++x->t.cements;
}

}  // namespace

Tally TallyAt(const ue_wrap::FVector& centre) {
    TallyCtx ctx{centre, -1, {}};
    void* const cls = OI::ClassByName(L"prop_C");
    ctx.nameOff = cls ? R::FindPropertyOffset(cls, L"name") : -1;
    if (cls && ctx.nameOff >= 0) OI::ForEachInstance(cls, &CountProp, &ctx);
    return ctx.t;
}

int SaveHolds(const wchar_t* recipe) {
    void* const save = ue_wrap::economy::SaveSlotPtr();
    const int32_t off = save ? R::FindPropertyOffset(R::ClassOf(save), L"crafts") : -1;
    if (off < 0) return -1;
    const ue_wrap::field_io::TArrayView& list =
        *reinterpret_cast<const ue_wrap::field_io::TArrayView*>(static_cast<const char*>(save) + off);
    if (list.num < 0 || (list.num > 0 && !list.data)) return -1;
    for (int32_t i = 0; i < list.num && i < 512; ++i)
        if (R::ToString(reinterpret_cast<const R::FName*>(list.data)[i]) == recipe) return 1;
    return 0;
}

// ---- the tick -------------------------------------------------------------------------------------------------------------

void Tick(coop::net::Session* session) {
    if (!session || !On()) return;
    g_session = session;
    g_isHost = coop::roster::LocalIsHost();
    if (!g_started) {
        g_started = true;
        DM::Enable();
        MarkBase();
    }
    if (g_ended) return;
    if (g_isHost) HostTick(*session);
    else ClientTick(*session);
}

bool IsHostRole() { return g_isHost; }

void NewLife() {
    g_ended = false;
    MarkBase();
}

}  // namespace coop::dev::craft_drill::detail

namespace coop::dev::craft_drill {

void Tick(coop::net::Session* session) { detail::Tick(session); }

void NoteCaptured(int peerSlot) {
    if (detail::On()) detail::HostNoteCaptured(peerSlot);
}

void OnDisconnect() {
    if (!detail::On()) return;
    if (detail::IsHostRole()) detail::HostOnDisconnect();
    else detail::ClientOnDisconnect();
}

}  // namespace coop::dev::craft_drill

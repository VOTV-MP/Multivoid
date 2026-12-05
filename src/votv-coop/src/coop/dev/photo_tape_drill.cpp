// coop/dev/photo_tape_drill.cpp -- see coop/dev/photo_tape_drill.h. The host's steps are photo_tape_drill_host.cpp, the
// clients' photo_tape_drill_client.cpp; this file is the log, the chat, the verdict, the reads and the tick.
//
// Every verdict is decided by an event: a lane's own count moving (an ask sent, an answer taken, a print filed), or a
// copy's state at a line the host said after the message it covers (one ordered channel). A bound only says INVALID, and
// a FAIL is said where it is decided with nothing after it.

#include "coop/dev/photo_tape_drill.h"

#include "photo_tape_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/actors/inventory.h"
#include "ue_wrap/actors/photo_store.h"
#include "ue_wrap/actors/prop_fire.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

#include <windows.h>

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace coop::dev::photo_tape_drill::detail {

namespace DC = coop::dev::drill_chat;
namespace RV = coop::rig_verdict;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace CR = ue_wrap::class_resolve;

namespace {

bool g_ended = false, g_armed = false;
uint64_t g_stepMs = 0;

char Who() { return coop::roster::LocalIsHost() ? 'H' : static_cast<char>('0' + coop::players::Registry::Get().LocalPeerId()); }

std::string Format(const char* fmt, va_list ap) {
    char buf[600];
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    return buf;
}

}  // namespace

Arm ArmOf() {
    static const Arm a = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::photo_tape_drill);
        if (v == "tape") return Arm::Tape;
        if (v == "tape-forged") return Arm::TapeForged;
        if (v == "photo") return Arm::Photo;
        if (v == "photo-forged") return Arm::PhotoForged;
        if (v == "photo-join") return Arm::PhotoJoin;
        return Arm::Off;
    }();
    return a;
}

// ---- the log, the chat, the verdict and the bound -------------------------------------------------------------------------

void Fact(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    const std::string text = Format(fmt, ap);
    va_end(ap);
    UE_LOGI("photo-tape-drill: [%c] %s", Who(), text.c_str());
}

void Say(const std::string& line) { DC::Say(std::string(kPrefix) + line); }
bool Seen(const std::string& line) { return DC::SeenHas(std::string(kPrefix) + line); }
bool Rest(const std::string& prefix, std::string* rest) { return DC::SeenRestOf(std::string(kPrefix) + prefix, rest); }

void Invalid(const char* why) {
    RV::Say(kTag, RV::Outcome::Invalid, "%s", why);
    g_ended = true;
}

void Fail(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    const std::string text = Format(fmt, ap);
    va_end(ap);
    RV::Say(kTag, RV::Outcome::Fail, "%s", text.c_str());
    Say(coop::roster::LocalIsHost() ? "h-fail" : "c-fail");
    g_ended = true;
}

void Pass(const char* why) {
    RV::Say(kTag, RV::Outcome::Pass, "%s", why);
    g_ended = true;
}

void Finish() { g_ended = true; }

void Go() { g_stepMs = ::GetTickCount64(); }

bool Late(const char* why, uint64_t boundMs) {
    if (::GetTickCount64() - g_stepMs <= boundMs) return false;
    Invalid(why);
    return true;
}

bool PeerFailed() {
    if (!Seen(coop::roster::LocalIsHost() ? "c-fail" : "h-fail")) return false;
    g_ended = true;
    return true;
}

// ---- what a peer reads and does -------------------------------------------------------------------------------------------

bool Numbers(const std::string& rest, double* out, int n) {
    const char* p = rest.c_str();
    for (int i = 0; i < n; ++i) {
        char* end = nullptr;
        out[i] = std::strtod(p, &end);
        if (end == p || !std::isfinite(out[i])) return false;
        p = end;
    }
    return true;
}

float Health(void* prop) {
    float h = -1.f;
    return prop && ue_wrap::prop::ReadImpactHealth(prop, h) ? h : -1.f;
}

bool SetHealth(void* prop, float h) { return prop && ue_wrap::prop::WriteImpactHealth(prop, h); }

void* PropOf(uint32_t eid) { return eid ? coop::element::LivePropActor(static_cast<coop::element::ElementId>(eid)) : nullptr; }

uint32_t EidOf(void* actor) {
    const coop::element::ElementId eid = actor ? coop::element::Registry::Get().EidForActor(actor) : coop::element::kInvalidId;
    return eid == coop::element::kInvalidId ? 0u : static_cast<uint32_t>(eid);
}

bool Click(void* item) {
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::ParamFrame f(item ? R::FindDispatchFunctionCached(R::ClassOf(item), L"playerHandUse_LMB") : nullptr);
    return me && f.valid() && f.Set<void*>(L"player", me) && ue_wrap::Call(item, f);
}

bool PocketPaper() {
    void* const me = coop::players::Registry::Get().Local();
    const CR::Resolved rc = CR::ResolveClass(kPaperCls, CR::AnyFamily(), CR::Load::Immediate);
    ue_wrap::FVector at{};
    if (!me || !rc.cls || !E::TryGetActorLocation(me, at)) return false;
    const int32_t before = ue_wrap::inventory::LivePersonalStoreCount();
    void* const paper = E::SpawnActor(rc.cls, at);
    ue_wrap::ParamFrame f(paper ? R::FindDispatchFunctionCached(R::ClassOf(me), L"putObjectInventory2") : nullptr);
    const bool ran = f.valid() && f.Set<void*>(L"inputPin", paper) && f.Set<bool>(L"noNotify", false) && ue_wrap::Call(me, f);
    const int32_t after = ue_wrap::inventory::LivePersonalStoreCount();
    Fact("a paper pocketed (ran %d, the pocket %d -> %d)", ran ? 1 : 0, before, after);
    return ran && after == before + 1;
}

uint32_t PictureHash(bool phys, int32_t index) {
    std::vector<uint8_t> b;
    if (index < 0 || !ue_wrap::photo_store::Read(phys, index, b)) return 0;
    uint32_t h = 2166136261u;
    for (uint8_t c : b) h = (h ^ c) * 16777619u;
    return h ? h : 1u;
}

bool Near(float a, float b) { return std::fabs(a - b) < 0.5f; }

// ---- the tick ---------------------------------------------------------------------------------------------------------------

void Tick(coop::net::Session* session) {
    if (!session || ArmOf() == Arm::Off || g_ended) return;
    if (!g_armed) {
        g_armed = true;
        Go();
        DC::SeenHas(kPrefix);  // the first read starts the chat history
    }
    if (coop::roster::LocalIsHost()) HostStep(*session);
    else ClientStep(*session);
}

void ResetAll() {
    g_ended = g_armed = false;
    g_stepMs = 0;
}

}  // namespace coop::dev::photo_tape_drill::detail

namespace coop::dev::photo_tape_drill {

void Tick(coop::net::Session* session) { detail::Tick(session); }

void OnDisconnect() {
    detail::ResetAll();
    detail::ResetHost();
    detail::ResetClient();
}

}  // namespace coop::dev::photo_tape_drill

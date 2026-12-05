// coop/dev/building_laid_drill.cpp -- see coop/dev/building_laid_drill.h. The arm, the log, the verdict, the words and the tick;
// the halves are building_laid_drill_host.cpp and building_laid_drill_client.cpp.
//
// Every verdict is decided by an event: the host's word, which follows its building ops on the one ordered stream, read with
// what the client's building lane holds for the piece then (a bound copy, a pending op, or nothing).

#include "coop/dev/building_laid_drill.h"

#include "building_laid_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/net/session.h"
#include "coop/player/roster.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"

#include <windows.h>

#include <cstdarg>
#include <cstdio>
#include <string>

namespace coop::dev::building_laid_drill::detail {

namespace RV = coop::rig_verdict;
namespace DM = coop::dev::drill_marker;
namespace R  = ue_wrap::reflection;

namespace {

coop::net::Session* g_session = nullptr;
bool g_ended = false, g_started = false;
uint32_t g_markBase = 0;

std::string Format(const char* fmt, va_list ap) {
    char buf[500];
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    return buf;
}

void End(RV::Outcome outcome, const std::string& text) {
    RV::Say(kTag, outcome, "%s", text.c_str());
    if (g_session) DM::Send(*g_session, DM::Tag::kLaid, kEnded);
    g_ended = true;
}

uint32_t Since() { return DM::Count(DM::Tag::kLaid) - g_markBase; }
uint32_t TokenAt(uint32_t k) { return k < Since() ? DM::TokenAt(DM::Tag::kLaid, g_markBase + k) : 0u; }

}  // namespace

const wchar_t* ClassOf(Arm arm) {
    switch (arm) {
    case Arm::Sticker: return L"sticker_C";
    case Arm::Candle: return L"candle_C";
    case Arm::Faucet: return L"faucet_C";
    case Arm::Lights:
    case Arm::PutLights: return L"xmaslight_C";
    case Arm::TakeCandle:
    case Arm::PutCandle: return L"candle_C";
    default: return L"rug_C";
    }
}

Arm CurrentArm() {
    static const Arm arm = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::building_laid_drill);
        return v == "rug"       ? Arm::Rug
               : v == "sticker" ? Arm::Sticker
               : v == "candle"  ? Arm::Candle
               : v == "faucet"  ? Arm::Faucet
               : v == "lights"  ? Arm::Lights
               : v == "gone"    ? Arm::Gone
               : v == "join"    ? Arm::Join
               : v == "put"     ? Arm::Put
               : v == "put_candle" ? Arm::PutCandle
               : v == "take"    ? Arm::Take
               : v == "take_candle" ? Arm::TakeCandle
               : v == "refused" ? Arm::Refused
               : v == "forged"  ? Arm::Forged
               : v == "put_lights" ? Arm::PutLights
                                : Arm::Off;
    }();
    return arm;
}

bool On() { return CurrentArm() != Arm::Off; }

void Fact(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    const std::string text = Format(fmt, ap);
    va_end(ap);
    UE_LOGI("[LAID-DRILL] [%c] %s", coop::roster::LocalIsHost() ? 'H' : 'C', text.c_str());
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

void Pass(const char* why) { End(RV::Outcome::Pass, why); }

bool PeerSaid(uint32_t word) {
    for (uint32_t k = 0; k < Since(); ++k)
        if (TokenAt(k) == word) return true;
    return false;
}

uint32_t DataCount() {
    uint32_t n = 0;
    for (uint32_t k = 0; k < Since(); ++k)
        if (TokenAt(k) & kData) ++n;
    return n;
}

uint32_t DataWordAt(uint32_t n) {
    for (uint32_t k = 0; k < Since(); ++k) {
        const uint32_t t = TokenAt(k);
        if ((t & kData) && n-- == 0) return t;
    }
    return 0;
}

uint64_t Now() { return ::GetTickCount64(); }

uint32_t PieceWord(uint32_t eid, Arm arm, uint32_t extra) {
    return kData | ((static_cast<uint32_t>(arm) & 0xFu) << 24) | ((extra & 0xFFu) << 16) | (eid & 0xFFFFu);
}
uint32_t EidOfWord(uint32_t word) { return word & 0xFFFFu; }
Arm ArmOfWord(uint32_t word) { return static_cast<Arm>((word >> 24) & 0xFu); }
uint32_t ExtraOfWord(uint32_t word) { return (word >> 16) & 0xFFu; }

int LightPoints(void* actor) {
    void* const fn = actor ? R::FindDispatchFunctionCached(R::ClassOf(actor), L"getData") : nullptr;
    ue_wrap::save_record::SaveRecord rec;
    if (!fn || !ue_wrap::save_record::CaptureRecordVia(actor, fn, rec)) return -1;
    int n = 0;
    for (const auto& g : rec.vectors) n += static_cast<int>(g.size());
    return n;
}

void Tick(coop::net::Session* session) {
    if (!session || !On()) return;
    g_session = session;
    if (!g_started) {
        g_started = true;
        DM::Enable();
        g_markBase = DM::Count(DM::Tag::kLaid);
    }
    if (g_ended) return;
    if (PeerSaid(kEnded)) {
        Fact("the other peer said its verdict -- this one stops");
        g_ended = true;
        return;
    }
    const bool acts = IsActArm(CurrentArm());
    if (coop::roster::LocalIsHost()) acts ? ActsHostTick(*session) : HostTick(*session);
    else acts ? ActsClientTick(*session) : ClientTick(*session);
}

}  // namespace coop::dev::building_laid_drill::detail

namespace coop::dev::building_laid_drill {

void Tick(coop::net::Session* session) { detail::Tick(session); }

bool FamilyOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::building_laid_family_off);
    return s;
}

}  // namespace coop::dev::building_laid_drill

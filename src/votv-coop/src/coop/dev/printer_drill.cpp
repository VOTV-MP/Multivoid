// coop/dev/printer_drill.cpp -- see coop/dev/printer_drill.h. The host's steps are printer_drill_host.cpp, the client's
// printer_drill_client.cpp; this file is the log, the chat, the verdict, the reads and the tick.
//
// Every verdict is decided by an event: the lane's own state at a line the other peer said after the message it covers (one
// ordered channel), or the engine's answer to a trace. A bound only says INVALID, and a FAIL is said where it is decided with
// nothing after it.

#include "coop/dev/printer_drill.h"

#include "printer_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/dev/rig_asset_folder.h"
#include "coop/props/printer_models.h"
#include "coop/net/session.h"
#include "coop/player/roster.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fstring_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/devices/printed_model.h"

#include <windows.h>

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <string>

namespace coop::dev::printer_drill::detail {

namespace DC = coop::dev::drill_chat;
namespace RV = coop::rig_verdict;
namespace R  = ue_wrap::reflection;
namespace OI = ue_wrap::object_index;

namespace {

bool g_ended = false, g_armed = false;
uint64_t g_stepMs = 0;

char Who() { return coop::roster::LocalIsHost() ? 'H' : 'C'; }

std::string Format(const char* fmt, va_list ap) {
    char buf[600];
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    return buf;
}

}  // namespace

Arm ArmOf() {
    static const Arm a = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::printer_drill);
        if (v == "host-print") return Arm::HostPrint;
        if (v == "client-print") return Arm::ClientPrint;
        if (v == "client-print-revoked") return Arm::ClientPrintRevoked;
        if (v == "stand-in") return Arm::StandIn;
        if (v == "stand-in-differs") return Arm::StandInDiffers;
        if (v == "join-mid") return Arm::JoinMid;
        return Arm::Off;
    }();
    return a;
}

bool ClientPrints(Arm a) { return a == Arm::ClientPrint || a == Arm::ClientPrintRevoked; }
bool StandIn(Arm a) { return a == Arm::StandIn || a == Arm::StandInDiffers; }

// ---- the log, the chat, the verdict and the bound -------------------------------------------------------------------------

void Fact(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    const std::string text = Format(fmt, ap);
    va_end(ap);
    UE_LOGI("printer-drill: [%c] %s", Who(), text.c_str());
}

void Say(const std::string& line) { DC::Say(std::string(kPrefix) + line); }
bool Seen(const std::string& line) { return DC::SeenHas(std::string(kPrefix) + line); }
bool Rest(const std::string& prefix, std::string* rest) { return DC::SeenRestOf(std::string(kPrefix) + prefix, rest); }
void Rests(const std::string& prefix, std::vector<std::string>* rests) { DC::SeenRestsOf(std::string(kPrefix) + prefix, rests); }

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

// ---- what a peer reads ----------------------------------------------------------------------------------------------------

void* PrinterWithEid(uint32_t* eidOut) {
    struct Ctx {
        void* found = nullptr;
        uint32_t eid = 0;
    } ctx;
    if (void* const cls = OI::ClassByName(L"3dPrinterAnim_C"))
        OI::ForEachInstance(cls, [](void* c, void* obj, int32_t) {
            Ctx* const x = static_cast<Ctx*>(c);
            if (x->found || !obj || !R::IsLive(obj) || R::NameStartsWith(R::NameOf(obj), L"Default__")) return;
            const coop::element::ElementId eid = coop::element::Registry::Get().EidForActor(obj);
            if (eid == coop::element::kInvalidId) return;
            x->found = obj;
            x->eid = static_cast<uint32_t>(eid);
        }, &ctx);
    if (eidOut) *eidOut = ctx.eid;
    return ctx.found;
}

int CountLive(const wchar_t* cls) {
    struct Ctx {
        int n = 0;
    } ctx;
    if (void* const k = OI::ClassByName(cls))
        OI::ForEachInstance(k, [](void* c, void* obj, int32_t) {
            if (obj && R::IsLive(obj) && !R::NameStartsWith(R::NameOf(obj), L"Default__")) ++static_cast<Ctx*>(c)->n;
        }, &ctx);
    return ctx.n;
}

// The start of every arm, on both peers, before any print: the game's asset folder is the rig's (never the player's own) and the
// fixture's .obj stands in it, read by the lane's own reader.
bool PrepareAssets() {
    std::string dir;
    std::string why;
    if (!coop::dev::rig_asset_folder::Check(&dir, &why)) {
        Invalid(why.c_str());
        return false;
    }
    if (coop::printer_models::HasModel(kModel)) return true;
    const std::string name(kModel, kModel + std::wcslen(kModel));
    const std::string path = dir + "\\meshes\\printer\\" + name + "\\" + name + ".obj";
    Invalid(("the fixture model is not in the rig's asset folder: " + path + " (tools/rig_media.py writes it)").c_str());
    return false;
}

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

bool CallNoArgs(void* obj, const wchar_t* fn) {
    void* const f = obj ? R::FindDispatchFunctionCached(R::ClassOf(obj), fn) : nullptr;
    ue_wrap::ParamFrame frame(f);
    return f && frame.valid() && ue_wrap::Call(obj, frame);
}

// What a player's press on the printer's screen runs: the screen opened at this printer, the game's selectMesh with the
// model, then its print. The lane's gate judges both as the game's (this is not its own call).
bool Select(void* printer, const std::wstring& model) {
    void* const fn = printer ? R::FindDispatchFunctionCached(R::ClassOf(printer), L"selectMesh") : nullptr;
    ue_wrap::ParamFrame f(fn);
    uint8_t name[16] = {};
    const bool sel = fn && f.valid() && ue_wrap::printed_model::SetScreenPrinter(printer) &&
                     ue_wrap::fstring_utils::MintFString(model, name) && f.SetRaw(L"meshName", name, sizeof(name)) && ue_wrap::Call(printer, f);
    return sel;
}

bool Press(void* printer, const std::wstring& model) { return Select(printer, model) && CallNoArgs(printer, L"print"); }

// ---- the tick ---------------------------------------------------------------------------------------------------------------

void Tick(coop::net::Session* session) {
    if (!session || ArmOf() == Arm::Off) return;
    if (g_ended) {
        if (coop::roster::LocalIsHost()) HostCleanup();
        return;
    }
    if (!g_armed) {
        g_armed = true;
        Go();
        DC::SeenHas(kPrefix);   // the first read starts the chat history
    }
    if (coop::roster::LocalIsHost()) HostStep(*session);
    else ClientStep();
}

void ResetAll() {
    g_ended = g_armed = false;
    g_stepMs = 0;
}

}  // namespace coop::dev::printer_drill::detail

namespace coop::dev::printer_drill {

void Tick(coop::net::Session* session) { detail::Tick(session); }

void OnDisconnect() {
    detail::ResetAll();
    detail::ResetHost();
    detail::ResetClient();
}

}  // namespace coop::dev::printer_drill

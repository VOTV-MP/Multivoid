// coop/dev/printer_model_drill.cpp -- see coop/dev/printer_model_drill.h. The host's steps are
// printer_model_drill_host.cpp, the guest's printer_model_drill_client.cpp, the fixtures printer_model_drill_fixtures.cpp;
// this file is the log, the chat, the verdict, the objects' shape and the tick.
//
// What is judged is what the engine holds (a printed object's sections, hulls, textures, lamp and bounds), read on both
// peers: the host's shape crosses as chat lines, one ordered channel, and the guest compares its own.

#include "coop/dev/printer_model_drill.h"

#include "printer_model_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/roster.h"
#include "coop/props/printer_models.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine_procmesh.h"

#include <windows.h>

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <vector>

namespace coop::dev::printer_model_drill::detail {

namespace DC = coop::dev::drill_chat;
namespace R  = ue_wrap::reflection;
namespace RV = coop::rig_verdict;
namespace PD = ue_wrap::printed_model;
namespace PX = ue_wrap::engine::procmesh;
namespace PM = coop::printer_models;

namespace {

bool g_ended = false, g_armed = false;
uint64_t g_stepMs = 0;

bool IsHost() { return coop::roster::LocalIsHost(); }
char Who() { return IsHost() ? 'H' : 'C'; }

std::string Format(const char* fmt, va_list ap) {
    char buf[600];
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    return buf;
}

// The verdict of a peer that found it, what it made taken back first: the runner kills the peers on the line.
void Say(RV::Outcome o, const std::string& why) {
    if (g_ended) return;
    g_ended = true;
    if (IsHost()) HostCleanup();
    else ClientCleanup();
    RV::Say(kTag, o, "%s: %s", IsHost() ? "host" : "client", why.c_str());
    if (o != RV::Outcome::Pass) DC::Say(std::string(kPrefix) + (IsHost() ? "h-fail" : "c-fail"));
}

// The words of a chat line, split on spaces.
std::vector<std::string> Words(const std::string& line) {
    std::istringstream in(line);
    std::vector<std::string> out;
    for (std::string w; in >> w;) out.push_back(w);
    return out;
}

std::string Names(const std::vector<std::wstring>& names) {
    std::string out;
    for (const std::wstring& n : names) {
        if (!out.empty()) out += '|';
        out += n.empty() ? std::string("-") : PM::ToUtf8(n);
    }
    return out.empty() ? "none" : out;
}

// Each texture's width and the first one's filter, then the model data's filter list. The game's print sets every
// section's texture to its filter, its `load` (a save's restore, a guest's copy) only the first's, so the later textures
// differ on the host itself before and after a restore; the list comes with the data either way.
std::string Textures(const PD::State& s) {
    std::string out;
    for (size_t i = 0; i < s.diffuseSizes.size(); ++i) {
        if (!out.empty()) out += '|';
        out += std::to_string(s.diffuseSizes[i]);
        if (i == 0) out += "," + std::to_string(s.diffuseFilters.empty() ? -1 : s.diffuseFilters[0]);
    }
    if (out.empty()) out = "none";
    out += ';';
    for (const int32_t f : s.filtersDiffuse) out += std::to_string(f) + ',';
    return out;
}

}  // namespace

Arm ArmOf() {
    static const Arm a = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::printer_model_drill);
        if (v == "print") return Arm::Print;
        if (v == "join") return Arm::Join;
        if (v == "off") return Arm::Off;
        if (v == "bad") return Arm::Bad;
        if (v == "late") return Arm::Late;
        if (v == "noyes") return Arm::NoYes;
        return Arm::None;
    }();
    return a;
}

int Life() {
    static const int life = static_cast<int>(coop::config::ResolveInt(::coop::config_registry::rows::printer_model_drill_life));
    return life;
}

void Fact(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    const std::string text = Format(fmt, ap);
    va_end(ap);
    UE_LOGI("printer-model-drill: [%c] %s", Who(), text.c_str());
}

void Say(const std::string& line) { DC::Say(std::string(kPrefix) + line); }
bool Seen(const std::string& line) { return DC::SeenHas(std::string(kPrefix) + line); }
bool Rest(const std::string& prefix, std::string* rest) { return DC::SeenRestOf(std::string(kPrefix) + prefix, rest); }

void Invalid(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    const std::string text = Format(fmt, ap);
    va_end(ap);
    Say(RV::Outcome::Invalid, text);
}

void Fail(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    const std::string text = Format(fmt, ap);
    va_end(ap);
    Say(RV::Outcome::Fail, text);
}

void Pass(const char* why) { Say(RV::Outcome::Pass, why); }

void Finish() {
    if (g_ended) return;
    g_ended = true;
    if (IsHost()) HostCleanup();
    else ClientCleanup();
}

bool Ended() { return g_ended; }

void Go() { g_stepMs = ::GetTickCount64(); }

bool Late(const char* why, uint64_t boundMs) {
    if (::GetTickCount64() - g_stepMs <= boundMs) return false;
    Invalid("%s", why);
    return true;
}

// ---- what a peer reads ------------------------------------------------------------------------------------------------------

void* ActorOfEid(uint32_t eid) {
    coop::element::Element* const el = coop::element::Registry::Get().Get(static_cast<coop::element::ElementId>(eid));
    void* const a = el ? el->GetActor() : nullptr;
    return (a && el->HoldsLive(a)) ? a : nullptr;
}

bool ReadShape(void* actor, Shape& out) {
    out = Shape{};
    void* const mesh = PD::Mesh(actor);
    if (!mesh || !PD::Read(actor, out.s)) return false;
    PX::LocalBounds(mesh, out.centre, out.half);
    return true;
}

void* PrinterMesh(void* printer) {
    const int32_t off = printer ? R::FindPropertyOffset(R::ClassOf(printer), L"mesh") : -1;
    return off < 0 ? nullptr : *reinterpret_cast<void* const*>(static_cast<const char*>(printer) + off);
}

// ---- the host's objects, over the chat --------------------------------------------------------------------------------------

void SayObject(char tag, uint32_t eid, const std::wstring& model) {
    Shape shape;
    // By its sections, not `loaded`: the game builds a printer's product through loadFromPrinter, which leaves that flag
    // unset, and only `load` (a save's restore, or ours) writes it.
    if (!ReadShape(ActorOfEid(eid), shape) || shape.s.sections != kModelSections) {
        Invalid("the host's object %c (eid %u) does not hold its model", tag, eid);
        return;
    }
    char line[220];
    std::snprintf(line, sizeof(line), "obj %c %u %016llx %s", tag, eid,
                  static_cast<unsigned long long>(PM::ModelHash(model)), PM::ToUtf8(model).c_str());
    Say(line);
    const PD::State& s = shape.s;
    std::snprintf(line, sizeof(line), "shape %c %d %d %d %d %d %.1f %.1f %.1f %.1f %.1f %.1f %.1f", tag, s.sections, s.hulls,
                  s.physicalMaterial, s.isLamp ? 1 : 0, s.hasLight ? 1 : 0, s.lampIntensity, shape.half.X, shape.half.Y,
                  shape.half.Z, shape.centre.X, shape.centre.Y, shape.centre.Z);
    Say(line);
    std::snprintf(line, sizeof(line), "names %c %s", tag, Names(s.sectionNames).c_str());
    Say(line);
    std::snprintf(line, sizeof(line), "tex %c %s", tag, Textures(s).c_str());
    Say(line);
    Fact("said object %c eid %u: %d section(s), %d hull(s), lamp %.0f, names %s, textures %s", tag, eid, s.sections, s.hulls,
         s.lampIntensity, Names(s.sectionNames).c_str(), Textures(s).c_str());
}

bool ReadObject(char tag, Object& out) {
    std::string rest;
    if (!Rest(std::string("obj ") + tag + " ", &rest)) return false;
    const std::vector<std::string> w = Words(rest);
    if (w.size() != 3) return false;
    out.eid = static_cast<uint32_t>(std::strtoul(w[0].c_str(), nullptr, 10));
    out.hash = std::strtoull(w[1].c_str(), nullptr, 16);
    out.name = PM::FromUtf8(w[2].data(), w[2].size());
    return out.eid != 0 && out.hash != 0;
}

bool DiffShape(char tag, const Shape& here, std::string* diff) {
    std::string shape, names, tex;
    if (!Rest(std::string("shape ") + tag + " ", &shape) || !Rest(std::string("names ") + tag + " ", &names) ||
        !Rest(std::string("tex ") + tag + " ", &tex))
        return false;
    const std::vector<std::string> w = Words(shape);
    if (w.size() != 12) return false;
    double n[12];
    for (size_t i = 0; i < 12; ++i) n[i] = std::strtod(w[i].c_str(), nullptr);
    const PD::State& s = here.s;
    const float mine[12] = {static_cast<float>(s.sections), static_cast<float>(s.hulls),
                            static_cast<float>(s.physicalMaterial), s.isLamp ? 1.f : 0.f, s.hasLight ? 1.f : 0.f,
                            s.lampIntensity, here.half.X, here.half.Y, here.half.Z, here.centre.X, here.centre.Y,
                            here.centre.Z};
    static const char* const kWhat[12] = {"sections", "hulls", "physmat", "is a lamp", "has a light", "lamp intensity",
                                          "half x", "half y", "half z", "centre x", "centre y", "centre z"};
    diff->clear();
    char line[200];
    for (size_t i = 0; i < 12; ++i) {
        if (std::fabs(n[i] - mine[i]) <= (i >= 6 ? kTolCm : 0.5f)) continue;
        std::snprintf(line, sizeof(line), "%s is %.1f here and %.1f on the host", kWhat[i], mine[i], n[i]);
        *diff = line;
        return true;
    }
    if (names != Names(s.sectionNames)) *diff = "section names are " + Names(s.sectionNames) + " here and " + names + " on the host";
    else if (tex != Textures(s)) *diff = "textures (widths, the first's filter; the data's filters) are " + Textures(s) + " here and " + tex + " on the host";
    return true;
}

// ---- the tick ---------------------------------------------------------------------------------------------------------------

void Tick(coop::net::Session* session) {
    if (!session || ArmOf() == Arm::None || g_ended) return;
    if (!g_armed) {
        g_armed = true;
        Go();
        DC::SeenHas(kPrefix);   // the first read starts the chat history
    }
    if (Seen(IsHost() ? "c-fail" : "h-fail")) {
        Fact("the other peer ended the drill, so no later step runs");
        Finish();
        return;
    }
    if (IsHost()) HostStep(*session);
    else ClientStep(*session);
}

void Disconnected() {
    if (g_ended) return;   // a verdict said is the process's last
    if (IsHost() && HostGuestLeft()) return;
    if (g_armed) Finish();
    g_ended = g_armed = false;
    g_stepMs = 0;
    ResetHost();
    ResetClient();
}

}  // namespace coop::dev::printer_model_drill::detail

namespace coop::dev::printer_model_drill {

void Tick(coop::net::Session* session) { detail::Tick(session); }

void OnDisconnect() {
    if (detail::ArmOf() != detail::Arm::None) detail::Disconnected();
}

}  // namespace coop::dev::printer_model_drill

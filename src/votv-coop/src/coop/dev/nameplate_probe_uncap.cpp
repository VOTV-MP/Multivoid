// coop/dev/nameplate_probe_uncap.cpp -- the nameplate probe's frame cap: what can hold a frame at a fixed rate, read, lifted for
// the run and given back (see nameplate_probe_detail.h).
//
// Five holders are lifted: the console's frame limit (t.MaxFPS), vsync (r.VSync) and the present interval (rhi.SyncInterval, the
// swap chain's own vsync), the engine's frame-rate smoothing and fixed frame rate (UEngine::bSmoothFrameRate, bUseFixedFrameRate),
// and the game settings' own limit (UGameUserSettings::FrameRateLimit, written only when it is not zero). Two more are only
// read and logged, so a run that stays capped says which of them stood in its way.

#include "nameplate_probe_detail.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_cvar.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>

namespace coop::dev::nameplate_probe::detail {
namespace {

namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;

// One bool member of an engine singleton, with the bit it sits in.
struct Switch {
    ue_wrap::CachedObjRef obj;
    int32_t off = -1;
    uint8_t mask = 0;
    bool found = false, wasOn = false, lifted = false;
};

// One float member of an engine singleton.
struct Limit {
    ue_wrap::CachedObjRef obj;
    int32_t off = -1;
    bool found = false, lifted = false;
    float was = 0.f;
};

bool g_active = false;
float g_fps = 0.f, g_vsync = 0.f, g_interval = 0.f;
Switch g_smooth, g_fixed;
Limit g_limit;

void FindSwitch(void* obj, const wchar_t* name, Switch& s) {
    s = Switch{};
    void* const cls = obj ? R::ClassOf(obj) : nullptr;
    if (!cls || !R::FindBoolProperty(cls, name, s.off, s.mask)) return;
    s.obj.Set(obj);
    s.found = true;
    s.wasOn = (*(static_cast<const uint8_t*>(obj) + s.off) & s.mask) != 0;
}

void Write(Switch& s, bool on) {
    void* const o = s.obj.Get();
    if (!o) return;
    uint8_t* const b = static_cast<uint8_t*>(o) + s.off;
    *b = on ? static_cast<uint8_t>(*b | s.mask) : static_cast<uint8_t>(*b & ~s.mask);
}

// "on", "off" or "n/a" for a switch the class does not carry.
const char* State(const Switch& s) { return !s.found ? "n/a" : s.wasOn ? "on" : "off"; }

float ReadCvar(const wchar_t* name) {
    float v = -1.f;
    return E::ReadConsoleVariableFloat(name, v) ? v : -1.f;
}

// The switch as it stands in memory now, which the game may have written since.
bool IsOn(const Switch& s) {
    const void* const o = s.obj.Get();
    return o && s.found && (*(static_cast<const uint8_t*>(o) + s.off) & s.mask) != 0;
}

float LimitNow() {
    float v = 0.f;
    if (const void* const s = g_limit.obj.Get()) std::memcpy(&v, static_cast<const uint8_t*>(s) + g_limit.off, sizeof(float));
    return v;
}

// Lifts what holds the frame: the engine and settings members that read on now, and the console variables named by `t`
// (t.MaxFPS), `v` (r.VSync) and `i` (rhi.SyncInterval). True when each console command was taken.
bool Lift(bool t, bool v, bool i) {
    if (IsOn(g_smooth)) { Write(g_smooth, false); g_smooth.lifted = true; }
    if (IsOn(g_fixed)) { Write(g_fixed, false); g_fixed.lifted = true; }
    if (g_limit.found && LimitNow() != 0.f) {
        if (void* const s = g_limit.obj.Get()) {
            const float zero = 0.f;
            std::memcpy(static_cast<uint8_t*>(s) + g_limit.off, &zero, sizeof(float));
            g_limit.lifted = true;
        }
    }
    bool ok = true;
    if (v) ok = E::ExecuteConsoleCommand(L"r.VSync 0") && ok;
    if (i) ok = E::ExecuteConsoleCommand(L"rhi.SyncInterval 0") && ok;
    if (t) ok = E::ExecuteConsoleCommand(L"t.MaxFPS 0") && ok;
    return ok;
}

}  // namespace

bool UncapFrame() {
    if (g_active) return true;
    if (!E::ReadConsoleVariableFloat(L"t.MaxFPS", g_fps) || !E::ReadConsoleVariableFloat(L"r.VSync", g_vsync) ||
        !E::ReadConsoleVariableFloat(L"rhi.SyncInterval", g_interval)) {
        Fact("t.MaxFPS, r.VSync or rhi.SyncInterval could not be read, so the uncap could not be given back: nothing was changed");
        return false;
    }
    void* const engine = R::FindObjectByClass(L"GameEngine");
    FindSwitch(engine, L"bSmoothFrameRate", g_smooth);
    FindSwitch(engine, L"bUseFixedFrameRate", g_fixed);
    g_limit = Limit{};
    if (void* const settings = R::FindObjectByClass(L"GameUserSettings")) {
        if (void* const cls = R::ClassOf(settings)) g_limit.off = R::FindPropertyOffset(cls, L"FrameRateLimit");
        if (g_limit.off >= 0) {
            g_limit.obj.Set(settings);
            g_limit.found = true;
            std::memcpy(&g_limit.was, static_cast<const uint8_t*>(settings) + g_limit.off, sizeof(float));
        }
    }
    Fact("frame holders before the uncap, lifted: t.MaxFPS=%g r.VSync=%g rhi.SyncInterval=%g | read only: "
         "t.IdleWhenNotForeground=%g r.OneFrameThreadLag=%g | engine (%s): bSmoothFrameRate=%s bUseFixedFrameRate=%s | "
         "game settings FrameRateLimit=%s%g",
         static_cast<double>(g_fps), static_cast<double>(g_vsync), static_cast<double>(g_interval),
         static_cast<double>(ReadCvar(L"t.IdleWhenNotForeground")), static_cast<double>(ReadCvar(L"r.OneFrameThreadLag")),
         engine ? "GameEngine" : "not found", State(g_smooth), State(g_fixed), g_limit.found ? "" : "n/a ", static_cast<double>(g_limit.was));

    g_active = true;   // before the calls: the give-back undoes whatever was tried
    return Lift(true, true, true);
}

bool ReliftFrame(const char* when, char* back, size_t size) {
    back[0] = '\0';
    if (!g_active) return false;
    float fps = -1.f, vsync = -1.f, interval = -1.f;
    const bool read = E::ReadConsoleVariableFloat(L"t.MaxFPS", fps) && E::ReadConsoleVariableFloat(L"r.VSync", vsync) &&
                      E::ReadConsoleVariableFloat(L"rhi.SyncInterval", interval);
    const bool smooth = IsOn(g_smooth), fixed = IsOn(g_fixed);
    const float limit = g_limit.found ? LimitNow() : 0.f;
    Fact("frame holders at the end of %s: t.MaxFPS=%g r.VSync=%g rhi.SyncInterval=%g FrameRateLimit=%g smoothing=%s fixed=%s%s", when,
         static_cast<double>(fps), static_cast<double>(vsync), static_cast<double>(interval), static_cast<double>(limit),
         smooth ? "on" : "off", fixed ? "on" : "off", read ? "" : " (a console variable was unread)");
    const bool t = read && fps != 0.f, v = read && vsync != 0.f, i = read && interval != 0.f;
    int n = 0;
    const auto add = [&](bool on, const char* name) {
        if (on && n >= 0) n += std::snprintf(back + n, size - static_cast<size_t>(n), "%s%s", n ? " " : "", name);
        if (n >= static_cast<int>(size)) n = -1;
    };
    add(t, "t.MaxFPS");
    add(v, "r.VSync");
    add(i, "rhi.SyncInterval");
    add(limit != 0.f, "FrameRateLimit");
    add(smooth, "smoothing");
    add(fixed, "fixed-frame-rate");
    if (back[0]) Lift(t, v, i);
    return back[0] != '\0';
}

bool GiveBackFrame() {
    if (!g_active) return true;
    g_active = false;
    if (g_smooth.lifted) Write(g_smooth, g_smooth.wasOn);
    if (g_fixed.lifted) Write(g_fixed, g_fixed.wasOn);
    if (g_limit.lifted) {
        if (void* const s = g_limit.obj.Get()) std::memcpy(static_cast<uint8_t*>(s) + g_limit.off, &g_limit.was, sizeof(float));
    }
    g_smooth.lifted = g_fixed.lifted = g_limit.lifted = false;
    wchar_t cmd[64];
    std::swprintf(cmd, 64, L"t.MaxFPS %g", static_cast<double>(g_fps));
    const bool fps = E::ExecuteConsoleCommand(cmd);
    std::swprintf(cmd, 64, L"r.VSync %d", static_cast<int>(std::lround(g_vsync)));
    const bool vsync = E::ExecuteConsoleCommand(cmd);
    std::swprintf(cmd, 64, L"rhi.SyncInterval %d", static_cast<int>(std::lround(g_interval)));
    return E::ExecuteConsoleCommand(cmd) && vsync && fps;
}

}  // namespace coop::dev::nameplate_probe::detail

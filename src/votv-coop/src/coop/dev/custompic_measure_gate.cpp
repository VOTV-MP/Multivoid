// coop/dev/custompic_measure_gate.cpp -- the custom-picture measure drill's paint gate: what a script_gate watch on a piece's
// paint function can do to a custom picture on every route, read on the spawned poster M3 painted from `mv_measure0`.
//
// Seam: ue_wrap/core/script_gate (WatchName on a Declared row; poster_C declares setPoster and poster_c_C inherits its body, so
// the watch matches the spawned poster_c_C). Three things are read, each against the poster's material "tex" parameter and its
// `filename`:
//   CANCEL  a PRE that refuses the body. A control paint (no watch mode) of a name no list holds shows what the body does
//           alone (its lookup misses and "tex" goes null); then the same paint under the watch leaves "tex" as it was. The
//           same is read for a paint the poster's own Blueprint makes (intComs_texturePickerApply writes `filename` and calls
//           setPoster by a local call, which ProcessEvent never sees), with the calling Blueprint frame the gate reports.
//   SWAP    a PRE that writes the appended name into `filename` for the body, and a POST that writes the host's name back:
//           the body must find the appended texture and the name afterwards must be the host's.
//   REENTER a repaint from inside that POST, once, after the host's name is back: the gate must take it through the same
//           PRE and leave the name the host's again.
// The watch is held by script_gate::Acquire for the legs and given back after them.

#include "custompic_measure_detail.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <windows.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

UE_FACT_FN(kRowSetPoster, "dev.custompic_measure", L"poster_C", L"setPoster", Declared);

namespace coop::dev::custompic_measure::detail {
namespace {

namespace SG = ue_wrap::script_gate;
namespace R = ue_wrap::reflection;

constexpr int kTag = 0x4347;   // the watch's tag ("CG"): only this drill registers it
constexpr const char* kOwed[] = {"cp.gate.control.tex", "cp.gate.cancel.tex", "cp.gate.cancel.bproute", "cp.gate.swap.tex",
                                 "cp.gate.swap.after", "cp.gate.reenter"};

enum class Mode : uint8_t { Off, Cancel, Swap };
enum class Ph : uint8_t { Install, Settle, Run, Done };

Ph g_ph = Ph::Install;
Mode g_mode = Mode::Off;
void* g_target = nullptr;            // the spawned poster: the watch acts on no other object
int32_t g_offFilename = -1;
R::FName g_swapName{};               // the name the body is shown under SWAP: the appended texture's
std::vector<R::FName> g_saved;       // the names PRE replaced, innermost last
int g_pre = 0, g_post = 0, g_cancels = 0;
bool g_reenter = false;              // the next SWAP POST repaints once
bool g_innerRan = false;
bool g_sawCall = false;              // the last PRE seen, for the Blueprint route
std::string g_lastCaller;            // that PRE's calling Blueprint function, empty for a call through ProcessEvent
std::string g_bodySaw;               // the `filename` at the SWAP POST's entry, before the name goes back
bool g_registered = false;
bool g_held = false;
uint64_t g_since = 0;

std::string Narrow(const std::wstring& w) {
    std::string out;
    for (const wchar_t c : w) out += c < 128 ? static_cast<char>(c) : '?';
    return out;
}

std::string NameText(const R::FName& n) { return Narrow(R::ToString(n)); }

bool ReadName(void* actor, R::FName& out) {
    if (!actor || g_offFilename < 0 || !R::IsLive(actor)) return false;
    std::memcpy(&out, static_cast<const uint8_t*>(actor) + g_offFilename, sizeof(out));
    return true;
}

bool WriteName(void* actor, const R::FName& in) {
    if (!actor || g_offFilename < 0 || !R::IsLive(actor)) return false;
    std::memcpy(static_cast<uint8_t*>(actor) + g_offFilename, &in, sizeof(in));
    return true;
}

SG::Verdict OnPre(const SG::Call& c) {
    if (c.object != g_target || g_mode == Mode::Off) return SG::Verdict::Run;
    ++g_pre;
    g_sawCall = true;
    g_lastCaller = c.callerFunction ? Narrow(R::ToString(R::NameOf(c.callerFunction))) : std::string();
    if (g_mode == Mode::Cancel) {
        ++g_cancels;
        return SG::Verdict::Cancel;
    }
    R::FName cur{};
    if (ReadName(c.object, cur)) {
        g_saved.push_back(cur);
        WriteName(c.object, g_swapName);
    }
    return SG::Verdict::Run;
}

void OnPost(const SG::Call& c) {
    if (c.object != g_target || g_mode != Mode::Swap) return;
    ++g_post;
    R::FName cur{};
    if (ReadName(c.object, cur)) g_bodySaw = NameText(cur);
    if (!g_saved.empty()) {
        WriteName(c.object, g_saved.back());
        g_saved.pop_back();
    }
    if (g_reenter) {
        g_reenter = false;
        g_innerRan = PosterPaint();   // through ProcessEvent into the same PRE, with the host's name back in `filename`
    }
}

// The "tex" read against what it was: "unchanged" (the appended texture still), "null" or "changed".
std::string Against(const PosterInfo& p) {
    void* tex = nullptr;
    if (!PosterTex(tex)) return "UNMEASURABLE (K2_GetTextureParameterValue did not run)";
    return tex == p.appended ? "unchanged" : tex ? "changed" : "null";
}

R::FName MakeName(const wchar_t* text) { return ue_wrap::fname_utils::StringToFName(text); }

// poster_C's own picker apply: the Blueprint writes `filename` and calls setPoster by a local call.
bool BlueprintRoute(void* actor, const R::FName& name) {
    void* const fn = R::FindDispatchFunction(R::ClassOf(actor), L"intComs_texturePickerApply", nullptr);
    ue_wrap::ParamFrame f(fn);
    const int32_t off = fn ? R::FindParamOffset(fn, L"pickedFilename") : -1;
    if (!fn || !f.valid() || off < 0 || !f.data() || off + static_cast<int32_t>(sizeof(name)) > f.FrameSize()) return false;
    std::memcpy(static_cast<uint8_t*>(f.data()) + off, &name, sizeof(name));
    return ue_wrap::Call(actor, f);
}

void Cancel(const PosterInfo& p, const R::FName& unlisted, const R::FName& unlisted2) {
    // The body alone: no watch mode, a name no list holds.
    g_mode = Mode::Off;
    WriteName(p.actor, unlisted);
    PosterPaint();
    void* tex = nullptr;
    Fact("cp.gate.control.tex", "%s (the body alone, a name no list holds: what the cancel is saved from)",
         PosterTex(tex) ? TexClass(tex) : "UNMEASURABLE");
    WriteName(p.actor, p.name);
    PosterPaint();   // the appended texture back on the material

    g_mode = Mode::Cancel;
    const int cancels0 = g_cancels;
    WriteName(p.actor, unlisted);
    const bool ran = PosterPaint();
    Fact("cp.gate.cancel.tex", "%s (setPoster %s, %d cancel(s))", Against(p).c_str(), ran ? "ran" : "did not run", g_cancels - cancels0);

    // The Blueprint route, with the texture put back first so a cancel is a thing that can be read.
    g_mode = Mode::Off;
    WriteName(p.actor, p.name);
    PosterPaint();
    g_mode = Mode::Cancel;
    g_sawCall = false;
    g_lastCaller.clear();
    const int cancels1 = g_cancels;
    if (!BlueprintRoute(p.actor, unlisted2)) {
        Skipped("cp.gate.cancel.bproute", "poster_C's intComs_texturePickerApply did not run (not resolved, or the firewall absorbed it)");
        return;
    }
    R::FName after{};
    ReadName(p.actor, after);
    Fact("cp.gate.cancel.bproute", "%s (%d cancel(s); `filename` after is %s)", Against(p).c_str(), g_cancels - cancels1,
         NameText(after).c_str());
    if (!g_sawCall) Fact("cp.gate.cancel.bproute_caller", "none (the gate never saw setPoster on this route)");
    else if (g_lastCaller.empty()) Fact("cp.gate.cancel.bproute_caller", "none (setPoster arrived through ProcessEvent)");
    else Fact("cp.gate.cancel.bproute_caller", "%s (a Blueprint frame called setPoster)", g_lastCaller.c_str());
}

void Swap(const PosterInfo& p, const R::FName& host) {
    g_mode = Mode::Swap;
    g_swapName = p.name;
    g_saved.clear();
    PosterClearTex();
    WriteName(p.actor, host);
    const int pre0 = g_pre, post0 = g_post;
    const bool ran = PosterPaint();
    R::FName after{};
    ReadName(p.actor, after);
    void* tex = nullptr;
    Fact("cp.gate.swap.tex", "%s (setPoster %s, %d PRE, %d POST; the body saw `filename` = %s)",
         PosterTex(tex) ? TexClass(tex) : "UNMEASURABLE", ran ? "ran" : "did not run", g_pre - pre0, g_post - post0,
         g_bodySaw.empty() ? "?" : g_bodySaw.c_str());
    Fact("cp.gate.swap.after", "%s (%s)", NameText(after).c_str(), after.ComparisonIndex == host.ComparisonIndex && after.Number == host.Number ? "the host's name" : "NOT the host's name");
}

void Reenter(const PosterInfo& p, const R::FName& host) {
    g_mode = Mode::Swap;
    g_swapName = p.name;
    g_saved.clear();
    PosterClearTex();
    WriteName(p.actor, host);
    g_innerRan = false;
    g_reenter = true;
    const int pre0 = g_pre, post0 = g_post;
    const bool ran = PosterPaint();
    g_reenter = false;
    R::FName after{};
    ReadName(p.actor, after);
    void* tex = nullptr;
    const bool read = PosterTex(tex);
    std::string broke;
    auto add = [&](const std::string& s) { broke += (broke.empty() ? "" : "; ") + s; };
    if (!ran) add("the outer setPoster did not run");
    if (!g_innerRan) add("the repaint inside the POST did not run");
    if (g_pre - pre0 != 2) add(std::to_string(g_pre - pre0) + " PRE(s) instead of 2");
    if (g_post - post0 != 2) add(std::to_string(g_post - post0) + " POST(s) instead of 2");
    if (!g_saved.empty()) add(std::to_string(g_saved.size()) + " name(s) left unrestored");
    if (!(after.ComparisonIndex == host.ComparisonIndex && after.Number == host.Number)) add("`filename` after is " + NameText(after));
    if (!read) add("\"tex\" could not be read");
    else if (tex != p.appended) add(std::string("\"tex\" is ") + TexClass(tex));
    Fact("cp.gate.reenter", "%s", broke.empty() ? "ok" : broke.c_str());
}

void Legs() {
    const PosterInfo p = ThePoster();
    if (!p.actor || !p.appended || p.offFilename < 0 || p.name.ComparisonIndex == 0) {
        SkipGate("M3 left no poster painted from the appended texture");
        return;
    }
    g_target = p.actor;
    g_offFilename = p.offFilename;
    const R::FName unlisted = MakeName(L"cp_gate_unlisted.png"), unlisted2 = MakeName(L"cp_gate_unlisted2.png"),
                   host = MakeName(L"host_name.png");
    if (unlisted.ComparisonIndex == 0 || unlisted2.ComparisonIndex == 0 || host.ComparisonIndex == 0) {
        SkipGate("a probe name could not be made an FName");
        return;
    }
    Cancel(p, unlisted, unlisted2);
    Swap(p, host);
    Reenter(p, host);
    g_mode = Mode::Off;
}

void Release() {
    if (g_registered) SG::UnwatchName(kRowSetPoster, kTag, &OnPre, &OnPost);
    g_registered = false;
    if (g_held) SG::Release("custompic gate");
    g_held = false;
    g_target = nullptr;
}

}  // namespace

void SkipGate(const char* why) {
    for (const char* key : kOwed) Skipped(key, why);
}

int StepGate() {
    switch (g_ph) {
    case Ph::Install:
        SG::Acquire("custompic gate");
        g_held = true;
        g_registered = SG::WatchName(kRowSetPoster, kTag, &OnPre, &OnPost);
        SG::ResolvePendingNames();
        g_since = ::GetTickCount64();
        if (!g_registered) {
            SkipGate("the script gate refused the watch on poster_C::setPoster");
            Release();
            g_ph = Ph::Done;
            return 1;
        }
        g_ph = Ph::Settle;
        return 0;
    case Ph::Settle:
        SG::ResolvePendingNames();
        if (!SG::NameWatchSettled(kRowSetPoster, kTag)) {
            if (::GetTickCount64() - g_since <= kWaitMs) return 0;
            SkipGate("the watch on poster_C::setPoster did not settle within 30 s");
        } else if (!SG::NameWatchLive(kRowSetPoster, kTag)) {
            SkipGate("the watch on poster_C::setPoster settled dead (the gate logged why)");
        } else {
            g_ph = Ph::Run;
            return 0;
        }
        Release();
        g_ph = Ph::Done;
        return 1;
    case Ph::Run:
        Legs();
        Release();
        g_ph = Ph::Done;
        return 1;
    case Ph::Done:
        return 1;
    }
    return 1;
}

}  // namespace coop::dev::custompic_measure::detail

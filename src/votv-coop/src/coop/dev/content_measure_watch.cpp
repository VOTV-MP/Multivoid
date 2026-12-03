// coop/dev/content_measure_watch.cpp -- the measure drill's watch on whiteboard_C::makeTris.
//
// Seam: ue_wrap/core/script_gate (WatchName on a Declared row). makeTris is a Blueprint function the board's own
// ubergraph calls by a local call, which ProcessEvent never sees (docs/coop-dispatch-visibility.md), so the gate's loop
// detour is the one place its calls can be counted. The pre callback records the board's state members and the size
// parameter at the body's entry; `Call::fromOurCode` tells the drill's own reflected calls from the game's.

#include "content_measure_detail.h"

#include "ue_wrap/actors/whiteboard.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <algorithm>
#include <cstring>

UE_FACT_FN(kRowMakeTris, "dev.content_measure", L"whiteboard_C", L"makeTris", Declared);

namespace coop::dev::content_measure::detail {
namespace {

namespace SG = ue_wrap::script_gate;
namespace R  = ue_wrap::reflection;

constexpr int kWatchTag = 0x4D57;            // the watch's tag ("MW"): only this drill registers it
constexpr size_t kMaxSegs = 16384;      // a stroke is a few dozen; the cap keeps a runaway board from growing the list

std::vector<Seg> g_segs;
uint64_t g_ours = 0;
int g_frameCalls = 0;
int g_maxFrame = 0;
bool g_registered = false;
bool g_held = false;

SG::Verdict OnPre(const SG::Call& c) {
    static R::ParamOffset sSize{L"size"};
    Seg s{};
    s.board = c.object;
    s.ours = c.fromOurCode;
    const int32_t off = sSize.Of(c.function);
    if (off >= 0 && c.locals) std::memcpy(&s.size, c.locals + off, sizeof(s.size));
    WB::ReadState(c.object, s.st);
    if (g_segs.size() < kMaxSegs) g_segs.push_back(s);
    if (s.ours) ++g_ours;
    else ++g_frameCalls;
    return SG::Verdict::Run;
}

}  // namespace

bool InstallWatch() {
    if (g_registered) return true;
    SG::Acquire("content measure");
    g_held = true;
    g_registered = SG::WatchName(kRowMakeTris, kWatchTag, &OnPre, nullptr);
    g_segs.reserve(1024);
    SG::ResolvePendingNames();
    return g_registered;
}

bool WatchSettled() {
    SG::ResolvePendingNames();
    return !g_registered || SG::NameWatchSettled(kRowMakeTris, kWatchTag);
}

bool WatchLive() { return g_registered && SG::NameWatchLive(kRowMakeTris, kWatchTag); }

void RemoveWatch() {
    if (g_registered) SG::UnwatchName(kRowMakeTris, kWatchTag, &OnPre, nullptr);
    g_registered = false;
    if (g_held) SG::Release("content measure");
    g_held = false;
}

const std::vector<Seg>& Segs() { return g_segs; }

std::vector<Seg> SegsOf(void* board, bool ours) {
    std::vector<Seg> out;
    for (const Seg& s : g_segs)
        if (s.board == board && s.ours == ours) out.push_back(s);
    return out;
}

uint64_t OursCount() { return g_ours; }

void FoldFrame() {
    g_maxFrame = std::max(g_maxFrame, g_frameCalls);
    g_frameCalls = 0;
}

int MaxPerFrame() { return g_maxFrame; }

}  // namespace coop::dev::content_measure::detail

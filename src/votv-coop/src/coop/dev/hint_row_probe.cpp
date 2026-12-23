// coop/dev/hint_row_probe.cpp -- see coop/dev/hint_row_probe.h.

#include "coop/dev/hint_row_probe.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/ftext_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/world/world_singleton.h"

#include <chrono>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace coop::dev::hint_row_probe {
namespace {

namespace R = ue_wrap::reflection;
namespace U = ue_wrap::umg;

// The row's own arithmetic (ui_hint.begin): pos = kRight - (width + kPad).
constexpr float  kRight = 2048.f, kPad = 64.f;
constexpr float  kOffLimit = 8.f;      // a row this far right of its place was measured early
constexpr float  kSlid = 0.95f;        // the spring's value at which the row has arrived
constexpr double kSlowMs = 2000.0;
constexpr double kPeriodMs = 500.0;

struct Sample {
    float pos = 0, spring = 0, targ = 0, siz = 0;
    bool  resiz = false;
    float retainer = -1;   // the retainer's desired width now; -1: no reading
    float text = -1;       // the text block's desired width now; -1: no reading
    float slotX = 0;       // the canvas slot's position
    bool  slotRead = false;
};

struct Row {
    void*       ptr = nullptr;
    int32_t     idx = -1;
    int         n = 0;
    std::string text;
    double      firstMs = 0, loggedMs = 0, slidMs = -1;
    double      longestMs = 0;
    uint64_t    firstFrame = 0;
    uint32_t    frames = 0;
    float       settled = 0;   // the last width above zero
    bool        sawRetainer = false;
    bool        present = false;
    Sample      last;
};

std::vector<Row>         g_rows;
void*                    g_gamemode = nullptr;   // the world the panel was resolved in
ue_wrap::CachedObjRef    g_panel;
uint64_t                 g_frame = 0;
double                   g_prevMs = 0;
int                      g_next = 1;
int                      g_ok = 0, g_mismeasured = 0, g_slow = 0, g_unmeasured = 0;

bool Armed() {
    static const bool on = coop::config::ResolveFlag(::coop::config_registry::rows::hint_row_probe);
    return on;
}

double NowMs() {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

void* ObjectAt(void* obj, R::InstanceOffset& off) {
    const int32_t at = obj ? off.Of(obj) : -1;
    return at < 0 ? nullptr : *reinterpret_cast<void**>(static_cast<uint8_t*>(obj) + at);
}

float FloatAt(void* obj, R::InstanceOffset& off) {
    const int32_t at = off.Of(obj);
    float v = 0;
    if (at >= 0) std::memcpy(&v, static_cast<uint8_t*>(obj) + at, sizeof(v));
    return v;
}

// The game's hint panel of this world (gamemode.hints.verT_hinTs), or null.
void* Panel() {
    static R::InstanceOffset sHints{L"hints"}, sBox{L"verT_hinTs"};
    if (void* const p = g_panel.Get()) return p;
    void* const panel = ObjectAt(ObjectAt(g_gamemode, sHints), sBox);
    g_panel.Set(panel);
    return panel;
}

std::wstring TextOf(void* textBlock) {
    void* const fn = textBlock ? R::FindFunction(R::ClassOf(textBlock), L"GetText") : nullptr;
    if (!fn) return {};
    ue_wrap::ParamFrame f(fn);
    uint8_t text[ue_wrap::ftext_utils::kFTextSize] = {};
    if (!f.valid() || !ue_wrap::Call(textBlock, f) || !f.GetRaw(L"ReturnValue", text, static_cast<int32_t>(sizeof(text))))
        return {};
    return ue_wrap::ftext_utils::FTextToString(text);
}

bool SlotPosition(void* widget, float& x) {
    static R::InstanceOffset sSlot{L"Slot"};
    void* const slot = ObjectAt(widget, sSlot);
    static void* sGetPosition = nullptr;   // CanvasPanelSlot's, a native function
    if (slot && !sGetPosition) sGetPosition = R::FindFunction(R::ClassOf(slot), L"GetPosition");
    void* const fn = sGetPosition;
    if (!slot || !fn) return false;
    ue_wrap::ParamFrame f(fn);
    ue_wrap::FVector2D at{};
    if (!f.valid() || !ue_wrap::Call(slot, f) || !f.GetRaw(L"ReturnValue", &at, static_cast<int32_t>(sizeof(at))))
        return false;
    x = at.X;
    return true;
}

float DesiredWidth(void* widget) {
    ue_wrap::FVector2D size{};
    return widget && U::WidgetDesiredSize(widget, size) ? size.X : -1.f;
}

Sample ReadRow(void* row) {
    static R::InstanceOffset sPos{L"pos"}, sSpring{L"spring_X"}, sTarg{L"Targ_X"}, sSiz{L"siz"}, sCanv{L"canv"},
        sRetainer{L"RetainerBox_80"}, sText{L"Tex_infoTex"};
    static R::BoolOffset sResiz{L"resiz"};
    Sample s;
    s.pos = FloatAt(row, sPos);
    s.spring = FloatAt(row, sSpring);
    s.targ = FloatAt(row, sTarg);
    s.siz = FloatAt(row, sSiz);
    int32_t at = 0;
    uint8_t mask = 0;
    if (sResiz.Of(row, at, mask)) s.resiz = (static_cast<uint8_t*>(row)[at] & mask) != 0;
    s.retainer = DesiredWidth(ObjectAt(row, sRetainer));
    s.text = DesiredWidth(ObjectAt(row, sText));
    s.slotRead = SlotPosition(ObjectAt(row, sCanv), s.slotX);
    return s;
}

void LogState(const Row& r, const char* what, const Sample& s, double now, double dt) {
    UE_LOGI("hint-row: %d %s frame %llu t=%.0fms dt=%.1fms pos=%.1f spring=%.3f targ=%.2f siz=%.2f resiz=%d "
            "retainer=%.1f text=%.1f slotX=%.1f%s",
            r.n, what, static_cast<unsigned long long>(g_frame - r.firstFrame), now - r.firstMs, dt, s.pos, s.spring,
            s.targ, s.siz, s.resiz ? 1 : 0, s.retainer, s.text, s.slotX, s.slotRead ? "" : " (no slot)");
}

void Watch(Row& r, const Sample& s, double now, double dt) {
    ++r.frames;
    if (r.frames == 1) {
        LogState(r, "FIRST", s, now, dt);
        r.loggedMs = now;
    } else {
        if (dt > r.longestMs) r.longestMs = dt;
        if (s.pos != r.last.pos) {
            LogState(r, "POS", s, now, dt);
            UE_LOGI("hint-row: %d POS %.1f -> %.1f: it implies a width of %.1f; the retainer's is %.1f, which puts the "
                    "row at %.1f", r.n, r.last.pos, s.pos, kRight - kPad - s.pos, s.retainer, kRight - (s.retainer + kPad));
        }
        if (s.targ != r.last.targ) LogState(r, "TARG", s, now, dt);
    }
    if (!r.sawRetainer && s.retainer > 0) {
        r.sawRetainer = true;
        LogState(r, "RETAINER", s, now, dt);
    }
    if (r.slidMs < 0 && s.spring >= kSlid) {
        r.slidMs = now - r.firstMs;
        LogState(r, "SLID", s, now, dt);
    }
    if (now - r.loggedMs >= kPeriodMs) {
        r.loggedMs = now;
        LogState(r, "NOW", s, now, dt);
    }
    if (s.retainer > 0) r.settled = s.retainer;
    r.last = s;
}

// The row is gone (or its world): the summary, from what was read while it stood.
void Done(const Row& r) {
    const float pos = r.last.pos;
    const float right = kRight - (r.settled + kPad);
    const float off = pos - right;
    const float atMeasure = pos != 0 ? kRight - kPad - pos : 0.f;
    const double age = NowMs() - r.firstMs;
    const char* verdict;
    // A row gone before it arrived, and before it could be called slow, says nothing about its slide.
    if (pos == 0 || r.settled <= 0 || (r.slidMs < 0 && age <= kSlowMs)) {
        verdict = "UNMEASURED";
        ++g_unmeasured;
    } else if (off > kOffLimit) {
        verdict = "MISMEASURED";
        ++g_mismeasured;
    } else if (r.slidMs > kSlowMs || (r.slidMs < 0 && age > kSlowMs)) {
        verdict = "SLOW";
        ++g_slow;
    } else {
        verdict = "OK";
        ++g_ok;
    }
    UE_LOGI("hint-row: %d DONE text=\"%s\" pos=%.1f right=%.1f off=%.1f widthAtMeasure=%.1f settled=%.1f slideMs=%.0f "
            "longestFrameMs=%.1f frames=%u verdict=%s",
            r.n, r.text.c_str(), pos, right, off, atMeasure, r.settled, r.slidMs, r.longestMs, r.frames, verdict);
}

void DoneAll() {
    for (const Row& r : g_rows) Done(r);
    g_rows.clear();
}

}  // namespace

void Tick() {
    if (!Armed()) return;
    ++g_frame;
    const double now = NowMs();
    const double dt = g_prevMs > 0 ? now - g_prevMs : 0.0;
    g_prevMs = now;
    void* const gamemode = ue_wrap::world_singleton::Gamemode();
    if (gamemode != g_gamemode) {   // another world, or none: its rows are gone with it
        DoneAll();
        g_panel.Reset();
        g_gamemode = gamemode;
    }
    void* const panel = gamemode ? Panel() : nullptr;
    for (Row& r : g_rows) r.present = false;
    const int32_t count = panel ? U::ChildCount(panel) : 0;
    for (int32_t i = 0; i < count; ++i) {
        void* const widget = U::ChildAt(panel, i);
        if (!widget) continue;
        const int32_t idx = R::InternalIndexOf(widget);
        Row* row = nullptr;
        for (Row& r : g_rows)
            if (r.ptr == widget && r.idx == idx) row = &r;
        if (!row) {
            static R::InstanceOffset sText{L"Tex_infoTex"};
            Row fresh;
            fresh.ptr = widget;
            fresh.idx = idx;
            fresh.n = g_next++;
            fresh.text = ue_wrap::log::Text(TextOf(ObjectAt(widget, sText)));
            fresh.firstMs = now;
            fresh.firstFrame = g_frame;
            UE_LOGI("hint-row: %d SEEN \"%s\"", fresh.n, fresh.text.c_str());
            g_rows.push_back(fresh);
            row = &g_rows.back();
        }
        row->present = true;
        Watch(*row, ReadRow(widget), now, dt);
    }
    for (size_t i = 0; i < g_rows.size();) {
        if (g_rows[i].present) {
            ++i;
            continue;
        }
        UE_LOGI("hint-row: %d GONE after %.0fms", g_rows[i].n, now - g_rows[i].firstMs);
        Done(g_rows[i]);
        g_rows.erase(g_rows.begin() + static_cast<std::ptrdiff_t>(i));
    }
}

void OnSessionEnd() {
    if (!Armed()) return;
    DoneAll();
    if (g_ok + g_mismeasured + g_slow + g_unmeasured == 0) return;
    UE_LOGI("hint-row: TOTAL rows=%d OK=%d MISMEASURED=%d SLOW=%d UNMEASURED=%d",
            g_ok + g_mismeasured + g_slow + g_unmeasured, g_ok, g_mismeasured, g_slow, g_unmeasured);
    g_ok = g_mismeasured = g_slow = g_unmeasured = 0;
}

}  // namespace coop::dev::hint_row_probe

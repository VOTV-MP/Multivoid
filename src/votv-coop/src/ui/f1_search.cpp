// ui/f1_search.cpp -- see ui/f1_search.h.

#include "ui/f1_search.h"

#include "l10n/l10n.h"
#include "ue_wrap/core/log.h"
#include "ui/palette.h"
#include "ui/pane_state.h"

#include "imgui.h"

#include <cctype>
#include <cfloat>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace ui::f1_search {
namespace {

constexpr size_t kQueryMax = 64;
constexpr size_t kWordMax = 8;
constexpr size_t kWordLen = 32;
constexpr double kFlashSeconds = 1.0;
// Frames the target pane is drawn without calling Anchor before the arm is dropped: the pane's own layout settles over
// two, and an anchor a pane does not draw would otherwise wait for a later visit.
constexpr int kMissFrames = 3;
// Where in the pane the scroll puts the control: a quarter of the way down, so what follows it is in view too.
constexpr float kScrollRatio = 0.25f;

// ---- the index --------------------------------------------------------------------------------------------------

struct Reg {
    const Entry* table;
    size_t count;
    const char* asCat;
    Source source;
};

// A function-local static: a Registrar of another file may run before this file's own statics.
std::vector<Reg>& Registry() {
    static std::vector<Reg> r;
    return r;
}

std::vector<Entry> g_all;       // every registered entry, collected by the first search
bool               g_collected = false;

void Collect() {
    if (g_collected) return;
    g_collected = true;
    for (const Reg& r : Registry()) {
        for (size_t i = 0; i < r.count; ++i) {
            Entry e = r.table[i];
            if (r.asCat) e.cat = r.asCat;
            g_all.push_back(e);
        }
        if (r.source) r.source(g_all);
    }
    UE_LOGI("f1-search: %zu entries from %zu registrations", g_all.size(), Registry().size());
}

// ---- the match --------------------------------------------------------------------------------------------------

struct Words {
    char   w[kWordMax][kWordLen] = {};
    size_t n = 0;
};

// The query's words, lower-cased (ASCII only: a byte of another script is compared as it is). Words past the table's
// are not searched for.
Words Split(const char* text) {
    Words out;
    const char* p = text;
    while (*p && out.n < kWordMax) {
        while (*p && std::isspace(static_cast<unsigned char>(*p))) ++p;
        if (!*p) break;
        size_t len = 0;
        while (*p && !std::isspace(static_cast<unsigned char>(*p))) {
            if (len + 1 < kWordLen) out.w[out.n][len++] = static_cast<char>(std::tolower(static_cast<unsigned char>(*p)));
            ++p;
        }
        out.w[out.n][len] = '\0';
        ++out.n;
    }
    return out;
}

bool ContainsI(const char* hay, const char* needle) {
    if (!hay) return false;
    const size_t n = std::strlen(needle);
    if (n == 0) return true;
    for (; *hay; ++hay) {
        size_t k = 0;
        while (k < n && hay[k] && std::tolower(static_cast<unsigned char>(hay[k])) == static_cast<unsigned char>(needle[k])) ++k;
        if (k == n) return true;
    }
    return false;
}

const char* LabelOf(const Entry& e) { return e.ctx ? l10n::Tc(e.ctx, e.label) : l10n::T(e.label); }

bool Matches(const Entry& e, const Words& words) {
    const char* const label = LabelOf(e);
    const char* const help = e.help ? l10n::T(e.help) : nullptr;
    for (size_t i = 0; i < words.n; ++i) {
        const char* const w = words.w[i];
        if (!ContainsI(label, w) && !ContainsI(e.label, w) && !ContainsI(help, w) && !ContainsI(e.help, w) &&
            !ContainsI(e.keywords, w))
            return false;
    }
    return true;
}

bool HasText(const char* s) {
    for (; *s; ++s)
        if (!std::isspace(static_cast<unsigned char>(*s))) return true;
    return false;
}

// ---- the box and its results ------------------------------------------------------------------------------------

struct Hit {
    size_t entry;     // into g_all
    char   text[192]; // the row as drawn, built when the filter ran
    float  top = 0.0f;     // where the row starts below the first one, in the layout last measured
    float  height = 0.0f;  // the wrapped text's height in that layout
};

char             g_buf[kQueryMax] = {};     // the box's own buffer
char             g_query[kQueryMax] = {};   // the text the hits were built for
bool             g_valid = false;           // the hits are a pure function of the query, the entries and the offered set
unsigned         g_gen = 0;
std::vector<Hit> g_hits;
// The entries that say for themselves whether they are drawn, with the answer the hits were built on.
struct Asked {
    size_t entry;   // into g_all
    bool   shown;
};
std::vector<Asked> g_asked;

// The layout the rows' top and height were measured for: the wrap width, the row gap and the font. A row's height
// is its text wrapped, so it moves only when one of these does, and the rows are measured then, once, not per frame.
float g_measuredWrap = -1.0f;
float g_measuredGap = -1.0f;
float g_measuredFont = -1.0f;
float g_measuredTotal = 0.0f;   // the whole list's height in that layout

bool Offered(const std::vector<ui::dev_menu::PaneRef>& offered, const Entry& e) {
    for (const auto& p : offered)
        if (std::strcmp(p.cat, e.cat) == 0 && std::strcmp(p.sub, e.sub) == 0) return true;
    return false;
}

// An entry's own answer is another than the one the hits were built on: a right given or taken, a mode read, while the text
// stands. A handful of entries has one, and this runs only while the box holds text.
bool AnswerChanged() {
    for (const Asked& a : g_asked)
        if (g_all[a.entry].shown() != a.shown) return true;
    return false;
}

void Rebuild(const std::vector<ui::dev_menu::PaneRef>& offered, unsigned generation) {
    Collect();
    std::snprintf(g_query, sizeof(g_query), "%s", g_buf);
    g_gen = generation;
    g_valid = true;
    g_hits.clear();
    g_asked.clear();
    g_measuredWrap = -1.0f;   // the rows below are new: measure them on the next draw
    const Words words = Split(g_query);
    for (size_t i = 0; i < g_all.size(); ++i) {
        const Entry& e = g_all[i];
        if (!Offered(offered, e) || !Matches(e, words)) continue;
        if (e.shown) {
            const bool shown = e.shown();
            g_asked.push_back({i, shown});
            if (!shown) continue;
        }
        Hit h;
        h.entry = i;
        l10n::Fmt(h.text, sizeof(h.text), l10n::T("%1$s > %2$s: %3$s"), l10n::T(e.cat), l10n::T(e.sub), LabelOf(e));
        g_hits.push_back(h);
    }
}

// Measures every row for a wrap width: its wrapped height, and where it starts (the rows are as tall as their text, with
// the style's gap between). The draw then reads these and touches only the rows in view.
void Measure(float wrap, float gap, float font) {
    float y = 0.0f;
    for (Hit& h : g_hits) {
        h.top = y;
        h.height = ImGui::CalcTextSize(h.text, nullptr, false, wrap).y;
        y += h.height + gap;
    }
    g_measuredTotal = y > gap ? y - gap : 0.0f;
    g_measuredWrap = wrap;
    g_measuredGap = gap;
    g_measuredFont = font;
}

// ---- the landing ------------------------------------------------------------------------------------------------

enum class State : uint8_t { Idle, Seeking, Flashing };

State        g_state = State::Idle;
char         g_id[48] = {};
const char*  g_targetCat = nullptr;
const char*  g_targetSub = nullptr;
AnchorReport g_report;
double       g_flashStart = 0.0;
int          g_flashFrame = 0;
int          g_missFrames = 0;

void Arm(const Entry& e) {
    g_report = AnchorReport();
    g_missFrames = 0;
    g_targetCat = e.cat;
    g_targetSub = e.sub;
    if (!e.anchor) {
        g_state = State::Idle;      // the pane alone is the answer: nothing to wait for
        g_report.done = true;
        return;
    }
    std::snprintf(g_id, sizeof(g_id), "%s", e.anchor);
    g_state = State::Seeking;
}

// The click on a result, from a mouse or the drill. The box empties, so the nav tree is back with the pane selected.
void Pick(const Entry& e) {
    ui::dev_menu::RequestSelect(e.cat, e.sub);
    Arm(e);
    g_buf[0] = '\0';
}

void DrawFlash(const ImVec2& mn, const ImVec2& mx, double now) {
    const float fade = 1.0f - static_cast<float>((now - g_flashStart) / kFlashSeconds);
    if (fade <= 0.0f) return;
    ImVec4 edge = ui::palette::kAnchorFlash;
    ImVec4 wash = ui::palette::kAnchorFlash;
    edge.w *= fade;
    wash.w *= fade * 0.25f;
    const ImVec2 pad(3.0f, 2.0f);
    ImDrawList* const dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(ImVec2(mn.x - pad.x, mn.y - pad.y), ImVec2(mx.x + pad.x, mx.y + pad.y), ImGui::GetColorU32(wash), 3.0f);
    dl->AddRect(ImVec2(mn.x - pad.x, mn.y - pad.y), ImVec2(mx.x + pad.x, mx.y + pad.y), ImGui::GetColorU32(edge), 3.0f, 0, 2.0f);
}

void AnchorArmed(const char* id) {
    if (std::strcmp(id, g_id) != 0) return;
    const ImVec2 mn = ImGui::GetItemRectMin();
    const ImVec2 mx = ImGui::GetItemRectMax();
    const double now = ImGui::GetTime();
    if (g_state == State::Seeking) {
        // The scroll lands on the next frame, once this one's content size is known; the report of "in view" waits for it.
        ImGui::SetScrollHereY(kScrollRatio);
        g_state = State::Flashing;
        g_flashStart = now;
        g_flashFrame = ImGui::GetFrameCount();
        g_report.drawn = true;
    }
    if (now - g_flashStart >= kFlashSeconds) return;
    DrawFlash(mn, mx, now);
    g_report.flashed = true;
    if (ImGui::GetFrameCount() > g_flashFrame) {
        const ImVec2 wp = ImGui::GetWindowPos();
        const ImVec2 ws = ImGui::GetWindowSize();
        if (mn.y >= wp.y && mx.y <= wp.y + ws.y) g_report.inView = true;
    }
}

}  // namespace

Registrar::Registrar(const Entry* table, size_t count) { Registry().push_back({table, count, nullptr, nullptr}); }
Registrar::Registrar(const Entry* table, size_t count, const char* asCat) {
    Registry().push_back({table, count, asCat, nullptr});
}
Registrar::Registrar(Source source) { Registry().push_back({nullptr, 0, nullptr, source}); }

bool DrawBox() {
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::InputTextWithHint("##f1search", l10n::T("Search settings..."), g_buf, sizeof(g_buf));
    return HasText(g_buf);
}

void DrawResults(const std::vector<ui::dev_menu::PaneRef>& offered, unsigned generation) {
    if (!g_valid || generation != g_gen || std::strcmp(g_buf, g_query) != 0 || AnswerChanged()) Rebuild(offered, generation);
    if (g_hits.empty()) {
        ui::pane_state::PaneState(ui::pane_state::PaneKind::Empty, l10n::T("Nothing matches that."),
                                  l10n::T("Try fewer or shorter words."));
        return;
    }
    // A row wraps to the column: the selectable is as tall as the wrapped text, and the text is drawn over it. The
    // heights are measured when the layout changes, and only the rows in the child's view are drawn: a broad query
    // matches most of the index, and the rest of the rows are skipped by moving the cursor, as a clipper does.
    const float wrap = ImGui::GetContentRegionAvail().x;
    const float gap = ImGui::GetStyle().ItemSpacing.y;
    const float font = ImGui::GetFontSize();
    if (wrap != g_measuredWrap || gap != g_measuredGap || font != g_measuredFont) Measure(wrap, gap, font);
    const float listTop = ImGui::GetCursorPos().y;
    const float viewTop = ImGui::GetScrollY() - listTop;
    const float viewBottom = viewTop + ImGui::GetWindowHeight();
    size_t first = 0;   // the first row that ends at or below the view's top
    for (size_t hi = g_hits.size(); first < hi;) {
        const size_t mid = first + (hi - first) / 2;
        if (g_hits[mid].top + g_hits[mid].height < viewTop) first = mid + 1; else hi = mid;
    }
    for (size_t i = first; i < g_hits.size() && g_hits[i].top <= viewBottom; ++i) {
        const Hit& h = g_hits[i];
        ImGui::SetCursorPosY(listTop + h.top);
        const ImVec2 start = ImGui::GetCursorScreenPos();
        ImGui::PushID(static_cast<int>(i));
        const bool clicked = ImGui::Selectable("##result", false, 0, ImVec2(0.0f, h.height));
        ImGui::PopID();
        const ImVec2 after = ImGui::GetCursorScreenPos();
        ImGui::SetCursorScreenPos(start);
        ImGui::PushTextWrapPos(start.x + wrap);
        ImGui::TextUnformatted(h.text);
        ImGui::PopTextWrapPos();
        ImGui::SetCursorScreenPos(after);
        if (clicked) {
            Pick(g_all[h.entry]);
            return;   // the box is empty: the rows after this one belong to a query that is gone
        }
    }
    // The list's full height, so the child's scrollbar spans every row and not just the ones drawn.
    ImGui::SetCursorPosY(listTop + g_measuredTotal);
    ImGui::Dummy(ImVec2(0.0f, 0.0f));
}

void Anchor(const char* id) {
    if (g_state == State::Idle) return;
    AnchorArmed(id);
}

void EndFrame(const char* drawnCat, const char* drawnSub) {
    if (g_state == State::Idle) return;
    if (g_state == State::Flashing) {
        if (ImGui::GetTime() - g_flashStart >= kFlashSeconds) {
            g_state = State::Idle;
            g_report.done = true;
        }
        return;
    }
    if (drawnCat && drawnSub && std::strcmp(g_targetCat, drawnCat) == 0 && std::strcmp(g_targetSub, drawnSub) == 0 &&
        ++g_missFrames >= kMissFrames) {
        g_state = State::Idle;
        g_report.missed = true;
        g_report.done = true;
    }
}

void Cancel() {
    g_state = State::Idle;
}

void Type(const char* text) { std::snprintf(g_buf, sizeof(g_buf), "%s", text ? text : ""); }

bool ResultsFor(const char* text) { return g_valid && text && std::strcmp(g_query, text) == 0; }

namespace {

const Hit* FindHit(const char* sub, const char* anchor) {
    for (const Hit& h : g_hits) {
        const Entry& e = g_all[h.entry];
        if (e.anchor && std::strcmp(e.sub, sub) == 0 && std::strcmp(e.anchor, anchor) == 0) return &h;
    }
    return nullptr;
}

}  // namespace

bool HasResult(const char* sub, const char* anchor, const char** cat) {
    const Hit* const h = FindHit(sub, anchor);
    if (!h) return false;
    if (cat) *cat = g_all[h->entry].cat;
    return true;
}

bool Click(const char* sub, const char* anchor) {
    const Hit* const h = FindHit(sub, anchor);
    if (!h) return false;
    Pick(g_all[h->entry]);
    return true;
}

AnchorReport Report() { return g_report; }

bool DropEntry(const char* sub, const char* anchor) {
    Collect();
    bool dropped = false;
    for (size_t i = 0; i < g_all.size();) {
        const Entry& e = g_all[i];
        if (e.anchor && std::strcmp(e.sub, sub) == 0 && std::strcmp(e.anchor, anchor) == 0) {
            g_all.erase(g_all.begin() + static_cast<std::ptrdiff_t>(i));
            dropped = true;
        } else {
            ++i;
        }
    }
    g_valid = false;
    g_hits.clear();   // its rows name entries by index, and the index just moved
    return dropped;
}

}  // namespace ui::f1_search

// ui/chat/chat_rows.cpp -- see ui/chat/chat_rows.h.

#include "ui/chat/chat_rows.h"

#include "coop/comms/chat_feed.h"
#include "coop/comms/chat_tabs.h"
#include "coop/dev/chat_drill_native.h"
#include "ui/native_screen.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_values.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace ui::chat_rows {

Boxes g_boxes;
std::vector<Data> g_lines;
std::vector<uint64_t> g_keys;
std::vector<Row> g_history;
std::vector<Row> g_next;
std::vector<Row> g_live;
std::deque<Data> g_queue;
bool g_rebuilding = false;
bool g_oldTabShown = false;
int g_builtPeak = 0;

namespace {

namespace NS = ui::native_screen;
namespace U  = ue_wrap::umg;
namespace E  = ue_wrap::engine;
namespace P  = ue_wrap::profile;
namespace cl = ui::chat_line;
namespace feed = coop::chat_feed;
using ue_wrap::FVector2D;

constexpr float kWrapReservePx = 28.f;        // the insets and the scroll bar, taken off the width a line wraps at
constexpr unsigned kRowsPerLine = 16;
constexpr int   kBuildPerTick = 2;
constexpr uint8_t kCollapsed = 1, kHitTestInvisible = 3, kSelfHitTestInvisible = 4;

cl::Style StyleFor(const Data& d) {
    cl::Style s;
    s.px = static_cast<int>(std::lround(g_boxes.textPx));
    s.wrapPx = g_boxes.width - kWrapReservePx;
    s.maxRows = kRowsPerLine;
    s.rowAlign = NS::kLeft;
    const int body = static_cast<int>(d.bodyRgb ? d.bodyRgb : 0xECECECu);
    s.body = NS::Srgb((body >> 16) & 255, (body >> 8) & 255, body & 255, 245.f / 255.f);
    s.nick = d.nickLen ? NS::Srgb(static_cast<int>((d.nickArgb >> 16) & 255), static_cast<int>((d.nickArgb >> 8) & 255),
                                  static_cast<int>(d.nickArgb & 255))
                       : s.body;
    s.tag = NS::Srgb(150, 150, 150);
    return s;
}

void ReadHeight(Row& row) {
    FVector2D desired{};
    if (U::WidgetDesiredSize(row.box, desired)) row.height = desired.Y;
}

}  // namespace

void FillRow(Row& row, const Data& d) {
    if (!cl::Build(g_boxes.tree, row.box, d.tag, d.text, d.nickBegin, d.nickLen, StyleFor(d), false, row.built))
        UE_LOGW("chat_lines: a line of %zu bytes did not build (step %d)", d.text.size(), static_cast<int>(row.built.fault));
    U::ForceLayoutPrepass(row.box);
    ReadHeight(row);
    row.tag = d.tag;
}

void ReadHeights(std::vector<Row>& rows) {
    if (coop::dev::chat_drill_native::Disabled(coop::dev::chat_drill_native::Fix::Heights)) return;
    for (Row& row : rows)
        if (!row.hidden) ReadHeight(row);   // a hidden row is not laid out
}

namespace {

// A row for `d` at the end of `parent`, pushed to `rows`.
void AddRow(void* parent, const Data& d, std::vector<Row>& rows) {
    Row row;
    row.key = d.key;
    row.box = NS::Spawn(P::name::VerticalBoxClass, g_boxes.tree);
    if (!row.box || !U::AddChild(parent, row.box)) {
        UE_LOGW("chat_lines: a row of %zu bytes did not attach", d.text.size());
        return;
    }
    E::SetWidgetVisibility(row.box, kHitTestInvisible);
    FillRow(row, d);
    rows.push_back(std::move(row));
}

}  // namespace

const Data* FindLine(uint64_t key) {
    for (const Data& d : g_lines)
        if (d.key == key) return &d;
    return nullptr;
}

namespace {

// `rows` is ascending by key.
bool Holds(const std::vector<Row>& rows, uint64_t key) {
    const auto it = std::lower_bound(rows.begin(), rows.end(), key, [](const Row& r, uint64_t k) { return r.key < k; });
    return it != rows.end() && it->key == key;
}

}  // namespace

void CollectLines(bool barOpen) {
    const coop::chat_tabs::Model& tabs = coop::chat_tabs::Now();
    size_t n = 0;
    feed::ForEachLine([&n, &tabs, barOpen](const feed::LineView& v) {
        // A shut chat shows every live line. In its channel's own tab a line has no tag: the history's always, a live
        // one while the bar is open.
        bool untagged = false;
        if (tabs.Drawn()) {
            const uint16_t tab = tabs.TabOf(v.channel);
            const bool open = tab == tabs.Open();
            if (!open && (!v.live || (barOpen && !v.passing))) return;
            untagged = open && tab != tabs.Main() && (!v.live || barOpen);
        }
        if (n == g_lines.size()) g_lines.emplace_back();
        Data& d = g_lines[n++];
        d.key = v.key;
        d.text.assign(v.text);
        d.nickBegin = v.nickBegin;
        d.nickLen = v.nickLen;
        d.nickArgb = v.nickArgb;
        d.bodyRgb = v.bodyRgb;
        d.live = v.live;
        d.tag.assign(untagged ? std::string_view{} : v.tag);
    });
    g_lines.resize(n);
    g_keys.clear();
    for (const Data& d : g_lines) g_keys.push_back(d.key);
    std::sort(g_keys.begin(), g_keys.end());
}

// The rows of lines the store no longer holds, out of `box`. The height taken out, for a pinned view.
float DropVanished(std::vector<Row>& rows, void* box) {
    float gone = 0.f;
    for (size_t i = 0; i < rows.size();) {
        if (std::binary_search(g_keys.begin(), g_keys.end(), rows[i].key)) { ++i; continue; }
        if (!coop::dev::chat_drill_native::Disabled(coop::dev::chat_drill_native::Fix::Heights)) ReadHeight(rows[i]);
        gone += rows[i].height;
        U::RemoveChild(box, rows[i].box);
        rows.erase(rows.begin() + static_cast<std::ptrdiff_t>(i));
    }
    return gone;
}

namespace {

// The waiting rows whose line the history holds now leave the live rows.
void DropHandedOver() {
    for (size_t i = 0; i < g_live.size();) {
        if (!g_live[i].waiting || !Holds(g_history, g_live[i].key)) { ++i; continue; }
        U::RemoveChild(g_boxes.live, g_live[i].box);
        g_live.erase(g_live.begin() + static_cast<std::ptrdiff_t>(i));
    }
}

}  // namespace

// The rebuilt box takes the old one's place.
void Swap() {
    U::RemoveChild(g_boxes.holder, g_boxes.history);
    g_boxes.history = g_boxes.next;
    g_boxes.next = nullptr;
    E::SetWidgetVisibility(g_boxes.history, kSelfHitTestInvisible);
    g_history = std::move(g_next);
    g_next.clear();
    g_rebuilding = false;
    g_oldTabShown = false;
    DropHandedOver();
}

void StartRebuild() {
    if (g_boxes.next) U::RemoveChild(g_boxes.holder, g_boxes.next);
    g_next.clear();
    g_queue.clear();
    g_rebuilding = false;
    g_boxes.next = NS::Spawn(P::name::VerticalBoxClass, g_boxes.tree);
    if (!g_boxes.next || !U::AddChild(g_boxes.holder, g_boxes.next)) {
        UE_LOGW("chat_lines: the history's second box did not attach");
        g_boxes.next = nullptr;
        g_oldTabShown = false;
        return;
    }
    E::SetWidgetVisibility(g_boxes.next, kCollapsed);
    g_rebuilding = true;
    for (const Data& d : g_lines)
        if (!d.live) g_queue.push_back(d);
    if (g_queue.empty()) Swap();
}

// A live row whose line retired: it moves into the history with its widgets when it is the history's newest and nothing
// is being built; otherwise it waits where it stands until the history holds its line.
void RetireRows() {
    for (size_t i = 0; i < g_live.size();) {
        Row& row = g_live[i];
        const Data* const d = row.waiting ? nullptr : FindLine(row.key);
        if (!d || d->live) { ++i; continue; }
        const bool newest = g_history.empty() || row.key > g_history.back().key;
        if (!g_rebuilding && !g_oldTabShown && g_queue.empty() && newest) {
            U::RemoveChild(g_boxes.live, row.box);
            U::AddChild(g_boxes.history, row.box);
            E::SetWidgetRenderOpacity(row.box, 1.f);
            row.alpha = 1.f;
            g_history.push_back(std::move(row));
            g_live.erase(g_live.begin() + static_cast<std::ptrdiff_t>(i));
            continue;
        }
        row.waiting = true;
        row.alpha = -1.f;
        ++i;
    }
}

// The retained lines the box being filled does not have yet. One that belongs before a built row starts a rebuild.
void QueueRetained() {
    const std::vector<Row>& built = g_rebuilding ? g_next : g_history;
    for (const Data& d : g_lines) {
        if (d.live || Holds(built, d.key)) continue;
        const auto at = std::lower_bound(g_queue.begin(), g_queue.end(), d.key,
                                         [](const Data& q, uint64_t k) { return q.key < k; });
        if (at != g_queue.end() && at->key == d.key) continue;
        if (!built.empty() && d.key < built.back().key) {
            StartRebuild();
            return;
        }
        g_queue.insert(at, d);
    }
}

void RetagLiveRows() {
    for (Row& row : g_live)
        if (const Data* const d = FindLine(row.key); d && d->tag != row.tag) FillRow(row, *d);
}

// A line the bar's state or a tab lets back in may be older than a row that stands: from the first such line on, each
// row that stands is moved to the end, behind it, with its widgets.
void AddLiveRows() {
    bool gap = false;
    for (const Data& d : g_lines) {
        if (!d.live) continue;
        const auto at = std::find_if(g_live.begin(), g_live.end(), [&d](const Row& r) { return r.key == d.key; });
        if (at == g_live.end()) {
            AddRow(g_boxes.live, d, g_live);
            gap = true;
        } else if (gap) {
            U::RemoveChild(g_boxes.live, at->box);
            U::AddChild(g_boxes.live, at->box);
            std::rotate(at, at + 1, g_live.end());
        }
    }
}

bool FeedQueue() {
    // A drill's red arm lifts the limit.
    const bool all = coop::dev::chat_drill_native::Disabled(coop::dev::chat_drill_native::Fix::Spread);
    int built = 0;
    bool added = false;
    for (; (all || built < kBuildPerTick) && !g_queue.empty(); ++built) {
        const Data d = std::move(g_queue.front());
        g_queue.pop_front();
        AddRow(g_rebuilding ? g_boxes.next : g_boxes.history, d, g_rebuilding ? g_next : g_history);
        added = true;
    }
    g_builtPeak = std::max(g_builtPeak, built);
    if (!added) return false;
    if (g_rebuilding) {
        if (!g_queue.empty()) return false;
        Swap();
        return true;
    }
    DropHandedOver();
    return true;
}

}  // namespace ui::chat_rows

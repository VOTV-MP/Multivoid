// ui/chat/chat_lines.cpp -- see ui/chat/chat_lines.h.
//
// The tree: at the screen's left, a box of the open height whose bottom is half way down; in it a fill and the game's frame,
// then a scroll box at the bottom that grows with its content up to that height. The scroll box holds the history, inside a
// holder that never moves, above the live rows. A row is one line built by ui/chat_line, and keeps its widgets when it
// retires from the live rows into the newest end of the history. The history is built two rows a tick, open or shut, so
// opening builds nothing. A line that belongs before a built one, a new size, emoji table or tree fill a second box, which
// takes the first one's place when it is whole.

#include "ui/chat/chat_lines.h"

#include "coop/comms/chat_feed.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ui/chat_line.h"
#include "ui/native_screen.h"
#include "ui/native_surface.h"
#include "ui/pause_menu_state.h"
#include "ue_wrap/chat/emoji_brush.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/size_box_limits.h"
#include "ue_wrap/engine/slate_brush.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"
#include "ue_wrap/engine/widget_pixels.h"
#include "ue_wrap/engine/widget_values.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <deque>
#include <string>
#include <utility>
#include <vector>

namespace ui::chat_lines {
namespace {

namespace NS = ui::native_screen;
namespace SF = ui::native_surface;
namespace SB = ue_wrap::slate_brush;
namespace U  = ue_wrap::umg;
namespace E  = ue_wrap::engine;
namespace P  = ue_wrap::profile;
namespace WC = ue_wrap::widget_click;
namespace CE = ue_wrap::chat_emoji;
namespace cl = ui::chat_line;
namespace feed = coop::chat_feed;
namespace CF = coop::config;
namespace CR = coop::config_registry;
using ue_wrap::FVector2D;

constexpr int   kZOrder = 900;                // under the typing bar and the dialogs
constexpr float kGapPx = 14.f;                // to the screen's left edge, and above the history's top
constexpr float kMaxWidthPx = 640.f;
constexpr float kWidthFrac = 0.42f;           // of the screen
constexpr float kHeightFrac = 2.f / 3.f;      // the open height, of the run from the bottom edge to the screen's top
constexpr float kBaseTextPx = 14.f;           // times the player's chat text size
constexpr float kInsetLeft = 10.f, kInsetTop = 6.f, kInsetRight = 4.f, kInsetBottom = 6.f;
constexpr float kWrapReservePx = 28.f;        // the insets and the scroll bar, taken off the width a line wraps at
constexpr unsigned kRowsPerLine = 16;
constexpr int   kBuildPerTick = 2;
constexpr float kFillAlpha = 0.65f;
constexpr float kAlphaStep = 0.01f;
constexpr uint8_t kVisible = 0, kCollapsed = 1, kHitTestInvisible = 3, kSelfHitTestInvisible = 4;

std::wstring W(const char* s) { return coop::text::FromUtf8Lossy(s); }

// One line of the store, copied so it can be built after the walk.
struct Data {
    uint64_t    key = 0;
    std::string text;
    uint8_t     nickBegin = 0, nickLen = 0;
    uint32_t    nickArgb = 0;
    bool        action = false, live = false;
};

struct Row {
    uint64_t  key = 0;
    void*     box = nullptr;      // the VerticalBox the line is built into
    cl::Built built;
    float     height = 0.f;
    float     alpha = -1.f;       // last written
    bool      waiting = false;    // retired, standing with the live rows until the history holds its line
    bool      hidden = false;
};

struct Tree {
    SF::Handle surface;
    void* root = nullptr;
    void* tree = nullptr;         // the outer of every piece
    void* sizeBox = nullptr;      // the open height
    void* stack = nullptr;
    void* fill = nullptr;
    void* frame = nullptr;
    void* cap = nullptr;          // the scroll box's most height
    void* scroll = nullptr;
    void* holder = nullptr;       // the history box stands in it
    void* history = nullptr;
    void* next = nullptr;         // the box a rebuild fills
    void* live = nullptr;
    void* more = nullptr;         // "new messages below"
};

struct Metrics {
    float size = 0.f;             // the chat text size
    float width = 0.f, height = 0.f;
};

Tree g_tree;                      // game thread, as all below
Metrics g_metrics;
float g_size = 0.f;               // the chat text size as last read from its row; 0 = to be read
std::vector<Data> g_lines;        // the store at the last sync: the retained tier by key, then the live tier by birth
std::vector<uint64_t> g_keys;     // its keys, sorted
std::vector<Row> g_history;       // ascending by key
std::vector<Row> g_next;          // a rebuild's, ascending by key
std::vector<Row> g_live;          // birth order
std::deque<Data> g_queue;         // the history lines to build, ascending by key
cl::Budget g_budget;
bool g_listening = false;
bool g_brushesSettled = false;
bool g_dirty = true;
bool g_newTree = false;
bool g_rebuilding = false;
uint32_t g_seenRevision = 0, g_seenEpoch = 0, g_seenBrush = 0;

bool g_open = false, g_appliedOpen = false;
bool g_paused = false, g_appliedPaused = false;
float g_reveal = 0.f, g_rampFrom = 0.f, g_rampTo = 0.f, g_appliedReveal = -1.f;
int64_t g_rampStart = 0;
bool g_openLogged = false;
int64_t g_openedAtMs = 0;

bool g_pinned = false;
float g_offset = 0.f;             // the scroll offset while pinned
uint64_t g_newestKey = 0;         // of the store
uint64_t g_pinNewest = 0;         // the newest key when the view was pinned
bool g_moreShown = false;
bool g_animShown = false;
bool g_viewMoved = false;         // a scroll: other animated rows may have come into view
// The ticks left on which the screen's size is read again after the window changed: the engine resizes its viewport at its
// next paint, after the window's message, and nothing says when, so this count is the one clock here.
int g_resizeTicks = 0;
constexpr int kResizeTicks = 3;

int64_t NowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

bool HaveTree() { return g_tree.surface.valid(); }
float TextPx() { return kBaseTextPx * g_metrics.size; }
float ViewMaxPx() { return std::max(0.f, g_metrics.height - kInsetTop - kInsetBottom); }

void FollowEnd() {
    if (!g_pinned && g_tree.scroll) U::ScrollToEnd(g_tree.scroll);
}

void ShowMore() {
    const bool want = g_pinned && g_newestKey > g_pinNewest;
    if (want == g_moreShown || !g_tree.more) return;
    g_moreShown = want;
    E::SetWidgetVisibility(g_tree.more, want ? kHitTestInvisible : kCollapsed);
}

// While pinned the store keeps what is being read.
void SetPinned(bool pinned) {
    if (pinned == g_pinned) return;
    g_pinned = pinned;
    g_pinNewest = g_newestKey;
    feed::SetRetentionFrozen(pinned);
    UE_LOGI("chat_lines: %s", pinned ? "PINNED (paged back; retention frozen)" : "FOLLOW (retention live)");
    ShowMore();
}

// The wheel and the scroll bar: the box says where they took it.
void OnUserScrolled(void* widget, void* params) {
    if (widget != g_tree.scroll || !params || !g_open) return;
    const float offset = *static_cast<const float*>(params);
    float end = 0.f;
    if (!U::ScrollOffsetOfEnd(g_tree.scroll, end)) return;
    g_offset = offset;
    SetPinned(offset < end - 1.f);
    g_viewMoved = true;
}

// The widgets went with the surface or are about to: every pointer and every row is dropped.
void Forget() {
    if (g_tree.scroll) WC::Unbind(g_tree.scroll);
    g_tree = Tree{};
    g_history.clear();
    g_next.clear();
    g_live.clear();
    g_queue.clear();
    g_rebuilding = false;
    g_moreShown = false;
    g_animShown = false;
    g_viewMoved = false;
    SetPinned(false);
    g_offset = 0.f;
    g_reveal = g_rampFrom = g_rampTo = 0.f;
    g_appliedReveal = -1.f;
    g_appliedOpen = false;
    g_appliedPaused = false;
    g_openLogged = false;
    g_dirty = true;
}

void OnReleased() { Forget(); }
void OnReady() { g_dirty = true; }
void OnSizeChanged() {
    g_size = 0.f;
    g_dirty = true;
}

// The chat text size. Its row is read from the ini file once, and again after a set; the subscription comes before the
// read, and a second one is a no-op.
float ChatSize() {
    if (g_size <= 0.f) {
        CF::Subscribe(CR::rows::ui_chat_size, &OnSizeChanged);
        g_size = CF::ResolveFloat(CR::rows::ui_chat_size);
    }
    return g_size;
}

bool ReadMetrics(Metrics& out) {
    FVector2D pixels{};
    float scale = 0.f;
    if (!E::GetViewportSize(pixels) || !U::ViewportScale(E::GetWorldContext(), scale) || scale <= 0.f) return false;
    out.size = ChatSize();
    out.width = std::min(pixels.X / scale * kWidthFrac, kMaxWidthPx);
    out.height = std::max(0.f, (pixels.Y / scale * 0.5f - kGapPx) * kHeightFrac);
    return true;
}

void SetOverlayAlign(void* widget, uint8_t h, uint8_t v) {
    U::SetSlotAlign(NS::SlotOf(widget), P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, h, v);
}

void PadOverlaySlot(void* widget, float l, float t, float r, float b) {
    NS::SetSlotPadding(NS::SlotOf(widget), P::off::UOverlaySlot_Padding, l, t, r, b);
}

// The dim strip at the foot of the frame, at the current text size, in place of the one before it.
void BuildMore() {
    if (g_tree.more) U::RemoveChild(g_tree.stack, g_tree.more);
    g_moreShown = false;
    void* const more = NS::Spawn(L"Overlay", g_tree.tree);
    void* const back = more ? NS::Spawn(L"Image", g_tree.tree) : nullptr;
    g_tree.more = nullptr;
    if (!back || !U::AddChild(g_tree.stack, more)) {
        UE_LOGW("chat_lines: the new-messages strip did not build");
        return;
    }
    U::SetImageTintRaw(back, ue_wrap::FLinearColor{0.f, 0.f, 0.f, kFillAlpha});
    U::AddChild(more, back);
    SetOverlayAlign(back, NS::kFill, NS::kFill);
    if (void* const text = NS::AddText(more, W(l10n::T("new messages below")).c_str(),
                                       static_cast<int32_t>(std::lround(TextPx())), NS::Dim(), NS::kJustCenter, 0.f))
        SetOverlayAlign(text, NS::kFill, NS::kCenter);
    SetOverlayAlign(more, NS::kFill, NS::kBottom);
    PadOverlaySlot(more, 2.f, 0.f, 2.f, 2.f);
    E::SetWidgetVisibility(more, kCollapsed);
    g_tree.more = more;
    ShowMore();
}

void ApplySize() {
    U::SetSizeBoxWidth(g_tree.sizeBox, g_metrics.width);
    U::SetSizeBoxHeight(g_tree.sizeBox, g_metrics.height);
    U::SetSizeBoxMaxHeight(g_tree.cap, ViewMaxPx());
    BuildMore();
}

bool BuildTree() {
    SB::Art art;
    const bool haveArt = SB::LoadArt(art);
    if (!haveArt) UE_LOGW("chat_lines: the game's brushes did not load (named above) -- the history has no frame");

    void* root = nullptr;
    void* ovl = nullptr;
    if (!NS::SpawnTreeRoot(E::GetWorldContext(), root, ovl)) return false;
    void* const tree = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(root) + P::off::UUserWidget_WidgetTree);
    void* const canvas = NS::Spawn(L"CanvasPanel", tree);
    void* const size = NS::Spawn(L"SizeBox", tree);
    void* const stack = NS::Spawn(L"Overlay", tree);
    void* const fill = NS::Spawn(L"Image", tree);
    void* const frame = haveArt ? NS::Spawn(L"Image", tree) : nullptr;
    void* const cap = NS::Spawn(L"SizeBox", tree);
    void* const scroll = cap ? NS::SpawnScrollBox(cap, nullptr) : nullptr;
    void* const content = NS::Spawn(P::name::VerticalBoxClass, tree);
    void* const holder = NS::Spawn(P::name::VerticalBoxClass, tree);
    void* const history = NS::Spawn(P::name::VerticalBoxClass, tree);
    void* const live = NS::Spawn(P::name::VerticalBoxClass, tree);
    if (!canvas || !size || !stack || !fill || !scroll || !content || !holder || !history || !live) return false;

    U::AddChild(ovl, canvas);
    SetOverlayAlign(canvas, NS::kFill, NS::kFill);
    void* const slot = U::AddChild(canvas, size);
    const float anchors[4] = {0.f, 0.5f, 0.f, 0.5f};
    const float alignment[2] = {0.f, 1.f};          // the box's bottom-left corner stands on the anchor
    const float position[2] = {kGapPx, 0.f};
    const bool autoSize = true;
    if (!slot || !U::CallOneValue(slot, L"CanvasPanelSlot", L"SetAnchors", anchors, sizeof(anchors)) ||
        !U::CallOneValue(slot, L"CanvasPanelSlot", L"SetAlignment", alignment, sizeof(alignment)) ||
        !U::CallOneValue(slot, L"CanvasPanelSlot", L"SetPosition", position, sizeof(position)) ||
        !U::CallOneValue(slot, L"CanvasPanelSlot", L"SetAutoSize", &autoSize, sizeof(autoSize))) {
        UE_LOGW("chat_lines: the box could not be placed on the screen");
        return false;
    }
    U::SetContent(size, stack);
    U::SetImageTintRaw(fill, ue_wrap::FLinearColor{0.f, 0.f, 0.f, kFillAlpha});
    U::AddChild(stack, fill);
    SetOverlayAlign(fill, NS::kFill, NS::kFill);
    if (frame) {
        SB::SetImageBox(frame, art.border);
        U::AddChild(stack, frame);
        SetOverlayAlign(frame, NS::kFill, NS::kFill);
        E::SetWidgetVisibility(frame, kCollapsed);
    }
    U::AddChild(stack, cap);
    SetOverlayAlign(cap, NS::kFill, NS::kBottom);
    PadOverlaySlot(cap, kInsetLeft, kInsetTop, kInsetRight, kInsetBottom);
    U::SetContent(cap, scroll);
    U::AddChild(scroll, content);
    U::AddChild(content, holder);
    U::AddChild(content, live);
    U::AddChild(holder, history);
    for (void* w : {ovl, canvas, size, stack, cap, content, holder, history, live})
        E::SetWidgetVisibility(w, kSelfHitTestInvisible);
    E::SetWidgetVisibility(fill, kCollapsed);
    E::SetWidgetVisibility(holder, kCollapsed);
    E::SetWidgetVisibility(scroll, kHitTestInvisible);
    const uint8_t noBar = kCollapsed;
    U::CallOneValue(scroll, L"ScrollBox", L"SetScrollBarVisibility", &noBar, sizeof(noBar));
    if (!WC::BindDelegate(scroll, L"OnUserScrolled", &OnUserScrolled))
        UE_LOGW("chat_lines: the scroll event did not bind -- a wheeled view does not hold its place");

    g_tree.root = root;
    g_tree.tree = tree;
    g_tree.sizeBox = size;
    g_tree.stack = stack;
    g_tree.fill = fill;
    g_tree.frame = frame;
    g_tree.cap = cap;
    g_tree.scroll = scroll;
    g_tree.holder = holder;
    g_tree.history = history;
    g_tree.live = live;
    g_tree.surface = SF::Show(root, kZOrder, SF::Input::None, {nullptr, &OnReleased, false, false, kSelfHitTestInvisible});
    if (!g_tree.surface.valid()) {
        WC::Unbind(scroll);
        g_tree = Tree{};
        return false;
    }
    g_metrics = Metrics{};        // the first sync sizes the new tree and builds its rows
    g_newTree = true;
    return true;
}

cl::Style StyleFor(const Data& d) {
    cl::Style s;
    s.px = static_cast<int>(std::lround(TextPx()));
    s.emotePx = TextPx();
    s.wrapPx = g_metrics.width - kWrapReservePx;
    s.maxRows = kRowsPerLine;
    s.rowAlign = NS::kLeft;
    s.body = d.action ? NS::Srgb(255, 214, 80, 245.f / 255.f) : NS::Srgb(236, 236, 236, 245.f / 255.f);
    s.nick = d.nickLen ? NS::Srgb(static_cast<int>((d.nickArgb >> 16) & 255), static_cast<int>((d.nickArgb >> 8) & 255),
                                  static_cast<int>(d.nickArgb & 255))
                       : s.body;
    return s;
}

void FillRow(Row& row, const Data& d) {
    if (!cl::Build(g_tree.tree, row.box, d.text, d.nickBegin, d.nickLen, StyleFor(d), false, row.built))
        UE_LOGW("chat_lines: a line of %zu bytes did not build (step %d)", d.text.size(), static_cast<int>(row.built.fault));
    U::ForceLayoutPrepass(row.box);
    FVector2D desired{};
    row.height = U::WidgetDesiredSize(row.box, desired) ? desired.Y : 0.f;
}

// A row for `d` at the end of `parent`, pushed to `rows`.
void AddRow(void* parent, const Data& d, std::vector<Row>& rows) {
    Row row;
    row.key = d.key;
    row.box = NS::Spawn(P::name::VerticalBoxClass, g_tree.tree);
    if (!row.box || !U::AddChild(parent, row.box)) {
        UE_LOGW("chat_lines: a row of %zu bytes did not attach", d.text.size());
        return;
    }
    E::SetWidgetVisibility(row.box, kHitTestInvisible);
    FillRow(row, d);
    rows.push_back(std::move(row));
}

const Data* FindLine(uint64_t key) {
    for (const Data& d : g_lines)
        if (d.key == key) return &d;
    return nullptr;
}

// `rows` is ascending by key.
bool Holds(const std::vector<Row>& rows, uint64_t key) {
    const auto it = std::lower_bound(rows.begin(), rows.end(), key, [](const Row& r, uint64_t k) { return r.key < k; });
    return it != rows.end() && it->key == key;
}

void CollectLines() {
    size_t n = 0;
    feed::ForEachLine([&n](const feed::LineView& v) {
        if (n == g_lines.size()) g_lines.emplace_back();
        Data& d = g_lines[n++];
        d.key = v.key;
        d.text.assign(v.text);
        d.nickBegin = v.nickBegin;
        d.nickLen = v.nickLen;
        d.nickArgb = v.nickArgb;
        d.action = v.action;
        d.live = v.live;
    });
    g_lines.resize(n);
    g_keys.clear();
    for (const Data& d : g_lines) g_keys.push_back(d.key);
    std::sort(g_keys.begin(), g_keys.end());
    g_newestKey = g_keys.empty() ? 0 : g_keys.back();
}

// The rows of lines the store no longer holds, out of `box`. The height taken out, for a pinned view.
float DropVanished(std::vector<Row>& rows, void* box) {
    float gone = 0.f;
    for (size_t i = 0; i < rows.size();) {
        if (std::binary_search(g_keys.begin(), g_keys.end(), rows[i].key)) { ++i; continue; }
        U::RemoveChild(box, rows[i].box);
        gone += rows[i].height;
        rows.erase(rows.begin() + static_cast<std::ptrdiff_t>(i));
    }
    return gone;
}

// The waiting rows whose line the history holds now leave the live rows.
void DropHandedOver() {
    for (size_t i = 0; i < g_live.size();) {
        if (!g_live[i].waiting || !Holds(g_history, g_live[i].key)) { ++i; continue; }
        U::RemoveChild(g_tree.live, g_live[i].box);
        g_live.erase(g_live.begin() + static_cast<std::ptrdiff_t>(i));
    }
}

// The rebuilt box takes the old one's place.
void Swap() {
    U::RemoveChild(g_tree.holder, g_tree.history);
    g_tree.history = g_tree.next;
    g_tree.next = nullptr;
    E::SetWidgetVisibility(g_tree.history, kSelfHitTestInvisible);
    g_history = std::move(g_next);
    g_next.clear();
    g_rebuilding = false;
    DropHandedOver();
    FollowEnd();
}

void StartRebuild() {
    if (g_tree.next) U::RemoveChild(g_tree.holder, g_tree.next);
    g_next.clear();
    g_queue.clear();
    g_rebuilding = false;
    g_tree.next = NS::Spawn(P::name::VerticalBoxClass, g_tree.tree);
    if (!g_tree.next || !U::AddChild(g_tree.holder, g_tree.next)) {
        UE_LOGW("chat_lines: the history's second box did not attach");
        g_tree.next = nullptr;
        return;
    }
    E::SetWidgetVisibility(g_tree.next, kCollapsed);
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
        if (!g_rebuilding && g_queue.empty() && (g_history.empty() || row.key > g_history.back().key)) {
            U::RemoveChild(g_tree.live, row.box);
            U::AddChild(g_tree.history, row.box);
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

// New live lines are built at once.
void AddLiveRows() {
    for (const Data& d : g_lines) {
        if (!d.live) continue;
        const bool have = std::any_of(g_live.begin(), g_live.end(), [&d](const Row& r) { return r.key == d.key; });
        if (!have) AddRow(g_tree.live, d, g_live);
    }
}

void Seen(uint32_t revision, uint32_t epoch, uint32_t brush) {
    g_seenRevision = revision;
    g_seenEpoch = epoch;
    g_seenBrush = brush;
    g_dirty = false;
}

// The rows brought to the store. Leaves the state dirty while the surface is not on the screen yet.
void Sync(uint32_t revision, uint32_t epoch, uint32_t brush) {
    // A tree that is off the screen takes nothing: the state stays dirty, and the store is copied once it shows.
    if (HaveTree() && !SF::IsShown(g_tree.surface)) { g_dirty = true; return; }
    const bool newEpoch = epoch != g_seenEpoch;
    const bool newBrushes = brush != g_seenBrush;
    CollectLines();
    if (!HaveTree()) {
        if (g_lines.empty() && !g_open) { Seen(revision, epoch, brush); return; }
        if (!BuildTree()) { Seen(revision, epoch, brush); return; }   // the next change tries again
        if (!SF::IsShown(g_tree.surface)) { g_dirty = true; return; }
    }
    Metrics now;
    if (!ReadMetrics(now)) { g_dirty = true; return; }
    const bool resized = now.size != g_metrics.size || now.width != g_metrics.width || now.height != g_metrics.height;
    const bool restyle = resized || newBrushes || g_newTree;
    g_metrics = now;
    g_newTree = false;
    if (resized) ApplySize();

    if (newEpoch) {
        // The keys started again: no row is carried over.
        for (const Row& r : g_history) U::RemoveChild(g_tree.history, r.box);
        for (const Row& r : g_live) U::RemoveChild(g_tree.live, r.box);
        g_history.clear();
        g_live.clear();
        g_queue.clear();
        SetPinned(false);
    } else {
        const float gone = DropVanished(g_history, g_tree.history);
        DropVanished(g_next, g_tree.next);
        DropVanished(g_live, g_tree.live);
        for (auto it = g_queue.begin(); it != g_queue.end();)
            it = std::binary_search(g_keys.begin(), g_keys.end(), it->key) ? it + 1 : g_queue.erase(it);
        if (g_pinned && gone > 0.f) {     // the store drops its oldest, above the view
            g_offset = std::max(0.f, g_offset - gone);
            U::SetScrollOffset(g_tree.scroll, g_offset);
        }
    }

    RetireRows();
    if (restyle || (newEpoch && g_rebuilding)) {
        StartRebuild();
        // A waiting row keeps its look: the rebuild supplies its line.
        for (Row& r : g_live) {
            if (r.waiting) continue;
            if (const Data* const d = FindLine(r.key)) FillRow(r, *d);
        }
    } else {
        QueueRetained();
        if (g_rebuilding && g_queue.empty()) Swap();   // the lines it waited for are gone
    }
    AddLiveRows();
    ShowMore();
    FollowEnd();
    Seen(revision, epoch, brush);
}

void ApplyOpen() {
    if (g_appliedOpen == g_open) return;
    g_appliedOpen = g_open;
    E::SetWidgetVisibility(g_tree.scroll, g_open ? kVisible : kHitTestInvisible);
    const uint8_t bar = g_open ? kVisible : kCollapsed;
    U::CallOneValue(g_tree.scroll, L"ScrollBox", L"SetScrollBarVisibility", &bar, sizeof(bar));
    FollowEnd();
}

// One value, both ways, for the frame and the history, and the floor of every live row's opacity.
void StepReveal() {
    const float target = g_open ? 1.f : 0.f;
    if (target != g_rampTo) {
        g_rampFrom = g_reveal;
        g_rampTo = target;
        g_rampStart = NowMs();
    }
    if (g_reveal != g_rampTo) {
        const int64_t elapsed = NowMs() - g_rampStart;
        const auto span = static_cast<int64_t>(feed::kRevealMs);
        g_reveal = elapsed >= span ? g_rampTo
                                   : g_rampFrom + (g_rampTo - g_rampFrom) * static_cast<float>(elapsed) / static_cast<float>(span);
    }
    if (g_reveal != g_appliedReveal) {
        const bool was = g_appliedReveal > 0.f;
        const bool is = g_reveal > 0.f;
        g_appliedReveal = g_reveal;
        for (void* w : {g_tree.fill, g_tree.frame, g_tree.holder}) {
            if (!w) continue;
            E::SetWidgetRenderOpacity(w, g_reveal);
            if (was != is)
                E::SetWidgetVisibility(w, !is ? kCollapsed : w == g_tree.holder ? kSelfHitTestInvisible : kHitTestInvisible);
        }
        if (was != is) FollowEnd();
    }
    if (g_open && g_reveal >= 1.f && !g_openLogged) {
        g_openLogged = true;
        g_openedAtMs = NowMs();
        const auto live = std::count_if(g_lines.begin(), g_lines.end(), [](const Data& d) { return d.live; });
        UE_LOGI("chat_lines: reveal open -- history=%d live=%d", static_cast<int>(g_lines.size() - static_cast<size_t>(live)),
                static_cast<int>(live));
    }
}

void StepLiveAlpha() {
    for (Row& row : g_live) {
        const float a = row.waiting ? g_reveal : std::max(feed::LiveAlpha(row.key), g_reveal);
        if (std::fabs(a - row.alpha) > kAlphaStep || (a != row.alpha && (a <= 0.f || a >= 1.f))) {
            row.alpha = a;
            E::SetWidgetRenderOpacity(row.box, a);
        }
        const bool hidden = row.waiting && g_reveal <= 0.f;
        if (hidden != row.hidden) {
            row.hidden = hidden;
            E::SetWidgetVisibility(row.box, hidden ? kCollapsed : kHitTestInvisible);
        }
    }
}

void FeedQueue() {
    bool added = false;
    for (int i = 0; i < kBuildPerTick && !g_queue.empty(); ++i) {
        const Data d = std::move(g_queue.front());
        g_queue.pop_front();
        AddRow(g_rebuilding ? g_tree.next : g_tree.history, d, g_rebuilding ? g_next : g_history);
        added = true;
    }
    if (!added) return;
    if (g_rebuilding) {
        if (g_queue.empty()) Swap();
        return;
    }
    DropHandedOver();
    FollowEnd();
}

// The effects of the animated rows in view, newest first, from the chat's own budget.
void RunAnimations() {
    g_animShown = false;
    g_viewMoved = false;
    const bool history = g_reveal > 0.f;
    float total = 0.f;
    for (const Row& r : g_live)
        if (!r.hidden) total += r.height;
    if (history)
        for (const Row& r : g_history) total += r.height;
    const float top = g_pinned ? g_offset : std::max(0.f, total - ViewMaxPx());
    const float bottom = top + ViewMaxPx();
    float y = total;
    const auto run = [&](Row& r) {
        y -= r.height;
        if (r.built.anims.empty() || y >= bottom || y + r.height <= top) return;
        cl::RunEffects(r.built, TextPx(), g_budget);
        g_animShown = true;
    };
    for (auto it = g_live.rbegin(); it != g_live.rend(); ++it)
        if (!it->hidden) run(*it);
    if (!history) return;
    for (auto it = g_history.rbegin(); it != g_history.rend() && y > top; ++it) run(*it);
}

}  // namespace

void Tick() {
    UE_ASSERT_GAME_THREAD("chat_lines::Tick");
    if (!g_listening) {
        g_listening = true;
        SF::AddReadyListener(&OnReady);
    }
    if (!g_brushesSettled) g_brushesSettled = CE::BrushTable() != CE::BrushState::Idle;
    if (g_resizeTicks > 0) {
        --g_resizeTicks;
        g_dirty = true;
    }

    // The pause menu's state has no event: the whole root leaves the screen under it.
    g_paused = ui::pause_menu_state::IsPauseMenuOpen();
    if (g_tree.root && g_paused != g_appliedPaused) {
        g_appliedPaused = g_paused;
        E::SetWidgetVisibility(g_tree.root, g_paused ? kCollapsed : kSelfHitTestInvisible);
    }

    const uint32_t revision = feed::Revision();
    const uint32_t epoch = feed::Epoch();
    const uint32_t brush = CE::BrushRevision();
    const bool changed = g_dirty || revision != g_seenRevision || epoch != g_seenEpoch || brush != g_seenBrush;
    if (!changed && g_queue.empty() && !g_rebuilding && g_live.empty() && g_reveal == g_rampTo && !g_animShown &&
        !g_viewMoved)
        return;

    if (changed) Sync(revision, epoch, brush);
    if (!HaveTree() || !SF::IsShown(g_tree.surface) || g_metrics.width <= 0.f) return;
    ApplyOpen();
    StepReveal();
    StepLiveAlpha();
    FeedQueue();
    if (!g_paused) RunAnimations();   // under the pause menu nothing of the chat is drawn
}

void OnViewportResized() { g_resizeTicks = kResizeTicks; }

bool Held() { return HaveTree(); }

unsigned EffectPeak() { return g_budget.peak; }

bool MeasureWidth(float& out) {
    Metrics metrics;
    if (!ReadMetrics(metrics)) return false;
    out = metrics.width;
    return true;
}

void SetOpen(bool open) {
    if (open == g_open) return;
    g_open = open;
    g_dirty = true;
    if (open) return;
    SetPinned(false);       // the next opening starts at the newest line
    if (g_openLogged) UE_LOGI("chat_lines: reveal closed -- held %lld ms", static_cast<long long>(NowMs() - g_openedAtMs));
    g_openLogged = false;
}

void Page(int direction) {
    if (!g_open || !g_appliedOpen || !g_tree.scroll) return;
    float end = 0.f;
    if (!U::ScrollOffsetOfEnd(g_tree.scroll, end) || end <= 0.f) return;
    FVector2D view{};
    if (!U::WidgetLocalSize(g_tree.scroll, view)) return;
    float row = TextPx();
    if (!g_history.empty() && g_history.back().built.rows > 0)
        row = g_history.back().height / static_cast<float>(g_history.back().built.rows);
    const float page = std::max(row, view.Y - row);
    const float from = g_pinned ? g_offset : end;
    const float to = std::clamp(from + static_cast<float>(direction) * page, 0.f, end);
    g_offset = to;
    U::SetScrollOffset(g_tree.scroll, to);   // raises no event, so the pin is set here
    SetPinned(to < end - 1.f);
    FollowEnd();
    g_viewMoved = true;
}

}  // namespace ui::chat_lines

// coop/dev/chat_drill_native_view.cpp -- the native arm's legs over the lines: look, scroll, ttl and evict. See
// coop/dev/chat_drill_native.h.

#include "chat_drill_native_detail.h"

#include "coop/comms/chat_feed.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "harness/screenshot.h"
#include "ui/chat/chat_bar.h"
#include "ui/chat/chat_emoji_grid.h"
#include "ue_wrap/chat/emoji_brush.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_pixels.h"
#include "ue_wrap/engine/widget_state.h"

#include <windows.h>

#include <cmath>
#include <cstdlib>

namespace coop::dev::chat_drill_native::detail {
namespace {

namespace CF = coop::chat_feed;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace U  = ue_wrap::umg;
namespace CE = ue_wrap::chat_emoji;
using ui::chat_lines::DrillRow;
using ui::chat_lines::DrillView;

constexpr uint8_t kCollapsed = 1;
constexpr uint64_t kTtlWaitMs = 13000;      // past a live line's whole life: the thing the ttl leg measures
constexpr float kEmojiMinDiff = 8.f;        // the mean change of a channel an emoji's own rect must show when it is hidden

// A posted PageDown until the view follows the newest line again.
bool PageToEnd() {
    for (int i = 0; i < 60 && View().pinned; ++i)
        if (!Press(VK_NEXT)) return false;
    if (View().pinned) return Failed("no_unpin", "Page Down did not bring the view back to the newest line");
    return Frames(5);
}

// The first history row that starts inside the pinned view.
DrillRow RowAtTop(const Rows& rows, float offset) {
    float y = 0.f;
    for (const DrillRow& row : rows.history) {
        if (y >= offset) return row;
        y += row.height;
    }
    return {};
}

// The view as the engine lays it out beside the heights the chat reckons with.
void NoteLayout(const char* when) {
    Q([when] {
        const DrillView v = ui::chat_lines::ReadForDrill();
        void* const scroll = v.cap ? U::ChildAt(v.cap, 0) : nullptr;
        if (!scroll) return false;
        std::vector<DrillRow> history, live;
        ui::chat_lines::RowsForDrill(history, live);
        float at = -1.f, end = -1.f, capY = 0.f, capH = 0.f, sum = 0.f, liveSum = 0.f;
        ue_wrap::FVector2D view{}, box{}, desired{};
        U::ScrollOffset(scroll, at);
        U::ScrollOffsetOfEnd(scroll, end);
        U::WidgetLocalSize(scroll, view);
        U::WidgetLocalSize(v.history, box);
        U::WidgetDesiredSize(v.history, desired);
        const bool cap = PlaceOf(v.cap, capY, capH);
        int placed = 0, inside = 0;
        unsigned long long firstIn = 0, lastIn = 0;
        float firstY = 0.f, rowH = 0.f;
        for (const DrillRow& row : history) {
            sum += row.height;
            float y = 0.f, h = 0.f;
            if (!PlaceOf(row.box, y, h)) continue;
            ++placed;
            if (y + h <= capY || y >= capY + capH) continue;
            if (!inside++) { firstIn = row.key; firstY = y; rowH = h; }
            lastIn = row.key;
        }
        for (const DrillRow& row : live) liveSum += row.height;
        Note("layout %s: offset own %.2f engine %.2f, end %.2f, view %.2f tall, history box %.2f wants %.2f reckoned %.2f, live reckoned %.2f",
             when, static_cast<double>(v.offset), static_cast<double>(at), static_cast<double>(end), static_cast<double>(view.Y),
             static_cast<double>(box.Y), static_cast<double>(desired.Y), static_cast<double>(sum), static_cast<double>(liveSum));
        Note("layout %s: frame %s at %.1f, %.1f tall; of %zu rows %d have a place, %d in the view: %llu at %.1f (%.2f tall) to %llu", when,
             cap ? "stands" : "has no place", static_cast<double>(capY), static_cast<double>(capH), history.size(), placed, inside, firstIn,
             static_cast<double>(firstY), static_cast<double>(rowH), lastIn);
        return true;
    });
}

// Where the row at the top of the pinned view stands on the screen, once it stands still. A row has a place only after it was
// drawn there, some frames after the page that brought it: the first reading may find none, or the one before the page.
bool PlaceOfTopRow(const DrillRow& top, float offset, float& y) {
    float last = 0.f, h = 0.f;
    bool had = false;
    int reads = 0, missing = 0;
    const bool still = WithinFrames(60, [&] {
        float now = 0.f;
        ++reads;
        const bool has = PlaceOf(top.box, now, h);
        if (!has) ++missing;
        const bool same = has && had && std::fabs(now - last) < 0.1f;
        had = has;
        last = now;
        return same && reads > 5;
    });
    Note("the row at the top of the view: %d readings, %d without a place", reads, missing);
    NoteLayout("read");
    if (!still)
        return Invalid("the row at the top of the view has no still place on the screen (row %llu of height %.1f, box %s, view at %.1f)",
                       static_cast<unsigned long long>(top.key), static_cast<double>(top.height), top.box ? "built" : "none",
                       static_cast<double>(offset));
    y = last;
    return true;
}

float HeightOf(const Rows& rows) {
    float y = 0.f;
    for (const DrillRow& row : rows.history) y += row.height;
    return y;
}

const DrillRow* Find(const std::vector<DrillRow>& rows, uint64_t key) {
    for (const DrillRow& row : rows)
        if (row.key == key) return &row;
    return nullptr;
}

uint64_t NewestLive(const Rows& rows) {
    uint64_t key = 0;
    for (const DrillRow& row : rows.live)
        if (row.key > key) key = row.key;
    return key;
}

// The first Image under `widget`: an emoji of a built line. Game thread.
void* FindImage(void* widget, int depth) {
    if (!widget || depth > 6) return nullptr;
    if (R::NameEquals(R::NameOf(R::ClassOf(widget)), L"Image")) return widget;
    const int32_t n = U::ChildCount(widget);
    for (int32_t i = 0; i < n; ++i)
        if (void* const found = FindImage(U::ChildAt(widget, i), depth + 1)) return found;
    return nullptr;
}

struct Shot {
    std::vector<uint32_t> pixels;
    int width = 0, height = 0;
};

bool Take(Shot& out) {
    return Frames(4) && (harness::screenshot::CapturePixels(out.pixels, out.width, out.height) ||
                         Invalid("the window's pixels could not be read"));
}

// The mean absolute change of a colour channel over the rect, between two captures of one size.
float Diff(const Shot& a, const Shot& b, int x0, int y0, int x1, int y1) {
    uint64_t sum = 0, count = 0;
    for (int y = y0; y < y1 && y < a.height; ++y)
        for (int x = x0; x < x1 && x < a.width; ++x) {
            const uint32_t p = a.pixels[static_cast<size_t>(y) * a.width + x], q = b.pixels[static_cast<size_t>(y) * b.width + x];
            for (int shift = 0; shift < 24; shift += 8, ++count)
                sum += static_cast<uint64_t>(std::abs(static_cast<int>((p >> shift) & 255) - static_cast<int>((q >> shift) & 255)));
        }
    return count ? static_cast<float>(sum) / static_cast<float>(count) : 0.f;
}

// The emoji of the line `key` is drawn: its own rect changes when its Image is made clear, more than the picture changes by
// itself. The open chat's fill stands behind it, so the world moves it little.
bool EmojiIsDrawn(uint64_t key) {
    const Rows rows = ReadRows();
    const DrillRow* row = Find(rows.history, key);
    if (!row) row = Find(rows.live, key);
    if (!row) return Invalid("the line with the emoji has no row any more");
    void* image = nullptr;
    ue_wrap::FVector2D at{}, size{};
    Q([&] {
        image = FindImage(row->box, 0);
        return image && U::PixelRect(image, E::GetWorldContext(), at, size) && size.X >= 4.f && size.Y >= 4.f;
    });
    if (!image) return Failed("emoji_not_drawn", "a line with an emoji built no Image for it");
    if (size.X < 4.f) return Invalid("the emoji's place on the screen could not be read");
    const int x0 = static_cast<int>(at.X), y0 = static_cast<int>(at.Y);
    const int x1 = static_cast<int>(at.X + size.X), y1 = static_cast<int>(at.Y + size.Y);
    Shot first, second, hidden;
    if (!Take(first) || !Take(second)) return false;
    Q([&] { return E::SetWidgetRenderOpacity(image, 0.f); });
    const bool taken = Take(hidden);
    Q([&] { return E::SetWidgetRenderOpacity(image, 1.f); });
    if (!taken) return false;
    const float still = Diff(first, second, x0, y0, x1, y1), gone = Diff(second, hidden, x0, y0, x1, y1);
    Note("emoji rect %dx%d: changes by itself %.1f, with the image clear %.1f", x1 - x0, y1 - y0,
         static_cast<double>(still), static_cast<double>(gone));
    if (still * 3.f >= kEmojiMinDiff) return Invalid("the picture behind the emoji moves too much to judge it");
    if (gone < kEmojiMinDiff || gone < still * 3.f) return Failed("emoji_not_drawn", "the emoji's rect looks the same without it");
    return true;
}

void SetSize(float size) {
    Q([size] {
        char text[16];
        std::snprintf(text, sizeof text, "%.2f", static_cast<double>(size));
        coop::config::SetValue(::coop::config_registry::rows::ui_chat_size, text);
        return true;
    });
}

bool Picture(const wchar_t* file) {
    if (!Frames(8)) return false;
    harness::screenshot::CaptureNamed(file);
    return true;
}

// The keys of two of the look leg's own three lines; other lines may stand beside them.
struct LookKeys {
    uint64_t emoji = 0, action = 0;
};

// A line with an emoji among words, a player's line of an emoji alone, one with a coloured nick in a coloured line.
bool PushLookLines(LookKeys& keys) {
    keys = LookKeys{};
    return Q([&] {
        if (CE::Names().empty()) return false;
        const std::string emoji = "[native-drill] look :" + CE::Names().front() + ": emoji";
        const std::string nick = "Tester";
        const std::string alone = nick + ": :" + CE::Names().back() + ":";
        const std::string action = nick + " opened the drill's door";
        CF::Push(emoji, CF::Keep::History);
        CF::PushAction(alone, 0, static_cast<uint8_t>(nick.size()), 0xFF66CCFFu);
        CF::PushAction(action, 0, static_cast<uint8_t>(nick.size()), 0xFF66CCFFu, 0xE6D27Au);
        CF::ForEachLine([&](const CF::LineView& v) {
            if (v.text == emoji) keys.emoji = v.key;
            if (v.text == action) keys.action = v.key;
        });
        return keys.emoji != 0 && keys.action != 0;
    }) || Invalid("the look leg's lines could not be pushed: the emoji table is not up, or the store does not hold them");
}

bool Look() {
    static const float kSizes[] = {0.75f, 1.6f, 1.0f};
    static const wchar_t* const kLive[] = {L"chat_native_live_075.png", L"chat_native_live_160.png", L"chat_native_live_100.png"};
    LookKeys keys;
    for (int i = 0; i < 3; ++i) {
        Q([] { CF::Reset(); return true; });
        SetSize(kSizes[i]);
        if (!Frames(10) || !PushLookLines(keys)) return false;
        if (!WithinFrames(120, [&] {
                std::vector<DrillRow> history, live;
                ui::chat_lines::RowsForDrill(history, live);
                return Find(live, keys.emoji) && Find(live, keys.action);
            }))
            return Failed("not_built", "the look leg's lines were not built as live rows");
        if (!Picture(kLive[i])) return false;
    }
    if (!OpenBar() || !Picture(L"chat_native_open.png") || !EmojiIsDrawn(keys.emoji)) return false;
    if (!Click([] { return ui::chat_bar::EmojiButtonForDrill(); }, "the emoji button")) return false;
    if (!Picture(L"chat_native_picker.png")) return false;
    std::string name;
    bool open = false;
    Q([&] {
        name = CE::Names().front();
        open = ui::chat_emoji_grid::Shown();
        return true;
    });
    if (!open) return Failed("picker_not_open", "the emoji button opened no picker");
    ui::chat_bar::PickEmojiForDrill(name);
    if (!WithinFrames(60, [&] { return std::string(ui::chat_bar::ReadForDrill().line) == ":" + name + ": "; }))
        return Failed("pick", "the picked emoji did not reach the line");
    Q([&] { open = ui::chat_emoji_grid::Shown(); return true; });
    if (!open) return Failed("picker_closed", "the emoji picker went away after one pick");
    if (!CloseBar() || !OpenBar() || !Type(L"/") || !Picture(L"chat_native_command.png")) return false;
    return CloseBar();
}

}  // namespace

bool LegLook() {
    float size = 1.f;
    Q([&] { size = coop::config::ResolveFloat(::coop::config_registry::rows::ui_chat_size); return true; });
    const bool ok = Look();
    SetSize(size);
    return ok;
}

bool LegScroll() {
    Q([] { CF::Reset(); return true; });
    PushLines("scroll", CF::kMaxRetained + CF::kMaxLines);
    if (!WaitHistory(CF::kMaxRetained) || !OpenBar()) return false;
    if (!Press(VK_PRIOR)) return false;
    if (!WithinFrames(60, [] { return ui::chat_lines::ReadForDrill().pinned; }))
        return Failed("no_pin", "Page Up did not hold the view back");
    if (!PageToEnd()) return false;
    if (!Wheel([] { return ui::chat_lines::ReadForDrill().cap; }, true)) return false;
    if (!WithinFrames(60, [] { return ui::chat_lines::ReadForDrill().pinned; }))
        return Failed("wheel_no_pin", "a wheel step toward older lines did not hold the view");

    const DrillView before = View();
    const DrillRow top = RowAtTop(ReadRows(), before.offset);
    float y0 = 0.f, y1 = 0.f, h = 0.f;
    if (!PlaceOfTopRow(top, before.offset, y0)) return false;
    PushLines("new", 1);
    if (!Frames(15)) return false;
    bool strip = false;
    Q([&] {
        const auto shown = U::WidgetVisibility(ui::chat_lines::ReadForDrill().more);
        strip = shown && *shown != kCollapsed;
        return true;
    });
    if (!strip) return Failed("no_strip", "a new line under a held view showed no 'new messages below'");
    if (!ScreenY(top.box, y1, h)) return Invalid("the row at the top of the view lost its place on the screen");
    if (std::fabs(y1 - y0) > 1.f)
        return Failed("view_moved", "the held view moved %.1f units for a new line", static_cast<double>(y1 - y0));
    return PageToEnd() && CloseBar();
}

bool LegTtl() {
    if (!OpenBar()) return false;
    const uint64_t was = NewestLive(ReadRows());
    PushLines("ttl", 1);
    uint64_t key = 0;
    if (!WithinFrames(90, [&] {
            std::vector<DrillRow> history, live;
            ui::chat_lines::RowsForDrill(history, live);
            for (const DrillRow& row : live)
                if (row.key > was) key = row.key;
            return key != 0;
        }))
        return Invalid("the line pushed for the leg was not built as a live row");
    // The duration is the thing measured: the line's whole life, spent with the chat open.
    const uint64_t until = ::GetTickCount64() + kTtlWaitMs;
    if (!WaitUntil("a live line's life to pass with the chat open", [until] { return ::GetTickCount64() >= until; }))
        return false;
    const Rows open = ReadRows();
    const DrillRow* const stood = Find(open.live, key);
    if (!stood || stood->alpha < 1.f) return Failed("faded_open", "a live line faded or retired while the chat was open");
    if (!CloseBar()) return false;
    return WaitUntil("the line to fade after the chat closed", [key] {
        std::vector<DrillRow> history, live;
        ui::chat_lines::RowsForDrill(history, live);
        const DrillRow* const row = Find(live, key);
        return !row || row->alpha < 1.f;
    });
}

bool LegEvict() {
    Q([] {
        CF::Reset();
        CF::SetRetentionFrozen(true);
        return true;
    });
    PushLines("evict", CF::kMaxHeldLines + CF::kMaxLines);
    if (!WaitHistory(CF::kMaxHeldLines) || !OpenBar()) return false;
    NoteLayout("opened");
    const float middle = HeightOf(ReadRows()) / 2.f;
    for (int i = 0; i < 60; ++i) {
        const DrillView v = View();
        if (v.pinned && v.offset <= middle) break;
        if (!Press(VK_PRIOR)) return false;
        NoteLayout("paged");
    }
    const DrillView before = View();
    if (!before.pinned || before.offset > middle) return Invalid("the view could not be paged to the middle of the history");
    const Rows rows = ReadRows();
    ue_wrap::FVector2D laid{};
    if (!Q([&] { return U::WidgetDesiredSize(ui::chat_lines::ReadForDrill().history, laid); }) || laid.Y <= 0.f)
        return Invalid("the engine's own height of the history could not be read");
    if (std::fabs(laid.Y - HeightOf(rows)) > 1.f)
        return Failed("heights", "the chat reckons with a history %.1f units tall, the engine laid out %.1f", static_cast<double>(HeightOf(rows)),
                      static_cast<double>(laid.Y));
    const DrillRow top = RowAtTop(rows, before.offset);
    const uint64_t oldest = rows.history.front().key;
    float y0 = 0.f, y1 = 0.f, h = 0.f;
    if (!PlaceOfTopRow(top, before.offset, y0)) return false;
    PushLines("evict-new", 1);
    if (!WithinFrames(120, [oldest] {
            std::vector<DrillRow> history, live;
            ui::chat_lines::RowsForDrill(history, live);
            return !history.empty() && history.front().key != oldest;
        }))
        return Invalid("one more line at the full store evicted nothing");
    if (!Frames(10) || !ScreenY(top.box, y1, h)) return Invalid("the row at the top of the view lost its place on the screen");
    if (std::fabs(y1 - y0) > 1.f)
        return Failed("evict_moved", "the row at the top of the view moved %.1f units at an eviction", static_cast<double>(y1 - y0));
    return PageToEnd() && CloseBar();
}

}  // namespace coop::dev::chat_drill_native::detail

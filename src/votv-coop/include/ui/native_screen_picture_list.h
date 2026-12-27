// ui/native_screen_picture_list.h -- the kit's list of pictures that opens under a widget: an overlay popup of rows, each a
// 52x52 picture and a label, over a full-screen catcher that closes it. It knows nothing of what the pictures are: a row is a
// label and a UTexture2D (or none, which draws a dark tile), the pick is a callback. A heading row names the rows under it
// and a disabled row says something of one that cannot be picked: neither has a picture, a button or an event.
//
// The popup is its own viewport widget, above the menu and every screen, placed by the anchor widget's own rect. Hover and
// click arrive as bound delegates (ue_wrap/widget_click); the chosen row takes RowSel's fill and the pointer lights the frame
// and text, as every selectable box of the kit. Past kMaxVisibleRows rows the list scrolls, and opens scrolled to the chosen
// row. A click on a row, on the catcher outside the list, Escape, or a world change closes it. A pick or a close request is
// taken in Tick, never inside the dispatch of the click that asked: a widget is not taken down in the middle of its own event.
//
// One list is open at a time: opening a second closes the first. Game thread only.

#pragma once

#include "ue_wrap/core/gc_pin.h"
#include "ue_wrap/core/slot_id.h"
#include "ue_wrap/core/types.h"
#include "ui/native_keys.h"

#include <cstdint>
#include <string>
#include <vector>

namespace ui::native_screen {

class PictureList {
public:
    inline static constexpr int kMaxVisibleRows = 6;
    inline static constexpr float kPicturePx = 52.f;   // a row's picture, square; the row it opens under draws the same size

    struct Row {
        enum class Kind : uint8_t { Normal, Heading, Disabled };
        std::wstring label;
        void* texture = nullptr;   // a UTexture2D shown at kPicturePx, or null for a dark tile
        Kind kind = Kind::Normal;
    };

    // Called from Tick with the row picked (an index into the rows given to Open), after which the list closes.
    using PickFn = void (*)(int row, void* user);

    // Opens the list with its top-left under `anchor`'s bottom-left corner (moved up when it would run off the screen), as wide
    // as the anchor, at least kMinWidthPx. `selected` is the row drawn chosen, or -1. False, said, when the anchor has no
    // place on screen yet or a widget does not build; nothing is left open then.
    bool Open(void* anchor, const std::vector<Row>& rows, int selected, PickFn onPick, void* user);

    // The same under a rect given in viewport pixels from the top-left (the space of umg::PixelRect), for a caller that has no
    // widget to anchor to.
    bool OpenAt(const ue_wrap::FVector2D& topLeftPx, const ue_wrap::FVector2D& sizePx, const std::vector<Row>& rows, int selected,
                PickFn onPick, void* user);

    // The picture of a row that had none when the list opened, or a new one.
    void SetTexture(int row, void* texture);

    // Takes the popup down. Safe when it is not open.
    void Close();

    bool IsOpen() const { return open_; }

    // Once per game tick while open: a picked row's callback, a close asked by the catcher, Escape, a world change.
    void Tick();

    // A Normal row scrolled into view, when the list scrolls.
    void Reveal(int row);

    // The row's button, for a drill that posts a click; null when not open, out of range or not a Normal row.
    void* RowButton(int row) const;

    inline static constexpr float kMinWidthPx = 280.f;

private:
    struct Part {
        void* btn = nullptr;
        void* edge = nullptr;
        void* face = nullptr;
        void* label = nullptr;
        void* image = nullptr;
    };

    // The delegates' handlers: widget_click's catch carries no object, so they find the open list.
    static void OnClicked(void* widget, void* params);
    static void OnHovered(void* widget, void* params);
    static void OnUnhovered(void* widget, void* params);
    static void OnCatcher(void* widget, void* params);

    int  PartOf(void* widget) const;
    void Paint(int row);
    bool Build(const std::vector<Row>& rows, float widthSlate, float xSlate, float ySlate, float heightSlate);

    bool open_ = false;
    ue_wrap::GcPin root_;
    ue_wrap::reflection::SlotId rootIdx_;
    void* catcher_ = nullptr;
    void* scroll_ = nullptr;   // the rows' scroll box when there are more rows than fit, else null
    std::vector<Part> parts_;
    int selected_ = -1;
    int hovered_ = -1;
    int pendingPick_ = -1;
    bool closeAsked_ = false;
    PickFn onPick_ = nullptr;
    void* user_ = nullptr;
    ui::native_keys::EscapeEdge escape_;
};

}  // namespace ui::native_screen

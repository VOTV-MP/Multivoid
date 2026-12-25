// ui/native_window_frame.h -- the window of the game's "Attention" screen (the save screen's canvas_saveMessage in ui_saveSlots_C),
// as a frame any native window of ours is built in: a black scrim (half see-through unless the owner asks), a window filled
// with inst_uiBackground and framed by inst_uiBorder, a title band at least 60 high (font_ui 32, white, centred, wrapped at
// the window's width, its own inner frame), a content column under it, and plain
// 200x100 buttons whose tops sit 50 above the window's bottom edge, so only their lower half shows, hanging 50 below the frame.
// The window and the button row are two slots of one overlay: the row is the first slot, bottom-aligned, so the window paints
// over its upper half. The window's fill image is Visible, so it takes the pointer everywhere inside the window and the hidden
// half of a button is never hovered or pressed; the lower half, outside the window's rect, takes it. The owner fills `column`
// and adds its buttons into `buttonRow`, then gives `root` to ui/native_surface. A window of two panes has its body built
// here (Spec::twoPaneListWidth), and its owner fills the head and the panes instead of the column. The window's own lines are
// here too: a line of text, a check line and the framed band a check row stands in at the window's bottom. Game thread only.

#pragma once

#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/slate_brush.h"

#include <cstdint>
#include <optional>
#include <string>

namespace ui::native_window_frame {

constexpr float kFrameInsetPx = 4.f;    // the inner frames' inset from the window's edge (the title's frame, the body)
constexpr float kButtonGapPx = 16.f;    // between two buttons
constexpr float kMarkGapPx = 6.f;       // between a line's text and its (?)
constexpr float kMarkWidthPx = 32.f;    // the "(?)" at kBodyPx, rounded up
constexpr float kEndPx = 10.f;          // under the last line of a window's content, so the window's bottom edge keeps its room
constexpr int32_t kBodyPx = 16;         // the window's text size, and the (?) mark's
constexpr float kBodyMarginPx = 6.f;    // a message line's margin past the frame's inset, and a check line's right one
constexpr float kCheckGapPx = 8.f;      // above each check line, and between a check's parts
constexpr float kPaneGapPx = 6.f;       // between the two panes of a two-pane body
constexpr float kStatusPx = 24.f;       // the status line's height under a two-pane body

struct Spec {
    std::string title;                  // UTF-8
    int width = 800;                    // the window's width in Slate units (the Attention window's)
    int height = 0;                     // the window's height, the hanging buttons apart; 0: it follows the content
    // Above 0 the body is two framed panes, the list this wide and the details filling the rest, with a status line under
    // them. With a height the panes take what the title, the head and the status line leave.
    int twoPaneListWidth = 0;
    const char* tag = "";               // names the window in the frame's log lines
    // False builds the fill Inert, which a drill does to show that a click on the window then reaches the button under it.
    bool fillTakesPointer = true;
    float scrimAlpha = 0.5f;            // the black behind the window; 1 hides what is behind it
};

struct Frame {
    ue_wrap::slate_brush::Art art;      // the game's brushes; `haveArt` false: the window is drawn flat
    bool haveArt = false;
    void* root = nullptr;               // the UUserWidget (outer: the game instance), what ui/native_surface takes
    void* column = nullptr;             // the VerticalBox under the title band, for the owner's content
    void* buttonRow = nullptr;          // the HorizontalBox the buttons go into (AddButton)
    void* fill = nullptr;               // the window's fill image: its rect is the window's, and it takes every click inside it
    void* window = nullptr;             // the SizeBox around the window and its buttons: collapsed, only the scrim stays
    void* title = nullptr;              // the title's TextBlock, null when it did not spawn
    void* titleBand = nullptr;          // the band around it, as wide as the window: clipped, it cuts a word wider than itself
    // The two-pane body's parts, all null without Spec::twoPaneListWidth.
    void* head = nullptr;               // the VerticalBox above the panes, for the owner's tabs and search
    void* listPane = nullptr;           // the VerticalBox inside the left pane's frame
    void* detailPane = nullptr;         // the VerticalBox inside the right pane's frame
    void* listBox = nullptr;            // the left pane whole: collapsed, the details take the body's width
    void* status = nullptr;             // the status line's TextBlock, empty until the owner writes it
};

// Builds the scrim, the stack, the fill and border, the content column and the title band. False when a widget did not spawn
// or the fill could not be made Visible (logged); the window is then not shown. The tree is unreferenced until its root is shown.
bool Build(const Spec& spec, Frame& out);

// One plain button of the game's Attention window into `frame.buttonRow`: 200 wide at least (a long label widens it, with 16 of
// padding each side), 100 high, the label at the engine's default size 24 with a 25 top padding. `gapAfter` is the room kept to
// the next button's left. A button takes no keyboard focus: Space and Enter do not press it. Null when it did not spawn.
void* AddButton(const Frame& frame, const std::string& label, float gapAfter);
// Such a button live or disabled: a disabled one takes no click and its label is drawn dim. False when a write failed.
bool SetButtonEnabled(void* button, bool enabled);
// Such a button shown, or left out with the row closed up over its place. False when the write failed. ButtonShown: nullopt
// when the widget cannot be read.
bool SetButtonShown(void* button, bool shown);
std::optional<bool> ButtonShown(void* button);

// A "(?)" in `hbox`, centred on the line, kMarkGapPx from the text. The mark takes the pointer and hovering it shows `help`
// (UTF-8) through the widget's own tooltip. Null when it did not spawn.
void* AddHelpMark(void* hbox, const std::string& help);

// A line of the window's text in the VerticalBox `column`: wrapped, `sidePx` from each side and `above` under what is over
// it. Inert. Null when it did not spawn.
void* AddTextLine(void* column, const std::string& utf8, const ue_wrap::FLinearColor& colour, float sidePx, float above);

// The widest a text beside a check's picture or a (?) may be in a window `windowWidth` wide: those and the margins stay free.
float WrapWidth(int windowWidth);
// A text in `hbox` that takes the room of its content (an Auto slot) and wraps at `maxW`, so what sits after it in the row
// sits right after the text. `leftGap` is the padding before it. Returns the box around the text. Null when it did not spawn.
void* AddWrappedText(void* hbox, const std::string& text, int32_t px, const ue_wrap::FLinearColor& tone, uint8_t justify,
                     float maxW, float leftGap);

struct CheckLine {
    void* button = nullptr;   // what a click lands on (ue_wrap/engine/widget_click)
    void* image = nullptr;    // what ui/native_screen_rows' SetCheck paints
    void* label = nullptr;    // the label's TextBlock
};
// One check's line: [the game's checkbox picture, 32 px][label][(?) when `help` is set], at the left of the VerticalBox
// `column`, `above` px under what is over it and `below` px over what follows. False when a widget did not spawn.
bool AddCheckLine(void* column, const std::string& label, const std::string& help, bool on, float labelMaxW, float above,
                  float below, CheckLine& out);
// Such a line live or disabled: a disabled one takes no click and its label is drawn dim. False when a write failed.
bool SetCheckEnabled(const CheckLine& line, bool enabled);

// The framed band at the window's bottom, as the game's check row is: the inner frame over a column of lines, added into
// `frame.column` after the owner's content. Returns that column, for the check lines. Null when a widget did not spawn.
void* AddBottomBand(const Frame& frame);

// What the owner's own lines are made of. A container that is not a button: it takes no hit itself, the widgets under it still do.
void* Passive(void* container);
// A leaf that is not a button (image, text): it takes no hit.
void* Inert(void* leaf);
void CenterSlot(void* widget, uint8_t h, uint8_t v);
// One 9-slice image filling `overlay`, from `material`; with no material a flat tint (the assets did not load). Inert.
void* FillImage(void* overlay, void* material, const ue_wrap::FLinearColor& flat);
// The game's typeface on a text block that StyleTextBlock dressed; before the tree is shown, as the style is.
void Face(void* textBlock);

}  // namespace ui::native_window_frame

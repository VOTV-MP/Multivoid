// ui/native_screen.h -- the construction kit every native (UMG) coop screen is built from: a
// hand-built UUserWidget added as a child of ui_menu_C::switcher_widgets, reflection only, no
// Blueprint, no editor, no pak. It holds what a second native screen needs as is (the measured
// palette, the framed box, the styled text block, the window shell, the donor-cloned button, the
// cursor-to-widget-space conversion); a screen's own model, columns and selection state stay in the screen. One owner, or
// the copies drift. The measurements are in docs/votv-ui-style.md. Game thread only: every
// function spawns UObjects or calls UFunctions.

#pragma once

#include "ue_wrap/core/types.h"

#include <cstddef>
#include <cstdint>
#include <optional>

namespace ui::native_screen {

using ue_wrap::FLinearColor;

// The rendered width of one frame ring, in Slate units: the game's 9-slice inst_uiBorder draws a
// 2 px light band and a 2 px dark one per edge. Every distance that lines a nested frame up with
// its parent's is this, not the 2 px the flat fallback insets its fill by; spelling both as 2.f
// is how a second ring once merged into the first.
inline constexpr float kNativeRingPx = 4.f;

// The gap between neighbouring framed boxes of a list, in Slate units: with none, two adjacent
// frames read as one 4 px rule. The browser's rows and its master tabs both keep it.
inline constexpr float kListGapPx = 3.f;

// EHorizontalAlignment / EVerticalAlignment: Fill=0, Left=1 / Top=1, Center=2, Right=3 / Bottom=3.
inline constexpr uint8_t kFill = 0, kLeft = 1, kCenter = 2, kRight = 3;
inline constexpr uint8_t kTop = 1, kBottom = 3;
// ETextJustify: Left=0, Center=1, Right=2.
inline constexpr uint8_t kJustLeft = 0, kJustCenter = 1, kJustRight = 2;

// The palette is the game's own, sampled by histogram (docs/votv-ui-style.md, "The measured
// palette" and "Metrics"); each line below names the doc row it comes from. The table is designed,
// not accumulated, so a colour outside it is a mistake. Functions, not constants: the
// sRGB-to-linear conversion is not constexpr, and a header-inline const would mint a copy per
// TU.
FLinearColor Srgb(int r, int g, int b, float a = 1.f);

FLinearColor Panel();    // #1A1A1A window fill (Surfaces: window fill)
FLinearColor Border();   // #646464 the flat frame's grey, the inner band of a left or right edge
FLinearColor RowBg();    // #313131 row fill, normal (Surfaces)
FLinearColor RowSel();   // #4A2205 row fill, selected (dark amber, as main's browser selected): the fill, never the text (Surfaces)
FLinearColor Text();     // #FFFFFF body and labels, idle (Text)
FLinearColor Accent();   // #FF7C00 section header, in-row button, interactive label (Text)
FLinearColor BtnLabel(); // #FF8900 a standalone button's label (Text)
FLinearColor Hover();    // #FFFF00 hover: the whole hover treatment (Text)
FLinearColor Amber();    // #FFAA00 a sub-section's text (Metrics, Settings)
FLinearColor Dim();      // #FFFFFF at alpha 0.5, a save slot's date line (Metrics, pick list)
FLinearColor Bad();      // #FF0000 a destructive action (Text)
FLinearColor Good();     // #5CD06A what has been done: a worn skin's word, a made one's state
FLinearColor Black();    // #000000 text input fill (Surfaces)
FLinearColor Value();    // #FFBC00 a value: a fact's figure, a name box (Text)
FLinearColor Plain();    // #FFFFFF the tint that leaves a button's own brushes as authored (Metrics, Everywhere)
FLinearColor CardPicked(); // #4A2205 a picked pick-list card's body tint, the same dark amber (Metrics, pick list)

// A pointer field at a byte offset; null for a null base or a negative offset, so an unresolved
// offset reads as absent.
void* ReadPtr(void* base, int32_t off);

// The switcher's own child of a class: the way to obtain a donor (FindObjectByClass returns a
// different non-CDO instance whose fields read null).
void* SwitcherChild(void* switcher, const wchar_t* className);

// A UPROPERTY pointer field by name off a live object.
void* DonorField(void* owner, const wchar_t* field);

// A widget inside a live UUserWidget's tree by name, for a donor that may not be a designer
// variable (a UMG widget gets a UPROPERTY only with "Is Variable" ticked; the frame donor
// ui_settings.image_border has it false, so a field read is null forever). One GUObjectArray
// walk: resolve once per menu instance and latch it (BorderDonorResolved), never per tick.
void* DonorChild(void* userWidget, const wchar_t* name);

// NewObject<cls>(outer); null if the class does not resolve.
void* Spawn(const wchar_t* cls, void* outer);

// A hand-built UUserWidget with its widget tree and the tree's root Overlay, wired the way a cooked widget is (the two
// back-pointers UMG writes; without them the tree renders nothing and reports no children). `outer` is the switcher for a menu
// page, the game instance for a surface on the viewport. False, outs null, when any of the three did not spawn.
bool SpawnTreeRoot(void* outer, void*& root, void*& overlay);

// A UUserWidget whose tree is a canvas with one auto-sized VerticalBox held in a corner of the screen, `marginX` and
// `marginY` Slate units inward from it, wired the way a cooked widget is. The caller fills the box and shows the root.
struct CornerBox {
    void* root = nullptr;
    void* box  = nullptr;
};
enum class Corner : uint8_t { LowerRight, LowerLeft };
// False, `out` untouched, when a part did not spawn or the canvas slot did not take its values.
bool BuildCornerBox(void* outer, Corner corner, float marginX, float marginY, CornerBox& out);

// One styled UTextBlock in `panel`; fillWeight > 0 makes it a filling horizontal-box slot
// (clipped, with a right gutter), 0 leaves the slot auto-sized.
void* AddText(void* panel, const wchar_t* initial, int32_t size, const FLinearColor& col,
              uint8_t justify, float fillWeight);

// A child added to a box with a fill weight on its slot; returns the slot, or null. Weight 0 is
// ESlateSizeRule::Automatic, above 0 is Fill. Two functions, not one with an offset parameter:
// the horizontal and vertical slot layouts are different structures, and a write through the
// wrong one lands in a neighbouring field and fails nowhere near the call.
void* AddHFill(void* hbox, void* child, float weight, uint8_t h, uint8_t v);
void* AddVFill(void* vbox, void* child, float weight, uint8_t h, uint8_t v);

// The same write on an existing slot: BuildButton attaches and centres its own button, so a
// caller wanting it to fill a grid cell reconfigures the slot.
void SetHSlot(void* slot, float weight, uint8_t h, uint8_t v);
void SetVSlot(void* slot, float weight, uint8_t h, uint8_t v);

// The slot a widget occupies (UWidget::Slot), or null when unattached.
void* SlotOf(void* widget);

// A slot's FMargin padding {left, top, right, bottom}; padOff is the slot type's own Padding
// offset, per box type for the reason above. This and the slot writes above are plain field writes, read when Slate builds
// the slot: on a box already on the screen they show nothing. What joins a shown screen is built apart, then put whole into a
// SizeBox laid out with that screen (SetContent; its slot fills by default).
void SetSlotPadding(void* slot, size_t padOff, float l, float t, float r, float b);

// The frame: a fill and a border image in one overlay, since every panel, row, header strip and
// value cell in VOTV's menus is a bordered box with sharp corners. With a donor the border is the
// game's own 9-slice material painted over the fill at full size; without one, a flat rectangle
// with the fill inset by borderPx. Returns the overlay to put content in. One ring per box: the
// ladder of bands on a native window is nesting (a panel's ring flush against its parent's), so
// nest boxes with zero content padding, never double a border.
//
// The frame donor is a live ui_settings_C.image_border, whose FSlateBrush every framed box
// clones; set it once per screen build, before the first AddFramedBox. A colour could never
// match: each native edge carries its own pair of 2 px bands (top and bottom #A5A5A5 to #585858,
// left and right #919191 to #646464, a bevel lit from above), which is the material inst_uiBorder
// as a 9-slice box with margin 0.5. Null is tolerated and degrades to the flat fill: a frame is
// cosmetic, unlike the donors that decide whether a screen is usable.
void SetBorderDonor(void* donorImage);

// Drops the cached donor on a menu-instance edge: it belongs to that menu's ui_settings, and
// carried across a rebuild CloneStyle would read a destroyed widget.
void ForgetBorderDonor();

// Whether SetBorderDonor ran for this menu instance, whatever the outcome, and the donor it published, if any,
// still lives: a builder resolves the donor once rather than walking the array on every retry tick.
bool BorderDonorResolved();

void* AddFramedBox(void* parent, const FLinearColor& fill, float borderPx);

// The framed box's parts, resolved by the kit. AddFramedBox's child order differs by frame (flat
// {edge, face, content}, framed {face, edge, content}), and a caller reading the slots by index
// once read a UImage as a panel: UPanelWidget::Slots and UImage::Brush sit at the same offset,
// so GetChildAt read the brush's vtable pointer as the slot array, an absorbed AV or every row
// blank. The border is found by reading it (a cloned frame carries the material in its brush's
// ResourceObject; a tinted fill carries nothing), never by counting. `content` is the child the
// caller added after the box was built, null if none. False when the overlay is not a framed box.
struct FramedParts {
    void* edge    = nullptr;  // the border image (the 9-slice ring when a donor was cloned)
    void* face    = nullptr;  // the fill image
    void* content = nullptr;  // whatever the caller put in
};
bool FramedBoxParts(void* overlay, FramedParts& out);

// The skin of a box the player picks from a set (a list row, a tab), one owner so the copies
// cannot drift (docs/votv-ui-style.md, State). Selection is the FILL (#4A2205 over #313131); the
// pointer lights the FRAME (#FFFF00 over #646464) and, in the caller's hands, the text; a selected
// box is deaf to the pointer in every channel, which PointerLit says for the text a caller colours
// itself. The dispatch setters: the parts are attached to Slate, where a raw write does not
// repaint.
bool PointerLit(bool hovered, bool selected);
void ApplySelectableSkin(void* face, void* edge, bool hovered, bool selected);

// The header's body is the game's own button brush, as the save slot's row body is (uicomp_saveSlot Image_background: the
// 9-slice inst_uiButton material, tinted). The brush is the Normal brush of a donor UButton (the save slots' Back button),
// set once per menu instance beside the border donor and dropped with it. A donor whose Normal brush carries no art is
// refused, as the border donor is.
void SetCardBodyDonor(void* donorButton);
void ForgetCardBodyDonor();

// Puts that brush on a framed box's face, over the box AddFramedBox built. False, leaving the flat tinted face, when there
// is no card donor or the box is the flat fallback (no border donor): in the flat layout the face is the second image, and a
// face carrying a resource would read as the frame to FramedBoxParts.
bool WearCardBrush(void* face);

// A UScrollBox in `parent` wearing the game's 16 px scrollbar (inst_uiScroll), its nine brushes cloned from `barDonor`
// (the settings window's scrollboxRoot); every scroll box of ours takes its bar this way. Null when it did not spawn.
void* SpawnScrollBox(void* parent, void* barDonor);

// A chrome UButton with an authored label, styled from a donor UButton: a real UButton, since
// that is what carries the game's press and hover sounds. The label is font_ui in BtnLabel(); its
// size is the shape of the game screen the caller's is built on (docs/votv-ui-style.md, Metrics).
// The save slots' button band labels are 15.
inline constexpr int32_t kPickListBtnPx = 15;
// The Settings footer's and Back's labels are 12.
inline constexpr int32_t kFooterBtnPx = 12;

void* BuildButton(void* parent, void* donorBtn, const wchar_t* label, int32_t fontSize);

// The look of a destructive button: a flat dark red body (the chrome tinted by its background colour) with its label in
// Bad(). Before or after the button is shown.
void TintDanger(void* button);

// A button of a fixed size in a HorizontalBox: a SizeBox of widthPx x heightPx (0 leaves that axis to the content) holding
// BuildButton's button stretched to fill it, attached to `hbox` left-aligned and vertically centred. Returns the button; the
// SizeBox is its parent, for a caller that sets the outer slot (`outBox`). Null if a widget did not spawn.
void* BuildSizedButton(void* hbox, void* donorBtn, const wchar_t* label, int32_t fontSize, float widthPx, float heightPx,
                       void** outBox = nullptr);

// The window shell: everything a native sub-screen is before its content, the UUserWidget for
// the menu's switcher, its widget tree, the full-screen scrim, the centred framed window, the
// title strip and the content column the caller fills. It builds and centres the window but
// does not attach `root` to the switcher: attaching is where a screen learns its own index, and
// a wrong one names one of the game's screens (clicking MULTIPLAYER once opened VOTV's Stats
// panel), so that step stays at each call site beside its index check.
struct WindowShell {
    void* root   = nullptr;   // the UUserWidget -- what the caller adds to the switcher
    void* screen = nullptr;   // the full-screen overlay under it, the scrim's and the window's parent: what a pane beside the window goes in
    void* scrim  = nullptr;   // the full-screen dim; also what absorbs a stray click
    void* column = nullptr;   // the UVerticalBox under the title, for the caller's content
    // The frame itself, the centred SizeBox at widthPx x heightPx. `root` is full-screen (the scrim
    // fills it), so a fit check against it reports slack while a footer sits outside the ring; "is
    // my content inside the frame" needs this rect.
    void* box    = nullptr;
    void* overlay  = nullptr;   // the framed box's overlay the column sits in
    void* titleRow = nullptr;   // the title strip's HorizontalBox, null for a window with no title
};

// False if any widget could not be spawned: a build failure to retry, never a window without a
// scrim. `title` may be null for a window with no title strip. `rightReservePx` is the width a
// pane beside the window's right edge takes: the window centres in the screen's width minus it,
// so the window and that pane are one group centred on the screen. 0 centres the window alone.
bool BuildWindowShell(void* switcher, float widthPx, float heightPx, const wchar_t* title,
                      WindowShell& out, float rightReservePx = 0.f);

// The switcher's active index, read once per menu tick: umg::SwitcherIndex is a ParamFrame
// allocation plus a ProcessEvent dispatch, and the screens compare the live index against
// their own in both directions at the menu's ~117 Hz. BeginMenuTick and EndMenuTick bracket the
// screens' ticks in the menu observer that drives them; ActiveIndex answers nullopt outside that
// bracket or on a failed read (umg::SwitcherIndex counts and logs each failure), and the cursor
// conversion below is kept only inside it. "No reading" is not "another page".
void    BeginMenuTick(void* switcher);
void    EndMenuTick();
std::optional<int32_t> ActiveIndex();

// Writes the switcher's active page and keeps this tick's reading true to it. The reading is taken once,
// before the screens tick, so a screen that shows or hides in the middle of the tick would otherwise be
// judged by the page from before its own write: a freshly shown screen read as "moved off" and closed
// in the tick that opened it, then revived the next one. Every screen's page write goes through here.
bool SetPage(void* switcher, int32_t index);

// Where the cursor is, in the space WidgetScreenRect reports in: the one conversion both hit
// tests go through (GetCursorPos gives desktop pixels; the rects are desktop pixels with the
// client origin included, measured with the window off the origin and the UI unscaled, and the
// conversion is Slate's own inverse so no scale is assumed). False means Slate's inverse would
// not resolve, a refusal: the caller reports no hit and never falls back to another space.
bool CursorInWidgetSpace(long& outX, long& outY);

// Whether a point in widget space lies inside one widget's rect, by geometry. The cursor is resolved
// once with CursorInWidgetSpace (the conversion is the expensive half: a reflected dispatch and an
// allocation), then this per widget. The coordinates must come from that conversion; raw desktop
// pixels are the same space only where that was measured (an unscaled UI), not at another scale.
bool WidgetContains(void* w, long hx, long hy);

// Whether a window's content fits its frame, measured rather than eyeballed: content taller than
// the window pushes the footer past the frame's bottom with nothing clipping it. One per window,
// read on the menu tick. It measures only after the layout moved (MarkDirty: a block that appears
// or collapses; Rearm: a fresh showing, which also logs a reading equal to the last), since a
// reading is two rect reads and six dispatches, and it waits out the switch frame, on which every
// rect reads 0x0. The line, logged when the reading or the named layout changes, is in the
// window's own units (the frame's measured height over `windowH`), so a reading on a small
// desktop says what it says on a large one. With a footer pinned down by a spacer the slack reads
// as the bottom padding until the content overflows; the overhang is what the probe is for.
class FitProbe {
public:
    FitProbe(const char* screen, float windowH) : screen_(screen), windowH_(windowH) {}
    void MarkDirty() { dirty_ = true; }
    // A window the player resized: the reading is in the new height's units from the next one.
    void SetWindowH(float windowH) { windowH_ = windowH; dirty_ = true; }
    void Rearm() { dirty_ = true; last_ = kNever; }
    // `frame` is the window's box (WindowShell::box), `footer` its lowest widget; `layout` names
    // what the height depended on, for the log line: a literal, compared by address.
    void Tick(void* frame, void* footer, const char* layout);

private:
    static constexpr float kNever = -99999.f;
    const char* screen_;
    float windowH_;
    bool  dirty_ = true;
    float last_  = kNever;
    const char* lastLayout_ = nullptr;
};

}  // namespace ui::native_screen

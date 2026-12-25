// ue_wrap/engine/umg_build.h -- the UMG primitives more than one feature needs: panels and
// slots, Slate style cloning, widget setters, the scroll box, geometry. Engine-wrapper territory:
// nothing here knows about lobbies or peers; the browser's own composition lives in
// ui/server_browser_native.cpp. Not a widget framework: no builder, no retained model, no
// abstraction over a screen. Game thread only; every call reaches the engine through
// ProcessEvent.

#pragma once

#include "ue_wrap/core/types.h"

#include <cstddef>
#include <cstdint>
#include <optional>

namespace ue_wrap::umg {

// Panels. UPanelWidget::AddChild is the one add that serves ScrollBox, Overlay, HorizontalBox,
// CanvasPanel and WidgetSwitcher alike; FindFunction matches the owning class with no
// super-walk, so it is resolved once on UPanelWidget. Returns the created slot, or nullptr.
void*   AddChild(void* panel, void* child);
bool    RemoveChild(void* panel, void* child);
// UPanelWidget::ClearChildren: detach every child (the objects survive). GAME THREAD. False, said once
// with the function's name, when the dispatch was refused.
bool    ClearChildren(void* panel);
int32_t ChildCount(void* panel);

// UPanelWidget::GetChildIndex: where this widget is, asked of the panel rather than inferred; -1
// when the child is not in the panel. A screen that adds itself to a shared container activates
// the index of its own widget, never the child count minus one, which is right only if the add
// succeeded and nothing was appended after it, and wrong it silently names one of the game's
// screens.
int32_t IndexOfChild(void* panel, void* child);
void*   ChildAt(void* panel, int32_t index);
int32_t IndexOfChild(void* panel, void* child);

// UContentWidget::SetContent, a SizeBox's, Button's or Border's single child. Latched, which is
// why it is here rather than open-coded: FindFunction has no result cache, and seven unlatched
// copies, two of them per row, looked it up again per row. False, logged once, if the class or
// function does not resolve.
bool    SetContent(void* contentWidget, void* child);

// The widget switcher.
bool    SwitcherSetIndex(void* switcher, int32_t index);
// nullopt = no reading (no switcher, the function unresolved, no param frame, or the dispatch refused or
// faulted); every such failure is counted and logged, rate-limited, with which of the four it was. A
// reading is the switcher's own index, which may be negative when the game leaves none active.
std::optional<int32_t> SwitcherIndex(void* switcher);

// UWidget::SetIsEnabled(bInIsEnabled), through the UFunction: a disabled button takes no click and
// draws as the donor's disabled style. GAME THREAD. False when the widget is null, the function
// unresolved or the dispatch refused (said once).
bool SetWidgetEnabled(void* widget, bool enabled);

// Slate style cloning. FSlateBrush is 0x88 bytes and carries an unreflected shared-pointer
// resource handle in the gap between its reflected members and its trailing bitfield bools,
// so a raw copy aliases a refcounted pointer with no reference added; Slate rebuilds the
// handle lazily from the resource object, so zeroing it is free and always correct. A table of
// brush offsets rather than one offset: FButtonStyle embeds four brushes, FScrollBarStyle nine,
// FEditableTextBoxStyle thirteen (a nested scrollbar style included), all measured from the
// header dump into sdk_profile.h. The zeroing is structural, not gated on any one donor's
// measurement.
bool CloneStyle(void* dst, size_t dstOff, void* src, size_t srcOff, size_t styleSize,
                const size_t* brushOffsets, int brushCount);

// Zero the unreflected handles of `brushCount` brushes in an already-copied style blob; exposed
// because the button inject clones a style that also carries two sound caches to zero.
void ZeroBrushHandles(void* styleBase, const size_t* brushOffsets, int brushCount);

// A whole UButton's look from one donor to another: the four-brush style, both sound resource
// objects and the two tints. The sounds are the point: each FSlateSound holds an unreflected
// shared-pointer cache past its resource object, and keeping the object while zeroing only the
// cache is what makes a cloned button play the native press and hover sounds. One owner; a
// second copy of a clone whose correctness turns on which trailing bytes to zero is what goes
// wrong on the next edit.
void CloneButtonStyle(void* dstButton, void* srcButton);

// A UButton made a bare hit area around `content` (already attached to nothing else): the button draws nothing of its
// own (background tint alpha 0, no style padding), the content fills it with no slot padding, and the click, hover and
// unhover events of the whole area are the button's. It is not focusable (a click on it leaves the keyboard where it was, and
// Space or Enter never press it). Written before the button is first built by Slate, as the style
// clone is. False when either is null or SetContent refused.
bool WrapFlat(void* button, void* content);

// Widget setters. The image tint through the SetBrushTintColor UFunction rather than a raw
// write: an image already attached to Slate would not repaint.
bool SetImageTint(void* image, const FLinearColor& tint);

// UButton::SetBackgroundColor through the UFunction: the tint the button's style brushes are drawn in, which lands on a
// button already attached to Slate. A button cloned from a donor starts at the donor's own tint.
bool SetButtonBackground(void* button, const FLinearColor& tint);

// A UImage with no resource object and only a tint draws a solid rect (the game's own save-slot
// scrim is exactly that), so a scrim needs no donor and no art. A raw write; call before
// attaching.
bool SetImageTintRaw(void* image, const FLinearColor& tint);

// The engine's own image import of a PNG/JPG/BMP byte buffer into a new UTexture2D
// (KismetRenderingLibrary::ImportBufferAsTexture2D, the call the game's own custom-image loader makes).
// GAME THREAD. Null when the buffer is empty or above 16 MiB, when its own header (ue_wrap/engine/image_header)
// names no size, one above kMaxImportSide on a side or above kMaxImportArea in pixels, or when the call fails; each
// failing step is said once with the function's name. A refusal on the header is counted in ImportRefusals.
//
// LIFETIME. The texture comes back UNROOTED, in the engine's transient package, and nothing here holds or
// frees it. An image that took it through SetImageTexture references it through its brush for as long
// as the image lives; once the last image that showed it is gone, the collector frees it, which is how a
// replaced preview is released. A caller that keeps the pointer across frames WITHOUT an image holds a
// ue_wrap::GcPin on it (ue_wrap/core/gc_pin.h), whose destructor unroots it, and takes it through
// reflection::IsLive before every use.
void* CreateTextureFromImageBytes(const uint8_t* data, size_t size);
// The decode bound is a COST bound, and a DECISION of ours: the byte cap cannot bound what an image costs to decode, so the
// header's size is bounded too, in pixels (4096 x 4096 = 16.7 M, about 64 MB of RGBA) and on a side (8192, the engine's
// texture side). The game's own preview is about 1080 a side, a tenth of that area.
inline constexpr int32_t kMaxImportSide = 8192;
inline constexpr int64_t kMaxImportArea = 4096ll * 4096ll;
// How many images CreateTextureFromImageBytes refused on their header (no size, or past either bound). Game thread.
uint32_t ImportRefusals();
// The texture an image's brush shows now: the brush's resource object, read raw (the brush is a struct member of the image,
// with no getter). Null for a null image or a brush with no resource. GAME THREAD (a read of a live widget).
void* ImageBrushTexture(void* image);
// UImage::SetBrushFromTexture; `matchSize` makes the brush take the texture's own size. GAME THREAD.
// False when the image is null, the signature is not what this was written against, or the dispatch was
// refused (each said once).
bool  SetImageTexture(void* image, void* texture2D, bool matchSize = false);

// USizeBox height and width, through the UFunctions: the values are plain fields, but the
// override bits are a bitfield, and a raw write silently does nothing.
bool SetSizeBoxHeight(void* sizeBox, float height);
bool SetSizeBoxWidth(void* sizeBox, float width);

// USizeBox::SetMaxDesiredWidth: the box is as wide as its content asks, up to this. For a panel
// that should hug what it holds and still never grow past a bound.
bool SetSizeBoxMaxWidth(void* sizeBox, float width);

// Style a freshly spawned UTextBlock as one of the game's own menu labels: its UI font at the
// given size, the colour with the slate colour rule forced to specified, no outline, and no
// shadow: the game draws no shadow on text inside a
// window (a caller on the main menu clones the menu's own shadow after this call). `justify` is
// ETextJustify: Left 0, Center 1, Right 2. Raw writes: before the block is attached, or follow
// with a dispatch setter. `face` is the font: Ui the game's menu font, Terminal the HUD's stat font (FSEX300), taken from the
// loaded fonts or loaded by path where the HUD is not resident (the main menu), and the UI font when it cannot be had.
enum class FontFace : uint8_t { Ui, Terminal };
bool StyleTextBlock(void* textBlock, int32_t fontSize, const FLinearColor& color,
                    uint8_t justify, FontFace face = FontFace::Ui);

// The font object of a face other than Ui, or null (Ui, or a Terminal font that could not be had: found among the loaded
// fonts, else loaded by path once, the failure latched and said once). GAME THREAD.
void* FaceFont(FontFace face);

// UTextBlock::SetShadowOffset and SetShadowColorAndOpacity: a drop shadow of `dx`, `dy` Slate units in `colour`, through the
// UFunctions, so it lands on a block already in a tree. False when the block is null or a function does not resolve.
bool SetTextShadow(void* textBlock, float dx, float dy, const FLinearColor& colour);

// The colour a text block holds (its ColorAndOpacity property, found by reflection), as SetColorAndOpacity last stored it: the
// property and not the pixels. False when the block is null or the property does not resolve.
bool TextColour(void* textBlock, FLinearColor& out);

// A raw colour write cannot recolour an already-attached block: UMG bakes properties into the
// Slate widget at attach. engine::SetTextBlockColorDispatch (the setter UFunction) is for
// anything in a constructed tree; StyleTextBlock owns build-time styling.

// UTextBlock::SetAutoWrapText: wrap a line instead of cutting it off. Clipping is right for a
// table cell, wrong for prose, where a truncated sentence reads as a rendering fault. Through
// the UFunction, so it lands on a constructed tree too. A word longer than the whole line (a folder's path) breaks inside
// itself: a field the Slate text reads when it is made, so that part is for a block not yet on the screen.
bool SetAutoWrapText(void* textBlock, bool wrap);

// UScrollBox::SetAlwaysShowScrollbar: the bar's track is drawn, and its width taken from the content, whether or not the content
// overflows. A table whose header strip keeps the bar's width clear needs it, or its columns shift by the bar's width when the
// list grows past one screen. Through the UFunction, so it lands on a constructed tree; false when the function is absent.
bool SetScrollBoxAlwaysShowBar(void* scrollBox, bool always);

// UWidget::SetClipping (Inherit 0, ClipToBounds 1). A text block in a weighted HorizontalBox
// slot overflows its column by default, since the slot bounds the layout, not the painting.
bool SetClipping(void* widget, uint8_t clipping);

// The scroll box, through the UFunctions. Three calls: ScrollOffsetOfEnd is the maximum
// scrollable offset (content minus viewport), so it answers "is there anything to scroll"
// directly. Each returns a bool and writes through a reference, since 0 is a legitimate answer
// to both getters and a sentinel would make an unresolved UFunction indistinguishable from a
// measurement.
bool SetScrollOffset(void* scrollBox, float offset);
bool ScrollOffset(void* scrollBox, float& out);
bool ScrollOffsetOfEnd(void* scrollBox, float& out);

// UScrollBox::ScrollToEnd: the box goes to the end of its content at its next layout, when the end is known. No
// OnUserScrolled is raised.
bool ScrollToEnd(void* scrollBox);

// UScrollBox::ScrollWidgetIntoView: the box scrolls so that `widget`, one of its descendants, is in its view, by the
// geometry the box arranged (not the one last painted). A row outside the view is never painted, so its cached geometry
// is a zero rect and a caller that computes an offset from the row's rect has nothing to compute from; this is the way
// to bring such a row in. The request is held by the box until it can be honoured, so the move shows a frame or two
// later. GAME THREAD. False when the function or a parameter name did not resolve, or the call was refused.
// `where` is the engine's EDescendantScrollDestination: IntoView scrolls the least that shows the widget, TopOrLeft puts it at
// the top of the view (a widget with a list that opens below it needs the room under it).
enum class ScrollWhere : uint8_t { IntoView = 0, TopOrLeft = 1, Center = 2, BottomOrRight = 3 };
bool ScrollWidgetIntoView(void* scrollBox, void* widget, bool animate = false, ScrollWhere where = ScrollWhere::IntoView);

// Where the view is, as a share of the CONTENT: 0 at the top, travel/content at the bottom
// (0.4945 on a list about twice its viewport), never 1. Read this, not ScrollOffset, whenever the
// question is "did it move": GetScrollOffset echoes the request (asked for a million it returns a
// million, on an empty box too), since it reports the desired offset with no clamp, so a
// set-then-get through it is a tautology. This reads the scrollbar's own distance from the top,
// post-layout state; with ScrollOffsetOfEnd it makes a verdict possible.
bool ViewOffsetFraction(void* scrollBox, float& out);

// Geometry: where a widget is on screen and how big, both in Slate's absolute space, the space
// the OS cursor is converted into (CursorToWidgetAbsolute) and SetCursorPos aims in. The answer
// to "point the cursor at that button", replacing arithmetic: a self-check that reconstructed a
// button's position from the window's design constants was a second implementation of the
// layout the engine had performed, went stale one commit later, and its failure was
// indistinguishable from the one it was built to find. `outSize` is the allotted size (not the
// desired one) in that same space. A widget's local size is in Slate units, which the UI scale
// separates from absolute space at every window height but 1080, and a local size beside an
// absolute corner mis-sized every hit test there: on an 853x640 window, rows 38 px apart each
// reported 64 px tall. `outScale`, when asked, is absolute over local, what a Slate-unit constant
// measures in this space. False, logged, if any link is unresolved, the outs untouched; a widget
// never painted has no cached geometry and legitimately reports a zero rect.
bool WidgetScreenRect(void* widget, FVector2D& outTopLeft, FVector2D& outSize,
                      float* outScale = nullptr);

// The allotted size in the widget's own Slate units, for layout arithmetic against other Slate
// units (a desired size, a row-height constant). Never for a hit test: see WidgetScreenRect.
bool WidgetLocalSize(void* widget, FVector2D& outSize);


// The OS cursor converted into the space WidgetScreenRect reports in (desktop pixels: client pixels plus the client origin),
// by Slate's own inverse transform rather than arithmetic here. `screenPos` is client pixels. False when unavailable, `out`
// untouched.
bool CursorToWidgetAbsolute(const FVector2D& screenPos, FVector2D& out);

// Why a widget takes no hits: the chain to the root, each link's live visibility logged
// (GetVisibility reads the built SWidget). One HitTestInvisible anywhere removes the whole
// subtree from the hit grid while leaving it visible, which no screenshot or click can
// localise. Diagnostic; not per frame.
void LogVisibilityChain(const char* tag, void* widget);

// Slot alignment, written raw at the offsets in sdk_profile.h. Horizontal: Fill 0, Left 1,
// Center 2, Right 3; vertical: Fill 0, Top 1, Center 2, Bottom 3.
bool SetSlotAlign(void* slot, size_t hAlignOff, size_t vAlignOff, uint8_t h, uint8_t v);

// A slot's padding after the tree is live, through its own SetPadding. UMG builds the Slate slot inside
// AddChild from the values the slot holds then, so a raw padding write after AddChild on a live
// panel never reaches the screen: the browser's rows lost their 2 px gap exactly so.
bool SetSlotPaddingLive(void* slot, float left, float top, float right, float bottom);

// UWidget::GetDesiredSize, what the widget asked for, as opposed to what the parent gave it;
// desired over allotted is the overflow. Zero is a legitimate answer (never laid out), hence
// the bool and the reference.
bool WidgetDesiredSize(void* widget, FVector2D& out);

// UWidget::SetRenderTranslation: move what a widget paints without moving its layout. The way to
// animate a position: a slot offset re-arranges the panel on every change, a render transform
// only repaints, and Slate culls a transformed child by its painted rect, so a roll moved this way
// under a clipping parent still draws the part that scrolled into view.
bool SetRenderTranslation(void* widget, const FVector2D& translation);

}  // namespace ue_wrap::umg

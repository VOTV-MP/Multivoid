
// ue_wrap/engine/umg_build.h -- the UMG primitives more than one feature needs.
#pragma once

#include "ue_wrap/core/types.h"

#include <cstddef>
#include <cstdint>

namespace ue_wrap::umg {

void*   AddChild(void* panel, void* child);
bool    RemoveChild(void* panel, void* child);
bool    ClearChildren(void* panel);
int32_t ChildCount(void* panel);

int32_t IndexOfChild(void* panel, void* child);
void*   ChildAt(void* panel, int32_t index);

bool    SetContent(void* contentWidget, void* child);

bool    SwitcherSetIndex(void* switcher, int32_t index);
int32_t SwitcherIndex(void* switcher);

bool    WidgetIsEnabled(void* widget);
uint8_t WidgetVisibility(void* widget);

bool CloneStyle(void* dst, size_t dstOff, void* src, size_t srcOff, size_t styleSize,
                const size_t* brushOffsets, int brushCount);
void ZeroBrushHandles(void* styleBase, const size_t* brushOffsets, int brushCount);
void CloneButtonStyle(void* dstButton, void* srcButton);

bool SetImageTint(void* image, const FLinearColor& tint);
bool SetImageTintRaw(void* image, const FLinearColor& tint);

void* CreateTextureFromImageBytes(const uint8_t* data, size_t size);
bool  SetImageTexture(void* image, void* texture2D, bool matchSize = false);

bool SetSizeBoxHeight(void* sizeBox, float height);
bool SetSizeBoxWidth(void* sizeBox, float width);
bool SetSizeBoxMaxWidth(void* sizeBox, float width);

bool SetScaleBoxFit(void* scaleBox, uint8_t stretch, uint8_t direction);

bool StyleTextBlock(void* textBlock, int32_t fontSize, const FLinearColor& color,
                    uint8_t justify);
bool SetAutoWrapText(void* textBlock, bool wrap);
bool SetClipping(void* widget, uint8_t clipping);

bool SetScrollOffset(void* scrollBox, float offset);
bool ScrollOffset(void* scrollBox, float& out);
bool ScrollOffsetOfEnd(void* scrollBox, float& out);
bool ViewOffsetFraction(void* scrollBox, float& out);

bool WidgetScreenRect(void* widget, FVector2D& outTopLeft, FVector2D& outSize,
                      float* outScale = nullptr);
bool WidgetLocalSize(void* widget, FVector2D& outSize);
bool CursorToWidgetAbsolute(const FVector2D& screenPos, FVector2D& out);
void LogVisibilityChain(const char* tag, void* widget);

bool SetSlotAlign(void* slot, size_t hAlignOff, size_t vAlignOff, uint8_t h, uint8_t v);
bool SetSlotHAlignLive(void* slot, uint8_t h);
bool SetSlotPaddingLive(void* slot, float left, float top, float right, float bottom);

bool WidgetDesiredSize(void* widget, FVector2D& out);
bool SetRenderTranslation(void* widget, const FVector2D& translation);

}  // namespace ue_wrap::umg
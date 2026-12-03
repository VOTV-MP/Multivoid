#pragma once

#include "ue_wrap/core/types.h"

#include <cstddef>
#include <cstdint>

namespace ui::native_screen {

using ue_wrap::FLinearColor;

inline constexpr float kNativeRingPx = 4.f;
inline constexpr float kListGapPx = 3.f;

inline constexpr uint8_t kFill = 0, kLeft = 1, kCenter = 2, kRight = 3;
inline constexpr uint8_t kTop = 1, kBottom = 3;
inline constexpr uint8_t kJustLeft = 0, kJustCenter = 1, kJustRight = 2;

FLinearColor Srgb(int r, int g, int b, float a = 1.f);

FLinearColor Panel();    // #161618 window / card fill
FLinearColor Border();   // #646464 default frame
FLinearColor RowBg();    // #242426 idle row / field fill
FLinearColor RowSel();   // #4A2205 burnt-amber selected fill
FLinearColor Text();     // #FFFFFF body & title text
FLinearColor Accent();   // #FF7C00 VOTV orange accent
FLinearColor Hover();    // #FFBC00 warm amber hover
FLinearColor Amber();    // #FFAA00 secondary amber
FLinearColor Dim();      // #A5A5A5 secondary grey
FLinearColor Own();      // #9EEAB3 own server green
FLinearColor Bad();      // #FF3030 error / mismatch red
FLinearColor Black();    // #0C0C0E status terminal fill

void* ReadPtr(void* base, int32_t off);
void* SwitcherChild(void* switcher, const wchar_t* className);
void* DonorField(void* owner, const wchar_t* field);
void* DonorChild(void* userWidget, const wchar_t* name);
void* Spawn(const wchar_t* cls, void* outer);

void* AddText(void* panel, const wchar_t* initial, int32_t size, const FLinearColor& col,
              uint8_t justify, float fillWeight);

void* AddHFill(void* hbox, void* child, float weight, uint8_t h, uint8_t v);
void* AddVFill(void* vbox, void* child, float weight, uint8_t h, uint8_t v);

void SetHSlot(void* slot, float weight, uint8_t h, uint8_t v);
void SetVSlot(void* slot, float weight, uint8_t h, uint8_t v);
void* SlotOf(void* widget);
void SetSlotPadding(void* slot, size_t padOff, float l, float t, float r, float b);

void SetBorderDonor(void* donorImage);
void SetBgDonor(void* donorImage);
void SetScrollDonor(void* donorScrollBox);
void ForgetBorderDonor();
bool BorderDonorResolved();
void ResolveDonorsFromSwitcher(void* switcher);
void StyleScrollBox(void* scrollBox);

void* AddFramedBox(void* parent, const FLinearColor& fill, float borderPx, bool useWindowBg = false);

struct FramedParts {
    void* edge    = nullptr;
    void* face    = nullptr;
    void* content = nullptr;
};
bool FramedBoxParts(void* overlay, FramedParts& out);

bool PointerLit(bool hovered, bool selected);
void ApplySelectableSkin(void* face, void* edge, bool hovered, bool selected);

inline constexpr int32_t kBtnFontPx = 20;
void* BuildButton(void* parent, void* donorBtn, const wchar_t* label, int32_t fontSize);

struct WindowShell {
    void* root     = nullptr;
    void* scrim    = nullptr;
    void* column   = nullptr;
    void* box      = nullptr;
    void* overlay  = nullptr;
    void* titleRow = nullptr;
};

bool BuildWindowShell(void* switcher, float widthPx, float heightPx, const wchar_t* title,
                      WindowShell& out);

int32_t ChildAtCursor(void* panel, int32_t count, long cx, long cy, int32_t hint = -1);
int32_t SafePriorIndex(int32_t live, int32_t ourIndex, int32_t previous);

void    BeginMenuTick(void* switcher);
void    EndMenuTick();
int32_t ActiveIndex();

bool CursorInWidgetSpace(long& outX, long& outY);
bool WidgetContains(void* w, long hx, long hy);
bool CursorOverWidget(void* w);

class HoverTracker {
public:
    bool Poll(void* panel, int32_t shownCount);
    int32_t Index() const { return index_; }
    void Reset();

private:
    long    lastX_ = -1, lastY_ = -1;
    float   lastFrac_  = -2.f;
    int32_t lastCount_ = -1;
    int32_t index_     = -1;
    bool    pending_   = false;
};

class FitProbe {
public:
    FitProbe(const char* screen, float windowH) : screen_(screen), windowH_(windowH) {}
    void MarkDirty() { dirty_ = true; }
    void Rearm() { dirty_ = true; last_ = kNever; }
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
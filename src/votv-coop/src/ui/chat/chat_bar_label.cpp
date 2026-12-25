// ui/chat/chat_bar_label.cpp -- see ui/chat/chat_bar_label.h.

#include "ui/chat/chat_bar_label.h"

#include "coop/comms/chat_words.h"
#include "coop/text/utf8_codec.h"
#include "ui/native_screen.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_values.h"

#include <chrono>
#include <cstdint>

namespace ui::chat_bar_label {
namespace {

namespace CW = coop::chat_words;
namespace NS = ui::native_screen;
namespace U  = ue_wrap::umg;
namespace E  = ue_wrap::engine;
namespace P  = ue_wrap::profile;
using ue_wrap::FVector2D;

constexpr float kPadPx = 6.f;   // between the box's edge and the words
constexpr uint64_t kBlinkMs = 400;   // each half of the blink
constexpr uint8_t kCollapsed = 1, kHitTestInvisible = 3;

struct Label {
    void* box = nullptr;    // the SizeBox in the bar's row
    void* text = nullptr;
    float barPx = 0.f;
    float fieldPx = 0.f;
    float gapPx = 0.f;
    std::string words;      // empty while collapsed
    bool lit = false;
    bool blinking = false;
    uint64_t blinkFromMs = 0;
};

Label g_label;

ue_wrap::FLinearColor Orange() { return NS::Srgb(255, 128, 0); }

uint64_t NowMs() {
    using namespace std::chrono;
    return static_cast<uint64_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

// Written only on a change.
void Light(bool lit) {
    if (!g_label.text || lit == g_label.lit) return;
    g_label.lit = lit;
    E::SetTextBlockColorDispatch(g_label.text, lit ? NS::Srgb(255, 255, 255) : Orange());
}

// Writes `words` and returns the width they need in the box, or 0 when they did not measure.
float Measure(const std::string& words, bool ownText) {
    E::SetWidgetText(g_label.text, coop::text::FromUtf8Lossy(words.data(), words.size()).c_str(), ownText);
    U::ForceLayoutPrepass(g_label.text);
    FVector2D desired{};
    if (!U::WidgetDesiredSize(g_label.text, desired) || desired.X <= 0.f) return 0.f;
    return desired.X + 2.f * kPadPx;
}

}  // namespace

bool Build(void* row, void* tree, float barPx, float fieldPx, float gapPx, float textPx) {
    Forget();
    void* const box = NS::Spawn(L"SizeBox", tree);
    void* const stack = box ? NS::Spawn(L"Overlay", tree) : nullptr;
    void* const back = stack ? NS::Spawn(L"Image", tree) : nullptr;
    void* const text = back ? NS::Spawn(P::name::TextBlockClass, tree) : nullptr;
    if (!text) return false;
    U::SetContent(box, stack);
    U::SetImageTintRaw(back, NS::Panel());
    U::AddChild(stack, back);
    U::SetSlotAlign(NS::SlotOf(back), P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kFill, NS::kFill);
    U::StyleTextBlock(text, static_cast<int32_t>(textPx + 0.5f), Orange(), NS::kJustLeft);
    U::AddChild(stack, text);
    U::SetSlotAlign(NS::SlotOf(text), P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kLeft, NS::kCenter);
    NS::SetSlotPadding(NS::SlotOf(text), P::off::UOverlaySlot_Padding, kPadPx, 0.f, kPadPx, 0.f);
    U::SetClipping(box, 1);   // EWidgetClipping::ClipToBounds, for words that did not measure
    E::SetWidgetVisibility(box, kCollapsed);
    void* const slot = NS::AddHFill(row, box, 0.f, NS::kFill, NS::kFill);
    if (!slot) return false;
    NS::SetSlotPadding(slot, P::off::UHorizontalBoxSlot_Padding, 0.f, 0.f, gapPx, 0.f);
    g_label = Label{box, text, barPx, fieldPx, gapPx, {}, false};
    return true;
}

void Forget() { g_label = Label{}; }

void Say(const coop::chat_channels::Channel* channel, void* fieldBox) {
    if (!g_label.box) return;
    std::string words = channel ? CW::Hearers(*channel) : std::string();
    if (words == g_label.words) return;
    g_label.words = std::move(words);
    float width = 0.f;
    if (channel) {
        const bool ownText = !channel->name.empty();   // a host's own name is a person's text
        const float half = g_label.barPx * 0.5f;
        const std::string name = CW::CutName(CW::Name(*channel), [&](const std::string& candidate) {
            return Measure(CW::Hearers(*channel, candidate), ownText) <= half;
        });
        width = Measure(CW::Hearers(*channel, name), ownText);   // the one that stays written
        if (width <= 0.f) {
            UE_LOGW("chat_bar: the label did not measure; it takes half the bar");
            width = half;
        }
        U::SetSizeBoxWidth(g_label.box, width);
    }
    E::SetWidgetVisibility(g_label.box, channel ? kHitTestInvisible : kCollapsed);
    U::SetSizeBoxWidth(fieldBox, channel ? g_label.fieldPx - width - g_label.gapPx : g_label.fieldPx);
}

void Blink(bool on) {
    g_label.blinking = on;
    if (on) g_label.blinkFromMs = NowMs();
    else Light(false);
}

void Tick() {
    if (g_label.blinking) Light(((NowMs() - g_label.blinkFromMs) / kBlinkMs) % 2 == 0);
}

const std::string& Words() { return g_label.words; }

}  // namespace ui::chat_bar_label

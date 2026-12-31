// ue_wrap/actors/mic_repeater.cpp -- see ue_wrap/actors/mic_repeater.h.

#include "ue_wrap/actors/mic_repeater.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"

#include <cstdint>
#include <cstring>

namespace ue_wrap::mic_repeater {
namespace {

namespace R = ue_wrap::reflection;

R::BoolOffset     g_streaming{L"isStreaming"};
R::InstanceOffset g_capture{L"audioStream"};

}  // namespace

bool Is(void* obj) {
    if (!obj) return false;
    void* cls = ue_wrap::object_index::ClassByName(kClassName);
    void* const of = R::ClassOf(obj);
    return cls && of && (of == cls || R::IsDescendantOfAny(of, &cls, 1));
}

bool ReadStreaming(void* toy, bool& streaming) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!toy || !g_streaming.Of(toy, off, mask)) return false;
    streaming = (static_cast<const uint8_t*>(toy)[off] & mask) != 0;
    return true;
}

bool WriteStreaming(void* toy, bool streaming) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!toy || !g_streaming.Of(toy, off, mask)) return false;
    uint8_t& at = static_cast<uint8_t*>(toy)[off];
    at = streaming ? static_cast<uint8_t>(at | mask) : static_cast<uint8_t>(at & ~mask);
    return true;
}

bool ReadCaptureActive(void* toy, bool& active) {
    active = false;
    if (!toy) return false;
    const int32_t off = g_capture.Of(toy);
    if (off < 0) return false;
    void* capture = nullptr;
    std::memcpy(&capture, static_cast<const uint8_t*>(toy) + off, sizeof(capture));
    if (!capture || !R::IsLive(capture)) return true;
    return ue_wrap::component_calls::IsActive(capture, active);
}

bool CallStartStreaming(void* toy) {
    void* const fn = toy ? R::FindDispatchFunctionCached(R::ClassOf(toy), L"startStreaming") : nullptr;
    if (!fn) return false;
    ue_wrap::ParamFrame frame(fn);
    return frame.valid() && ue_wrap::Call(toy, frame);
}

}  // namespace ue_wrap::mic_repeater

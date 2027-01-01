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
R::InstanceOffset g_playback{L"Audio"};
R::InstanceOffset g_recorded{L"recorded"};

// The live object a field of the toy holds, or null.
void* Held(void* toy, int32_t off) {
    void* held = nullptr;
    std::memcpy(&held, static_cast<const uint8_t*>(toy) + off, sizeof(held));
    return held && R::IsLive(held) ? held : nullptr;
}

// A no-argument bool UFunction of `obj`, false when it does not resolve.
bool Says(void* obj, const wchar_t* name) {
    void* const fn = obj ? R::FindDispatchFunctionCached(R::ClassOf(obj), name) : nullptr;
    if (!fn) return false;
    ue_wrap::ParamFrame frame(fn);
    return frame.valid() && ue_wrap::Call(obj, frame) && frame.Get<bool>(L"ReturnValue");
}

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

bool ReadGameUse(void* toy, bool& runs, bool& recorded) {
    runs = recorded = false;
    bool streaming = false;
    if (!toy || !ReadStreaming(toy, streaming)) return false;
    const int32_t play = g_playback.Of(toy), capture = g_capture.Of(toy), rec = g_recorded.Of(toy);
    if (play < 0 || capture < 0 || rec < 0) return false;
    void* const wave = Held(toy, rec);
    recorded = wave != nullptr;
    runs = streaming || Says(Held(toy, play), L"IsPlaying") || Says(Held(toy, capture), L"IsPlaying") ||
           Says(wave, L"IsCapturing");
    return true;
}

bool ClearRecorded(void* toy) {
    const int32_t off = toy ? g_recorded.Of(toy) : -1;
    if (off < 0) return false;
    void* const none = nullptr;
    std::memcpy(static_cast<uint8_t*>(toy) + off, &none, sizeof(none));
    return true;
}

bool WriteRecorded(void* toy, void* wave) {
    const int32_t off = toy ? g_recorded.Of(toy) : -1;
    if (off < 0) return false;
    std::memcpy(static_cast<uint8_t*>(toy) + off, &wave, sizeof(wave));
    return true;
}

bool CallStartStreaming(void* toy) {
    void* const fn = toy ? R::FindDispatchFunctionCached(R::ClassOf(toy), L"startStreaming") : nullptr;
    if (!fn) return false;
    ue_wrap::ParamFrame frame(fn);
    return frame.valid() && ue_wrap::Call(toy, frame);
}

bool CallSetFace(void* toy, float volume) {
    void* const fn = toy ? R::FindDispatchFunctionCached(R::ClassOf(toy), L"setFace") : nullptr;
    if (!fn) return false;
    ue_wrap::ParamFrame frame(fn);
    return frame.valid() && frame.Set<float>(L"volume", volume) && ue_wrap::Call(toy, frame);
}

bool ReadRecorded(void* toy) {
    const int32_t off = toy ? g_recorded.Of(toy) : -1;
    return off >= 0 && Held(toy, off) != nullptr;
}

}  // namespace ue_wrap::mic_repeater

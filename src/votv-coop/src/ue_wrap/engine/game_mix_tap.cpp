// ue_wrap/engine/game_mix_tap.cpp -- see ue_wrap/engine/game_mix_tap.h.

#include "ue_wrap/engine/game_mix_tap.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/safe_read.h"
#include "ue_wrap/core/scan_ledger.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/core/sig_scan.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>

namespace ue_wrap::game_mix_tap {
namespace {

namespace R = ue_wrap::reflection;
namespace prof = ue_wrap::profile;

constexpr float kSide = 0.70710678f;  // -3 dB
constexpr size_t kNameWindow = 0x80;  // how far into the called function the load of its name is looked for

// The engine's submix buffer listener interface, laid out slot for slot: one virtual and no virtual destructor.
struct SubmixListener {
    virtual void OnNewSubmixBuffer(const void* submix, float* audio, int32_t samples, int32_t channels, int32_t rate,
                                   double clock) = 0;
};

// Neither is ever freed: the engine may call the listener after it was taken off. The ring stands apart from it, so that its
// zeros cost the file nothing.
Ring g_ring;

struct Tap final : SubmixListener {
    std::atomic<int32_t> otherRate{0};       // a rate other than kRate the listener saw
    std::atomic<int32_t> otherChannels{-1};  // a channel count it could not take down to two; -1: none
    std::atomic<bool> blankOutput{false};    // [dev] DrillBlankOutput

    void OnNewSubmixBuffer(const void*, float* audio, int32_t samples, int32_t channels, int32_t rate, double) override {
        if (!audio) return;
        if (rate != kRate) otherRate.store(rate, std::memory_order_relaxed);
        else if (channels < 2 || channels > 8) otherChannels.store(channels, std::memory_order_relaxed);
        else g_ring.Write(audio, samples / channels, channels);
        // The engine hands out its own buffer, before the device takes it: zeroed after the copy, nothing reaches the speakers.
        if (samples > 0 && blankOutput.load(std::memory_order_relaxed)) std::memset(audio, 0, sizeof(float) * samples);
    }
};
Tap g_tap;

// Both calls take the device, the listener and the submix; a null submix is the master.
using ListenerCall = void(__fastcall*)(void* device, SubmixListener* listener, void* submix);

// Game thread only from here on.
enum class Code : uint8_t { NotAsked, Proven, Refused };
Code g_code = Code::NotAsked;
uintptr_t g_register = 0;
uintptr_t g_unregister = 0;
void* g_device = nullptr;  // the one the listener was put on
int g_holders = 0;

// A sample greater than this would overflow the echo filter's powers, and it would never recover.
constexpr float kMost = 8.0f;

float Held(float v) { return std::isfinite(v) ? std::clamp(v, -kMost, kMost) : 0.0f; }

// The two bodies of the shared pattern. False unless .text holds exactly two.
bool TwoBodies(uintptr_t text, size_t size, uintptr_t (&body)[2]) {
    int found = 0;
    for (uintptr_t from = text; from < text + size;) {
        const uintptr_t hit = ue_wrap::FindPatternIn(from, text + size - from, prof::kSigSubmixListenerBody);
        if (!hit) break;
        if (found == 2) return false;
        body[found++] = hit;
        from = hit + 1;
    }
    return found == 2;
}

// The target of the near call the body makes at kSubmixListenerCallOff, or 0.
uintptr_t CalleeOf(uintptr_t body, uintptr_t text, size_t size) {
    const uintptr_t at = body + prof::kSubmixListenerCallOff;
    if (at + 5 > text + size || *reinterpret_cast<const uint8_t*>(at) != 0xE8) return 0;
    int32_t rel = 0;
    std::memcpy(&rel, reinterpret_cast<const void*>(at + 1), sizeof(rel));
    const uintptr_t to = at + 5 + rel;
    return to >= text && to < text + size ? to : 0;
}

// Whether a RIP-relative LEA in the first kNameWindow bytes of `fn` points at the ASCII `name`. The load stands past the
// function's first unwind entry, so it is looked for by bytes and not inside an entry's bounds.
bool LoadsName(uintptr_t fn, const char* name, uintptr_t textEnd) {
    uintptr_t image = 0;
    size_t imageSize = 0;
    ue_wrap::MainModuleRange(image, imageSize);
    const size_t length = std::strlen(name) + 1;
    for (size_t i = 0; i < kNameWindow && fn + i + 7 <= textEnd; ++i) {
        const auto* const code = reinterpret_cast<const uint8_t*>(fn + i);
        if ((code[0] != 0x48 && code[0] != 0x4C) || code[1] != 0x8D || (code[2] & 0xC7) != 0x05) continue;
        int32_t rel = 0;
        std::memcpy(&rel, code + 3, sizeof(rel));
        const uintptr_t to = fn + i + 7 + rel;
        if (to >= image && to + length <= image + imageSize &&
            std::memcmp(reinterpret_cast<const void*>(to), name, length) == 0)
            return true;
    }
    return false;
}

// Finds the two calls in the image. Null when both are proven, else the step that did not hold.
const char* ProveCalls() {
    uintptr_t text = 0;
    size_t size = 0;
    uintptr_t body[2] = {};
    if (!ue_wrap::MainTextRange(text, size) || !TwoBodies(text, size, body))
        return "the shared body pattern does not have exactly two matches";
    for (const uintptr_t fn : body) {
        const uintptr_t callee = CalleeOf(fn, text, size);
        if (!callee) continue;
        if (LoadsName(callee, "RegisterSubmixBufferListener", text + size)) g_register = fn;
        else if (LoadsName(callee, "UnregisterSubmixBufferListener", text + size)) g_unregister = fn;
    }
    if (!g_register || !g_unregister) return "the functions the two bodies call do not load the two listener names";
    return nullptr;
}

bool CallsProven() {
    if (g_code != Code::NotAsked) return g_code == Code::Proven;
    const char* const failed = ProveCalls();
    g_code = failed ? Code::Refused : Code::Proven;
    ue_wrap::scan_ledger::Record(ue_wrap::scan_ledger::Scan::SubmixListener, !failed);
    if (failed) UE_LOGW("game_mix_tap: %s -- the game's mix is not listened to in this game version", failed);
    return !failed;
}

// The audio device the engine object holds: among the bytes of the class Engine's own members, the one pointer whose table is
// in the image and holds the two calls at their entries. Null when there is none, or more than one.
void* FindDevice() {
    void* const engine = R::FindObjectByClass(prof::name::GameEngineClass);
    void* const cls = R::FindClass(L"Engine");
    if (!engine || !cls) return nullptr;
    const int32_t begin = (R::StructSize(R::SuperStructOf(cls)) + 7) & ~7;
    const int32_t end = R::StructSize(cls);
    uintptr_t image = 0;
    size_t imageSize = 0;
    ue_wrap::MainModuleRange(image, imageSize);
    const size_t tableBytes = prof::kFAudioDevice_UnregisterSubmixListener_VtblOff + sizeof(uintptr_t);
    uintptr_t found = 0;
    for (int32_t off = begin; off + 8 <= end; off += 8) {
        uintptr_t device = 0, table = 0, add = 0, remove = 0;
        if (!SafeReadBytes(static_cast<const uint8_t*>(engine) + off, &device, sizeof(device)) || !device || (device & 7))
            continue;
        if (!SafeReadBytes(reinterpret_cast<const void*>(device), &table, sizeof(table)) || table < image ||
            table + tableBytes > image + imageSize)
            continue;
        if (!SafeReadBytes(reinterpret_cast<const void*>(table + prof::kFAudioDevice_RegisterSubmixListener_VtblOff), &add,
                           sizeof(add)) ||
            !SafeReadBytes(reinterpret_cast<const void*>(table + prof::kFAudioDevice_UnregisterSubmixListener_VtblOff),
                           &remove, sizeof(remove)) ||
            add != g_register || remove != g_unregister)
            continue;
        if (found && found != device) return nullptr;
        found = device;
    }
    return reinterpret_cast<void*>(found);
}

}  // namespace

void Ring::Write(const float* in, int frames, int channels) {
    const uint64_t at = written.load(std::memory_order_relaxed);
    for (int i = 0; i < frames; ++i, in += channels) {
        float left = Held(in[0]);
        float right = Held(in[1]);
        if (channels == 4) {  // FL FR BL BR
            left += kSide * Held(in[2]);
            right += kSide * Held(in[3]);
        } else if (channels == 5) {  // FL FR FC BL BR
            const float centre = kSide * Held(in[2]);
            left += centre + kSide * Held(in[3]);
            right += centre + kSide * Held(in[4]);
        } else if (channels == 6 || channels == 8) {  // FL FR FC LFE, then one or two surround pairs
            const float centre = kSide * Held(in[2]);
            left += centre;
            right += centre;
            for (int pair = 4; pair + 1 < channels; pair += 2) {
                left += kSide * Held(in[pair]);
                right += kSide * Held(in[pair + 1]);
            }
        }
        float* const out = frame[(at + i) % kFrames];
        out[0] = left;
        out[1] = right;
    }
    written.store(at + frames, std::memory_order_release);
}

bool Acquire() {
    if (!CallsProven()) return false;
    void* const device = FindDevice();
    if (!device) {
        UE_LOGI("game_mix_tap: the engine's audio device was not found now -- no tap until the next asking");
        return false;
    }
    // A second time for one device changes nothing: the engine adds a listener once.
    reinterpret_cast<ListenerCall>(g_register)(device, &g_tap, nullptr);
    if (g_holders++ == 0) UE_LOGI("game_mix_tap: listening to the game's master mix");
    g_device = device;
    return true;
}

void Release() {
    if (g_holders == 0 || --g_holders > 0) return;
    // The engine gives no notice when it destroys its device, so the call goes out only to a device it still holds.
    if (FindDevice() == g_device) reinterpret_cast<ListenerCall>(g_unregister)(g_device, &g_tap, nullptr);
    g_device = nullptr;
    UE_LOGI("game_mix_tap: taken off the game's mix");
}

const Ring& Mix() { return g_ring; }

bool CodeRefused() { return g_code == Code::Refused; }

void LogUnusable() {
    static bool said = false;
    if (said) return;
    const int32_t rate = g_tap.otherRate.load(std::memory_order_relaxed);
    const int32_t channels = g_tap.otherChannels.load(std::memory_order_relaxed);
    if (rate) UE_LOGW("game_mix_tap: the game mixes at %d Hz, not %d -- nothing is taken from it", rate, kRate);
    else if (channels >= 0) UE_LOGW("game_mix_tap: the game mixes in %d channels, not 2 to 8 -- nothing is taken from it", channels);
    else return;
    said = true;
}

void DrillBlankOutput() { g_tap.blankOutput.store(true, std::memory_order_relaxed); }

}  // namespace ue_wrap::game_mix_tap

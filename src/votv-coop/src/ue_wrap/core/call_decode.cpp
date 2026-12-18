// ue_wrap/core/call_decode.cpp -- see ue_wrap/core/call_decode.h.

#include "ue_wrap/core/call_decode.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/safe_read.h"
#include "ue_wrap/core/sig_scan.h"

#include <cstring>

namespace ue_wrap::call_decode {
namespace {

constexpr size_t kMaxBudget = 0x400;
constexpr std::uint8_t kCall = 0xE8, kJmp = 0xE9;

bool InRange(std::uintptr_t p, std::uintptr_t begin, size_t size) { return p >= begin && p < begin + size; }

// The target of the `E8|E9 rel32` at `p` (the address of its first byte); the rel32 is read from `at`.
std::uintptr_t Target(std::uintptr_t p, const std::uint8_t* at) {
    std::int32_t rel;
    std::memcpy(&rel, at + 1, sizeof(rel));
    return p + 5 + static_cast<std::intptr_t>(rel);
}

// The same over an explicit text range, which the boot check sets to its own array.
size_t CallTargetsIn(std::uintptr_t code, size_t budget, std::uintptr_t text, size_t textSize, Site* out,
                     size_t cap) {
    if (!out || !cap || !InRange(code, text, textSize)) return 0;
    std::uint8_t first;
    if (!SafeReadBytes(reinterpret_cast<const void*>(code), &first, 1)) return 0;
    if (first == kJmp) {
        std::uint8_t head[5];
        if (SafeReadBytes(reinterpret_cast<const void*>(code), head, sizeof(head))) {
            const std::uintptr_t t = Target(code, head);
            if (InRange(t, text, textSize)) code = t;   // the stub's target, once
        }
    }
    if (budget > kMaxBudget) budget = kMaxBudget;
    if (code + budget > text + textSize) budget = text + textSize - code;
    if (budget < 5) return 0;
    std::uint8_t bytes[kMaxBudget];
    if (!SafeReadBytes(reinterpret_cast<const void*>(code), bytes, budget)) return 0;
    size_t n = 0;
    for (size_t i = 0; i + 5 <= budget && n < cap; ++i) {
        if (bytes[i] != kCall && bytes[i] != kJmp) continue;
        const std::uintptr_t t = Target(code + i, bytes + i);
        if (!InRange(t, text, textSize) || InRange(t, code, budget)) continue;
        bool seen = false;
        for (size_t k = 0; k < n && !seen; ++k) seen = out[k].target == t;
        if (!seen) out[n++] = {code + i, t};
    }
    return n;
}

}  // namespace

size_t CallTargets(std::uintptr_t code, size_t budget, Site* out, size_t cap) {
    std::uintptr_t text = 0;
    size_t textSize = 0;
    if (!MainTextRange(text, textSize)) return 0;
    return CallTargetsIn(code, budget, text, textSize, out, cap);
}

std::uintptr_t FollowStub(std::uintptr_t code) {
    std::uintptr_t text = 0;
    size_t textSize = 0;
    std::uint8_t head[5];
    if (!MainTextRange(text, textSize) || !InRange(code, text, textSize)) return code;
    if (!SafeReadBytes(reinterpret_cast<const void*>(code), head, sizeof(head)) || head[0] != kJmp) return code;
    const std::uintptr_t t = Target(code, head);
    return InRange(t, text, textSize) ? t : code;
}

bool RunSelftest() {
    int checks = 0, failed = 0;
    auto ok = [&](bool cond, const char* what) {
        ++checks;
        if (!cond) {
            ++failed;
            UE_LOGE("call_decode selftest FAIL: %s", what);
        }
    };
    alignas(16) static std::uint8_t buf[0x100];
    std::memset(buf, 0x90, sizeof(buf));
    const std::uintptr_t b = reinterpret_cast<std::uintptr_t>(buf);
    auto put = [&](size_t at, std::uint8_t op, std::uintptr_t target) {
        const std::int32_t rel = static_cast<std::int32_t>(target - (b + at + 5));
        buf[at] = op;
        std::memcpy(buf + at + 1, &rel, sizeof(rel));
    };
    // The stretch is the first 0x30 bytes; the text range is the whole array.
    put(0x01, kCall, b + 0x80);    // a call out of the stretch
    put(0x08, kJmp, b + 0x90);     // a tail jump out of the stretch
    put(0x10, kCall, b + 0x80);    // the same call again
    put(0x18, kCall, b + 0x04);    // a call inside the stretch
    put(0x20, kCall, b + 0x4000);  // a call outside the text range
    Site t[8];
    size_t n = CallTargetsIn(b, 0x30, b, sizeof(buf), t, 8);
    ok(n == 2 && t[0].target == b + 0x80 && t[0].at == b + 0x01 && t[1].target == b + 0x90 && t[1].at == b + 0x08,
       "a call and a jump out of the stretch, the repeat once, the rest left out");
    n = CallTargetsIn(b, 0x30, b, sizeof(buf), t, 1);
    ok(n == 1 && t[0].target == b + 0x80, "the cap stops the list");
    put(0xC0, kJmp, b + 0x00);     // a stub at 0xC0 into the stretch
    n = CallTargetsIn(b + 0xC0, 0x30, b, sizeof(buf), t, 8);
    ok(n == 2 && t[0].target == b + 0x80, "a leading stub is followed once and its target is the stretch");
    ok(CallTargetsIn(b, 0x30, b, sizeof(buf), nullptr, 8) == 0, "no output buffer gives nothing");
    ok(CallTargetsIn(b + sizeof(buf), 0x30, b, sizeof(buf), t, 8) == 0, "code outside the text range gives nothing");
    ok(CallTargetsIn(0x8, 0x30, 0x0, 0x100, t, 8) == 0, "an unreadable address gives nothing, with no fault");
    if (failed == 0) UE_LOGI("call_decode selftest: ALL PASS (%d checks)", checks);
    return failed == 0;
}

}  // namespace ue_wrap::call_decode

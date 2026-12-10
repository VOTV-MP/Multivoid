// ue_wrap/engine/input_settings.cpp -- see ue_wrap/engine/input_settings.h.

#include "ue_wrap/engine/input_settings.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/safe_read.h"

#include <cstring>

namespace R = ue_wrap::reflection;

namespace ue_wrap::input_settings {
namespace {

// UE 4.27, engine-stable: FInputActionKeyMapping and FInputAxisKeyMapping are both 0x28 bytes, the row's name an FName at
// 0 and its FKey at 0x10 (the FKey's own first member is the key's FName). An action row's four modifier flags are bits
// 0..3 of the byte at 8, in the order Shift, Ctrl, Alt, Cmd (the engine declares them as four one-bit fields).
constexpr int32_t kRowSize = 0x28;
constexpr int32_t kKeyAt = 0x10;
constexpr int32_t kFlagsAt = 8;
// A bound on the rows read: the game's table holds under a hundred, and a header that claims more is not a table.
constexpr int32_t kMaxRows = 2048;

struct ArrayHeader {
    uint8_t* data;
    int32_t num;
    int32_t max;
};

// A name for logs and compares: ASCII as it is, anything else '?'.
std::string Narrow(const std::wstring& w) {
    std::string s;
    s.reserve(w.size());
    for (wchar_t c : w) s.push_back(c < 0x80 ? static_cast<char>(c) : '?');
    return s;
}

bool ReadRows(void* settings, void* cls, const wchar_t* prop, bool axis, std::vector<KeyUse>& out) {
    const int32_t off = R::FindPropertyOffset(cls, prop);
    if (off < 0) {
        UE_LOGW("input_settings: %ls is not on the game's InputSettings class", prop);
        return false;
    }
    ArrayHeader a{};
    if (!ue_wrap::SafeReadBytes(static_cast<const uint8_t*>(settings) + off, &a, sizeof(a))) return false;
    if (a.num < 0 || a.num > kMaxRows || (a.num > 0 && !a.data)) {
        UE_LOGW("input_settings: %ls reads as %d rows -- not a table", prop, a.num);
        return false;
    }
    for (int32_t i = 0; i < a.num; ++i) {
        uint8_t row[kRowSize];
        if (!ue_wrap::SafeReadBytes(a.data + static_cast<size_t>(i) * kRowSize, row, kRowSize)) return false;
        R::FName name{};
        R::FName key{};
        std::memcpy(&name, row, sizeof(name));
        std::memcpy(&key, row + kKeyAt, sizeof(key));
        KeyUse u;
        u.action = Narrow(R::ToString(name));
        u.key = Narrow(R::ToString(key));
        u.axis = axis;
        if (!axis) {
            u.shift = (row[kFlagsAt] & 1u) != 0;
            u.ctrl = (row[kFlagsAt] & 2u) != 0;
            u.alt = (row[kFlagsAt] & 4u) != 0;
        }
        out.push_back(std::move(u));
    }
    return true;
}

}  // namespace

bool ReadMappings(std::vector<KeyUse>& out) {
    out.clear();
    void* const settings = R::FindClassDefaultObject(L"InputSettings");
    void* const cls = settings ? R::ClassOf(settings) : nullptr;
    if (!cls) {
        UE_LOGW("input_settings: the game's InputSettings object is not found");
        return false;
    }
    return ReadRows(settings, cls, L"ActionMappings", false, out) && ReadRows(settings, cls, L"AxisMappings", true, out);
}

}  // namespace ue_wrap::input_settings

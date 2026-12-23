// ue_wrap/engine/input_settings.cpp -- see ue_wrap/engine/input_settings.h.

#include "ue_wrap/engine/input_settings.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/ftext_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/safe_read.h"

#include <cstring>

namespace R = ue_wrap::reflection;

namespace ue_wrap::input_settings {
namespace {

// A bound on the rows read: the game's table holds under a hundred, and a header that claims more is not a table.
constexpr int32_t kMaxRows = 2048;
// A bound on one row's size: the two engine row structs are 0x28 bytes.
constexpr int32_t kMaxRowBytes = 128;

struct ArrayHeader {
    uint8_t* data;
    int32_t num;
    int32_t max;
};

// Where a row's members are, read from the engine's own row struct (FInputActionKeyMapping or FInputAxisKeyMapping): the
// element size, the row's name, the key's FName (the row's Key member's offset plus FKey::KeyName's), and for an action
// row the three modifier flags. The two structs differ -- the axis row's Key sits ahead of its Scale -- so each is read
// on its own.
struct RowLayout {
    int32_t size = 0;
    int32_t nameAt = -1;
    int32_t keyAt = -1;
    int32_t flagByte[3] = {-1, -1, -1};   // bShift, bCtrl, bAlt
    uint8_t flagMask[3] = {0, 0, 0};
};

bool ResolveLayout(void* cls, const wchar_t* arrayProp, const wchar_t* nameProp, bool withFlags, RowLayout& out) {
    void* const row = R::PropertyArrayInnerStruct(cls, arrayProp);
    if (!row) {
        UE_LOGW("input_settings: the row struct of %ls does not resolve", arrayProp);
        return false;
    }
    out.size = R::StructSize(row);
    out.nameAt = R::FindPropertyOffset(row, nameProp);
    const int32_t keyMember = R::FindPropertyOffset(row, L"Key");
    void* const keyStruct = R::PropertyInnerStruct(row, L"Key");
    const int32_t keyName = keyStruct ? R::FindPropertyOffset(keyStruct, L"KeyName") : -1;
    if (out.size <= 0 || out.size > kMaxRowBytes || out.nameAt < 0 || keyMember < 0 || keyName < 0) {
        UE_LOGW("input_settings: %ls row layout unreadable (size %d, %ls at %d, Key at %d, KeyName at %d)", arrayProp, out.size,
                nameProp, out.nameAt, keyMember, keyName);
        return false;
    }
    out.keyAt = keyMember + keyName;
    if (out.nameAt + static_cast<int32_t>(sizeof(R::FName)) > out.size ||
        out.keyAt + static_cast<int32_t>(sizeof(R::FName)) > out.size) {
        UE_LOGW("input_settings: %ls members run past the row's %d bytes", arrayProp, out.size);
        return false;
    }
    if (!withFlags) return true;
    static const wchar_t* const kFlags[3] = {L"bShift", L"bCtrl", L"bAlt"};
    for (int i = 0; i < 3; ++i) {
        if (!R::FindBoolProperty(row, kFlags[i], out.flagByte[i], out.flagMask[i]) || out.flagByte[i] < 0 ||
            out.flagByte[i] >= out.size) {
            UE_LOGW("input_settings: %ls of the action row does not resolve", kFlags[i]);
            return false;
        }
    }
    return true;
}

// A name for logs and compares: ASCII as it is, anything else '?'.
std::string Narrow(const std::wstring& w) {
    std::string s;
    s.reserve(w.size());
    for (wchar_t c : w) s.push_back(c < 0x80 ? static_cast<char>(c) : '?');
    return s;
}

// An FName from a row's bytes, rendered; false for one that cannot be a name (a negative index or number, one the engine
// renders as nothing, or one the engine faults on), so a row whose name cannot be read is never taken as a row that binds
// nothing.
bool ReadName(const uint8_t* row, int32_t at, std::string& out) {
    R::FName n{};
    std::memcpy(&n, row + at, sizeof(n));
    if (n.ComparisonIndex < 0 || n.Number < 0) return false;
    std::wstring w;
    if (!R::TryToString(n, w)) return false;
    out = Narrow(w);
    return !out.empty();
}

bool ReadRows(void* settings, void* cls, const wchar_t* arrayProp, const wchar_t* nameProp, bool axis,
              std::vector<KeyUse>& out) {
    // The two row layouts are facts of the engine's structs: kept once they resolve, a failed resolve tried again at the
    // next read. Game thread.
    static RowLayout sLayout[2];
    static bool sResolved[2] = {false, false};
    const int which = axis ? 1 : 0;
    if (!sResolved[which]) {
        RowLayout fresh;
        if (!ResolveLayout(cls, arrayProp, nameProp, !axis, fresh)) return false;
        sLayout[which] = fresh;
        sResolved[which] = true;
    }
    const RowLayout& L = sLayout[which];
    const int32_t off = R::FindPropertyOffset(cls, arrayProp);
    if (off < 0) {
        UE_LOGW("input_settings: %ls is not on the game's InputSettings class", arrayProp);
        return false;
    }
    ArrayHeader a{};
    if (!ue_wrap::SafeReadBytes(static_cast<const uint8_t*>(settings) + off, &a, sizeof(a))) return false;
    if (a.num < 0 || a.num > kMaxRows || a.max < a.num || (a.num > 0 && !a.data)) {
        UE_LOGW("input_settings: %ls reads as %d of %d rows -- not a table", arrayProp, a.num, a.max);
        return false;
    }
    for (int32_t i = 0; i < a.num; ++i) {
        uint8_t row[kMaxRowBytes];
        if (!ue_wrap::SafeReadBytes(a.data + static_cast<size_t>(i) * L.size, row, static_cast<size_t>(L.size))) return false;
        KeyUse u;
        u.axis = axis;
        if (!ReadName(row, L.nameAt, u.action) || !ReadName(row, L.keyAt, u.key)) {
            UE_LOGW("input_settings: row %d of %ls has a name that does not read; the table is not trusted", i, arrayProp);
            return false;
        }
        if (!axis) {
            u.shift = (row[L.flagByte[0]] & L.flagMask[0]) != 0;
            u.ctrl = (row[L.flagByte[1]] & L.flagMask[1]) != 0;
            u.alt = (row[L.flagByte[2]] & L.flagMask[2]) != 0;
        }
        out.push_back(std::move(u));
    }
    return true;
}

// The engine's display name of the key `key` names. An FKey is its name first; the engine looks its details up from the
// name. Empty when the call does not run.
std::wstring DisplayNameOf(const std::string& key) {
    static void* sCdo = nullptr;
    static void* sFn = nullptr;
    if (!sFn) {
        void* const cls = R::FindClass(L"KismetInputLibrary");
        sCdo = cls ? R::FindClassDefaultObject(L"KismetInputLibrary") : nullptr;
        sFn = sCdo ? R::FindFunction(cls, L"Key_GetDisplayName") : nullptr;
    }
    if (!sFn) return {};
    ParamFrame f(sFn);
    const R::FName name = fname_utils::StringToFName(std::wstring(key.begin(), key.end()));
    if (!f.valid() || !f.SetRaw(L"Key", &name, static_cast<int32_t>(sizeof(name))) || !Call(sCdo, f)) return {};
    uint8_t text[ftext_utils::kFTextSize] = {};
    if (!f.GetRaw(L"ReturnValue", text, static_cast<int32_t>(sizeof(text)))) return {};
    return ftext_utils::FTextToString(text);
}

}  // namespace

std::wstring KeyLabelOf(const std::string& action) {
    std::vector<KeyUse> rows;
    if (!ReadMappings(rows)) return {};
    for (const KeyUse& u : rows) {
        // Without case: an FName is rendered as whatever first registered it spelled it.
        if (u.axis || ::_stricmp(u.action.c_str(), action.c_str()) != 0) continue;
        if (u.key == "None" || u.key.rfind("Gamepad_", 0) == 0) continue;
        return DisplayNameOf(u.key);
    }
    return {};
}

bool ReadMappings(std::vector<KeyUse>& out) {
    out.clear();
    void* const settings = R::FindClassDefaultObject(L"InputSettings");
    void* const cls = settings ? R::ClassOf(settings) : nullptr;
    if (!cls) {
        UE_LOGW("input_settings: the game's InputSettings object is not found");
        return false;
    }
    return ReadRows(settings, cls, L"ActionMappings", L"ActionName", false, out) &&
           ReadRows(settings, cls, L"AxisMappings", L"AxisName", true, out);
}

}  // namespace ue_wrap::input_settings

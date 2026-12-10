
// ue_wrap/world/game_rules.cpp -- see ue_wrap/world/game_rules.h.

#include "ue_wrap/world/game_rules.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/world/world_singleton.h"
#include "ue_wrap/world/game_mode.h"

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwctype>

namespace ue_wrap::game_rules {
namespace {

namespace R = ue_wrap::reflection;

std::string TrimmedKey(const std::wstring& name) {
    size_t cut = name.size();
    for (size_t i = 0; i + 1 < name.size(); ++i) {
        if (name[i] == L'_' && std::iswdigit(name[i + 1])) { cut = i; break; }
    }
    std::string out;
    out.reserve(cut);
    for (size_t i = 0; i < cut; ++i) out.push_back(static_cast<char>(name[i]));
    return out;
}

std::string PrettyLabel(const std::wstring& name) {
    size_t cut = name.size();
    for (size_t i = 0; i + 1 < name.size(); ++i) {
        if (name[i] == L'_' && std::iswdigit(name[i + 1])) { cut = i; break; }
    }
    std::string out;
    out.reserve(cut + 4);
    bool first = true;
    for (size_t i = 0; i < cut; ++i) {
        wchar_t c = name[i];
        if (c == L'_') { out.push_back(' '); continue; }
        if (first) {
            out.push_back(static_cast<char>(std::towupper(c)));
            first = false;
        } else if (std::iswupper(c)) {
            out.push_back(' ');
            out.push_back(static_cast<char>(std::towlower(c)));
        } else {
            out.push_back(static_cast<char>(c));
        }
    }
    if (out.empty()) out = "(rule)";
    return out;
}

std::string EnumValueName(void* enumObj, uint8_t value) {
    static void* sCdo = nullptr;
    static void* sFn = nullptr;
    if (!enumObj) return {};
    if (!sCdo) sCdo = R::FindClassDefaultObject(L"KismetNodeHelperLibrary");
    if (sCdo && !sFn) sFn = R::FindFunction(R::ClassOf(sCdo), L"GetEnumeratorUserFriendlyName");
    if (!sCdo || !sFn) return {};
    ue_wrap::ParamFrame f(sFn);
    if (!f.valid() || !f.Set<void*>(L"Enum", enumObj) || !f.Set<uint8_t>(L"EnumeratorValue", value)) return {};
    if (!ue_wrap::Call(sCdo, f)) return {};
    R::FString ret{};
    if (!f.GetRaw(L"ReturnValue", &ret, sizeof(ret)) || !ret.Data) return {};
    std::string out;
    for (int32_t i = 0; i + 1 < ret.Num; ++i) out.push_back(static_cast<char>(ret.Data[i]));
    R::EngineFree(ret.Data);
    return out;
}

bool ReadRulesAt(void* owner, const wchar_t* prop, std::vector<RuleField>& out, bool withNames) {
    out.clear();
    void* cls = owner ? R::ClassOf(owner) : nullptr;
    if (!cls) return false;
    const int32_t off = R::FindPropertyOffset(cls, prop);
    void* structObj = R::PropertyInnerStruct(cls, prop);
    if (off < 0 || !structObj) return false;
    uint8_t* base = reinterpret_cast<uint8_t*>(owner) + off;

    for (const R::StructFieldInfo& fi : R::EnumerateStructFields(structObj)) {
        RuleField rf;
        rf.key = TrimmedKey(fi.name);
        rf.label = PrettyLabel(fi.name);

        int32_t bOff = -1;
        uint8_t bMask = 0;
        if (R::FindBoolProperty(structObj, fi.name.c_str(), bOff, bMask) && bOff >= 0) {
            rf.kind = Kind::Bool;
            rf.bval = (base[bOff] & bMask) != 0;
        } else if (fi.size == 4) {
            rf.kind = Kind::Float;
            rf.fval = *reinterpret_cast<float*>(base + fi.offset);
        } else {
            rf.kind = Kind::Enum;
            rf.ival = base[fi.offset];
            if (withNames) {
                rf.valueName = EnumValueName(R::PropertyEnum(structObj, fi.name.c_str()),
                                             static_cast<uint8_t>(rf.ival));
            }
        }
        out.push_back(std::move(rf));
    }
    return !out.empty();
}

}  // namespace

bool ReadLocal(Snapshot& out) {
    out.valid = false;
    out.savedValid = false;
    out.gamemode = -1;
    out.gamemodeName.clear();
    out.fields.clear();
    out.saved.clear();

    void* gi = world_singleton::GameInstance();
    if (!gi) return false;
    void* giClass = R::ClassOf(gi);
    if (!giClass) return false;

    out.gamemode = ue_wrap::game_mode::ReadFrom(gi);
    if (out.gamemode >= 0) out.gamemodeName = ue_wrap::game_mode::NameOrOrdinal(out.gamemode);

    out.valid = ReadRulesAt(gi, L"gameRules", out.fields, /*withNames=*/true);

    const int32_t saveOff = R::FindPropertyOffset(giClass, L"save_gameInst");
    if (saveOff >= 0) {
        void* save = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(gi) + saveOff);
        if (save && R::IsLive(save)) out.savedValid = ReadRulesAt(save, L"localGameRules", out.saved, /*withNames=*/true);
    }
    return out.valid;
}

bool ReadFromSaveObject(void* saveObj, std::vector<RuleField>& out) {
    if (!saveObj || !R::IsLive(saveObj)) {
        out.clear();
        return false;
    }
    return ReadRulesAt(saveObj, L"localGameRules", out, /*withNames=*/true);
}

bool ReadDefaultSavedRules(std::vector<RuleField>& out) {
    void* cdo = R::FindClassDefaultObject(L"saveSlot_C");
    return ReadFromSaveObject(cdo, out);
}

std::vector<EnumChoice> EnumChoicesForRule(const std::string& key) {
    std::vector<EnumChoice> out;
    void* cdo = R::FindClassDefaultObject(L"saveSlot_C");
    void* cls = cdo ? R::ClassOf(cdo) : nullptr;
    void* structObj = cls ? R::PropertyInnerStruct(cls, L"localGameRules") : nullptr;
    if (!structObj) return out;

    void* enumObj = nullptr;
    for (const R::StructFieldInfo& fi : R::EnumerateStructFields(structObj)) {
        if (TrimmedKey(fi.name) == key) {
            enumObj = R::PropertyEnum(structObj, fi.name.c_str());
            break;
        }
    }
    if (!enumObj) return out;

    for (int v = 0; v < 16; ++v) {
        const std::string name = EnumValueName(enumObj, static_cast<uint8_t>(v));
        if (name.empty() || name == "Invalid" || name == "(INVALID)" || name == "None" ||
            name.find("_MAX") != std::string::npos) {
            break;
        }
        bool dup = false;
        for (const EnumChoice& existing : out) {
            if (existing.name == name) { dup = true; break; }
        }
        if (dup) break;
        out.push_back(EnumChoice{v, name});
    }
    return out;
}

std::string SerializeRuleValue(const RuleField& rf) {
    switch (rf.kind) {
        case Kind::Bool:
            return rf.bval ? "1" : "0";
        case Kind::Enum:
            return std::to_string(rf.ival);
        case Kind::Float: {
            char buf[32];
            std::snprintf(buf, sizeof(buf), "%.3f", rf.fval);
            return std::string(buf);
        }
    }
    return {};
}

void ReadUnlockProgress(UnlockProgress& out) {
    out = UnlockProgress{};
    void* saveMain = R::FindObjectByClass(L"save_main_C");
    if (!saveMain || !R::IsLive(saveMain)) return;
    void* cls = R::ClassOf(saveMain);
    if (!cls) return;

    const auto* base = reinterpret_cast<const uint8_t*>(saveMain);
    const int32_t daysOff = R::FindPropertyOffset(cls, L"maxDays");
    if (daysOff >= 0) {
        out.maxDays = *reinterpret_cast<const int32_t*>(base + daysOff);
    }

    const int32_t namesOff = R::FindPropertyOffset(cls, L"achievementsNames");
    const int32_t compOff  = R::FindPropertyOffset(cls, L"achievementsCompleted");
    if (namesOff >= 0 && compOff >= 0) {
        struct RawFNameArr { const R::FName* Data; int32_t Num; int32_t Max; };
        struct RawBoolArr  { const uint8_t*  Data; int32_t Num; int32_t Max; };
        const auto* names = reinterpret_cast<const RawFNameArr*>(base + namesOff);
        const auto* comp  = reinterpret_cast<const RawBoolArr*>(base + compOff);
        if (names->Data && names->Num > 0 && names->Num < 4096 &&
            comp->Data && comp->Num >= names->Num) {
            for (int32_t i = 0; i < names->Num; ++i) {
                if (R::NameEquals(names->Data[i], L"alphaFinish") && comp->Data[i] != 0) {
                    out.alphaFinish = true;
                    break;
                }
            }
        }
    }
}

int ReadDifficulty() {
    static void*   sGiClass = nullptr;
    static int32_t sOff = -1;
    void* gi = world_singleton::GameInstance();
    void* giClass = gi ? R::ClassOf(gi) : nullptr;
    if (!giClass) return -1;
    if (giClass != sGiClass) {
        const int32_t rulesOff = R::FindPropertyOffset(giClass, L"gameRules");
        void* rules = rulesOff >= 0 ? R::PropertyInnerStruct(giClass, L"gameRules") : nullptr;
        if (!rules) return -1;
        sGiClass = giClass;
        sOff = -1;
        for (const R::StructFieldInfo& fi : R::EnumerateStructFields(rules))
            if (TrimmedKey(fi.name) == "difficulty") {
                if (fi.size == 1) sOff = rulesOff + fi.offset;
                else UE_LOGW("game_rules: gameRules.difficulty is %d bytes, not one -- latched OFF; game version "
                             "mismatch?", fi.size);
                break;
            }
    }
    return sOff >= 0 ? static_cast<int>(reinterpret_cast<const uint8_t*>(gi)[sOff]) : -1;
}

const RuleField* NthOfKind(const std::vector<RuleField>& rules, Kind kind, int n) {
    for (const RuleField& f : rules) {
        if (f.kind != kind) continue;
        if (n-- == 0) return &f;
    }
    return nullptr;
}

int ApplySavedToProcess(void* gameInstance, void* save) {
    if (!gameInstance || !save || !R::IsLive(save)) return -1;
    void* giClass = R::ClassOf(gameInstance);
    void* saveClass = R::ClassOf(save);
    if (!giClass || !saveClass) return -1;
    const int32_t dstOff = R::FindPropertyOffset(giClass, L"gameRules");
    const int32_t srcOff = R::FindPropertyOffset(saveClass, L"localGameRules");
    void* dstStruct = R::PropertyInnerStruct(giClass, L"gameRules");
    void* srcStruct = R::PropertyInnerStruct(saveClass, L"localGameRules");
    const int32_t size = R::StructSize(dstStruct);
    if (dstOff < 0 || srcOff < 0 || !dstStruct || dstStruct != srcStruct || size <= 0) return -1;

    uint8_t* dst = reinterpret_cast<uint8_t*>(gameInstance) + dstOff;
    const uint8_t* src = reinterpret_cast<const uint8_t*>(save) + srcOff;
    if (std::memcmp(dst, src, static_cast<size_t>(size)) == 0) return 0;

    std::vector<RuleField> before, saved;
    ReadRulesAt(gameInstance, L"gameRules", before, /*withNames=*/false);
    ReadRulesAt(save, L"localGameRules", saved, /*withNames=*/false);
    int changed = 0;
    for (size_t i = 0; i < before.size() && i < saved.size(); ++i) {
        const RuleField& a = before[i];
        const RuleField& b = saved[i];
        if (a.bval != b.bval || a.ival != b.ival || a.fval != b.fval) ++changed;
    }
    std::memcpy(dst, src, static_cast<size_t>(size));
    return changed;
}

WriteResult WriteSavedRule(void* save, const std::string& key, const std::string& value) {
    if (!save || !R::IsLive(save)) return WriteResult::Unresolved;
    void* saveClass = R::ClassOf(save);
    const int32_t off = saveClass ? R::FindPropertyOffset(saveClass, L"localGameRules") : -1;
    void* structObj = saveClass ? R::PropertyInnerStruct(saveClass, L"localGameRules") : nullptr;
    if (off < 0 || !structObj) return WriteResult::Unresolved;
    uint8_t* base = reinterpret_cast<uint8_t*>(save) + off;

    for (const R::StructFieldInfo& fi : R::EnumerateStructFields(structObj)) {
        if (TrimmedKey(fi.name) != key) continue;
        const char* text = value.c_str();
        char* end = nullptr;
        int32_t bOff = -1;
        uint8_t bMask = 0;
        if (R::FindBoolProperty(structObj, fi.name.c_str(), bOff, bMask) && bOff >= 0) {
            if (value != "0" && value != "1") return WriteResult::BadValue;
            if (value == "1") base[bOff] |= bMask;
            else base[bOff] &= static_cast<uint8_t>(~bMask);
        } else if (fi.size == 4) {
            errno = 0;
            const float f = std::strtof(text, &end);
            if (end == text || *end != '\0' || errno != 0) return WriteResult::BadValue;
            *reinterpret_cast<float*>(base + fi.offset) = f;
        } else {
            errno = 0;
            const long n = std::strtol(text, &end, 10);
            if (end == text || *end != '\0' || errno != 0 || n < 0 || n > 255) return WriteResult::BadValue;
            base[fi.offset] = static_cast<uint8_t>(n);
        }
        return WriteResult::Written;
    }
    return WriteResult::UnknownKey;
}

}  // namespace ue_wrap::game_rules
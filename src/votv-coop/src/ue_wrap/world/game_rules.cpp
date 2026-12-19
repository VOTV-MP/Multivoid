// ue_wrap/world/game_rules.cpp -- see ue_wrap/world/game_rules.h.

#include "ue_wrap/world/game_rules.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/world/world_singleton.h"
#include "ue_wrap/world/game_mode.h"  // the mode byte: a GI member, not one of the rules

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwctype>

namespace ue_wrap::game_rules {
namespace {

namespace R = ue_wrap::reflection;

// The member name with its blueprint tail cut: "fallDamage_8_AEEA..." -> "fallDamage". The cut is
// at the first "_<digit>", which is where the tail always starts; a human sub-word such as
// "enableMG_math" keeps its "_". Unique within the struct, so it is the key a rule is known by.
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

// Trim a GUID-mangled BP member name to its stable human prefix + light prettify:
// "fallDamage_8_AEEA..." -> "Fall damage". The member name is unique within the
// struct (BP enforces it), so the trimmed prefix is a unique key; prettify is
// cosmetic. Cut at the first "_<digit>" (the BP index/GUID tail always starts
// that way; a human sub-word like "enableMG_math" keeps its non-digit "_").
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
            // camelCase word break -> " lowercased".
            out.push_back(' ');
            out.push_back(static_cast<char>(std::towlower(c)));
        } else {
            out.push_back(static_cast<char>(c));
        }
    }
    if (out.empty()) out = "(rule)";
    return out;
}

// The game's display name of one enumerator, through the same library function its rules pane
// fills its combo boxes with. Empty when the library or the enum is not there.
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
    R::EngineFree(ret.Data);  // the returned string is ours: the frame is freed raw, not destructed
    return out;
}

// The rules struct at `owner.<prop>`, member by member. The struct is all bool + TEnumAsByte(1) +
// float(4) (no int32/FName), so: FindBoolProperty -> Bool; else size==4 -> Float; else 1-byte ->
// Enum. A future recook that adds an int32 member would render as Float, caught at the next
// struct re-RE. `withNames` also asks the game for each enum value's display name, one UFunction
// call per enum member: for a reader that shows the rules, not for the boot path's compare.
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

    // The GameInstance through the world singleton, whose hold is revalidated by slot and serial,
    // never by reading the object: a teardown or rehost that freed it reads as gone. Null until it
    // boots.
    void* gi = world_singleton::GameInstance();
    if (!gi) return false;
    void* giClass = R::ClassOf(gi);
    if (!giClass) return false;

    out.gamemode = ue_wrap::game_mode::ReadFrom(gi);
    if (out.gamemode >= 0) out.gamemodeName = ue_wrap::game_mode::NameOrOrdinal(out.gamemode);

    out.valid = ReadRulesAt(gi, L"gameRules", out.fields, /*withNames=*/true);

    // The saved copy, off the save object the GameInstance holds for this world.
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
    if (ReadRulesAt(saveObj, L"localGameRules", out, /*withNames=*/true)) return true;
    static bool said = false;
    if (!said) {
        said = true;
        UE_LOGW("game_rules: ReadFromSaveObject: the save object holds no readable localGameRules; said once");
    }
    return false;
}

bool ReadDefaultSavedRules(std::vector<RuleField>& out) {
    void* cdo = R::FindClassDefaultObject(L"saveSlot_C");
    if (!cdo) {
        static bool said = false;
        if (!said) {
            said = true;
            UE_LOGW("game_rules: ReadDefaultSavedRules: the saveSlot_C default object is not there; said once");
        }
        out.clear();
        return false;
    }
    return ReadFromSaveObject(cdo, out);
}

std::vector<EnumChoice> EnumChoicesForRule(const std::string& key) {
    std::vector<EnumChoice> out;
    void* cdo = R::FindClassDefaultObject(L"saveSlot_C");
    void* cls = cdo ? R::ClassOf(cdo) : nullptr;
    void* structObj = cls ? R::PropertyInnerStruct(cls, L"localGameRules") : nullptr;
    static bool saidStruct = false, saidEnum = false;
    if (!structObj) {
        if (!saidStruct) {
            saidStruct = true;
            UE_LOGW("game_rules: EnumChoicesForRule: saveSlot_C's localGameRules struct does not resolve; said once");
        }
        return out;
    }

    void* enumObj = nullptr;
    for (const R::StructFieldInfo& fi : R::EnumerateStructFields(structObj)) {
        if (TrimmedKey(fi.name) == key) {
            enumObj = R::PropertyEnum(structObj, fi.name.c_str());
            break;
        }
    }
    if (!enumObj) {
        if (!saidEnum) {
            saidEnum = true;
            UE_LOGW("game_rules: EnumChoicesForRule: rule '%s' has no enum object (not an enum rule, or the "
                    "member is gone); said once", key.c_str());
        }
        return out;
    }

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
            std::snprintf(buf, sizeof(buf), "%.9g", rf.fval);   // nine digits read back as the same float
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
    static bool saidDays = false, saidAch = false;
    const int32_t daysOff = R::FindPropertyOffset(cls, L"maxDays");
    if (daysOff >= 0) {
        out.maxDays = *reinterpret_cast<const int32_t*>(base + daysOff);
    } else if (!saidDays) {
        saidDays = true;
        UE_LOGW("game_rules: ReadUnlockProgress: save_main_C has no maxDays; said once");
    }

    const int32_t namesOff = R::FindPropertyOffset(cls, L"achievementsNames");
    const int32_t compOff  = R::FindPropertyOffset(cls, L"achievementsCompleted");
    if ((namesOff < 0 || compOff < 0) && !saidAch) {
        saidAch = true;
        UE_LOGW("game_rules: ReadUnlockProgress: save_main_C has no achievementsNames/achievementsCompleted "
                "(names@%d completed@%d); said once", namesOff, compOff);
    }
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
        } else if (names->Num >= 4096 || (names->Data && names->Num > 0 && (!comp->Data || comp->Num < names->Num))) {
            static bool saidSkip = false;
            if (!saidSkip) {
                saidSkip = true;
                UE_LOGW("game_rules: ReadUnlockProgress: achievementsNames holds %d names and achievementsCompleted %d "
                        "flags (data %p) -- the arrays disagree or are past 4095, alphaFinish stays false; said once",
                        names->Num, comp->Num, static_cast<const void*>(comp->Data));
            }
        }
    }
}

bool ReadAchievements(std::vector<Achievement>& out) {
    out.clear();
    void* saveMain = R::FindObjectByClass(L"save_main_C");
    void* cls = saveMain && R::IsLive(saveMain) ? R::ClassOf(saveMain) : nullptr;
    if (!cls) return false;
    const int32_t namesOff = R::FindPropertyOffset(cls, L"achievementsNames");
    const int32_t compOff  = R::FindPropertyOffset(cls, L"achievementsCompleted");
    if (namesOff < 0 || compOff < 0) return false;
    struct RawArr { const uint8_t* Data; int32_t Num; int32_t Max; };
    const auto* base  = reinterpret_cast<const uint8_t*>(saveMain);
    const auto* names = reinterpret_cast<const RawArr*>(base + namesOff);
    const auto* comp  = reinterpret_cast<const RawArr*>(base + compOff);
    if (!names->Data || names->Num < 0 || names->Num >= 4096) return false;
    for (int32_t i = 0; i < names->Num; ++i) {
        Achievement a;
        a.name = R::ToString(reinterpret_cast<const R::FName*>(names->Data)[i]);
        a.completed = comp->Data && i < comp->Num && comp->Data[i] != 0;
        out.push_back(std::move(a));
    }
    return true;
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
                // One byte, as the rules classify it (ReadRulesAt); a recook that widened it reads as absent.
                if (fi.size == 1) sOff = rulesOff + fi.offset;
                else UE_LOGW("game_rules: gameRules.difficulty is %d bytes, not one -- latched OFF; game version "
                             "mismatch?", fi.size);
                break;
            }
    }
    return sOff >= 0 ? static_cast<int>(reinterpret_cast<const uint8_t*>(gi)[sOff]) : -1;
}

int ReadLatchedDifficulty() {
    void* gm = world_singleton::Gamemode();
    void* cls = gm ? R::ClassOf(gm) : nullptr;
    const int32_t off = cls ? R::FindPropertyOffset(cls, L"difficulty") : -1;
    if (off < 0) return -1;
    // enum_difficulty is a one-byte enum, as the rules struct's member it is copied from.
    return static_cast<int>(reinterpret_cast<const uint8_t*>(gm)[off]);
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
    // One struct type on both sides, or the bytes do not mean the same thing.
    if (dstOff < 0 || srcOff < 0 || !dstStruct || dstStruct != srcStruct || size <= 0) return -1;

    uint8_t* dst = reinterpret_cast<uint8_t*>(gameInstance) + dstOff;
    const uint8_t* src = reinterpret_cast<const uint8_t*>(save) + srcOff;
    // The boot loop re-asserts this on every poll: equal bytes are the common case and cost nothing.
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
    // The members are bools, bytes and one float: a plain value copy is the whole assignment.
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

std::vector<RuleWrite> WriteSavedRules(void* save,
                                       const std::vector<std::pair<std::string, std::string>>& rules) {
    std::vector<RuleWrite> out;
    out.reserve(rules.size());
    std::vector<RuleField> held;
    // Empty when the object is not readable: every entry then says Unresolved.
    if (save && R::IsLive(save)) ReadRulesAt(save, L"localGameRules", held, /*withNames=*/false);
    int written = 0, changed = 0;
    for (const auto& kv : rules) {
        RuleWrite w;
        w.key = kv.first;
        w.after = kv.second;
        for (const RuleField& f : held)
            if (f.key == kv.first) { w.before = SerializeRuleValue(f); break; }
        w.result = WriteSavedRule(save, kv.first, kv.second);
        switch (w.result) {
            case WriteResult::Written:
                ++written;
                if (w.before != w.after) {
                    ++changed;
                    UE_LOGI("game_rules: rule '%s' %s -> %s", w.key.c_str(),
                            w.before.empty() ? "?" : w.before.c_str(), w.after.c_str());
                }
                break;
            case WriteResult::UnknownKey:
                UE_LOGW("game_rules: rule '%s' names no member of the saved rules; not written", w.key.c_str());
                break;
            case WriteResult::BadValue:
                UE_LOGW("game_rules: rule '%s' cannot take '%s'; not written", w.key.c_str(), w.after.c_str());
                break;
            case WriteResult::Unresolved:
                UE_LOGW("game_rules: rule '%s': the save object's rules are unresolved; not written",
                        w.key.c_str());
                break;
        }
        out.push_back(std::move(w));
    }
    UE_LOGI("game_rules: %d of %zu rule(s) written to saveSlot_C %p, %d changed", written, rules.size(), save,
            changed);
    return out;
}

}  // namespace ue_wrap::game_rules

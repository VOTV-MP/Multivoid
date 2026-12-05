
// ue_wrap/world/game_rules.h -- the world rules of the running world (engine substrate).
#pragma once

#include <string>
#include <vector>

namespace ue_wrap::game_rules {

enum class Kind { Bool, Enum, Float };

struct RuleField {
    std::string key;
    std::string label;
    Kind        kind = Kind::Bool;
    bool        bval = false;   // Kind::Bool
    int         ival = 0;       // Kind::Enum: the ordinal
    std::string valueName;      // Kind::Enum: the game's own name for it ("Normal")
    float       fval = 0.f;     // Kind::Float
};

struct EnumChoice {
    int         value = 0;
    std::string name;
};

struct UnlockProgress {
    int  maxDays = 0;
    bool alphaFinish = false;
};

struct Snapshot {
    bool                   valid = false;
    int                    gamemode = -1;
    std::string            gamemodeName;
    std::vector<RuleField> fields;
    bool                   savedValid = false;
    std::vector<RuleField> saved;
};

bool ReadLocal(Snapshot& out);
bool ReadFromSaveObject(void* saveObj, std::vector<RuleField>& out);
bool ReadDefaultSavedRules(std::vector<RuleField>& out);
std::vector<EnumChoice> EnumChoicesForRule(const std::string& key);
std::string SerializeRuleValue(const RuleField& rf);
void ReadUnlockProgress(UnlockProgress& out);

const RuleField* NthOfKind(const std::vector<RuleField>& rules, Kind kind, int n);
int ReadDifficulty();
int ApplySavedToProcess(void* gameInstance, void* save);

enum class WriteResult { Written, UnknownKey, BadValue, Unresolved };
WriteResult WriteSavedRule(void* save, const std::string& key, const std::string& value);

}  // namespace ue_wrap::game_rules
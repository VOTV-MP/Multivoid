// ue_wrap/world/game_rules.h -- the world rules of the running world (engine substrate).
//
// The per-world settings are one struct, Fstruct_gameRules: 36 members, fall damage, difficulty,
// seasons, food spoilage, the minigame and decay toggles. The game keeps it twice. The SAVED copy is
// saveSlot.localGameRules, and a save file names only the rules that differ from the defaults. The
// PER-PROCESS copy is mainGameInstance.gameRules, never saved, and it is the one nearly every rule
// is read from (three are read off the save object: blood loss, experimental WIP, cold swap). One
// blueprint writes the process copy, the game's slot menu on its way into a world, so a load that
// does not pass that menu puts the rules in force itself: ApplySavedToProcess, called by the two
// boots in ue_wrap/engine/engine_save.cpp, on the host and on a joiner alike. A joiner loads the
// host's captured save, whose saved copy is the host's, so every peer ends under the host's rules.
// ReadLocal reads BOTH copies of the local peer, so a rule whose copies differ stays visible.
// Members are enumerated by reflection, so the list adapts if a patch adds or removes a rule.
// Principle 7: the engine read and write only -- ui/ owns the render. Game thread.
#pragma once

#include <string>
#include <vector>

namespace ue_wrap::game_rules {

enum class Kind { Bool, Enum, Float };

// One rule, resolved + read. `key` is the member name with its blueprint tail cut ("fallDamage"),
// the name a rule is known by; `label` is the same, prettified ("Fall damage"); `kind` picks which
// value member is meaningful.
struct RuleField {
    std::string key;
    std::string label;
    Kind        kind = Kind::Bool;
    bool        bval = false;   // Kind::Bool
    int         ival = 0;       // Kind::Enum: the ordinal
    std::string valueName;      // Kind::Enum: the game's own name for it ("Normal"); empty if the
                                //             enum object did not resolve
    float       fval = 0.f;     // Kind::Float
};

// One selectable value of an enum rule: its ordinal and the game's own display name for it.
struct EnumChoice {
    int         value = 0;
    std::string name;
};

// What the local save_main object says has been unlocked: the furthest day reached and whether the
// alpha ending was finished.
struct UnlockProgress {
    int  maxDays = 0;
    bool alphaFinish = false;
};

struct Snapshot {
    bool                   valid = false;
    int                    gamemode = -1;   // mainGameInstance.GameMode ordinal
    std::string            gamemodeName;    // "Story"/"Sandbox"/... or "#N"
    std::vector<RuleField> fields;          // gameRules members, declaration order
    bool                   savedValid = false;  // the save object was up and `saved` was read
    std::vector<RuleField> saved;           // the same members off the save object's localGameRules
};

// Snapshot the local peer's world rules into `out`. Returns false (out.valid
// stays false) if the GameInstance / gameRules struct isn't resolvable yet
// (still booting). Game-thread only.
bool ReadLocal(Snapshot& out);

// The rules of ANY save object (`saveObj.localGameRules`), not only the local world's. GAME THREAD (it
// reads a live engine object). False, said once, when the object holds no readable rules.
bool ReadFromSaveObject(void* saveObj, std::vector<RuleField>& out);
// The rules a new game starts with: the saveSlot_C class default object's `localGameRules`. GAME THREAD.
bool ReadDefaultSavedRules(std::vector<RuleField>& out);
// The selectable values of the enum rule `key`, in ordinal order, from the game's own enum names.
// GAME THREAD (one UFunction call per value); empty, said once, when the struct or the enum does not resolve.
std::vector<EnumChoice> EnumChoicesForRule(const std::string& key);
// A rule's value as the text WriteSavedRule takes: bool "0"/"1", enum ordinal, float "%.3f". Pure: any thread.
std::string SerializeRuleValue(const RuleField& rf);
// Read the unlock progress off the live save_main object. GAME THREAD. Zeroed when the object is not up;
// a member that does not resolve is said once.
void ReadUnlockProgress(UnlockProgress& out);

// The `n`-th rule of `kind` in declaration order, or null. The game's rules pane addresses a rule
// this way: a checkbox row carries the index of its bool among the bools, the slider row of its
// float among the floats, a combo row of its enum among the enums.
const RuleField* NthOfKind(const std::vector<RuleField>& rules, Kind kind, int n);

// The process copy's difficulty ordinal (0 the easiest), one byte read at an offset resolved once from the rules
// struct: no snapshot, no allocation. -1 while the GameInstance or its rules struct is not resolvable. Game thread.
int ReadDifficulty();

// Put the save's rules in force: copy `save.localGameRules` over `gameInstance.gameRules`. The
// game does this in its slot menu on the way into a world (ui_saveSlots, the one blueprint that
// writes the process copy), so a load that does not pass that menu has to do it itself, and BEFORE
// the travel: difficulty, fall damage, water fall damage, nightmares and the grass rule are latched
// on a BeginPlay. Returns how many rules the copy changed, 0 when the two already agreed, -1 when
// either struct could not be resolved (nothing written). Game thread.
int ApplySavedToProcess(void* gameInstance, void* save);

// The outcome of WriteSavedRule.
enum class WriteResult { Written, UnknownKey, BadValue, Unresolved };

// Write one rule into `save.localGameRules`, the saved copy a new game starts from: `key` is a
// RuleField.key, `value` the text of the member's kind (a bool "0" or "1", an enum's ordinal, a
// float). Nothing is written unless the key and the value both parse. Unresolved: the save or its
// rules struct could not be read. Game thread.
WriteResult WriteSavedRule(void* save, const std::string& key, const std::string& value);

}  // namespace ue_wrap::game_rules

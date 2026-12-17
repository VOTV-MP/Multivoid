// coop/dev/settings_section_probe_detail.h -- what the settings-section probe's files share. A private header of
// coop/dev/settings_section_probe*.cpp (src tree, not include/).

#pragma once

#include "ue_wrap/core/cached_obj_ref.h"

#include <cstdint>
#include <string>

namespace coop::dev::settings_section_probe::detail {

inline constexpr const char* kTag = "settings-probe";

// The four rows of the section, in the order they are added and pressed.
enum Row : int { kCheck = 0, kSlider, kCombo, kText, kRows };
inline constexpr const char* kRowName[kRows] = {"check", "slider", "combo", "text"};

// What the rows are set to by hand, and so what a press must move them from.
inline constexpr float kSliderStart = 3.f;
inline constexpr float kSliderMin = 0.f, kSliderMax = 10.f;
inline constexpr const wchar_t* kComboOptions[3] = {L"alpha", L"beta", L"gamma"};
inline constexpr const wchar_t* kTextStart = L"hello";

// The specialCase every row carries: an FName that no branch of ui_settings_C's three special-case switches names.
inline constexpr const wchar_t* kSpecialCase = L"multivoid_probe";
// The variableIndex of a row that must write no game field, and of the red arm's checkbox: bool case 0 of the slot's switch.
inline constexpr int32_t kFreeIndex = -1;
inline constexpr int32_t kRedIndex = 0;

// The objects of the section, held across ticks by slot and serial.
struct Section {
    ue_wrap::CachedObjRef settings;       // the ui_settings_C the rows were added to
    ue_wrap::CachedObjRef scroll;         // its scrollboxRoot
    ue_wrap::CachedObjRef area;           // our UExpandableArea
    ue_wrap::CachedObjRef row[kRows];     // the uicomp_settingsSlot_C of each row
    ue_wrap::CachedObjRef ctl[kRows];     // the control inside it that a player presses
    bool built = false;
    bool red = false;
};
Section& Sec();

// A settingsCopy comparison against the baseline: the same bytes, a difference, or no reading.
enum class Snap { Unchanged, Changed, Unread };

// What the watches saw, written by their callbacks, read by the drill's steps. Game thread.
struct Events {
    bool     pendingBuild = false;   // a ui_settings_C started and has no section yet
    uint32_t startSeq = 0;
    uint32_t changeSeq = 0;
    int      lastRow = -1;
    std::string lastValue;           // what the row's widget held at the change
    Snap     lastSnap = Snap::Unread;   // the settingsCopy comparison made at the change
    std::string lastWhere;           // where the first differing byte is, when there is one
    bool     lastSet = false;        // the change was a set made by a call of ours, not a press
    bool     acceptOurs = false;     // set by the drill around such a call, so the handler it raises is a change
    uint32_t applySeq = 0;
    Snap     applySnap = Snap::Unread;
    uint64_t foreign = 0;            // watched handler calls of rows that are not ours
    uint64_t ours = 0;               // calls of our rows made inside a call of ours (the combo's own set)
};
Events& Ev();

// Reflected calls and field writes on the game's widgets. A class name is the owning class of the function (a
// FindFunction does not climb), null for the object's own class. Game thread.
namespace calls {
bool Void(void* obj, const wchar_t* cls, const wchar_t* fn);
bool SetBool(void* obj, const wchar_t* cls, const wchar_t* fn, const wchar_t* param, bool v);
bool SetFloat(void* obj, const wchar_t* cls, const wchar_t* fn, const wchar_t* param, float v);
bool SetString(void* obj, const wchar_t* cls, const wchar_t* fn, const wchar_t* param, const wchar_t* s);
bool SetText(void* obj, const wchar_t* cls, const wchar_t* fn, const wchar_t* param, const wchar_t* s);
bool GetBool(void* obj, const wchar_t* cls, const wchar_t* fn, bool& out);
bool GetFloat(void* obj, const wchar_t* cls, const wchar_t* fn, float& out);
bool GetString(void* obj, const wchar_t* cls, const wchar_t* fn, std::wstring& out);
bool GetText(void* obj, const wchar_t* cls, const wchar_t* fn, std::wstring& out);

bool WriteInt(void* obj, const wchar_t* prop, int32_t v);
bool WritePtr(void* obj, const wchar_t* prop, void* v);
bool WriteName(void* obj, const wchar_t* prop, const wchar_t* name);
bool WriteText(void* obj, const wchar_t* prop, const wchar_t* s);
int32_t TArrayNum(void* obj, const wchar_t* prop);   // -1 when the property is not found

std::string Narrow(const std::wstring& w);
}  // namespace calls

// The section is added to the started screen. False, with why, when a widget could not be made.
namespace build {
bool Make(void* settings, bool red, const char** why);

enum class Served { Idle, Built, Failed };
// The section is added to a settings screen that has started and collected its rows, once it is the screen the gamemode's menu
// shows; the game's settings are the baseline from then on. Idle while there is nothing to do or the screen is not ready.
// Failed carries why, and is said once. Asked each frame tail. Game thread.
Served Service(bool red, const char** why);
}

// The pause arm: the drill that opens the pause menu in a gameplay world, presses its Settings button, and says whether the
// settings screen that is shown took the section. Once per frame tail while the arm is on. Game thread.
namespace pause {
void OnFrameTail();
}

// The script-gate post watches and the byte comparison of settingsCopy.
namespace watch {
enum class State { Pending, Live, Dead };
// Registers each watch not yet settled (and holds the gate while the probe runs); asked every tick until all settle.
void Install();
// Pending until every watch has settled, Live when all are live, Dead with the first dead one named.
State Poll(const char** deadWhich);
// The byte snapshot of settingsCopy taken now, the baseline later comparisons are made against. False when it cannot be read.
bool Baseline();
// The row's widget value as text, "?" when it cannot be read.
std::string ReadBack(Row r);
// The verdict's end of the watches: the summary of the handler calls that were not ours, then every watch retired and the
// gate hold released. Called once, from the verdict.
void Close();
}  // namespace watch

}  // namespace coop::dev::settings_section_probe::detail

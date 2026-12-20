// ui/mod_settings/mod_settings_detail.h -- what the files of ui/mod_settings share (a private header: src tree, not include/).
// The table's types, the section's objects, the stage and the events the watches write. Game thread, but for the table.

#pragma once

#include "coop/config/config_registry.h"
#include "l10n/mark.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ue_wrap/core/cached_obj_ref.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace ui::mod_settings::detail {

inline constexpr const char* kTag = "mod-settings";

// The catalogue context of a section header; a row's label and description are context-free msgids, so a text the F1 menu
// already carried keeps its translation.
inline constexpr const char* kSectionCtx = "settings section";

// The slot's variableType: the page of its widget switcher. Picture is the button page: the button holds a picture and a label.
enum class Kind : uint8_t { Check, FloatSlider, Combo, Text, Picture };

// The pair of rows of the name colour, which stay in step: the preset combo and the exact text.
enum class Link : uint8_t { None, ColourPreset, ColourText };

// One choice of a combo: the row's value, and the words the player reads.
struct Option {
    std::string  token;
    std::wstring label;
};
using OptionsFn = void (*)(std::vector<Option>& out);

// One row of the table, as mod_settings_rows.inc gives it. `read` is the row's value as the stage compares it (a flag "1"/"0", a
// number at the row's decimals, an enum or string token); `write` and `reset` are the writers the F1 pane of that row used. A text
// row (and a nameplate Custom row) has no `reset` (null): the game's Reset keeps what the player typed or chose. `reset` says whether it set
// anything (a row at its default is left).
struct Entry {
    Kind        kind;
    int         section;
    const coop::config_registry::Row* row;
    const char* label;       // msgid; null for a font row, whose label is the role's
    const char* desc;        // msgid
    int         role;        // a font row's role, else -1
    double      lo, hi;      // a slider's range
    int         decimals;    // a float slider's digits
    OptionsFn   options;     // a combo's choices
    std::string (*read)();
    bool        (*write)(const std::string& token);
    bool        (*reset)();
    Link        link;        // one of the name colour's two rows, else None
};

struct SectionInfo {
    const char* header;      // msgid
};

// The table, in the order the .inc lists it. Built once; read from the game thread.
const Entry*       Entries(size_t& count);
const SectionInfo* Sections(size_t& count);

// The counts, known at compile time from the same .inc.
enum SectionId : int {
#define MS_SECTION(id, header) id,
#define MS_CHECK(...)
#define MS_FLOAT(...)
#define MS_ENUM(...)
#define MS_FAILCLOSED(...)
#define MS_FAILCLOSED_KEPT(...)
#define MS_CHECK_KEPT(...)
#define MS_PICK(...)
#define MS_TEXT(...)
#define MS_NICK(...)
#define MS_SKIN(...)
#define MS_COLOUR(...)
#define MS_COLOUR_TEXT(...)
#define MS_FONT(...)
#include "ui/mod_settings/mod_settings_rows.inc"
#undef MS_SECTION
#undef MS_CHECK
#undef MS_FLOAT
#undef MS_ENUM
#undef MS_FAILCLOSED
#undef MS_FAILCLOSED_KEPT
#undef MS_CHECK_KEPT
#undef MS_PICK
#undef MS_TEXT
#undef MS_NICK
#undef MS_SKIN
#undef MS_COLOUR
#undef MS_COLOUR_TEXT
#undef MS_FONT
    kSectionCount
};
enum : size_t {
    kEntryCount = 0
#define MS_SECTION(id, header)
#define MS_CHECK(...) + 1
#define MS_FLOAT(...) + 1
#define MS_ENUM(...) + 1
#define MS_FAILCLOSED(...) + 1
#define MS_FAILCLOSED_KEPT(...) + 1
#define MS_CHECK_KEPT(...) + 1
#define MS_PICK(...) + 1
#define MS_TEXT(...) + 1
#define MS_NICK(...) + 1
#define MS_SKIN(...) + 1
#define MS_COLOUR(...) + 1
#define MS_COLOUR_TEXT(...) + 1
#define MS_FONT(...) + 1
#include "ui/mod_settings/mod_settings_rows.inc"
#undef MS_SECTION
#undef MS_CHECK
#undef MS_FLOAT
#undef MS_ENUM
#undef MS_FAILCLOSED
#undef MS_FAILCLOSED_KEPT
#undef MS_CHECK_KEPT
#undef MS_PICK
#undef MS_TEXT
#undef MS_NICK
#undef MS_SKIN
#undef MS_COLOUR
#undef MS_COLOUR_TEXT
#undef MS_FONT
};

// The specialCase every row carries: an FName that no branch of ui_settings_C's three special-case switches names, and a
// variableIndex no struct member of the game's settings has, so the game's own handler never writes its settingsCopy.
inline constexpr const wchar_t* kSpecialCase = L"multivoid_setting";
inline constexpr int32_t kFreeIndex = -1;

// The ui_menu_C member that holds the menu's pages (the settings screen, the Binds screen): the page switcher.
inline constexpr const wchar_t* kMenuSwitcher = L"switcher_widgets";

// The objects of the section, held across ticks by slot and serial.
struct Section {
    ue_wrap::CachedObjRef settings;               // the ui_settings_C the section was added to
    ue_wrap::CachedObjRef scroll;                 // its scrollboxRoot
    ue_wrap::CachedObjRef area[kSectionCount];    // one UExpandableArea per section
    ue_wrap::CachedObjRef row[kEntryCount];       // the uicomp_settingsSlot_C of each row
    ue_wrap::CachedObjRef ctl[kEntryCount];       // the control inside it that a player presses
    bool built = false;
};
Section& Sec();   // mod_settings_objects.cpp, the lowest file: it calls none of the rest
// A UExpandableArea's own bIsExpanded, read live (what a player sees), and its header text block (the part a player presses to fold
// it); false and null for no area. (mod_settings_objects.cpp.)
bool AreaExpanded(void* area);
void* AreaHeader(void* area);
// An object a raw read or write is about to touch is live and of the class the call names; false, with why, when it is not.
// (mod_settings_objects.cpp.)
bool ExpectClass(void* obj, const wchar_t* cls, const wchar_t* what, const char** why);

// What the section and the Binds screen's rows both build with (mod_settings_section.cpp).
// CreateWidget, a widget of a Blueprint class: declared in ui/mod_settings/mod_settings_calls.h.
// An expandable area as the game's own sections are: the header text, area and body spawned and styled from the donor section
// `donorMember` of `donorOwner`, then (after the caller put its rows in the body) attached to the scroll box.
struct Area {
    void* area = nullptr;
    void* header = nullptr;
    void* body = nullptr;
};
bool BeginArea(void* donorOwner, const wchar_t* donorMember, void* scroll, const std::wstring& title, Area& out, const char** why);
bool EndArea(void* scroll, const Area& a, const char** why);

// The section (mod_settings_section.cpp).
// What a row that changes by itself (the skin row's list pick) tells its caller: the row's index. The watches hand the stage's
// OnChange, so the row kind never calls the stage.
using ChangedFn = void (*)(size_t index);
// Added to the started screen: false, with why, when a widget could not be made. `changed` is what the rows that change by
// themselves call when they do.
bool Make(void* settings, ChangedFn changed, const char** why);
// Every row's widget set to its row's value, or one row's. No handler runs for a set (the combo's, a Direct selection, is
// ignored by the watch).
void FillAll();
void Fill(size_t index);
// One row's widget set to a token (the row's own value, or the one a linked row asks for).
void FillToken(size_t index, const std::string& token);
// What a row's widget holds, as the row's token (the stage's value); false when the widget cannot be read.
bool WidgetToken(size_t index, std::string& out);
// Which row owns this slot object, or -1.
int RowOfSlot(void* slot);

// The stage (mod_settings_stage.cpp): the values the player changed and has not applied.
struct Events {
    uint32_t startSeq = 0;
    uint32_t changeSeq = 0;
    int      lastRow = -1;
    uint32_t applySeq = 0;
    uint32_t backSeq = 0;
    uint32_t resetSeq = 0;
    uint32_t fillSeq = 0;
};
Events& Ev();
// A row's widget changed: its value is staged, or unstaged when it is the row's own value again.
void OnChange(size_t index);
// The value staged for a row, false when none is (mod_settings_stage.cpp). The nameplate section reads it to show a style that
// is not applied yet.
bool StagedToken(size_t index, std::string& out);
// `token` staged for a row as a change of its widget would be (the widget is not read, nor set); an unchanged value unstages.
void StageToken(size_t index, const std::string& token);
// The game's Apply: every staged value is written through its row's writer, then the rows are filled again.
void OnApply();
// The game's Back: the stage is dropped.
void OnBack();
// The game's Reset: every row but a text row goes to its default and is written; a text row keeps what the player typed.
void OnReset();
// Drops the stage alone (a screen that is replaced).
void DropStage();
// The screen started again, or a section was built: the stage is dropped and every row is filled from its row.
void OnOpen();

// The observers (mod_settings_watch.cpp) the Binds screen's hold relies on: its button, its Back, and the settings screen's Back and
// the menu's Settings button. Null when every one is live, else the label of the first that is not.
const char* BindsObserverMissing();

}  // namespace ui::mod_settings::detail

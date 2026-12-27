// ui/mod_settings/mod_settings_detail.h -- what the files of ui/mod_settings share (a private header: src tree, not include/).
// The table's types, the section's objects, the stage and the events the watches write. Game thread, but for the table.

#pragma once

#include "coop/config/config.h"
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

// The catalogue context of a section header; a row's label and description are context-free msgids.
inline constexpr const char* kSectionCtx = "settings section";
// The catalogue context of a MS_SERVER_OWNED row's label: its one word may stand elsewhere in another sense.
inline constexpr const char* kOwnedRowCtx = "settings row";
// The catalogue context of a text row's hint, the one the mod's own text boxes use.
inline constexpr const char* kHintCtx = "field hint";

// The slot's variableType: the page of its widget switcher. Picture is the button page: the button holds a picture and a label.
// Action and Info are on the button page too and Meter on the float slider's; none of the three has a value (HasValue): an act
// is a button, a fact a short text, a meter a reading the player only looks at, and a place an act with the folder it changes
// written beside its button.
enum class Kind : uint8_t { Check, FloatSlider, Combo, Text, Picture, Action, Info, Meter, Place };

// The pair of rows of the name colour, which stay in step: the preset combo and the exact text.
enum class Link : uint8_t { None, ColourPreset, ColourText };

// One choice of a combo: the row's value, and the words the player reads.
struct Option {
    std::string  token;
    std::wstring label;
    std::wstring about;   // what this choice adds under the row's description while it is shown
};
using OptionsFn = void (*)(std::vector<Option>& out);

// What an act's button does, and what a fact row shows. A fact is read when the screen is opened: its short value, and its
// description, which arrives as the table's translated text and may be added to. False: the row is hidden.
using PressFn = void (*)();
using InfoFn = bool (*)(std::wstring& value, std::wstring& description);

// What a meter reads now (the section clamps it to the entry's range), and whether its row stands. The row's rule is handed the
// lookup of what is chosen on the screen for a config row, so a meter's reader knows nothing of the table it stands in.
using LevelFn = float (*)();
using ChosenFn = std::string (*)(const coop::config_registry::Row*);
using ShownFn = bool (*)(ChosenFn chosen);

// What a row shows and allows now. `shown`: not Collapsed. `enabled`: its control and label answer a press (the slot itself is
// never disabled, since a disabled slot takes no hover and the description is read on hover); a change of a row that is not
// enabled in the state last applied stages nothing. `keepStaged`: when the row locks, the value staged for it stays (else it is
// dropped and the widget shows what the config holds). `token`: what the row's widget shows instead of the row's own value,
// null or empty for the own value; it points at storage that outlives the call (a literal or a table). `why`: what a closed row
// says under the pointer, above its own text, a marked msgid; null for an open row and for one with nothing to say.
struct RowState {
    bool        shown;
    bool        enabled;
    bool        keepStaged = false;
    const char* token = nullptr;
    const char* why = nullptr;
    constexpr bool operator==(const RowState& o) const {
        return shown == o.shown && enabled == o.enabled && keepStaged == o.keepStaged && token == o.token && why == o.why;
    }
};

// THE rule of a row's state, a pure function of the session's side, what the row declares and whether this player holds
// the right to it. A Server or Host row is the hosting machine's: a client in a session does not see it, but for a Server
// row he is trusted with (`held`), which is shown and enabled. A Host row is never a client's. Every other row, and every
// row on the host or with no session, is shown and enabled.
constexpr bool IsHostingScope(coop::config_registry::RowScope scope) {
    return scope == coop::config_registry::RowScope::Server || scope == coop::config_registry::RowScope::Host;
}
constexpr RowState StateFor(coop::config::SessionSide side, coop::config_registry::RowScope scope, bool held = false) {
    if (!IsHostingScope(scope) || side != coop::config::SessionSide::Client) return {true, true};
    if (scope == coop::config_registry::RowScope::Server && held) return {true, true};
    return {false, false};
}
namespace state_check {
using S = coop::config::SessionSide;
using C = coop::config_registry::RowScope;
static_assert(StateFor(S::None, C::Server) == RowState{true, true}, "no session: a server row is the player's own");
static_assert(StateFor(S::None, C::Host) == RowState{true, true}, "no session: a hosting row is the player's own");
static_assert(StateFor(S::None, C::Player) == RowState{true, true}, "no session: a player row");
static_assert(StateFor(S::None, C::Machine) == RowState{true, true}, "no session: a machine row");
static_assert(StateFor(S::None, C::Dev) == RowState{true, true}, "no session: a dev row");
static_assert(StateFor(S::Host, C::Server) == RowState{true, true}, "the host edits its server rows");
static_assert(StateFor(S::Host, C::Host) == RowState{true, true}, "the host edits its hosting rows");
static_assert(StateFor(S::Host, C::Player) == RowState{true, true}, "the host's player rows are its own");
static_assert(StateFor(S::Host, C::Machine) == RowState{true, true}, "the host's machine rows are its own");
static_assert(StateFor(S::Host, C::Dev) == RowState{true, true}, "the host's dev rows are its own");
static_assert(StateFor(S::Client, C::Server) == RowState{false, false}, "a client does not see a server row");
static_assert(StateFor(S::Client, C::Host) == RowState{false, false}, "a client does not see a hosting row");
static_assert(StateFor(S::Client, C::Player) == RowState{true, true}, "a player's own row is a client's to edit");
static_assert(StateFor(S::Client, C::Machine) == RowState{true, true}, "a machine row is a client's to edit");
static_assert(StateFor(S::Client, C::Dev) == RowState{true, true}, "a dev row is a client's to edit");
static_assert(!StateFor(S::Client, C::Server).keepStaged && StateFor(S::Client, C::Server).token == nullptr,
              "the scope rule drops a staged value when the row leaves and shows the row's own value");
static_assert(StateFor(S::Client, C::Server, true) == RowState{true, true}, "a trusted client edits a server row");
static_assert(StateFor(S::Client, C::Host, true) == RowState{false, false}, "no right opens a hosting row to a client");
static_assert(StateFor(S::Client, C::Player, true) == RowState{true, true}, "a right changes no player row");
static_assert(StateFor(S::Client, C::Machine, true) == RowState{true, true}, "a right changes no machine row");
static_assert(StateFor(S::Client, C::Dev, true) == RowState{true, true}, "a right changes no dev row");
static_assert(StateFor(S::None, C::Server, true) == RowState{true, true} && StateFor(S::Host, C::Server, true) == RowState{true, true},
              "a right takes nothing from the host or a player alone");
}  // namespace state_check

// One row of the table, as mod_settings_rows.inc gives it. `read` is the row's value as the stage compares it (a flag "1"/"0", a
// number at the row's decimals, an enum or string token); `write` and `reset` are the row's writers, `write` answering what
// became of the value (Apply says a refused one, and one held but not saved, at the page's foot). A row
// with no `reset` (null) is one the game's Reset leaves: what the player typed or chose (a text row, a nameplate Custom row), or a
// rule other players live under. `reset` says whether it set anything (a row at its default is left).
// An act, a fact and a meter stand on no config row: `row`, `read`, `write` and `reset` are null, and nothing is staged,
// applied, reset, saved or searched by value for them. Every reader of those fields asks HasValue first.
// A server rule kept outside the config has `read` and `write` and no `row`: it stages and applies like a row, and every
// reader of `row` copes with its absence. It and its act carry their scope themselves (`server`).
struct Entry {
    Kind        kind;
    int         section;
    const coop::config_registry::Row* row;
    const char* label;       // msgid
    const char* desc;        // msgid
    double      lo, hi;      // a slider's range
    int         decimals;    // a float slider's digits
    OptionsFn   options;     // a combo's choices
    std::string (*read)();
    coop::config::SetResult (*write)(const std::string& token);
    bool        (*reset)();
    Link        link;        // one of the name colour's two rows, else None
    const char* ident = nullptr;    // an act's, a fact's or a meter's name; null for a row with a value
    const char* button = nullptr;   // an act's button (msgid)
    PressFn     press = nullptr;    // an act
    InfoFn      info = nullptr;     // a fact
    LevelFn     level = nullptr;    // a meter
    ShownFn     shown = nullptr;    // a meter
    bool        server = false;     // no config row, and a server rule's scope
    const char* labelCtx = nullptr; // the label's catalogue context, null for a context-free one
    const char* hint = nullptr;     // a text row's grey words while it is empty: a msgid of kHintCtx, or words no pack holds
};

// Whether an entry has a value of its own: a value to read, a widget that stages, a part in Apply and Reset.
constexpr bool HasValue(const Entry& e) { return e.read != nullptr; }
// What tells one entry from another: its row's key, else its identifier.
inline const char* NameOf(const Entry& e) { return e.row ? e.row->key : e.ident; }
// The scope that decides who sees the entry: its row's, or the one it carries; false for an entry with none.
inline bool EntryScope(const Entry& e, coop::config_registry::RowScope& out) {
    if (e.server) {
        out = coop::config_registry::RowScope::Server;
        return true;
    }
    return e.row && coop::config_registry::ScopeOf(e.row, out);
}

// The line of words at the head of a section's body: its msgid, null when none is shown now, and the name that fills its %1$s,
// empty for a line with none.
struct HeadText {
    const char* msgid = nullptr;
    std::string name;
};

struct SectionInfo {
    const char* header;      // msgid
    // The head line by the session's side and by whether a row of the section stands on it, a search aside; null for a
    // section with none.
    HeadText (*head)(coop::config::SessionSide side, bool rowStands);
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
#define MS_ACTION(...)
#define MS_INFO(...)
#define MS_METER(...)
#define MS_PLACE(...)
#define MS_SERVER_CHECK(...)
#define MS_SERVER_ENUM(...)
#define MS_SERVER_METRES(...)
#define MS_SERVER_PICK(...)
#define MS_SERVER_TEXT(...)
#define MS_SERVER_NUMBER(...)
#define MS_SERVER_OWNED(...)
#define MS_SERVER_ACTION(...)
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
#undef MS_ACTION
#undef MS_INFO
#undef MS_METER
#undef MS_PLACE
#undef MS_SERVER_CHECK
#undef MS_SERVER_ENUM
#undef MS_SERVER_METRES
#undef MS_SERVER_PICK
#undef MS_SERVER_TEXT
#undef MS_SERVER_NUMBER
#undef MS_SERVER_OWNED
#undef MS_SERVER_ACTION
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
#define MS_ACTION(...) + 1
#define MS_INFO(...) + 1
#define MS_METER(...) + 1
#define MS_PLACE(...) + 1
#define MS_SERVER_CHECK(...) + 1
#define MS_SERVER_ENUM(...) + 1
#define MS_SERVER_METRES(...) + 1
#define MS_SERVER_PICK(...) + 1
#define MS_SERVER_TEXT(...) + 1
#define MS_SERVER_NUMBER(...) + 1
#define MS_SERVER_OWNED(...) + 1
#define MS_SERVER_ACTION(...) + 1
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
#undef MS_ACTION
#undef MS_INFO
#undef MS_METER
#undef MS_PLACE
#undef MS_SERVER_CHECK
#undef MS_SERVER_ENUM
#undef MS_SERVER_METRES
#undef MS_SERVER_PICK
#undef MS_SERVER_TEXT
#undef MS_SERVER_NUMBER
#undef MS_SERVER_OWNED
#undef MS_SERVER_ACTION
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
    ue_wrap::CachedObjRef scroll;                 // our own scroll box, the areas in it (mod_settings_page)
    // Our page: the game's list beside ours and the visibility it was found with, the button that swaps them and its word,
    // the button row's canvas slot and the offsets it had, and whether ours is the list shown.
    ue_wrap::CachedObjRef gameList, pageButton, pageLabel, rowSlot;
    float rowOffsets[4] = {};
    uint8_t gameVis = 0;
    bool ours = false;
    ue_wrap::CachedObjRef area[kSectionCount];    // one UExpandableArea per section
    ue_wrap::CachedObjRef head[kSectionCount];    // the text block of a section's head line (null for a section with none)
    ue_wrap::CachedObjRef row[kEntryCount];       // the uicomp_settingsSlot_C of each row
    ue_wrap::CachedObjRef ctl[kEntryCount];       // the control inside it that a player presses
    // What the state pass last applied, so a pass touches the engine only for what changed (0 = not applied yet).
    bool locked[kEntryCount] = {};                // the row was not enabled
    uint8_t vis[kEntryCount] = {};                // the slot's visibility + 1
    uint8_t areaVis[kSectionCount] = {};          // the area's visibility + 1
    uint8_t headVis[kSectionCount] = {};          // the head line's visibility + 1
    const char* headShown[kSectionCount] = {};    // the msgid the head line shows
    std::string headName[kSectionCount];          // and the name in it
    // The words the row's name carries on its widget besides its label (LabelOf): that a change of it is for everyone, and
    // what its value is now, where that moved under a staged one.
    bool everyone[kEntryCount] = {};
    std::string nowShown[kEntryCount];
    uint8_t enabledSet[kEntryCount] = {};         // 1 enabled, 2 disabled
    std::string shownToken[kEntryCount];          // the token the widget was last filled with by a state's `token`
    // What the row's description holds above and below its own text: the reason the last pass closed it (null: none) and what the
    // shown choice of a combo adds.
    const char* why[kEntryCount] = {};
    std::wstring about[kEntryCount];
    // The game's search test per row, for the text it last ran with: a pass with the same text asks the engine nothing.
    std::wstring filterQuery;
    bool filterKnown[kEntryCount] = {};
    bool filterMatch[kEntryCount] = {};
    // A hosting text row is refilled by a change of the config only when its stored value changed, so a change of another row
    // does not take the words a host is typing.
    std::string textFilled[kEntryCount];
    bool textSeen[kEntryCount] = {};
    bool infoShown[kEntryCount] = {};             // a fact row's last read said there is something to show
    float meterAt[kEntryCount] = {};              // the reading a meter's handle stands at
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
// A struct property of `src` copied whole onto the same property of `dst`, its brushes' handles zeroed; false when the two do
// not hold it at one offset. A raw write. (mod_settings_objects.cpp.)
bool CloneProp(void* dst, void* src, const wchar_t* prop);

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
// themselves call when they do; `shown` runs each time our page comes up.
bool Make(void* settings, ChangedFn changed, void (*shown)(), const char** why);
// Every row's widget set to its row's value, or one row's. No handler runs for a set (the combo's, a Direct selection, is
// ignored by the watch).
void FillAll();
void Fill(size_t index);
// A meter's handle and value box set to its reading. Without `always`, a reading that moved less than half a unit writes
// nothing.
void FillMeter(size_t index, bool always);
// One row's widget set to a token (the row's own value, or the one a linked row asks for).
void FillToken(size_t index, const std::string& token);
// What a row's widget holds, as the row's token (the stage's value); false when the widget cannot be read.
bool WidgetToken(size_t index, std::string& out);
// The standing sections' words written again after the mod's language changed: headers, rows and the part's own. The widgets
// stay, so folded areas, the scroll offset, what is staged and the click bindings do too.
void Relabel();
// Which row owns this slot object, or -1.
int RowOfSlot(void* slot);
// The place in the table of the entry named `ident` (an act's, a fact's, a meter's or a rule's kept outside the config),
// kEntryCount when there is none.
size_t EntryNamed(const char* ident);
// A combo whose choices say something of themselves: the row's description, then what the choice of `token` says.
void DescribeShown(size_t index, const std::string& token);
// The hover text of a standing row with a name of its own: why it is closed, its own text, what its shown choice adds; false
// when it could not be written. (mod_settings_description.cpp.) A fact row's comes with its value, from FillInfo.
bool DescribeRow(size_t index, const Entry& e);
// A value written as text beside a row (mod_settings_section.cpp): the size and the colour of the value a slider row shows.
bool StyleValueText(void* row, void* text, const char** why);
// The name a row shows: its msgid's translation, with what the state pass adds to it (Section::everyone, nowShown).
std::wstring LabelOf(const Entry& e);
// One standing row's words written again: its name and description, an act's button, a combo's choices.
void RelabelRow(size_t index);

// The staged values (mod_settings_staged.cpp): what each row's widget changed to and the config does not hold yet. A store that
// calls nothing above it. A state function reads it for another row: the nameplate section's Custom rows follow the style that is
// staged and not applied yet.
bool HasStaged(size_t index);
// The value staged for a row, false when none is.
bool StagedToken(size_t index, std::string& out);
// The value the player sees in the row of `e` at `index`: what is staged for it, else what the config holds.
std::string ChosenToken(size_t index, const Entry& e);
// `was` is the value in force when the row was first staged, kept until the stage of that row drops.
void PutStaged(size_t index, const std::string& token, std::string was = {});
const std::string& StagedOver(size_t index);
void DropStaged(size_t index);
// Drops every row's (also for a screen that is replaced).
void DropStage();
// Drops every row's but `kept`'s, whose refused value and held table stay for the next Apply; kEntryCount keeps none.
void DropStageBut(size_t kept);

// The stage (mod_settings_stage.cpp): what a change, Apply, Back and Reset do to the staged values.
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
// `token` staged for a row as a change of its widget would be (the widget is not read, nor set); an unchanged value unstages.
// The states are applied after it (the staged value may open or close other rows).
void StageToken(size_t index, const std::string& token);
// The game's Apply: every staged value is written through its row's writer, then the rows are filled again.
void OnApply();
// The game's Back: the stage is dropped.
void OnBack();
// The game's Reset: every row with a reset goes to its default and is written; the others stay as they are.
void OnReset();

// The states (mod_settings_state.cpp). Every decision about a row's shown or enabled state goes through StateFor and
// ApplyStates; nothing else reads the session's side. ApplyStates sets, for every entry, its visibility and whether its control
// answers, then each area's visibility, in one pass; the search text is read from the screen's box each time. False when
// the sections do not stand; else whether a search text stands. Game thread.
bool ApplyStates();
// How many state passes have run to their end.
uint32_t StatePasses();
// What the state pass applied is forgotten, so the next pass writes every widget (the widgets were all filled again).
void ForgetApplied();
// Whether the row stood on the screen at the last pass: neither its own state nor the search hid it.
bool RowStands(size_t index);
// One row's widget filled with what the row shows now: the token its state asks for, else its staged value, else its own value.
void FillShown(size_t index);
// The scope rule on what an entry's config row declares: whether the session lets this machine write the row (what a snapshot and
// a restore of values ask).
RowState ScopeState(const Entry& e, coop::config::SessionSide side);
// An entry's state for `side`: what its section says of it (mod_settings_part.h), else the scope rule.
RowState StateOf(const Entry& e, coop::config::SessionSide side);
// The config's notice that the server rows or the session's side changed: the rows holding no staged value are filled again,
// then ApplyStates. Registered with coop::config::SubscribeServerRows.
void OnServerRows();
// The game's search box changed, and its Hide all was pressed: ours follow (mod_settings_state.cpp).
void OnSearchChanged();
void OnHideAll();
// Registers OnServerRows with the config, and the rights observer behind the head lines, once.
void SubscribeStates();
// The screen started again, or a section was built: the stage is dropped and every row is filled from its row.
void OnOpen();

// The observers (mod_settings_watch.cpp) the Binds screen's hold relies on: its button, its Back, and the settings screen's Back and
// the menu's Settings button. Null when every one is live, else the label of the first that is not.
const char* BindsObserverMissing();

}  // namespace ui::mod_settings::detail

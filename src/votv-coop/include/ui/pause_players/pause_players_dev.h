// ui/pause_players/pause_players_dev.h -- [dev] what the Players page's drill (coop/dev/pause_players_drill.h) reads and drives: the page's
// counters, its widgets to aim a posted press at, synthetic rows through the model's own entry, and the red knobs, each a
// switch on one production path (probes are exempt from RULE 2, as the browser-state drill's are). Game thread only.

#pragma once

#include "coop/permissions/grants_core.h"
#include "coop/player/roster_ledger.h"  // BuildMark, the build row's

#include <cstdint>
#include <string>

namespace ui::pause_players::dev {

// The run's red knob for `arm`: true when the pause_players_drill row reads "<arm>_red". Latched on first call.
bool Red(const char* arm);

struct Counts {
    unsigned enter = 0;     // enterPause watch fires on the pause instance
    unsigned resume = 0;    // resume watch fires on a menu this page holds
    unsigned built = 0;     // page builds that succeeded (every delegate bound)
    unsigned opened = 0;    // shows that ran the open work
    unsigned closed = 0;    // close works that ran with the page shown
    unsigned menuDrops = 0; // menus the page dropped because they died or were replaced
    unsigned frames = 0;    // pause frames the shown page ran, counted once what follows a change is repainted
};
const Counts& Seen();

bool WatchesLive();
bool PageShownNow();
int  PageIndex();            // the page's index in the menu's switcher, -1 before it is built

void* PlayersButton();       // the injected button, null before the first enterPause in a session
void* CardButton(int rank);  // the card showing `rank` in the window, null outside it
void* BandButton(int which); // 0 tp, 1 tphere, 2 restore, 3 cremate, 4 kick, 5 ban, 6 stuck, 7 lightning, 8 owed lightning
// Whether that button stands on the page: its cell and its row, as the widgets hold their visibility. And the two
// buttons for everyone's row, and the divider over it.
bool BandShown(int which);
bool EveryoneRowShown();
bool EveryoneDividerShown();
void* ListedButton();
void* CopyButton();
void* WorldRulesButton();    // the page's World rules button, null before the page is built
void* ContentButton();       // the page's Custom content button, shown or not; null before the page is built
// Whether the page holds `code` as its Code state: what the host's join code reads on the page, compared in memory and never logged.
bool JoinCodeIs(const std::string& code);

// The port to open: what the page holds (0 with none), its line's value as the widget reads (empty while the line is not shown)
// and the line's Copy button.
uint16_t OpenPort();
std::wstring PortLine();
void* PortCopyButton();

// The password line: its Change button (ui/host_access_window), its Show button and its value as the widget reads, empty while the line is not
// shown.
void* PasswordChangeButton();
void* PasswordShowButton();
std::wstring PasswordLine();

// A guest's line about the host's files this PC lacks, as the widget reads; empty while it is collapsed.
std::wstring FilesLine();

// What reads on screen is a button's tint times its label's colour: the live values of Help & Info's button (button_Help,
// tex_btnhelp) and of the Players button and its label, each colour as r, g, b, a, the label's use rule beside it.
struct HighlightView {
    bool    read = false;          // all four colours could be read
    float   helpTint[4] = {};
    float   helpLabel[4] = {};
    uint8_t helpRule = 0;
    float   ourTint[4] = {};
    float   ourLabel[4] = {};
    uint8_t ourRule = 0;
};
// Told, in the tick watch's post, after each change of Help & Info's label colour the Players label follows (or, in the red,
// does not): the view read in that same call. Null clears it.
using BlinkObserver = void (*)(const HighlightView&);
void SetBlinkObserver(BlinkObserver observer);

// The count line's text and a band button's label (BandButton's numbers), read back from the widgets.
std::wstring CountLine();
std::wstring BandLabel(int which);
// The reply line under the buttons, read back from its widget.
std::wstring ReplyLine();
// The details column's text, read back from its widget.
std::wstring DescLine();
// The guest's own row ("The host lets you: ..."), and the mark beside the name on the card showing `rank`.
std::wstring OwnRightsLine();
std::wstring CardMark(int rank);
// The page opened as the Players button's press does, and the card of `rank` picked as its press does; the details
// column's "Skin" value, whether the line under it about a skin that is not here stands, and the texture the image of
// the card of `rank` holds.
void OpenPage();
void PickCard(int rank);
void PressBand(int which);   // the handler of a band button (BandButton's numbers), as its click runs it
std::wstring SkinLine();
bool NotHereShown();
void* CardPicture(int rank);

// The host's rights block (ui/pause_players/pause_players_rights.h): `records` names the one under Seen before, else the
// seated player's. Every button is null, and the head empty, while the block or the part is not shown. A check is named
// by its line's word in the rights table; RightsChecked reads the picture its image holds.
std::wstring RightsHead(bool records);
void* RightsCheck(bool records, const char* token);
bool RightsChecked(bool records, const char* token);
void* RightsCheatsButton(bool records);
std::wstring RightsCheatsText(bool records);
void* RightsRunButton(bool records);
void* RightsClearButton(bool records);
// The text the page gives an answer on the cheats button, in the interface's language.
std::wstring RightsCheatsAnswer(coop::permissions::grants::OwnAnswer answer);

// The details column's build row for the picked player, read off the widgets: the text of the "Multivoid" row, empty
// while the row is collapsed, and whether the column's text holds the paragraph that says what it means. False with no
// pick (playerNo is then 0), and when a widget could not be read.
struct BuildRowView {
    uint16_t playerNo = 0;
    coop::roster_ledger::BuildMark mark = coop::roster_ledger::BuildMark::Unknown;   // what the page was drawn from
    std::wstring row;
    bool help = false;
};
bool BuildRowNow(BuildRowView& out);

// Synthetic rows through the model's entry (replacing earlier ones; 0 removes them), redrawn as the observers redraw.
void SetSynthetic(int count);
// One row's ping changes through the same entry (a perf sample); true when a card in the window showed that row and was bound
// again, false when `rank` is not a row or is outside the window.
bool TouchRow(int rank);
// The list scrolled to `offset` as a player's wheel does: the box's offset set and the window rebound. True when the window
// moved (a step to the first rank it already had changes nothing).
bool ScrollList(float offset);
// The mic word of the card showing `rank` as its text block holds it ("muted for you", "talking"...); empty with no such card.
std::wstring CardMic(int rank);
// What the last session end left, read inside the end itself: whether the Players button is shown, whether the page is shown,
// the menu switcher's index (-1 unread) against the page's, and the stored join code state (0 = none).
struct EndView {
    unsigned count = 0;
    bool     buttonOn = false;
    bool     pageShown = false;
    int      switcherIndex = -1;
    int      pageIndex = -1;
    int      codeState = -1;
};
const EndView& LastEnd();

// Some action button is on screen.
bool BandAnyShown();
// The volume slider, the mute check, the slider's own value, and how many volume writes the page made.
void* VolumeSlider();
void* MuteButton();
bool SliderValue(float& out);
unsigned VolumeWrites();
// The volume row's widgets and the pick's answer, for the drill's account of a row that did not lay out.
struct VolumeView {
    void* box = nullptr;         // the details box
    void* voiceHead = nullptr;   // the sub-head above the volume row
    void* volumeBox = nullptr;   // the horizontal box holding the game's row and the percent text
    void* muteBox = nullptr;
    void* everyone = nullptr;    // the "Mute for everyone" check, null while its row is not shown
    void* row = nullptr;         // the game's uicomp_settingsSlot_C
    void* slider = nullptr;      // its slider_v_flo, a USlider
    void* valueBox = nullptr;    // its textbox_value, which the page keeps collapsed
    bool  haveEntry = false;     // the pick names a row of the model
    int   slot = -1;
    bool  isLocal = false;
    bool  synthetic = false;
    bool  voiceTarget = false;   // VoiceTarget() answered: the volume rows are shown
};
void VolumeViewNow(VolumeView& out);

// How many card widgets exist.
int LiveCards();

// The page's parts, for their rects; a null where the page has none. The right panel is the details column's box.
struct Parts {
    void* panel = nullptr;   // the list panel
    void* side = nullptr;    // the right panel
    void* strip = nullptr;   // the host's tabs
    void* list = nullptr;    // the box of the Playing list's height
    void* back = nullptr;    // Back
    void* cards = nullptr;   // the host's Playing box, collapsed on a record tab
    void* records = nullptr;   // the record lists' box, collapsed on Playing
};
void PartsNow(Parts& out);
// Whether a row on screen in the record list draws `text`, read from the row's own text blocks.
bool RecordRowDraws(const std::wstring& text);
// The runs of the handlers of the band's buttons and of the two buttons for everyone, over the whole session.
unsigned PageButtonsHandled();

// The host's tabs and record lists. `tab` is in the order of records::Tab.
void* TabButton(int tab);
int   RecordRank(const std::string& id);   // the row of `id` on the record tab shown, -1 for none
void* RecordRow(int rank);                 // that row's button, null outside the window
bool  RecordMarkedBanned(int rank);        // the row shows the word "Banned"
void* RecordUnbanButton();                 // null while it is not shown
void* RecordBanButton();                   // null while it is not shown
struct RecordPanel {
    std::wstring reason, address, id;      // what the right panel's values read
    void* idText = nullptr;                // the id's text block, for its size
};
bool ReadRecordPanel(RecordPanel& out);    // false while the panel is not shown

// The host's two buttons for everyone: 0 brings them here, 1 restores their vitals.
void* EveryoneButton(int which);

}  // namespace ui::pause_players::dev

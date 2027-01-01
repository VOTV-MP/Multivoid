// coop/dev/photo_album_drill_detail.h -- what the photo album drill's files share: the words between the host and its two
// guests, what a peer reads of its album and the acts it does as a player does them (photo_album_drill_world.cpp), the
// guests' half (photo_album_drill_guest.cpp), and the host's run, which its script (photo_album_drill.cpp) and its steps
// (photo_album_drill_steps.cpp) work on. Game thread.
#pragma once

#include "coop/dev/drill_reds.h"

#include <cstdint>
#include <iterator>
#include <set>

namespace coop::net { class Session; }

namespace coop::dev::photo_album_drill::detail {

// A marker is a word in the top byte, the sender's slot below it and a value in the low half. A guest answers each word
// but Quit and Ended with Done and its flags; what a word reads comes as its own words, then Done.
enum class Word : uint8_t {
    Hello = 1, Done, Number, DigestLo, DigestHi, Pictures, Printed, Length, Standing,  // a guest to the host
    Shoot = 20, Print, Delete, Hold, Settle, Stand, Forge, Quiet, Report, Quit, Ended,  // the host to a guest
};

// Hello's value: the red arms armed on the guest, and the drill's two knobs when their rows are set.
inline constexpr uint32_t kRedNumbers = 1, kRedPrint = 2, kRedFax = 4, kRedOrder = 8, kRedJoin = 16, kRedHeader = 32;
inline constexpr uint32_t kRedBits = 0x3F, kHoldKnob = 0x100, kForgeKnob = 0x200;

inline constexpr uint32_t kFailed = 1;       // Done's flag: the guest could not do the word; its own log says why
inline constexpr uint16_t kNoNumber = 0xFFFF;  // Report: no print to look at

uint32_t Token(Word word, int senderSlot, uint32_t value);
void Say(coop::net::Session& s, Word word, uint32_t value);              // a guest to the host, the host to every guest
void SayTo(coop::net::Session& s, int slot, Word word, uint32_t value);  // the host to one guest

// ---- what a peer reads ----
uint32_t LocalReds();   // the red arms armed on this peer
uint32_t LocalKnobs();  // kHoldKnob and kForgeKnob, as this peer's rows are set

// What a peer's album holds: a digest over each number that holds a picture or a print (the number, both hashes), the
// counts and the length, empty entries included.
struct Album {
    uint32_t digest = 0;
    int pictures = 0, printed = 0, length = 0;
};
Album ReadAlbum(const char* when);  // one log line a held number, and one for the whole

// ---- the acts, as a player does them ----
enum class Going { Working, Done, Failed };
struct Act {
    int sub = 0;
    uint64_t next = 0;         // the page is built again at most twice a second
    std::set<int32_t> before;  // the numbers that held a picture before a photograph
    int32_t number = -1;       // the number the photograph took
};
// The gamemode's `photo` once the camera has reloaded; done when a number that held nothing holds a picture. `slot` is
// this peer's: of several new numbers its own is taken.
Going Shoot(Act& act, uint32_t slot, const char*& why);
Going Delete(Act& act, int32_t number, const char*& why);  // the page slot's delete button
Going Print(Act& act, int32_t number, const char*& why);   // the page slot's print button, once the fax is free
// The host: a fax stands in front of this player, as one bought in the shop and put down does. A fresh game has none.
Going StandFax(Act& act, const char*& why);
// A print of `number` stands here and no drop of it waits to be decided (coop/props/prop_drop_intent).
bool Settled(int32_t number, const char*& why);

// ---- the guests' half ----
void GuestTick(coop::net::Session& s);
void GuestReset(uint32_t fromMarker);  // the words before `fromMarker` are not this guest's

}  // namespace coop::dev::photo_album_drill::detail

namespace coop::dev::photo_album_drill::host {

inline constexpr uint64_t kActMs = 60000;     // a guest's word or an outcome; INVALID only
inline constexpr uint64_t kPrintMs = 120000;  // the fax's print and what follows it; INVALID only
inline constexpr uint64_t kJoinMs = 600000;   // the guests' boot and join, and the rejoin; INVALID only

inline constexpr const char* kRedNames[] = {"album_numbers_off", "album_print_off", "album_fax_off",
                                            "album_order_off",   "album_join_off",  "album_header_off"};

enum class Step : uint8_t { Alone, Join, Together, Fax, Held, Rejoin, Forged, Leave, Count };
inline constexpr const char* kSteps[] = {"the host alone",      "the guests' join", "two photographs at once",
                                         "a print at the fax",  "held streams",     "the rejoin",
                                         "a forged picture",    "the guests leave"};
static_assert(std::size(kSteps) == static_cast<size_t>(Step::Count), "one name a step");

struct Reported {     // what one guest sent
    int pending = 0;  // words sent that it has not done
    bool hello = false;
    uint32_t knobs = 0, flags = 0;  // Hello's value, and Done's flags
    uint16_t number = 0, digestLo = 0, digestHi = 0, pictures = 0, printed = 0, length = 0, standing = 0;
};

struct Run {
    bool started = false, ended = false, clientStarted = false;
    uint32_t read = 0;
    Step step = Step::Alone;
    int sub = 0, fence = 0;
    uint64_t deadline = 0;
    const char* why = "nothing yet";  // what is waited for, which a passed bound names
    Reported c[3];                    // the two guests' slots, 1 and 2
    coop::dev::DrillReds reds{"PHOTO-ALBUM-DRILL", kRedNames, std::size(kRedNames)};
    detail::Act act;                  // the host's own act
    detail::Album base;               // the host's album before its own photographs of a step
    int pictures = 0, printed = 0;    // what the host's album must hold once the step is done
    // The numbers the run works with.
    uint16_t first = 0;               // the host's first photograph
    uint16_t hostShot = 0;            // the host's of the two taken at once
    uint16_t gone = 0, kept = 0;      // guest one's two held photographs: never sent, and sent as a print
    uint16_t late = 0;                // the host's, taken and printed while guest two loads
    uint16_t newest = 0;              // the host's last of the rejoin, the album's last entry
    int prints = 0;                   // the printed photographs standing here before a step's print
    uint64_t header = 0, refused = 0; // the host's refusal counts before the forged picture
    int entries = 0;
};
extern Run g;
extern coop::net::Session* g_session;

const char* Name();            // the step that runs
void Waits(const char* why);   // said when it changes and again every twenty seconds
void Invalid(const char* fmt, ...);  // the run could not measure, and ends here
// A step's one check. `explains`: the reds whose damage a failure like this is. False when the run has ended.
bool Judge(uint32_t explains, bool ok, const char* fmt, ...);
void Next();
void Go(int sub, uint64_t boundMs = kActMs);
void Send(int slot, detail::Word word, uint32_t value);  // to one guest, its answer then awaited
bool Answered(const char* what);  // every word sent is done; `what` is waited for until then
// The step's fence: true once both guests have reported behind the host's words. `number`: the print each looks at.
bool Fenced(uint16_t number);
// The host's album against what the step expects, then each guest's report against the host's. With `number` not
// kNoNumber, one print of it stands on every peer and shows a picture. False when the run has ended.
bool JudgeAlbums(uint32_t explains, uint16_t number);

void RunStep(coop::net::Session& s);  // the current step (photo_album_drill_steps.cpp)

}  // namespace coop::dev::photo_album_drill::host

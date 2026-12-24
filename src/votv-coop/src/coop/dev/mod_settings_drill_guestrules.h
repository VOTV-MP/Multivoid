// coop/dev/mod_settings_drill_guestrules.h -- what the two halves of the mod-settings drill's guestrules arm share: the
// co-op rules it moves and the values each peer gives them, the readers of a row on the screen, a press by the cursor, the
// verdict, and the lines the two peers say to each other in the chat. A private header of
// coop/dev/mod_settings_drill_guestrules*.cpp (src tree, not include/).

#pragma once

#include "mod_settings_drill_detail.h"

#include "coop/dev/posted_click.h"

#include <cstdint>
#include <string>
#include <vector>

namespace coop::dev::mod_settings_drill::detail::guestrules {

namespace CR = coop::config_registry;
namespace RV = coop::rig_verdict;

// The lines the peers say: each ends a step, and the other peer waits for it. A line holds no other line's words.
inline constexpr const char* kSayUp = "gr: screen up";
inline constexpr const char* kSayFirstMoved = "gr: first moved";
inline constexpr const char* kSayFirstStands = "gr: first stands";
inline constexpr const char* kSayHostReady = "gr: host ready";
inline constexpr const char* kSayNoRight = "gr: one done";
inline constexpr const char* kSayApplied = "gr: two done";
inline constexpr const char* kSayHostPage = "gr: six done";
inline constexpr const char* kSayStaged = "gr: three staged";
inline constexpr const char* kSayMoved = "gr: three done";
inline constexpr const char* kSayGone = "gr: four gone";
inline constexpr const char* kSayBack = "gr: four back";
inline constexpr const char* kSayGoneAgain = "gr: five gone";
inline constexpr const char* kSayRejoined = "gr: seven done";
inline constexpr const char* kSayRestored = "gr: restored";
inline constexpr const char* kSayEnd = "gr: eight staged";
inline constexpr const char* kSayFailed = "gr: failed";

// The announced line of a changed rule, whose words between the name and the label a peer looks for.
inline constexpr const char* kAnnounce = "%1$s changed a co-op rule: %2$s is now %3$s.";

// The server rules, every one a guest can be trusted with.
const std::vector<const CR::Row*>& Rules();
// The row's value as the host sets it for the run, and as the guest picks it: they differ for every row.
std::string HostValue(const CR::Row* row);
std::string GuestPick(const CR::Row* row);

std::string InForce(const CR::Row* row);                  // the value in force on this install, as the row's text
std::string OwnText(const CR::Row* row);                  // this install's own value below the session
bool        SameValue(const CR::Row* row, const std::string& a, const std::string& b);
std::string Widget(const CR::Row* row);                   // the widget's token, "?" when unread
bool        Shown(const CR::Row* row);
bool        Enabled(const CR::Row* row);
std::wstring NameShown(const CR::Row* row);               // the row's name as it is painted, empty when unread
bool        Announced();                                  // the chat holds a changed rule's line
// The widget takes `token` and its change handler runs, as a player's pick does; false when the row is not to be picked.
bool        Pick(const CR::Row* row, const std::string& token);

// One press of a widget by the cursor: a row scrolled into view first, then aimed, pressed and released. Done once the
// release is posted; the caller judges the effect.
struct Click {
    posted_click::Aim aim;
    int               state = 0;
    bool              scrollRequested = false;
    void Reset();
    Pace Press(void* widget, bool inScroll, const char* what, const char*& why);
};

// The step bookkeeping of one half: the step, when it began, and the frames a condition has held.
struct Steps {
    int      at = 0;
    uint64_t ms = 0;
    int      frames = 0;
    void Go(int step);
    // True once `holds` has been true for the frames a posted change takes to reach the screen.
    bool Settled(bool holds);
};

// Says the verdict once, after this peer's own cleanup; a failure is told to the other peer in the chat too.
void Finish(RV::Outcome outcome, const char* fmt, ...);
bool Done();

coop::net::Session* TheSession();

void HostTick();
void HostCleanUp();   // the host's values go back and the guest's rights are taken, while the session still runs
void GuestTick();
void GuestCleanUp();

}  // namespace coop::dev::mod_settings_drill::detail::guestrules

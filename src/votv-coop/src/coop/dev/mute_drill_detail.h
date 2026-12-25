// coop/dev/mute_drill_detail.h -- private to the mute drill (coop/dev/mute_drill.h): the state its three scripts
// share, the words the peers pass by drill markers, and the screen instruments. Game thread.

#pragma once

#include "coop/net/session.h"
#include "coop/session/rig_verdict.h"

#include <cstddef>
#include <cstdint>
#include <string>

namespace coop::dev::mute_drill::detail {

inline constexpr const char* kTag = "mute-drill";
inline constexpr int kSlotA = 1;
inline constexpr int kSlotB = 2;
inline constexpr int kBurstFrames = 50;
inline constexpr int kMinFrames = 45;              // of a burst let through: fewer is a lost packet, INVALID
inline constexpr uint32_t kStepMs = 90000;         // a step's bound: INVALID only
inline constexpr uint32_t kBootMs = 420000;        // a step that waits for a game to start
inline constexpr const char* kReason = "spam";     // the reason of the leg 1 mute, as A must be told it
inline constexpr const char* kLine[] = {"mutedrill-a0", "mutedrill-a1", "mutedrill-a3", "mutedrill-a4", "mutedrill-a5"};
enum Line { kLine0, kLine1, kLine3, kLine4, kLine5 };
inline constexpr const char* kCardWord = "muted on this server";   // the card's msgid

enum class Role : uint8_t { Host = 0, A = 1, B = 2, None = 3 };

// The legs, as bits of the masks of what was announced and done. L4Plate is the host's word to B that the plate
// change of the returned permission is ahead of it on the ordered stream.
enum Leg : uint16_t { L0, L1, L2, L3, L4, L4Back, L4Plate, L5, L6, L6Lifted, Bye };

// A marker's token: who said it (8 bits), what (8), its argument (16).
enum class Code : uint8_t { Go = 1, End, Ready, Done, Denied, Fail, Invalid };

// What a client found wrong. A marker carries the number; the host words it.
enum class Why : uint16_t {
    None, Timeout, Seconds, Reason, VoiceLine, ToastMissing, ToastTwice, NotDenied, HeadMissing,
    HeadStands, LateRow, LatePlate, NoFrames, FramesLost, CheckMissing, CheckShown, CardWord, Screen,
    MuteRefused, PlateStays
};
const char* WhyText(Why why);

struct Step {
    const char* waits;
    uint32_t boundMs;
    bool (*run)();   // true once done; a failure ends the script from inside it
};
struct Script {
    const Step* steps = nullptr;
    size_t count = 0;
};

struct State {
    coop::net::Session* session = nullptr;
    Role role = Role::None;
    int life = 1;
    bool red = false;          // a red arm: the run ends after leg 1
    bool pictures = false;     // the picture arm, where A changes no stored choice
    int sub = 0;               // where inside the step
    // HOST: what the clients' markers said.
    bool ready[3] = {};        // by role
    int aLife = 0;
    uint16_t done[3] = {};     // the legs each client has finished
    bool denied = false;       // A's machine reads itself denied hiding its plate
    // CLIENT: what the host's markers said.
    uint16_t go = 0;           // the legs announced
    bool stopped = false;      // this client's script is over (it failed, or the host ended the run)
};
extern State g;

// ---- words and endings --------------------------------------------------------------------------------------------
void Send(Code code, uint16_t arg);                  // a client to the host
void SendTo(int slot, Code code, uint16_t arg);      // the host to one client
void Announce(Leg leg);                              // the host to every client
void Done(Leg leg);                                  // a client: its part of the leg is over
bool Went(Leg leg);                                  // a client: the host announced it
bool Finished(Role who, Leg leg);                    // the host: that client is done with it
// HOST: decides the run. The mutes are lifted and the permissions returned, the clients are told, and the verdict is
// said once they have answered or 5 s have passed.
void HostEnd(coop::rig_verdict::Outcome how, const std::string& why);
bool Fail(const std::string& why);                   // the host's FAIL; answers false
bool Invalid(const std::string& why);                // the host's INVALID; answers false
// CLIENT: says what it found, to its own log and to the host, and stops. Answers false.
bool PeerFail(Why why, const std::string& measured);
bool PeerInvalid(Why why, const std::string& measured);
// Both roles: what this process could not drive or capture is INVALID, a client's told to the host. Answers false.
bool ScreenInvalid(const std::string& why);

// ---- the screens (mute_drill_screen.cpp): each is asked every tick until it answers true ----------------------------
bool OpenPause();               // the game's pause menu, by the player's Escape
bool OpenPlayers();             // the pause menu, then the Players page
bool PickCard(int slot);        // the card of the player in that slot, pressed and picked
int  RankOfSlot(int slot);      // -1 when the page has no row for it
bool Press(void* widget, const char* what);
bool CloseMenu();               // the pause menu's resume
bool OpenSettings();            // the pause menu, then the game's Settings with the mod's sections
bool CloseSettings();           // the screen's Back, then the menu's resume
bool ReadPlateHead(bool& shown);   // the plate head line, under Multiplayer: Profile; false when it cannot be read
bool Picture(const wchar_t* file);   // stands still, is shot, stands still again
void ResetScreens();            // a step that changes starts every instrument afresh

// ---- the scripts ----------------------------------------------------------------------------------------------------
Script HostScript();            // mute_drill_host.cpp
Script HostPictureScript();
Script PlayerScript(Role role, int life, bool picture);   // mute_drill_players.cpp

void HostRestore();             // mute_drill_host.cpp: the known clients' mutes lifted and permissions returned
void PeerRestore();             // mute_drill_players.cpp: A gives its nameplate choice back

}  // namespace coop::dev::mute_drill::detail

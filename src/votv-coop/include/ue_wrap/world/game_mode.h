// ue_wrap/world/game_mode.h -- the game's mode enum, and the mode the running world is under.
//
// VOTV names its campaign flavours in one blueprint enum, enum_gamemode: eight members, story
// through solar, whose ordinals are not the order the mode menu shows them in (sandbox is 4, not
// 1). The cook strips the enumerators' display names, so the ordinal-to-name map below comes from
// the enum asset's own name table, cross-read against the save-name prefixes the game's slot menu
// derives per mode. The mode a world runs under is one byte on the GameInstance, outside the rules
// struct: read by the rules snapshot and the save browser, written by the two boots in
// ue_wrap/engine/engine_save.cpp, and relayed to a joining peer in the save-transfer header. One
// owner for all of it, so the bound, the names and the byte's address are each stated once.
// Principle 7: the engine read and write only -- ui/ owns the render. Game thread.
#pragma once

#include <string>

namespace ue_wrap::game_mode {

// enum_gamemode's member count (its enum_MAX): an ordinal at or above it names no mode.
constexpr int kCount = 8;

// Story, the mode a peer falls back to when no other answer is representable.
constexpr int kStory = 0;

// Infinite, the second mode whose guns are held only through the exits FungunHoldAllowed reads.
constexpr int kInfinite = 1;

// Custom, the mode the game's save refuses as "invalid mode" (mainGamemode.cpp, save, label 67624).
constexpr int kCustom = 3;

// Sandbox, the mode whose rules let a player cheat (ordinal 4 in the name table, game_mode.cpp).
constexpr int kSandbox = 4;

// The three seasonal and survival flavours, at the ordinals the name table gives them (game_mode.cpp): Halloween, the
// calm Ambient mode, and Solar, the bad-sun survival.
constexpr int kHalloween = 5;
constexpr int kAmbient   = 6;
constexpr int kSolar     = 7;

constexpr bool IsValid(int ord) { return ord >= 0 && ord < kCount; }

// The game's own name for an ordinal ("Sandbox"), or null when the ordinal names no mode.
const wchar_t* Name(int ord);

// The same for a narrow-string caller, rendering an ordinal that names no mode as "#N".
std::string NameOrOrdinal(int ord);

// The mode `gameInstance` is under, -1 when the member does not resolve. Game thread.
int ReadFrom(void* gameInstance);

// The local peer's mode, -1 before the GameInstance boots. Game thread.
int ReadLocal();

// Put `mode` in force on `gameInstance`; returns the ordinal it replaced, or -1 when the member
// does not resolve or `mode` names no mode (nothing written). Game thread.
int WriteTo(void* gameInstance, int mode);

// Whether the running world lets its players cheat, as the game's own gate, lib_C::isBuoyant, answers when its
// gamemode is not flying: the gamemode's hasWeapon, which Sandbox sets (mainGamemode.cpp:2879-2883,
// lib.cpp:1646-1688). Read, never that gate called: its flying branch reads a key file and, without one, quits
// the game (lib.cpp:1690-1698). False while flying, or when the gamemode or its members do not read. Game thread.
bool CheatsAllowed(bool& allowed);

// The gamemode's hasWeapon, whether the player moves or flies: what a weapon's own begin play asks (prop_physgun_s_C ends
// the game where it is false). Read, never written. False, with `has` unchanged, when it does not read. Game thread.
bool HasWeapon(bool& has);

// Whether the running world lets a player hold the rocket or sticky launcher, as the guns' own hold gate answers for
// a gun that does not ignore story mode (neither launcher does): true when the GameInstance's mode reads as a valid
// mode that is neither story nor infinite, or when any of the gamemode's isChristmas, isHalloween or
// unlockFungunsInStory reads true. A member that does not read grants nothing, and a mode that does not read
// leaves the three flags still read. Read, never the gate called: it force-drops the gun. Game thread.
bool FungunHoldAllowed();

// The four holiday flags of the game's gamemode, which mainGamemode_C::setJolly writes from the machine's date, once per
// level load (mainGamemode.cpp:17083-17162): isHalloween, isChristmas, isEaster and april1st.
struct Holidays {
    bool halloween = false;
    bool christmas = false;
    bool easter = false;
    bool april1st = false;
    bool operator==(const Holidays& o) const {
        return halloween == o.halloween && christmas == o.christmas && easter == o.easter && april1st == o.april1st;
    }
    bool operator!=(const Holidays& o) const { return !(*this == o); }
};

// The four flags of `gamemode` (an AmainGamemode_C), each read as the bit a Blueprint bool is. False, with `out` unchanged,
// on null or when any of the four does not resolve. Game thread.
bool ReadHolidays(void* gamemode, Holidays& out);

// The four flags written to `gamemode` as setJolly leaves them. False, with nothing written, on null or when any of the four
// does not resolve. Game thread.
bool WriteHolidays(void* gamemode, const Holidays& h);

// The gamemode's own setJolly, which writes the four flags from the machine's date (and hints "Holidays DISABLED" and leaves them
// as they are when the game rules turn holidays off). A reflected call of the Blueprint function: any watch on it fires. False on
// null or when the call does not dispatch. Game thread.
bool CallSetJolly(void* gamemode);

}  // namespace ue_wrap::game_mode

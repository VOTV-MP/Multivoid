// ue_wrap/world/game_mode.cpp -- see ue_wrap/world/game_mode.h.

#include "ue_wrap/world/game_mode.h"

#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/world/world_singleton.h"

#include <cstdint>

namespace ue_wrap::game_mode {
namespace {

namespace R = ue_wrap::reflection;

// Declaration order, so the index is the ordinal. Tutorial and custom are front-door menu modes
// like the rest; they are the two the slot menu gives no save-name prefix, which is a fact about
// save names and not about the modes.
const wchar_t* const kNames[kCount] = {
    L"Story", L"Infinite", L"Tutorial", L"Custom", L"Sandbox", L"Halloween", L"Ambient", L"Solar",
};

// The byte's offset on the GameInstance class, resolved by name rather than pinned: the property
// is reflected, and a recook that moves it then moves the read and the write together. Kept per class object.
int32_t ModeOffset(void* gameInstance) {
    static R::InstanceOffset s_mode{L"GameMode"};
    return s_mode.Of(gameInstance);
}

// A bool member of the gamemode, read as the bit a Blueprint bool is: several share a byte, so a whole-byte read answers for its neighbours.
bool GamemodeBool(void* gm, R::BoolOffset& member, bool& out) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!member.Of(gm, off, mask)) return false;
    out = (*(static_cast<const uint8_t*>(gm) + off) & mask) != 0;
    return true;
}

}  // namespace

bool CheatsAllowed(bool& allowed) {
    static R::BoolOffset s_hasWeapon{L"hasWeapon"};
    static R::BoolOffset s_isFlying{L"isFlying"};
    void* gm = world_singleton::Gamemode();
    bool flying = false, weapon = false;
    if (!gm || !GamemodeBool(gm, s_isFlying, flying) || flying || !GamemodeBool(gm, s_hasWeapon, weapon)) return false;
    allowed = weapon;
    return true;
}

bool HasWeapon(bool& has) {
    static R::BoolOffset s_hasWeapon{L"hasWeapon"};
    void* gm = world_singleton::Gamemode();
    bool weapon = false;
    if (!gm || !GamemodeBool(gm, s_hasWeapon, weapon)) return false;
    has = weapon;
    return true;
}

bool FungunHoldAllowed() {
    static R::BoolOffset s_christmas{L"isChristmas"};
    static R::BoolOffset s_halloween{L"isHalloween"};
    static R::BoolOffset s_unlock{L"unlockFungunsInStory"};
    const int mode = ReadLocal();
    if (IsValid(mode) && mode != kStory && mode != kInfinite) return true;
    void* gm = world_singleton::Gamemode();
    if (!gm) return false;
    bool v = false;
    if (GamemodeBool(gm, s_christmas, v) && v) return true;
    if (GamemodeBool(gm, s_halloween, v) && v) return true;
    return GamemodeBool(gm, s_unlock, v) && v;
}

namespace {

// The four holiday members of the gamemode as bits: the byte and the mask the class declares each with, found by name per
// class object (isHalloween, isChristmas, isEaster, april1st, in that order).
bool HolidayPlaces(void* gm, uint8_t* (&b)[4], uint8_t (&m)[4]) {
    static R::BoolOffset s_member[4] = {R::BoolOffset{L"isHalloween"}, R::BoolOffset{L"isChristmas"},
                                        R::BoolOffset{L"isEaster"}, R::BoolOffset{L"april1st"}};
    if (!gm) return false;
    for (int i = 0; i < 4; ++i) {
        int32_t off = -1;
        if (!s_member[i].Of(gm, off, m[i])) return false;
        b[i] = static_cast<uint8_t*>(gm) + off;
    }
    return true;
}

}  // namespace

bool ReadHolidays(void* gamemode, Holidays& out) {
    uint8_t* b[4];
    uint8_t m[4];
    if (!HolidayPlaces(gamemode, b, m)) return false;
    out.halloween = (*b[0] & m[0]) != 0;
    out.christmas = (*b[1] & m[1]) != 0;
    out.easter = (*b[2] & m[2]) != 0;
    out.april1st = (*b[3] & m[3]) != 0;
    return true;
}

bool WriteHolidays(void* gamemode, const Holidays& h) {
    uint8_t* b[4];
    uint8_t m[4];
    if (!HolidayPlaces(gamemode, b, m)) return false;
    const bool v[4] = {h.halloween, h.christmas, h.easter, h.april1st};
    for (int i = 0; i < 4; ++i) *b[i] = v[i] ? static_cast<uint8_t>(*b[i] | m[i]) : static_cast<uint8_t>(*b[i] & ~m[i]);
    return true;
}

bool CallSetJolly(void* gamemode) { return gamemode && component_calls::CallParamlessNamed(gamemode, L"setJolly"); }

const wchar_t* Name(int ord) { return IsValid(ord) ? kNames[ord] : nullptr; }

std::string NameOrOrdinal(int ord) {
    const wchar_t* n = Name(ord);
    if (!n) return "#" + std::to_string(ord);
    std::string out;
    for (const wchar_t* p = n; *p; ++p) out.push_back(static_cast<char>(*p));
    return out;
}

int ReadFrom(void* gameInstance) {
    const int32_t off = ModeOffset(gameInstance);
    if (off < 0) return -1;
    return *(reinterpret_cast<uint8_t*>(gameInstance) + off);
}

int ReadLocal() {
    // A null GameInstance is the answer "not booted yet"; the singleton finds it the moment it is.
    return ReadFrom(world_singleton::GameInstance());
}

int WriteTo(void* gameInstance, int mode) {
    if (!IsValid(mode)) return -1;
    const int32_t off = ModeOffset(gameInstance);
    if (off < 0) return -1;
    uint8_t* gm = reinterpret_cast<uint8_t*>(gameInstance) + off;
    const int old = *gm;
    *gm = static_cast<uint8_t>(mode);
    return old;
}

}  // namespace ue_wrap::game_mode

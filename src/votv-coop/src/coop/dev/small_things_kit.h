// src/coop/dev/small_things_kit.h -- private to coop/dev/small_things_drill: a part's shape and the hands its stages share.

#pragma once

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace coop::net { class Session; }

namespace coop::dev::small_things {

// One act and what it must leave. `why` is filled where a function answers false, and the part is then INVALID.
struct Part {
    const char* stage;
    bool guestActs;                        // else the host acts, once the guest has marked its world
    bool keepMark;                         // the world was marked by the part before
    bool (*stand)(std::string& why);       // HOST: what the part needs, noted by Stand
    bool (*arm)(std::string& why);         // GUEST: a few seconds before the act
    bool (*act)(std::string& why);         // the acting side
    std::string (*read)();                 // this world as a line, the same on both peers when they agree
    std::string (*missing)();              // what the act should have left here and did not
    void (*tick)() = nullptr;              // both, each tick of the part once the world is marked
    void (*clear)() = nullptr;             // both, at the part's end
    int reads = 16;                        // the guest's reads, one in a second and a half
};

const std::vector<Part>& PropParts();    // bait, davy, dart, cook, debris, mynet
const std::vector<Part>& WorldParts();   // erieball, flicker, rope, hand, sounds
void StandClock();                       // HOST, before anyone joined: the clock of the sounds stage
void WatchClock(coop::net::Session* s);  // both, each tick: the clocks' strikes
void ForgetClock();

// ---- this peer ----
bool IsGuest();
void SetGuest(bool guest);
void* Me();
void* Held();
uint64_t Now();
bool TakeInHand(const wchar_t* cls, const wchar_t* path, std::string& why);
void EmptyHand();
void KeepAlive(bool on);     // no blast or fall ends this peer's player while a part runs
bool Go(const ue_wrap::FVector& at);   // this peer's player, set there
void GoHome();               // and back where the first Go found it

// ---- the things the host stood, by their ids on both peers ----
void* Stand(const wchar_t* path, const ue_wrap::FVector& at, const wchar_t* row = nullptr);   // HOST
void Adopt(void* prop);                  // HOST: a thing the world already has
void* Thing(int i);                      // here, or null once gone
int Things();
bool ThingIds(std::string& ids);         // HOST: every id, false while one is owed
void SetThings(const std::vector<uint32_t>& ids);   // GUEST
void DropThings(bool destroy);
bool ByGuest(float ahead, float side, ue_wrap::FVector& at);   // HOST: a place before slot 1's body

// ---- what is new since the mark ----
void Mark();                             // every prop here now, round Thing(0) or slot 1's player
void MarkAround(const ue_wrap::FVector& at);   // the centre alone, moved
const ue_wrap::FVector& Centre();
struct Born { void* actor; uint32_t eid; std::wstring cls; };
std::vector<Born> NewProps(float cm);    // but what a hand holds and the woods let fall
std::string Line(const std::vector<Born>& born);   // "eid:class" sorted

// ---- small ----
std::vector<void*> Live(const wchar_t* cls);     // of exactly that class
std::vector<void*> OfKind(const wchar_t* cls);   // its subclasses' too
std::string Narrow(const std::wstring& w);
float Apart(const ue_wrap::FVector& a, const ue_wrap::FVector& b);
bool Flag(void* obj, const wchar_t* name);
bool PutFlag(void* obj, const wchar_t* name, bool v);
void* Ref(void* obj, const wchar_t* name);
template <class T>
bool Put(void* obj, const wchar_t* name, const T& v) {
    const int32_t off = obj ? ue_wrap::reflection::FindPropertyOffset(ue_wrap::reflection::ClassOf(obj), name) : -1;
    if (off >= 0) std::memcpy(static_cast<uint8_t*>(obj) + off, &v, sizeof(v));
    return off >= 0;
}
template <class T>
bool Get(void* obj, const wchar_t* name, T& v) {
    const int32_t off = obj ? ue_wrap::reflection::FindPropertyOffset(ue_wrap::reflection::ClassOf(obj), name) : -1;
    if (off >= 0) std::memcpy(&v, static_cast<const uint8_t*>(obj) + off, sizeof(v));
    return off >= 0;
}
bool Use(void* prop, uint8_t action);    // the prop's own action, by this player
bool CallWithMe(void* obj, const wchar_t* fn);   // fn(player)
bool CallBare(void* obj, const wchar_t* fn);
void HearFrom();                         // a sound part begins: the relay's counts now
void Hear();                             // each tick
bool HeardPeer(const wchar_t* path);     // a peer's sound, played here
bool HeardOwn(const wchar_t* path);      // the game's own, played here for a listed caller

}  // namespace coop::dev::small_things

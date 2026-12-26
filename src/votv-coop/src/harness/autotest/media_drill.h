// harness/autotest/media_drill.h -- what the arms of the media device drill share (harness/autotest/autotest_media.cpp and
// media_drill_missing.cpp): a device by its key, its interface, the writes a player's hand makes on it, the lane's decisions and
// the other peer's signals. Private to the drill. Find, Matches and AnswerOf run on the game thread; every other routine is
// called from the drill's thread and does its own work on the game thread.

#pragma once

#include "coop/world/media_device_sync.h"
#include "ue_wrap/world/media_device.h"

#include <cstdint>
#include <string>

namespace harness::autotest::media_drill {

namespace MD = ue_wrap::media_device;

// The interface's own buttons, by the delegate each one fires.
extern const wchar_t* const kStopButton;
extern const wchar_t* const kPlayButton;
extern const wchar_t* const kModeButton;

// The picture a TV's edit carries.
constexpr float kVolume = 30.f, kBrightness = 0.7f, kSqueezeX = 7.f, kSqueezeY = 9.f;
constexpr int32_t kKeepChannel = -2;

constexpr int kStepSec = 120;  // a step's bound, past which the arm is INVALID

// What a device must read: any field left at its default is not judged but the track and the play state.
struct Expect {
    int32_t  channel = kKeepChannel;  // a TV's, or kKeepChannel
    uint64_t track = 0;
    bool     playing = false;
    int      mode = -1;               // -1: any
    bool     picture = false;         // a TV's volume, brightness and squeeze are kVolume, kBrightness, kSqueeze*
};

bool Matches(const MD::State& s, const Expect& e);
std::string Describe(const MD::State& s);

// The device a key names here, by the lane's own lookup (an ATV radio's key is `atv:<key>`). Null when there is none.
void* Find(const std::string& key);

// Whether the device named by `key` has run its BeginPlay (ue_wrap::media_device::IsReady). Game thread.
bool IsReady(const std::string& key);

// Whether the device named by `key` has its media open (ue_wrap::media_device::IsOpen). Game thread.
bool IsOpen(const std::string& key);

// The rig's catalog: the game's asset folder checked to be rig_asset_folder and the radio and TV lists refilled from it by
// the game's own import_radio and import_tv (mainGamemode_C events: the fill is theirs, with no seam of ours inside), with
// the Custom Content rule checked on (openLink refuses without it; the host's save gives it every peer). Game thread work
// done here; call it once the world is up. Says INVALID under `tag` and returns false when the folder is not set, the rule
// is off or the game does not resolve.
bool PrepareCatalog(const char* tag);

// A TV's cord, by a write, since the cord is another lane: its openLink needs it.
void PowerOn(const std::string& key);

// HOST: a radio (or a TV) born 120 cm along the world X axis from a player and `sideCm` along Y: the host's own, or with
// `besideSlot` the puppet of that client. Its key; empty when the player is not there, the class is not loaded or the device has
// no key yet.
std::string Spawn(bool tv, float sideCm, int besideSlot = 0);

// How far this peer's player stands from the device, in cm; -1 when either cannot be read.
float DistanceCm(const std::string& key);

// The first two tracks of this peer's catalog for the device.
bool Catalog(const std::string& key, uint64_t& first, uint64_t& second);

// The device's interface, opened as the player's use key opens it, and closed.
void OpenInterface(const std::string& key);
bool InterfaceUp();
void CloseInterface();

// The interface's own stop, play and mode buttons, and a TV's channel; a TV's picture by the interface's values.
void Button(const wchar_t* name);
void SetChannel(int32_t channel);
void SetPicture(const std::string& key);

// The device's own openLink for `track`, from its time 0, playing or paused; a TV's `channel` first unless kKeepChannel.
void Pick(const std::string& key, uint64_t track, bool playing, int32_t channel = kKeepChannel);

// The lane's decisions so far, and what the device reads now; ReadDevice is false when it cannot be read.
coop::media_device_sync::Counters Counters();
bool ReadDevice(const std::string& key, MD::State& s);

// The host's lane's decision, after decision number `after`, to send this device holding a state that is `expect`: its answer
// to this edit, which neither a heartbeat of an older state nor another device's send can be. Game thread.
bool AnswerOf(const std::string& key, uint32_t after, const Expect& expect, coop::media_device_sync::SentRecord& rec);

// The other peer's signal `name`, unless it said its verdict (`endName`) first. False then, and on a bound (INVALID said).
bool AwaitSignal(const char* name, const char* endName, std::string& text);

// The missing arm (media_drill_missing.cpp), each peer's side.
void RunMissingHost();
void RunMissingClient();

}  // namespace harness::autotest::media_drill

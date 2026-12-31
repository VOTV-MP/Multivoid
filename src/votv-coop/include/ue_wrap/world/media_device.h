// ue_wrap/world/media_device.h -- a placed internet radio (prop_radio_internet_C) or TV (prop_tv2_C and its family) and its
// media player.
//
// A track crosses as a hash of its catalog link and is opened only from this peer's own catalog, so no peer can make
// another open an address or a path of its choosing. The ATV's radio (prop_radio_atv_C, a child actor of the ATV) is
// one of them.
// Engine-wrapper layer: no network. Game thread.

#pragma once

#include <cstdint>
#include <string>

namespace ue_wrap::media_device {

enum class Kind : uint8_t { None, Radio, Tv };

struct State {
    uint64_t track = 0;  // 0: nothing selected
    int64_t  ticks = 0;  // the player's time, 100 ns
    bool     playing = false;
    uint8_t  mode = 0;   // playmode, 0 to 3
    // A TV's own:
    int32_t  channel = -1;  // -1: on no channel, and so with no player
    float    volume = 0.f;
    float    brightness = 0.f;
    float    squeezeX = 0.f;
    float    squeezeY = 0.f;
    // A TV's screen: whether it shows a security camera, and that camera, null when it is gone. The actor is this
    // peer's own, good for the call it is read or written in, never kept.
    bool     isSecurity = false;
    void*    camera = nullptr;
};

Kind KindOf(void* actor);
inline bool IsDevice(void* actor) { return KindOf(actor) != Kind::None; }

// True for a class of either family; the answer is kept per class.
bool IsDeviceClass(void* cls);

// Stable across installation roots: lower case, forward slashes, the part under radio/ or tv/ for a file. Never 0.
uint64_t TrackId(std::wstring link);

// False while the player is opening a track, or when the actor is not a device.
bool Read(void* actor, State& out);

enum class Apply : uint8_t { Done, Waiting, NoSuchTrack };

// Move the device to `state`: a TV's channel and picture, the device's own openLink for another track, which finishes
// later, then its time, play or pause and mode. NoSuchTrack when this peer cannot open it, and then its player is closed:
// its catalog has no such track, or its Custom Content rule is off, which openLink refuses with a hint on every call, so it
// is never called then. A state with no track leaves the player and `data` as they are (ClearTrack). `opened`, when given,
// is set when this call ran the device's openLink or changed a TV's channel. The screen is ApplyScreen's.
Apply ApplyState(void* actor, const State& state, bool* opened = nullptr);

// A TV's screen alone, into isSecurity and camera: readable while a track opens. False for a radio, or a TV that has not
// run its BeginPlay, and `out` is left as it was.
bool ReadScreen(void* actor, State& out);

// The screen moved by the interface's own two calls: bindCamera with the name of `state.camera`, then setAsSecurity when
// the kind of screen changes. A security screen with no camera given is left alone. Neither call bears repeating (a bind
// makes a new render target, an unchanged switch shows a hint), and the game binds the first camera of a name, so the
// caller decides when a screen is to be moved. True when a call ran.
bool ApplyScreen(void* actor, const State& state);

// For a copy that follows a device with no track: its player is closed, as the game closes one it empties, and its `data`
// names no track, as on a device that never had one. Nothing while a track of its own is opening.
void ClearTrack(void* actor);

// Whether this peer's Custom Content rule is on for `actor`'s world: off, no track opens here, so this tells the two causes of
// Apply::NoSuchTrack apart.
bool CustomContentOn(void* actor);

// Whether the device has run its own BeginPlay: a radio always, a TV once its interface is set. ApplyState does nothing to a TV
// before that (Apply::Waiting), and a caller that acts on a TV waits for it.
bool IsReady(void* actor);

// Whether the device's player has media open: not preparing one, and a url loaded. A track named in `data` is not yet that: a
// file the player cannot open leaves `data` set and this false.
bool IsOpen(void* actor);

// Whether this peer can open `track` on this device (no track, 0, always): in its catalog, with its Custom Content rule on. A
// host that takes a client's edit asks this first, so a track it cannot open changes nothing.
bool HasTrack(void* actor, uint64_t track);

// The track at `index` of this peer's catalog for this device, 0 past its end.
uint64_t CatalogTrack(void* actor, int index);

// The device this peer's player has its interface open on, or null.
void* DeviceWithOpenInterface(void* player);

}  // namespace ue_wrap::media_device

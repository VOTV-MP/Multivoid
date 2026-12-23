// ue_wrap/devices/video_camera.h -- what the video camera's overlay shows on this machine. The video cameras
// (prop_vidcam_C and its five qualities) have no state of their own: each world has one camera manager
// (RCM_cameraManager_C, the gamemode's `RCM_manager`) that records through whichever camera began play last. Its
// overlay widget (`camUI`, a ui_vcam_C) is shown while the player holds a video camera or a recording runs, the
// dropped camera's included. A recording counts as a running event (lib_C::setEvent) until it stops: by the record button
// of the camera's own screen (right click with the camera in hand), by Alt with the held use on a camera put down (a
// click or a held use without Alt only pauses it), by its 720 s limit, or by a flat battery.
// Engine-wrapper layer: reads only, no coop state. Game thread.

#pragma once

#include <cstdint>

namespace ue_wrap::video_camera {

enum class View : uint8_t {
    None,         // no overlay: no camera in hand and nothing recording, or no world
    Viewfinder,   // the overlay, a camera in hand, not recording
    Recording,    // a recording runs (or is paused), held or dropped
};

// The overlay's state now. False when the gamemode, its manager or the overlay widget does not read.
bool ReadView(View& out);

// The seconds of the take the recorder holds: it counts them while it records, keeps them through the export that follows
// a stop, and reads zero again once that export is over. False when the gamemode or its manager does not read.
bool ReadTakeSeconds(float& out);

// The camera's own screen, which the right button opens with a camera in the hand: a canvas of the overlay widget with a
// switcher of pages, one of which holds the record button.
struct Screen {
    bool  open = false;
    bool  controlsUp = false;      // the switcher shows the controls page, where the record button stands
    void* controlsTab = nullptr;   // the button that turns to that page
    void* recordButton = nullptr;  // starts and stops a take
};

// The screen's state and two of its buttons. False when the gamemode, its manager or a part of the screen does not read.
bool ReadScreen(Screen& out);

}  // namespace ue_wrap::video_camera

// ue_wrap/devices/security_camera.h -- the security camera class's engine access: the base prop_camera_bad_C
// and its descendants (the store's prop_camera_good_C, the cursed camera). The two bits a player and the game's own
// events write (`active`: the LED, the click, the laptop's camera list and capture gate; `isLight`: the spotlight,
// flipped from the laptop's camera panel) and their refresh verbs; the watched light `spec`, the aim targets and
// addAngle, and the name; and the laptop widget's selected camera, button repaint, aim sliders and slot name boxes.
// Principle-7 engine-wrapper layer: no network, no coop state.
//
// Resolved lazily like ue_wrap/devices/appliance: the base class by name through the object index once it
// loads, the two bits' offsets and masks once from the class (a BP bool may share its byte with its
// siblings, so each carries a mask), the verbs per instance through the dispatch cache. A camera is an
// Aprop_C, so its identity is the prop's own Key. Game thread only.

#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace ue_wrap::security_camera {

// The one action a camera offers a player (its getActionOptions lists only this): actionOptionIndex with it
// negates `active` and runs updState().
inline constexpr uint8_t kUseAction = 8;

// Resolve the base class and the two bits. True once both bits resolved; a class not loaded yet costs one
// object-index lookup. Idempotent. Game thread.
bool EnsureResolved();

// A prop_camera_bad_C or any descendant, by class alone: the scan hub's class-pure predicate (the hub keeps
// one verdict per class). False until resolved.
bool IsCameraClass(void* obj);

// A camera of the cursed class (its night roll writes `active` in its own tick). False until resolved.
bool IsCursed(void* obj);

// The camera's prop Key, or "" when `obj` is no camera, its key is empty or None, or it is the key its class
// carries by default (the cursed class's fixed "cursedcam": a copy that never took a key of its own, which no
// per-key lane can name).
std::wstring KeyOf(void* cam);

// A camera a per-key lane can address: IsCameraClass and a KeyOf that is not empty.
bool IsCamera(void* obj);

// The two bits. False when the camera or the bit did not resolve; `on` is left untouched then.
bool ReadActive(void* cam, bool& on);
bool ReadLight(void* cam, bool& on);
bool WriteActive(void* cam, bool on);
bool WriteLight(void* cam, bool on);

// `spec`, the watched bit: upd() lights an active camera's LED green with it and blue without. Only the laptop's camera
// pick writes it; no save holds it. False when the camera or the bit did not resolve; `on` is left untouched then.
bool ReadSpec(void* cam, bool& on);
bool WriteSpec(void* cam, bool on);

// Where the camera is told to look: rot_X, rot_Y and zoom, the targets its turn runs to. False when the camera or a
// field did not resolve; the three are left untouched then.
bool ReadAim(void* cam, float& x, float& y, float& zoom);

// addAngle(x, y, zoom): added to the targets, which the game clamps to the camera's limits, and the turn started. False
// when the verb did not resolve or the call did not run.
bool CallAddAngle(void* cam, float x, float y, float zoom);

// The laptop widget's three camera sliders set to these values; SetValue raises no change event. False when a slider or
// its verb did not resolve.
bool SetLaptopAimSliders(void* widget, float x, float y, float zoom);

// cameraName, which the camera's look-at text and the laptop's slot boxes show. False when the camera or the field did
// not resolve, or the write did not take.
bool ReadName(void* cam, std::wstring& name);
bool WriteName(void* cam, const std::wstring& name);

// The camera a laptop camera slot (uicomp_camSlot_C) shows, or null: a drone's slot holds none.
void* SlotCamOf(void* slot);

// The name box of each of the laptop widget's camera slots that shows `cam`, set to `name`: a box keeps its own text
// and writes it back into the camera when it loses the focus. The number of boxes written.
int SetLaptopSlotNames(void* widget, void* cam, const std::wstring& name);

// The camera panel's controls, worked as a player works them: each runs the widget event the game binds to the control.
// Each is false when its widget, its event or a parameter did not resolve or the call did not run.

// The laptop widget's camera slots (uicomp_camSlot_C) as camSlots lists them, the live ones appended to `slots`.
void LaptopSlots(void* widget, std::vector<void*>& slots);
bool CallSlotPress(void* slot);             // a slot's button: the game's setCam with its camera or drone
bool CallLaptopCamRefresh(void* widget);    // the list's refresh button: the game's genCams
// An aim slider's change event with its new value, `axis` 0 X, 1 Y, 2 zoom; the event reads the two other sliders
// itself, so all three are set first (SetLaptopAimSliders).
bool CallLaptopAimChanged(void* widget, int axis, float value);
// A slot's name box: its text set, as typing leaves it, and then committed as Enter does.
bool CommitSlotName(void* slot, const std::wstring& name);

// upd(): the LED template from `active` and the spotlight from `isLight`. updState(): upd() and, when the
// camera is on, the button click. False when the verb did not resolve or the call did not run.
bool CallUpd(void* cam);
bool CallUpdState(void* cam);

// The laptop interface widget's selected camera (ui_laptop_C::cam), or null; live or null.
void* LaptopCamOf(void* widget);

// The widget's updCam(): the camera panel's buttons from the selected camera's bits.
bool CallUpdCam(void* widget);

// updCam() on every laptop widget that has `cam` selected. The number repainted.
int RefreshLaptopsShowing(void* cam);

// [dev] The drills' hands on the laptop's camera panel: the interface widget this world holds (null before it
// is built), the camera it has selected (setCam's own write of `cam`, without the camera slot it also builds),
// and its camera-light button's click, dispatched as the button's own event.
void* LaptopWidget();
bool SetLaptopCam(void* widget, void* cam);
bool CallLaptopLightClick(void* widget);

}  // namespace ue_wrap::security_camera

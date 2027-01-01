// coop/dev/laptop_camera_drill_detail.h -- what the laptop camera drill's files share: the words, what a peer reads of
// the cameras and the calls it makes on the laptop, the TV and the kerfur (laptop_camera_drill_world.cpp), the guests'
// half (laptop_camera_drill_guest.cpp), and the host's run, which its script (laptop_camera_drill.cpp) and its steps
// (laptop_camera_drill_steps.cpp) work on. Game thread.
#pragma once

#include "coop/dev/director/aim_fan.h"
#include "coop/dev/director/director.h"  // BackgroundWalk
#include "coop/dev/drill_reds.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/types.h"

#include <cstdint>
#include <iterator>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace coop::net { class Session; }

namespace coop::dev::laptop_camera_drill::detail {

// A marker is a word in the top byte, the sender's slot below it and a value in the low half. A guest answers each word
// but Quit with Done and its flags; a read comes as its values and then Done.
enum class Word : uint8_t {
    Reds = 1, Done, Light, Aim, Name, Screen, Shown, KerfurKey, Lamp,  // a guest to the host
    Enter = 20, Pick, Turn, Rename, Before, PickNew, Leave, WantLight, WantAim, Watch, Read, TvKey, TvShow, TvRead,
    KerfurRead, Quit, Ended, Abandon,  // the host to a guest
};

inline constexpr uint32_t kRedLight = 1, kRedAim = 2, kRedName = 4, kRedJoin = 8, kRedTv = 16, kRedKerfur = 32;

// Done's flags.
inline constexpr uint32_t kKeyKnown = 1;   // the new camera had its key when it was picked
inline constexpr uint32_t kAbandoned = 2;  // the answer to Abandon: the words before it are over, whatever they did
inline constexpr uint32_t kFailed = 4;     // the guest could not do the word; its own log says why
inline constexpr uint32_t kSame = 8;       // Watch: the light and the aim wanted are the ones here

// The two names the drill types into a camera's box, ten characters each.
inline constexpr const wchar_t* kNames[2] = {L"gate_cam_1", L"gate_cam_2"};

uint32_t Token(Word word, int senderSlot, uint32_t value);
void Say(coop::net::Session& s, Word word, uint32_t value);              // a guest to the host, the host to every guest
void SayTo(coop::net::Session& s, int slot, Word word, uint32_t value);  // the host to one guest

// ---- what a peer reads ----
using Cameras = std::vector<std::pair<std::wstring, void*>>;
Cameras Indexed();                            // the cameras the lanes index, by key
uint16_t KeyHash(const std::wstring& key);
void* CameraOfHash(uint16_t hash);            // null when no indexed camera has a key of this hash
uint16_t LightDigest();                       // which keys are lit
uint16_t AimDigest();                         // each camera's angles and zoom, to half a unit
uint16_t NameDigest();                        // each camera's name
void LogCameras(const char* when);            // every camera in full
// What one camera shows, with no key: a kerfur's camera is named by its creature's id while a guest is here, and by the
// game's own key once the last one has left.
struct Shown {
    void* camera = nullptr;
    bool lit = false, active = false, lamp = false;
    int32_t aim[3] = {};  // to half a unit, as AimDigest
    std::wstring name;
};
std::vector<Shown> ShownCameras();            // one for each indexed camera, by actor
// What differs first between two such lists, null when they are the same.
const char* FirstChange(const std::vector<Shown>& was, const std::vector<Shown>& now);
bool Lit(void* cam);
bool LitAlone(void* cam);                     // lit, and no other camera
void* NewCamera(const std::vector<void*>& before);  // the one indexed camera not in `before`; null for none or several

// ---- the laptop ----
struct Visit {
    int sub = 0;
    ue_wrap::CachedObjRef laptop, box, screen;
    std::vector<ue_wrap::FVector> ring;
    size_t stand = 0;
    std::shared_ptr<coop::director::BackgroundWalk> walk;
    coop::director::AimFan aim;
};
enum class Going { Working, Done, Failed };
Going OpenLaptop(Visit& v, void* me, const char*& why);  // the walk, the aim on the screen and the enter
void CancelVisit(Visit& v);
bool LaptopHeld();                            // this peer holds the laptop's claim
void CloseScreen(void* me);                   // leave the interface the player is inside
void Refresh();                               // the camera list's refresh button
void SlotCameras(std::vector<void*>& out);    // the cameras the list's slots show
bool PressSlotOf(void* cam);                  // the slot that shows `cam`; false when none does
void* PickedCam();                            // the camera the laptop's widget has selected
struct AimAt { float x, y, zoom; };
AimAt Variant(int v);                         // the two targets the drill turns a camera between
int VariantAway(void* cam);                   // the one that differs from where `cam` looks in all three
bool AimIs(void* cam, int v);
bool MoveSliders(int v);                      // all three set, then each one's change event
bool TypeName(void* cam, const wchar_t* name);  // into the box of the slot that shows `cam`, and committed
std::wstring NameOf(void* cam);
bool ClickLamp();                             // the camera panel's light button, on the selected camera
bool LampOn(void* cam);

// ---- the TV and what the host places ----
void* SpawnTv(void* me);
std::wstring TvKeyOf(void* tv);
void* TvOfHash(uint16_t hash);
std::wstring ScreenKey(void* tv);             // the key of the camera on the TV's own screen; empty for none
bool OpenTv(void* tv, void* me);
bool ShowOnTv(void* tv, void* cam);           // the screen moved by the interface's own two calls
bool SwitchOn(void* cam, void* me);           // the camera's use verb when it is off; true when it is on
void* SpawnCamera();                          // beside the laptop
void* SpawnKerfur();                          // beside the laptop

uint32_t LocalReds();                         // the red arms armed on this peer

// ---- the guests' half ----
void GuestTick(coop::net::Session& s);
void GuestReset(uint32_t fromMarker);  // the words before `fromMarker` are not this guest's

}  // namespace coop::dev::laptop_camera_drill::detail

namespace coop::dev::laptop_camera_drill::host {

inline constexpr uint64_t kActMs = 60000;    // a guest's word or an outcome; INVALID only
inline constexpr uint64_t kWalkMs = 400000;  // a walk to the laptop; INVALID only
inline constexpr uint64_t kJoinMs = 600000;  // the guests' boot and join, and the rejoin; INVALID only

inline constexpr const char* kRedNames[] = {"camera_light_off", "camera_aim_off", "camera_name_off",
                                            "camera_join_off", "tv_camera_off", "kerfur_camera_key_off"};

enum class Step : uint8_t { Solo, Join, Pick, Aim, Name, Muted, NewCamera, Loading, Rejoin, Tv, Kerfur, AllLeave, Count };
inline constexpr const char* kSteps[] = {"the host alone", "the guests' join", "a guest's pick", "a guest's aim",
                                         "a guest's name", "a muted guest's name", "a new camera",
                                         "picks while one loads", "the rejoin", "a camera on a TV",
                                         "a kerfur's camera", "the guests leave"};
static_assert(std::size(kSteps) == static_cast<size_t>(Step::Count), "one name a step");

struct Reported {         // what one guest sent
    int pending = 0;      // words sent that it has not done
    bool giving = false;  // told to give up its words: what it reports until its answer belongs to them
    bool redsIn = false, lamp = false;
    uint32_t reds = 0, flags = 0;
    uint16_t light = 0, aim = 0, name = 0, screen = 0, shown = 0, kerfurKey = 0;
};

struct Run {
    bool started = false, ended = false, clientStarted = false;
    uint32_t read = 0;
    Step step = Step::Solo;
    int sub = 0;
    bool asked = false, givingUp = false, marked = false;  // marked: the rejoin's marker is said
    uint64_t deadline = 0, next = 0;
    Reported c[3];  // the two guests' slots, 1 and 2
    coop::dev::DrillReds reds{"LAPTOP-CAMERA-DRILL", kRedNames, std::size(kRedNames)};
    std::string unmeasured, muted;  // the steps given up, by name; the muted guest's identity
    detail::Visit visit;
    // The run's own.
    std::wstring a, b, added, nameBefore;  // the cameras' keys, and A's name before the muted one
    std::vector<void*> before;             // the indexed cameras before the host placed one
    ue_wrap::CachedObjRef tv;
    ue_wrap::CachedObjRef lit;             // the camera a guest lit last before it left
    int gone = 0, variant = 0;             // the guest that left to rejoin; the aim asked for
    bool lamp = false;                     // the kerfur's lamp before its click
    size_t count = 0;
    uint32_t polls = 0;
    int asks = 0;                          // how often the guest in the world was asked while the other loads
    uint64_t passAt = 0;                   // the index pass the last guest left at
    uint16_t light = 0, aim = 0, name = 0;  // the host's digests at a read
    std::vector<detail::Shown> shown;       // the host's cameras before the guests left
};
extern Run g;
extern coop::net::Session* g_session;

const char* Name();                // the step that runs
void* Me();
void Arm(uint64_t boundMs);
void Waits(const char* why);       // said when it changes and again every twenty seconds
void Unmute();
// A step that measured nothing. The run goes on with the next unless `last`: the end's verdict is then INVALID and names
// every such step.
void NotMeasured(bool last, const char* fmt, ...);
// A step's one check. `explains`: the reds whose damage a failure like this is. False when the run has ended.
bool Judge(uint32_t explains, bool ok, const char* fmt, ...);
void Next();
void Go(int sub, uint64_t boundMs = kActMs);
void Send(int slot, detail::Word word, uint32_t value);  // to one guest, its answer then awaited
void SendBoth(detail::Word word, uint32_t value);
// The host's word Read, once its lane has nothing under way; true when both guests have answered it.
bool ReadAll();

void RunStep(coop::net::Session& s);  // the current step, once no guest's word is open (laptop_camera_drill_steps.cpp)

}  // namespace coop::dev::laptop_camera_drill::host

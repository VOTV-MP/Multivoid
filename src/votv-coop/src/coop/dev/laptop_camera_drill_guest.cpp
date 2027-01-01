// coop/dev/laptop_camera_drill_guest.cpp -- see coop/dev/laptop_camera_drill.h. A guest: the host's words done one at a
// time as a player does them, and what it reads sent back.

#include "laptop_camera_drill_detail.h"

#include "coop/dev/drill_marker.h"
#include "coop/dev/drill_waits.h"
#include "coop/interactables/interactable_sync.h"
#include "coop/interactables/laptop_camera.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/world/media_device_sync.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/desk/device_screen.h"
#include "ue_wrap/world/media_device.h"

#include <windows.h>

#include <algorithm>

namespace coop::dev::laptop_camera_drill::detail {
namespace {

namespace DM = coop::dev::drill_marker;
namespace IS = coop::interactable_sync;
namespace LC = coop::laptop_camera;
namespace MS = coop::media_device_sync;

struct Guest {
    uint32_t read = 0, scanned = 0, abandon = 0;  // marker counts
    bool redsSent = false, ended = false;
    // the word being done
    int sub = 0;
    uint32_t flags = 0, mark = 0;
    uint64_t next = 0, passAt = 0;
    Visit visit;
    ue_wrap::CachedObjRef cam;  // the new camera picked
    // kept from one word to a later one
    std::vector<void*> slotsBefore, camsBefore;
    uint16_t wantLight = 0, wantAim = 0, tvHash = 0;
};
Guest g;
coop::dev::DrillWaits g_waits{"LAPTOP-CAMERA-DRILL"};

// Said when it changes and again every twenty seconds: the rig ends a run whose drill is silent.
void Waiting(const char* why) {
    if (g_waits.For(why)) g_waits.Over();
}

bool Fail(const char* why) {
    UE_LOGW("[LAPTOP-CAMERA-DRILL] guest: %s", why);
    g.flags |= kFailed;
    return true;
}

// The camera list's refresh, pressed at most twice a second; true when it was pressed now.
bool Refreshed() {
    const uint64_t now = ::GetTickCount64();
    if (now < g.next) return false;
    g.next = now + 500;
    Refresh();
    return true;
}

bool LaneQuiet() {
    if (!LC::dev::Read().waiting) return true;
    Waiting("the camera lane to have no report under way");
    return false;
}

// The guest's own camera goes on its copy of the TV: the interface opened, its first reading taken, the screen moved by
// the interface's calls and the edit sent.
bool ShowOwn(void* me, uint16_t camHash) {
    void* const tv = TvOfHash(g.tvHash);
    MS::Held held;
    if (g.sub == 0) {
        if (!tv || !ue_wrap::media_device::IsReady(tv) || !MS::HeldFor(TvKeyOf(tv), held)) {
            Waiting("the TV and the host's state of it");
            return false;
        }
        g.mark = MS::Read().watching;
        if (!OpenTv(tv, me)) return Fail("the TV's interface did not open");
        g.sub = 1;
        return false;
    }
    if (g.sub == 1) {
        if (MS::Read().watching <= g.mark) {
            Waiting("the first reading of the open TV");
            return false;
        }
        g.mark = MS::Read().editsSent;
        if (!ShowOnTv(tv, CameraOfHash(camHash))) return Fail("the camera did not go on the TV");
        g.sub = 2;
    }
    if (MS::Read().editsSent > g.mark) return true;
    Waiting("the TV's edit to be sent");
    return false;
}

// One of the host's words: true once it is done.
bool Do(coop::net::Session& s, void* me, Word word, uint32_t value) {
    switch (word) {
    case Word::Enter: {
        const char* why = "the laptop";
        const Going going = OpenLaptop(g.visit, me, why);
        if (going == Going::Done) return true;
        if (going == Going::Working) {
            Waiting(why);
            return false;
        }
        CancelVisit(g.visit);
        return Fail(why);
    }
    case Word::Pick:
        if (!LaptopHeld()) return Fail("the laptop is not held at a pick");
        if (g.sub == 0) {
            if (!PressSlotOf(CameraOfHash(static_cast<uint16_t>(value)))) {
                Refreshed();
                Waiting("a slot that shows the camera to pick");
                return false;
            }
            g.sub = 1;
        }
        return LaneQuiet();
    case Word::Turn:
        if (!LaptopHeld() || !PickedCam()) return Fail("no camera is picked to turn");
        if (g.sub == 0) {
            if (!MoveSliders(static_cast<int>(value))) return Fail("the aim sliders did not move");
            g.sub = 1;
        }
        return LaneQuiet();
    case Word::Rename:
        if (!LaptopHeld()) return Fail("the laptop is not held at a rename");
        if (g.sub == 0) {
            if (!TypeName(PickedCam(), kNames[value & 1])) return Fail("the name box did not take the name");
            g.sub = 1;
        }
        return LaneQuiet();
    case Word::Before:
        Refresh();
        g.slotsBefore.clear();
        SlotCameras(g.slotsBefore);
        g.camsBefore.clear();
        for (const auto& c : Indexed()) g.camsBefore.push_back(c.second);
        return true;
    case Word::PickNew: {
        if (!LaptopHeld()) return Fail("the laptop is not held at the new camera's pick");
        if (g.sub == 0) {
            if (!Refreshed()) return false;
            std::vector<void*> now;
            SlotCameras(now);
            for (void* cam : now) {
                if (std::find(g.slotsBefore.begin(), g.slotsBefore.end(), cam) != g.slotsBefore.end()) continue;
                const bool keyed = !IS::CameraKey(cam).empty();
                if (keyed) g.flags |= kKeyKnown;
                if (!PressSlotOf(cam)) return Fail("the new camera's slot did not take the press");
                UE_LOGI("[LAPTOP-CAMERA-DRILL] guest: the new camera picked, its key %s at the pick",
                        keyed ? "known" : "not yet known");
                g.cam.Set(cam);
                g.sub = 1;
                return false;
            }
            Waiting("a slot for the new camera");
            return false;
        }
        if (IS::CameraKey(g.cam.Get()).empty()) {
            Waiting("the new camera's key");
            return false;
        }
        return LaneQuiet();
    }
    case Word::Leave:
        if (g.sub == 0) {
            CloseScreen(me);
            g.sub = 1;
        }
        if (!LaptopHeld()) return true;
        Waiting("the laptop left");
        return false;
    case Word::WantLight: g.wantLight = static_cast<uint16_t>(value); return true;
    case Word::WantAim: g.wantAim = static_cast<uint16_t>(value); return true;
    case Word::Watch:
        if (LightDigest() != g.wantLight || AimDigest() != g.wantAim) return true;
        g.flags |= kSame;
        LogCameras("guest, the host's light and aim");
        return true;
    case Word::Read:
        if (Indexed().size() != value) {
            Waiting("as many indexed cameras as the host has");
            return false;
        }
        if (!LaneQuiet()) return false;
        LogCameras("guest, a read");
        Say(s, Word::Light, LightDigest());
        Say(s, Word::Aim, AimDigest());
        Say(s, Word::Name, NameDigest());
        return true;
    case Word::TvKey: g.tvHash = static_cast<uint16_t>(value); return true;
    case Word::TvShow: return ShowOwn(me, static_cast<uint16_t>(value));
    case Word::TvRead: {
        void* const tv = TvOfHash(static_cast<uint16_t>(value));
        MS::Held held;
        if (!tv || !MS::HeldFor(TvKeyOf(tv), held) || !held.settled) {
            Waiting("the TV to have come to the host's state");
            return false;
        }
        const std::wstring own = ScreenKey(tv);
        UE_LOGI("[LAPTOP-CAMERA-DRILL] guest: the TV's screen shows camera '%ls', the state held names '%ls'",
                own.c_str(), held.camera.c_str());
        Say(s, Word::Screen, own.empty() ? 0 : KeyHash(own));
        Say(s, Word::Shown, held.camera.empty() ? 0 : KeyHash(held.camera));
        if (ue_wrap::device_screen::ReadActiveInterface(me) && !LaptopHeld()) CloseScreen(me);
        return true;
    }
    case Word::KerfurRead: {
        const size_t count = value & 0xFFu;
        const bool lamp = (value >> 8) != 0;
        void* const cam = Indexed().size() == count ? NewCamera(g.camsBefore) : nullptr;
        if (!cam) {
            Waiting("the kerfur's camera in the index");
            return false;
        }
        if (g.sub == 0) {
            g.passAt = IS::CameraIndexPasses();
            g.sub = 1;
        }
        // The lamp's word lands at an index pass at the latest; after two, what it shows is what it holds.
        if (LampOn(cam) != lamp && IS::CameraIndexPasses() < g.passAt + 2) {
            Waiting("the kerfur camera's lamp");
            return false;
        }
        LogCameras("guest, the kerfur's camera");
        Refresh();
        std::vector<void*> shown;
        SlotCameras(shown);
        UE_LOGI("[LAPTOP-CAMERA-DRILL] guest: the kerfur's camera is on this laptop's list: %d, of %zu (not judged)",
                std::find(shown.begin(), shown.end(), cam) != shown.end() ? 1 : 0, shown.size());
        Say(s, Word::KerfurKey, KeyHash(IS::CameraKey(cam)));
        Say(s, Word::Lamp, LampOn(cam) ? 1 : 0);
        return true;
    }
    default: return true;
    }
}

}  // namespace

void GuestTick(coop::net::Session& s) {
    const uint32_t count = DM::Count(DM::Tag::kCamera);
    for (; g.scanned < count; ++g.scanned) {
        const Word word = static_cast<Word>(DM::TokenAt(DM::Tag::kCamera, g.scanned) >> 24);
        if (word == Word::Abandon) g.abandon = g.scanned + 1;
        if (word != Word::Ended) continue;
        g.ended = true;  // the run's end wins over the word being done
        CancelVisit(g.visit);
        return;
    }
    void* const me = coop::players::Registry::Get().Local();
    if (g.ended) return;
    if (!me || !coop::net_pump::HasAnnouncedWorldReady() ||
        coop::join_progress::CurrentPhase() != coop::join_progress::Phase::Idle) {
        Waiting("this guest's body and world");
        return;
    }
    if (!g.redsSent) {
        g.redsSent = true;
        Say(s, Word::Reds, LocalReds());
    }
    if (g.abandon > g.read) {
        CancelVisit(g.visit);
        if (ue_wrap::device_screen::ReadActiveInterface(me)) CloseScreen(me);
        if (LaptopHeld()) {  // the next step may be another peer's at the laptop
            Waiting("the laptop left");
            return;
        }
        g.sub = 0;
        g.flags = 0;
        Say(s, Word::Done, kAbandoned);
        g.read = g.abandon;
        return;
    }
    if (g.read >= count) {
        Waiting("the host's next word");
        return;
    }
    const uint32_t token = DM::TokenAt(DM::Tag::kCamera, g.read);
    const Word word = static_cast<Word>(token >> 24);
    if (word == Word::Quit) {
        ++g.read;
        CancelVisit(g.visit);
        coop::net_pump::LeaveToMainMenu(s, "camera drill: the guest leaves");
        return;  // the teardown has reset this state
    }
    if (!Do(s, me, word, token & 0xFFFFu)) return;
    g_waits.Over();
    Say(s, Word::Done, g.flags);
    g.sub = 0;
    g.flags = 0;
    g.next = 0;
    ++g.read;
}

void GuestReset(uint32_t fromMarker) {
    CancelVisit(g.visit);
    g = Guest{};
    g.read = g.scanned = fromMarker;
}

}  // namespace coop::dev::laptop_camera_drill::detail

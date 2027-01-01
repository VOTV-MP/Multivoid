// coop/dev/laptop_camera_drill_steps.cpp -- see coop/dev/laptop_camera_drill.h. The host's steps: who acts, what the host
// itself must show then, and what each guest read. Each begins by reading the state it needs and gives itself up when it
// cannot get it.

#include "laptop_camera_drill_detail.h"

#include "coop/interactables/interactable_sync.h"
#include "coop/interactables/laptop_camera.h"
#include "coop/moderation/mute.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster_ledger.h"
#include "coop/world/media_device_sync.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/devices/security_camera.h"
#include "ue_wrap/world/media_device.h"

#include <windows.h>

#include <ctime>

namespace coop::dev::laptop_camera_drill::host {
namespace {

namespace SC = ue_wrap::security_camera;
namespace IS = coop::interactable_sync;
namespace LC = coop::laptop_camera;
namespace MS = coop::media_device_sync;
namespace M  = coop::moderation;
using namespace detail;

constexpr long long kMuteSeconds = 3600;  // lifted by the step; the end lifts it too

void* Cam(const std::wstring& key) { return IS::ResolveCamera(key); }

bool Same(uint32_t explains, int slot, const char* what, uint16_t theirs, uint16_t mine) {
    return Judge(explains, theirs == mine, "guest %d reads the %s %04X, the host %04X", slot, what, theirs, mine);
}

// The host's own slot press. The game's list holds the cameras that are on and is rebuilt within the refresh, so one that
// is on and not in it is said at once; one still off is waited for.
bool Press(const std::wstring& key, const char* why) {
    void* const cam = Cam(key);
    if (PressSlotOf(cam)) return true;
    if (::GetTickCount64() >= g.next) {
        g.next = ::GetTickCount64() + 500;
        Refresh();
        if (PressSlotOf(cam)) return true;
        bool on = false;
        if (!SC::ReadActive(cam, on) || on) {
            NotMeasured(false, "%s: none after a refresh, the camera here %d, on %d", why, cam != nullptr, on);
            return false;
        }
    }
    Waits(why);
    return false;
}

// The same for a camera of the base, switched on in the same call: the cursed one puts itself out every half a minute.
bool PressOn(const std::wstring& key, const char* why) {
    if (SwitchOn(Cam(key), Me())) return Press(key, why);
    NotMeasured(false, "%s: the camera did not switch on", why);
    return false;
}

// The host at the laptop; true once it holds it. A failure gives the step up.
bool AtLaptop() {
    const char* why = "the laptop";
    const Going going = OpenLaptop(g.visit, Me(), why);
    if (going == Going::Done) return true;
    if (going == Going::Working) Waits(why);
    else NotMeasured(false, "%s", why);
    return false;
}

// The first two stages of a step of guest 1's at the laptop: it holds it, and camera A is picked.
bool GuestAtA() {
    if (g.sub == 0) {
        Go(1);
        Send(1, Word::Enter, 0);
        return false;
    }
    if (g.sub == 1) {
        Go(2);
        Send(1, Word::Pick, KeyHash(g.a));
        return false;
    }
    return true;
}

// The rejoin's marker, then the guest the rig took away. False until one has left.
bool GuestAway(coop::net::Session& s) {
    if (!g.marked) {
        g.marked = true;
        UE_LOGI("camera drill: guest two may leave now");
    }
    for (int i = 1; i <= 2; ++i) {
        if (s.IsSlotConnected(i)) continue;
        g.gone = i;
        g.c[i] = Reported{};
        UE_LOGI("camera drill: guest two is away");
        return true;
    }
    Waits("a guest to leave for its rejoin");
    return false;
}

void Solo() {
    if (g.sub == 0) {
        const Cameras cams = Indexed();
        if (cams.size() < 2) return Waits("two of the base's cameras in the index");
        for (const auto& c : cams)
            if (!SwitchOn(c.second, Me())) return NotMeasured(true, "a camera of the base did not switch on");
        // A is not the cursed camera, whose night roll renames it.
        for (const auto& c : cams)
            if (g.a.empty() && !SC::IsCursed(c.second)) g.a = c.first;
        if (g.a.empty()) g.a = cams[0].first;
        for (const auto& c : cams)
            if (g.b.empty() && c.first != g.a) g.b = c.first;
        UE_LOGI("[LAPTOP-CAMERA-DRILL] camera A '%ls', camera B '%ls'", g.a.c_str(), g.b.c_str());
        return Go(1, kWalkMs);
    }
    if (g.sub == 1) {
        if (!AtLaptop()) return;
        Refresh();
        return Go(2);
    }
    if (g.sub == 2) {
        if (PressOn(g.a, "a slot for camera A")) Go(3);
        return;
    }
    if (g.sub == 3) {
        if (!PressOn(g.b, "a slot for camera B")) return;
        CloseScreen(Me());
        return Go(4);
    }
    if (LaptopHeld()) return Waits("the laptop left");
    LogCameras("the host alone, after A and then B");
    if (Judge(0, LitAlone(Cam(g.b)), "after A and then B, B alone is lit")) Next();
}

void Join(coop::net::Session& s) {
    if (g.sub == 0) {
        if (!s.IsSlotWorldReady(1) || !s.IsSlotWorldReady(2)) return Waits("both guests' worlds to be ready");
        if (!g.c[1].redsIn || !g.c[2].redsIn) return Waits("both guests' first word");
        g.reds.armed = LocalReds() | g.c[1].reds | g.c[2].reds;
        UE_LOGI("[LAPTOP-CAMERA-DRILL] red arms: %s", g.reds.armed ? g.reds.List(g.reds.armed).c_str() : "none");
        if (!LitAlone(Cam(g.b))) return NotMeasured(false, "the host does not have B alone lit");
        return Go(1);
    }
    if (!ReadAll()) return;
    for (int i = 1; i <= 2; ++i)
        if (!Same(kRedLight, i, "light", g.c[i].light, g.light)) return;
    Next();
}

void PickStep() {
    if (!GuestAtA() || !ReadAll()) return;
    if (!Judge(0, LitAlone(Cam(g.a)), "the host has A alone lit after guest 1's pick")) return;
    for (int i = 1; i <= 2; ++i)
        if (!Same(kRedLight, i, "light", g.c[i].light, g.light)) return;
    Next();
}

void AimStep() {
    if (!GuestAtA()) return;
    if (g.sub == 2) {
        g.variant = VariantAway(Cam(g.a));
        Go(3);
        return Send(1, Word::Turn, static_cast<uint32_t>(g.variant));
    }
    if (!ReadAll()) return;
    if (!Judge(0, AimIs(Cam(g.a), g.variant), "the host's camera A turned to where guest 1's sliders say")) return;
    for (int i = 1; i <= 2; ++i)
        if (!Same(kRedAim, i, "aim", g.c[i].aim, g.aim)) return;
    Next();
}

void NameStep() {
    if (!GuestAtA()) return;
    if (g.sub == 2) {
        Go(3);
        return Send(1, Word::Rename, 0);
    }
    if (!ReadAll()) return;
    if (!Judge(0, NameOf(Cam(g.a)) == kNames[0], "the host's camera A is named '%ls'", NameOf(Cam(g.a)).c_str())) return;
    for (int i = 1; i <= 2; ++i)
        if (!Same(kRedName, i, "names", g.c[i].name, g.name)) return;
    Next();
}

void MutedStep(coop::net::Session& s) {
    if (!GuestAtA()) return;
    if (g.sub == 2) {
        const coop::roster_ledger::Row& row = coop::roster_ledger::Get(1);
        const long long until = static_cast<long long>(std::time(nullptr)) + kMuteSeconds;
        if (!row.occupied() || M::mute::Mute(M::TokenFor(1, row.playerNo, row.bornGeneration), until, nullptr, "") !=
                                   M::ModResult::Done)
            return NotMeasured(false, "the host could not mute guest 1");
        g.muted = s.ProvedGuidForSlot(1);
        g.nameBefore = NameOf(Cam(g.a));
        Go(3);
        return Send(1, Word::Rename, 1);
    }
    if (g.sub == 3) {
        g.variant = VariantAway(Cam(g.a));
        Go(4);
        return Send(1, Word::Turn, static_cast<uint32_t>(g.variant));
    }
    if (!ReadAll()) return;
    Unmute();
    if (!Judge(0, NameOf(Cam(g.a)) == g.nameBefore, "the host's camera A is named '%ls' after the muted guest's rename",
               NameOf(Cam(g.a)).c_str()) ||
        !Judge(0, AimIs(Cam(g.a), g.variant), "the host's camera A turned for the muted guest"))
        return;
    for (int i = 1; i <= 2; ++i)
        if (!Same(kRedName, i, "names", g.c[i].name, g.name) || !Same(kRedAim, i, "aim", g.c[i].aim, g.aim)) return;
    Next();
}

void NewCameraStep() {
    if (g.sub == 0) {
        Go(1);
        return Send(1, Word::Enter, 0);
    }
    if (g.sub == 1) {
        Go(2);
        return Send(1, Word::Before, 0);
    }
    if (g.sub == 2) {
        g.before.clear();
        for (const auto& c : Indexed()) g.before.push_back(c.second);
        void* const cam = SpawnCamera();
        if (!cam || !SwitchOn(cam, Me())) return NotMeasured(false, "the placed camera did not spawn and switch on");
        Go(3);
        return Send(1, Word::PickNew, 0);
    }
    if (g.sub == 3) {
        void* const cam = NewCamera(g.before);
        if (!cam) return Waits("the host's index to hold the placed camera");
        g.added = IS::CameraKey(cam);
        UE_LOGI("[LAPTOP-CAMERA-DRILL] the placed camera's key '%ls'; guest 1 had it at the pick: %s", g.added.c_str(),
                (g.c[1].flags & kKeyKnown) ? "yes" : "no");
        return Go(4);
    }
    if (g.sub == 4) {
        if (!ReadAll()) return;
        if (!Judge(0, LitAlone(Cam(g.added)), "the host has the new camera alone lit")) return;
        for (int i = 1; i <= 2; ++i)
            if (!Same(kRedLight, i, "light", g.c[i].light, g.light)) return;
        Go(5);
        return Send(1, Word::Leave, 0);
    }
    Next();
}

// The host's own pick and turn while the rejoining guest is connected and still loading: the guest in the world has them
// before that one is. It is asked four times a second. One that answered so often and never had them by the time the other
// is ready was made to wait for that one; fewer answers than that only say that the other loaded quickly.
void LoadingStep(coop::net::Session& s) {
    constexpr int kEnoughAsks = 12;
    const int stayer = 3 - g.gone;
    if (g.sub == 0) {
        if (!AtLaptop()) return;
        Refresh();
        return Go(1, kJoinMs);
    }
    if (g.sub == 1) {
        if (GuestAway(s)) Go(2, kJoinMs);
        return;
    }
    if (g.sub == 2) {
        if (s.IsSlotWorldReady(g.gone))
            return NotMeasured(false, "slot %d was ready before the host had picked and turned", g.gone);
        if (!s.IsSlotConnected(g.gone)) return Waits("the guest that left to be connected again");
        if (!PressOn(g.a, "a slot for camera A")) return;
        g.variant = VariantAway(Cam(g.a));
        if (!MoveSliders(g.variant)) return NotMeasured(false, "the host's aim sliders did not move");
        if (!Judge(0, LitAlone(Cam(g.a)) && AimIs(Cam(g.a), g.variant), "the host has its own pick and turn of A")) return;
        g.asks = 0;
        g.next = 0;
        return Go(3, kJoinMs);
    }
    const bool has = g.asks > 0 && (g.c[stayer].flags & kSame);
    if (has || (s.IsSlotWorldReady(g.gone) && g.asks >= kEnoughAsks)) {
        if (Judge(kRedLight | kRedAim, has, "guest %d had the host's light and aim while slot %d was loading: %d (asked %d "
                  "times)", stayer, g.gone, has, g.asks))
            Next();
        return;
    }
    if (s.IsSlotWorldReady(g.gone))
        return NotMeasured(false, "slot %d was ready after %d asks of guest %d", g.gone, g.asks, stayer);
    if (::GetTickCount64() < g.next) return Waits("the guest in the world to have the host's light and aim");
    g.next = ::GetTickCount64() + 250;
    ++g.asks;
    Send(stayer, Word::WantLight, LightDigest());
    Send(stayer, Word::WantAim, AimDigest());
    Send(stayer, Word::Watch, 0);
    Arm(kJoinMs);
}

void RejoinStep(coop::net::Session& s) {
    if (g.sub == 0) {
        if (!g.gone) {  // the step before gave itself up with both guests still here
            if (GuestAway(s)) Arm(kJoinMs);
            return;
        }
        if (!s.IsSlotWorldReady(g.gone) || !g.c[g.gone].redsIn) return Waits("the rejoined guest's world and first word");
        if (LC::dev::LitKey().empty()) return NotMeasured(false, "the host has no camera lit");
        return Go(1);
    }
    if (!ReadAll()) return;
    for (int i = 1; i <= 2; ++i) {
        const bool back = i == g.gone;
        if (!Same(back ? kRedJoin : kRedLight, i, "light", g.c[i].light, g.light) ||
            !Same(back ? kRedJoin : kRedAim, i, "aim", g.c[i].aim, g.aim) ||
            !Same(back ? kRedJoin : kRedName, i, "names", g.c[i].name, g.name))
            return;
    }
    Next();
}

void TvStep() {
    const int stayer = g.gone ? 3 - g.gone : 1;  // the guest that has been in the world throughout
    if (g.sub == 0) {
        g.tv.Set(SpawnTv(Me()));
        if (!g.tv.Get()) return NotMeasured(false, "the host's TV did not spawn");
        return Go(1);
    }
    const std::wstring key = TvKeyOf(g.tv.Get());
    MS::SentRecord sent;
    if (g.sub == 1) {
        if (key.empty() || !ue_wrap::media_device::IsReady(g.tv.Get()) || !MS::LastSent(key, sent))
            return Waits("the TV ready and its first state sent");
        const std::wstring name = NameOf(Cam(g.b));
        int named = 0;
        for (const auto& c : Indexed())
            if (NameOf(c.second) == name) ++named;
        if (named != 1)
            return NotMeasured(false, "camera B's name '%ls' is %d cameras', and a TV binds the first of a name",
                               name.c_str(), named);
        Go(2);
        return SendBoth(Word::TvKey, KeyHash(key));
    }
    if (g.sub == 2) {
        Go(3);
        return Send(stayer, Word::TvShow, KeyHash(g.b));
    }
    if (g.sub == 3) {
        g.polls = MS::Read().polls;
        return Go(4);
    }
    if (g.sub == 4) {
        if (MS::Read().polls < g.polls + 2 || !MS::LastSent(key, sent))
            return Waits("the host's next looks at the TV");
        if (!Judge(0, sent.camera == g.b && ScreenKey(g.tv.Get()) == g.b,
                   "the host's TV shows '%ls' and it decided '%ls'", ScreenKey(g.tv.Get()).c_str(), sent.camera.c_str()))
            return;
        Go(5);
        return SendBoth(Word::TvRead, KeyHash(key));
    }
    const uint16_t want = KeyHash(g.b);
    for (int i = 1; i <= 2; ++i)
        if (!Judge(kRedTv, g.c[i].screen == want && g.c[i].shown == want,
                   "guest %d: its TV shows %04X and the state it holds %04X, camera B is %04X", i, g.c[i].screen,
                   g.c[i].shown, want))
            return;
    Next();
}

// A kerfur the host places here and now: this says nothing of one loaded from a save.
void KerfurStep() {
    if (g.sub == 0) {
        if (!AtLaptop()) return;
        Go(1);
        return SendBoth(Word::Before, 0);
    }
    if (g.sub == 1) {
        g.before.clear();
        for (const auto& c : Indexed()) g.before.push_back(c.second);
        if (!SpawnKerfur()) return NotMeasured(false, "the host's kerfur did not spawn");
        return Go(2);
    }
    if (g.sub == 2) {
        void* const cam = NewCamera(g.before);
        if (!cam || IS::CameraKey(cam).empty()) return Waits("the kerfur's camera in the host's index");
        g.added = IS::CameraKey(cam);
        if (!Press(g.added, "a slot for the kerfur's camera")) return;
        g.lamp = LampOn(cam);
        if (!ClickLamp()) return NotMeasured(false, "the laptop's light button did not run");
        return Go(3);
    }
    void* const cam = Cam(g.added);
    if (g.sub == 3) {
        if (!cam || LampOn(cam) == g.lamp || LC::dev::Read().waiting)
            return Waits("the kerfur camera's lamp switched and the lane quiet");
        Go(4);
        return SendBoth(Word::KerfurRead,
                        static_cast<uint32_t>(Indexed().size() & 0xFFu) | (LampOn(cam) ? 0x100u : 0u));
    }
    for (int i = 1; i <= 2; ++i)
        if (!Same(kRedKerfur, i, "kerfur camera's key", g.c[i].kerfurKey, KeyHash(g.added)) ||
            !Judge(kRedKerfur, g.c[i].lamp == LampOn(cam), "guest %d has the kerfur camera's lamp %d, the host %d", i,
                   g.c[i].lamp, LampOn(cam)))
            return;
    Next();
}

void AllLeaveStep() {
    const int stayer = g.gone ? 3 - g.gone : 1;  // the guest that has been in the world throughout
    // The kerfur's camera when there is one: its key changes as the last guest leaves, and the lit word follows it.
    const auto pick = [] { return Cam(g.added) ? g.added : g.a; };
    if (g.sub == 0) {
        CloseScreen(Me());
        return Go(1);
    }
    if (g.sub == 1) {
        if (LaptopHeld()) return Waits("the laptop left");
        Go(2);
        return Send(stayer, Word::Enter, 0);
    }
    if (g.sub == 2) {
        Go(3);
        return Send(stayer, Word::Pick, KeyHash(pick()));
    }
    if (g.sub == 3) {
        if (LC::dev::Read().waiting) return Waits("the host's lane to have nothing under way");
        LogCameras("the host, before the guests leave");
        if (!LitAlone(Cam(pick()))) return NotMeasured(false, "the host does not have the guest's pick alone lit");
        g.lit.Set(Cam(pick()));
        g.count = Indexed().size();
        g.shown = ShownCameras();
        for (int i = 1; i <= 2; ++i)
            if (g_session->IsSlotConnected(i)) SayTo(*g_session, i, Word::Quit, 0);
        return Go(4);
    }
    if (g.sub == 4) {
        for (int i = 1; i < static_cast<int>(coop::players::kMaxPeers); ++i)
            if (coop::roster_ledger::Occupied(i)) return Waits("both guests gone");
        g.passAt = IS::CameraIndexPasses();
        return Go(5);
    }
    if (g.sub == 5) {
        // Read after a pass of the index that came behind the last leave.
        if (IS::CameraIndexPasses() == g.passAt || Indexed().size() != g.count)
            return Waits("the host's cameras indexed after the last leave");
        LogCameras("the host, after the last guest left");
        const char* const changed = FirstChange(g.shown, ShownCameras());
        if (!Judge(0, !changed, "the host's %zu cameras as before the guests left; changed: %s", g.count,
                   changed ? changed : "nothing"))
            return;
        const std::wstring key = IS::CameraKey(g.lit.Get());
        if (!Judge(0, !key.empty() && LC::dev::LitKey() == key, "the lit word names '%ls' and the lit camera's key is '%ls'",
                   LC::dev::LitKey().c_str(), key.c_str()))
            return;
        return Go(6, kWalkMs);
    }
    if (!AtLaptop() || !PressOn(g.b, "a slot for camera B")) return;
    LogCameras("the host alone, after picking B");
    if (!Judge(0, LitAlone(Cam(g.b)), "B alone is lit after the host's pick, the guest's out")) return;
    Next();
}

}  // namespace

void RunStep(coop::net::Session& s) {
    switch (g.step) {
    case Step::Solo: return Solo();
    case Step::Join: return Join(s);
    case Step::Pick: return PickStep();
    case Step::Aim: return AimStep();
    case Step::Name: return NameStep();
    case Step::Muted: return MutedStep(s);
    case Step::NewCamera: return NewCameraStep();
    case Step::Loading: return LoadingStep(s);
    case Step::Rejoin: return RejoinStep(s);
    case Step::Tv: return TvStep();
    case Step::Kerfur: return KerfurStep();
    case Step::AllLeave: return AllLeaveStep();
    default: return;
    }
}

}  // namespace coop::dev::laptop_camera_drill::host

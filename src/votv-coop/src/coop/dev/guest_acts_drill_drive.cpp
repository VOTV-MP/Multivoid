// coop/dev/guest_acts_drill_drive.cpp -- the guest's acts drill's drive and box steps (see coop/dev/guest_acts_drill.h): a drive
// let fall on a drive box by the guest and then by the host, then a drive that falls on the box the guest holds. Each take
// is counted on the box's own filled slots, on both peers.

#include "guest_acts_drill_detail.h"  // co-located private header (src tree, not include/)

#include "coop/dev/director/aimed_grab.h"
#include "coop/interactables/mirror_slot_entry.h"  // Refused
#include "coop/net/session.h"

#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflected_offset.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/desk/drive_chain.h"
#include "ue_wrap/desk/signal_dynamic.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <optional>
#include <string>

namespace coop::dev::guest_acts_drill::detail::drive {
namespace {

namespace DC = ue_wrap::drive_chain;
namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;

constexpr const wchar_t* kBox = L"/Game/objects/prop_box.prop_box_C";
constexpr const wchar_t* kDrive = L"/Game/objects/prop_drive.prop_drive_C";
constexpr float kDriveReachCm = 120.f;
constexpr float kBoxReachCm = 95.f;     // near enough for a thing at the arm's full length to hang over the box
constexpr float kOverCm = 55.f;         // the held drive is brought this far over the box's origin
constexpr float kArmMinCm = 50.f;       // the game's own clamp of the arm's length, which the scroll wheel sets
constexpr float kArmMaxCm = 150.f;
constexpr float kSideCm = 150.f;        // from here the view meets the box's side
constexpr float kSideReachCm = 30.f;
constexpr float kOnBoxFlatCm = 25.f;    // a drive this near the box's middle and this far over its origin lies on its slots
constexpr float kOnBoxUpCm = 8.f;
constexpr float kOverFlatCm = 5.f;      // the held drive hangs over the box's middle
constexpr float kOverUpCm = 25.f;
constexpr float kLeanCm = 40.f;         // the aim is corrected by no more than this
constexpr int kOverTicks = 20;          // ... for this long before it is let go
constexpr int kTries = 5;               // drives let fall before the box counts as missed
constexpr float kFallCm = 150.f;        // the drive of the last step falls on the held box from here
constexpr uint64_t kBoundMs = 30000;    // a hand never over the box: INVALID
constexpr uint64_t kHoldMs = 2000;      // the box taken up, until it hangs still in the hand

// How many of a drive box's slots are filled (prop_box_C::drives_in); -1 when it does not read.
int Filled(void* box) {
    const int32_t off = box ? R::FindPropertyOffset(R::ClassOf(box), L"drives_in") : -1;
    if (off < 0) return -1;
    struct {
        const uint8_t* data;
        int32_t num;
        int32_t max;
    } a{};
    std::memcpy(&a, static_cast<const uint8_t*>(box) + off, sizeof(a));
    if (a.num == 0) return 0;
    if (!a.data || a.num < 0 || a.num > 64) return -1;
    int n = 0;
    for (int32_t i = 0; i < a.num; ++i) n += a.data[i] != 0;
    return n;
}

// HOST: the lid off the box, as the box's own "Open" leaves it: a closed box lets no drive to its slots. Its upd sends the record.
bool Open(void* box) {
    namespace CC = ue_wrap::component_calls;
    namespace IO = ue_wrap::field_io;
    return IO::WriteNameProperty(box, L"name", L"drivebox_sb") && IO::WriteBoolProperty(box, L"opened", true) &&
           IO::WriteBoolProperty(box, L"noOverlap", true) && CC::CallParamlessNamed(box, L"init") &&
           CC::CallParamlessNamed(box, L"upd");
}

// HOST: a signal row on the drive: a box takes only a drive that holds one.
bool WriteRow(void* drive) {
    ue_wrap::signal_dynamic::Row row;
    row.name = L"GUEST-ACTS";
    row.id = L"GA";
    row.object = L"guestacts";
    row.signal = L"guestacts";
    row.size = 10.f;
    row.decoded = 10.f;
    row.date = 638000000000000000LL;   // non-zero: no receiver stamps one
    return DC::EnsureResolved() && DC::WriteDriveRow(drive, row);
}

// Turns the view at the point over `box` and sets the arm's length (grabLen, as the scroll wheel does) to reach it. True once
// `held` hangs there. `lean` gathers what the aim is off by, since a hand holds a thing by the point it took it at.
bool BringOver(void* held, void* box, ue_wrap::FVector& lean) {
    ue_wrap::FVector at{}, by{};
    void* const me = Me();
    const int32_t arm = ue_wrap::reflected_offset::MainPlayer_grabLen();
    if (!me || arm < 0 || !E::TryGetActorLocation(held, at) || !E::TryGetActorLocation(box, by)) return false;
    const float offX = by.X - at.X, offY = by.Y - at.Y, off = std::hypot(offX, offY);
    if (off < kLeanCm && std::hypot(lean.X, lean.Y) < kLeanCm) {
        lean.X += offX * 0.05f;
        lean.Y += offY * 0.05f;
    }
    const ue_wrap::FVector eye = E::GetCameraLocation();
    const ue_wrap::FVector to{by.X + lean.X, by.Y + lean.Y, by.Z + kOverCm};
    E::SetControlRotation(E::GetController(me), coop::director::LookAt(eye, to));
    *reinterpret_cast<float*>(static_cast<uint8_t*>(me) + arm) = std::clamp(Dist(eye, to), kArmMinCm, kArmMaxCm);
    return off < kOverFlatCm && at.Z - by.Z > kOverUpCm;
}

// A drive taken up with the player's own grab, carried to the box and let fall on it, by either peer.
class Thrower {
public:
    enum class S { Idle, WalkDrive, Grab, WalkBox, Aim, Done, Failed };

    bool Start(void* drive, void* box) {
        Reset();
        lean_ = {};
        ue_wrap::FVector at{};
        if (!drive || !box || !E::TryGetActorLocation(drive, at)) return false;
        drive_.Set(drive);
        box_.Set(box);
        walk_.Start(at, kDriveReachCm, false, drive);
        s_ = S::WalkDrive;
        return true;
    }

    S Tick() {
        ue_wrap::FVector at{};
        if (s_ == S::Aim && !drive_.Alive() && box_.Alive()) return s_ = S::Done;   // the box took it out of the hand
        if (s_ != S::Idle && s_ != S::Done && s_ != S::Failed && (!drive_.Alive() || !box_.Alive())) return Fail(Why::NoThrow);
        switch (s_) {
        case S::Idle:
        case S::Done:
        case S::Failed:
            break;
        case S::WalkDrive:
            if (walk_.State() == 2) return Fail(Why::NoWalk);
            if (walk_.State() == 1) {
                grab_.emplace(Me(), drive_.Get());
                s_ = S::Grab;
            }
            break;
        case S::Grab: {
            const auto state = grab_->Tick();
            if (state == coop::director::GrabState::Working) break;
            grab_.reset();
            if (state == coop::director::GrabState::Failed || !E::TryGetActorLocation(box_.Get(), at)) return Fail(Why::NoGrab);
            walk_.Start(at, kBoxReachCm, true, box_.Get());
            s_ = S::WalkBox;
            break;
        }
        case S::WalkBox:
            if (walk_.State() == 2) return Fail(Why::NoWalk);
            if (walk_.State() == 1) {
                over_ = 0;
                aimMs_ = Now();
                s_ = S::Aim;
            }
            break;
        case S::Aim: {
            over_ = BringOver(drive_.Get(), box_.Get(), lean_) ? over_ + 1 : 0;
            if (over_ < kOverTicks) {
                if (Now() - aimMs_ < kBoundMs) break;
                ue_wrap::FVector by{};
                if (E::TryGetActorLocation(drive_.Get(), at) && E::TryGetActorLocation(box_.Get(), by))
                    UE_LOGW("%s the held drive never came over the box: %.0f cm beside it, %.0f cm up", kTag,
                            std::hypot(at.X - by.X, at.Y - by.Y), at.Z - by.Z);
                return Fail(Why::NoThrow);
            }
            if (!coop::director::CallOnPlayer(Me(), L"dropGrabObject")) return Fail(Why::NoThrow);
            s_ = S::Done;
            break;
        }
        }
        return s_;
    }

    bool Busy() const { return s_ != S::Idle && s_ != S::Done && s_ != S::Failed; }
    Why why() const { return why_; }
    void Reset() {
        walk_.Stop();
        grab_.reset();
        drive_.Reset();
        box_.Reset();
        s_ = S::Idle;
    }

private:
    S Fail(Why why) {
        walk_.Stop();
        grab_.reset();
        why_ = why;
        s_ = S::Failed;
        return s_;
    }

    S s_ = S::Idle;
    Why why_ = Why::NoThrow;
    int over_ = 0;
    ue_wrap::FVector lean_{};
    uint64_t aimMs_ = 0;
    Walk walk_;
    std::optional<coop::director::AimedGrab> grab_;
    ue_wrap::CachedObjRef drive_, box_;
};

// ---- the host ----
enum class H : int {
    Lay, Bind, GuestThrows, GuestRest, GuestRead, LayOwn, BindOwn, OwnThrows, OwnRest, OwnRead,
    AskHold, Held, HeldRest, SetDown, DownRest, HeldRead,
};
ue_wrap::CachedObjRef g_box, g_drive;
int g_tries = 0;   // of the step under way
Thrower g_own;

void Go(H h) { Next(static_cast<int>(h)); }

// HOST: a thing laid on the floor round the guest, at the first side that has a floor: on a slope one side has none.
// `ahead` false leaves out the place straight ahead, where the box stands.
void* LayNear(const wchar_t* path, float cm, bool ahead) {
    constexpr float kSides[][2] = {{1.f, 0.f},   {0.f, 1.f},    {0.f, -1.f},   {-1.f, 0.f},
                                   {0.7f, 0.7f}, {0.7f, -0.7f}, {-0.7f, 0.7f}, {-0.7f, -0.7f}};
    for (const auto& side : kSides)
        if (side[0] == 1.f && !ahead) continue;
        else if (void* const laid = LayByGuest(path, side[0] * cm, side[1] * cm)) return laid;
    UE_LOGW("%s no floor round the guest within %.0f cm", kTag, cm);
    return nullptr;
}

// HOST: a drive with a row, laid by the guest.
bool LayDrive() {
    void* const drive = LayNear(kDrive, 130.f, false);
    if (!drive || !WriteRow(drive)) return false;
    E::SetActorSimulatePhysics(drive, true);
    g_drive.Set(drive);
    g_tries = 1;
    return true;
}

// HOST: a drive with a row, let fall on the box the guest holds.
bool DropOnHeld() {
    ue_wrap::FVector at{};
    void* const cls = ue_wrap::asset_load::LoadObjectByPath(kDrive);
    if (!cls || !E::TryGetActorLocation(g_box.Get(), at)) return false;
    at.Z += kFallCm;
    void* const drive = E::SpawnActor(cls, at);
    if (!drive || !WriteRow(drive)) return false;
    E::SetActorSimulatePhysics(drive, true);
    g_drive.Set(drive);
    return true;
}

bool OnBox() {
    ue_wrap::FVector at{}, by{};
    return E::TryGetActorLocation(g_drive.Get(), at) && E::TryGetActorLocation(g_box.Get(), by) &&
           std::hypot(at.X - by.X, at.Y - by.Y) < kOnBoxFlatCm && at.Z - by.Z > kOnBoxUpCm;
}

// HOST, a rest after a fall: the drive lies beside the box and may be let fall once more.
bool Wide(int want) {
    if (g_tries >= kTries || !g_drive.Alive() || Filled(g_box.Get()) >= want || OnBox()) return false;
    UE_LOGI("%s fall %d went wide: the drive lies beside the box", kTag, g_tries);
    ++g_tries;
    return true;
}

// HOST, a rest after a fall: the box holds `want` drives and the drive is gone.
bool Judge(coop::net::Session& s, int want) {
    void* const box = g_box.Alive() ? g_box.Get() : nullptr;
    const int filled = Filled(box);
    const bool loose = g_drive.Alive();
    UE_LOGI("%s the host's box holds %d drive(s) of %d, the drive %s", kTag, filled, want, loose ? "stands" : "is gone");
    if (filled < 0) { Miss(s, "the host's box does not read"); return false; }
    if (filled < want && loose && !OnBox()) {
        Miss(s, "the drive missed the box");
        return false;
    }
    if (filled != want) { Fail(s, "the host's box does not hold what was put in it"); return false; }
    if (loose) { Fail(s, "the drive is loose in the host's world after the box took it"); return false; }
    return true;
}

// ---- the guest ----
enum class G : uint8_t { Idle, Throwing, Read, StepBack, GrabBox, Hold };
G g_g = G::Idle;
uint64_t g_gMs = 0;
uint32_t g_boxEid = 0, g_want = 0;
bool g_told = false;   // the host heard that the box hangs in the hand
uint64_t g_refused0 = 0;   // the takes this game had refused when it did
ue_wrap::CachedObjRef g_gBox, g_gDrive;
Thrower g_throw;
Walk g_walk;
std::optional<coop::director::AimedGrab> g_grab;

void Go(G g) {
    g_g = g;
    g_gMs = Now();
}

}  // namespace

bool Host(coop::net::Session& s, const Heard* heard) {
    switch (static_cast<H>(Step())) {
    case H::Lay: {
        if (In() < kRestMs) return false;
        Phase("drive");
        void* const box = LayNear(kBox, 250.f, true);
        if (!box || !Open(box)) { Miss(s, "the host could not lay and open its box"); return false; }
        if (!LayDrive()) { Miss(s, "the host could not lay its drive"); return false; }
        g_box.Set(box);
        Go(H::Bind);
        return false;
    }
    case H::Bind: {
        const uint32_t box = EidOf(g_box.Get()), drive = EidOf(g_drive.Get());
        if (!box || !drive || In() < kRestMs) return false;
        Send(s, Word::BoxId, box);
        Send(s, Word::ThrowDrive, drive);
        Go(H::GuestThrows);
        return false;
    }
    case H::GuestThrows:
        if (heard && heard->word == Word::Threw) Go(H::GuestRest);
        return false;
    case H::GuestRest:
        if (In() < kRestMs * 2) return false;
        if (Wide(1)) {
            Send(s, Word::ThrowDrive, EidOf(g_drive.Get()));
            Go(H::GuestThrows);
            return false;
        }
        if (!Judge(s, 1)) return false;
        Send(s, Word::ReadBox, 1);
        Go(H::GuestRead);
        return false;
    case H::GuestRead:
        if (heard && heard->word == Word::BoxRead) Go(H::LayOwn);
        return false;
    case H::LayOwn:
        if (!LayDrive()) { Miss(s, "the host could not lay its own drive"); return false; }
        Go(H::BindOwn);
        return false;
    case H::BindOwn:
        if (!EidOf(g_drive.Get()) || In() < kRestMs) return false;
        if (!g_own.Start(g_drive.Get(), g_box.Get())) { Miss(s, "the host could not set out for its drive"); return false; }
        Send(s, Word::OwnDrive, EidOf(g_drive.Get()));   // the guest watches its copy go
        Go(H::OwnThrows);
        return false;
    case H::OwnThrows: {
        const auto state = g_own.Tick();
        if (state == Thrower::S::Failed) { Miss(s, WhyText(static_cast<uint32_t>(g_own.why()))); return false; }
        if (state == Thrower::S::Done) Go(H::OwnRest);
        return false;
    }
    case H::OwnRest:
        if (In() < kRestMs * 2) return false;
        if (Wide(2)) {
            if (!g_own.Start(g_drive.Get(), g_box.Get())) Miss(s, "the host could not set out for its drive");
            else Go(H::OwnThrows);
            return false;
        }
        if (!Judge(s, 2)) return false;
        Send(s, Word::ReadBox, 2);
        Go(H::OwnRead);
        return false;
    case H::OwnRead:
        if (heard && heard->word == Word::BoxRead) Go(H::AskHold);
        return false;
    case H::AskHold:
        Phase("box");
        g_tries = 1;
        Send(s, Word::CarryBox, EidOf(g_box.Get()));
        Go(H::Held);
        return false;
    case H::Held:
        if (!heard || heard->word != Word::Carried) return false;
        if (!DropOnHeld()) { Miss(s, "the host could not let a drive fall on the held box"); return false; }
        Go(H::HeldRest);
        return false;
    case H::HeldRest:
        if (In() < kRestMs * 2) return false;
        if (Wide(3)) {
            E::DestroyActor(g_drive.Get());
            if (!DropOnHeld()) Miss(s, "the host could not let a drive fall on the held box");
            else Go(H::HeldRest);
            return false;
        }
        Send(s, Word::SetDown);
        Go(H::SetDown);
        return false;
    case H::SetDown:   // the host takes the record of a box in a guest's hand once the hand lets it go
        if (heard && heard->word == Word::Down) Go(H::DownRest);
        return false;
    case H::DownRest:
        if (In() < kRestMs || !Judge(s, 3)) return false;
        Send(s, Word::ReadBox, 3);
        Go(H::HeldRead);
        return false;
    case H::HeldRead:
        return heard && heard->word == Word::BoxRead;
    }
    return false;
}

void GuestWord(coop::net::Session& s, Word w, uint32_t value) {
    switch (w) {
    case Word::BoxId:
        g_boxEid = value;
        return;
    case Word::ThrowDrive: {
        g_gBox.Set(Copy(g_boxEid));
        g_gDrive.Set(Copy(value));
        if (!g_throw.Start(g_gDrive.Get(), g_gBox.Get())) return GuestMiss(s, Why::NoCopy);
        return Go(G::Throwing);
    }
    case Word::OwnDrive:
        g_gDrive.Set(Copy(value));
        if (!g_gDrive.Alive()) GuestMiss(s, Why::NoCopy);
        return;
    case Word::ReadBox:
        g_want = value;
        return Go(G::Read);
    case Word::CarryBox: {
        g_gDrive.Reset();
        ue_wrap::FVector at{};
        if (!g_gBox.Alive() || !E::TryGetActorLocation(g_gBox.Get(), at)) return GuestMiss(s, Why::NoCopy);
        // A step back first: from over the box the view meets its slots alone.
        ue_wrap::FVector me{};
        if (!Me() || !E::TryGetActorLocation(Me(), me)) return GuestMiss(s, Why::NoWalk);
        const float dx = me.X - at.X, dy = me.Y - at.Y, flat = std::hypot(dx, dy);
        const float ux = flat > 1.f ? dx / flat : 1.f, uy = flat > 1.f ? dy / flat : 0.f;
        g_walk.Start({at.X + ux * kSideCm, at.Y + uy * kSideCm, me.Z}, kSideReachCm);
        return Go(G::StepBack);
    }
    case Word::SetDown:
        g_g = G::Idle;
        if (!coop::director::CallOnPlayer(Me(), L"dropGrabObject")) return GuestMiss(s, Why::NoThrow);
        Send(s, Word::Down);
        return;
    default:
        return;
    }
}

void GuestTick(coop::net::Session& s) {
    switch (g_g) {
    case G::Idle:
        return;
    case G::Throwing: {
        const auto state = g_throw.Tick();
        if (state == Thrower::S::Failed) { GuestMiss(s, g_throw.why()); return Go(G::Idle); }
        if (state == Thrower::S::Done) {
            Send(s, Word::Threw);
            return Go(G::Idle);
        }
        return;
    }
    case G::Read: {
        const int filled = Filled(g_gBox.Alive() ? g_gBox.Get() : nullptr);
        if (filled > static_cast<int>(g_want)) { GuestFail(s, Why::BoxMore); return Go(G::Idle); }
        if (filled == static_cast<int>(g_want) && !g_gDrive.Alive()) {
            Send(s, Word::BoxRead, g_want);
            return Go(G::Idle);
        }
        if (Now() - g_gMs > kGuestBoundMs) {
            UE_LOGW("%s the guest's box holds %d drive(s) of %u, the drive %s", kTag, filled, g_want,
                    g_gDrive.Alive() ? "stands" : "is gone");
            GuestMiss(s, Why::NeverRead);
            return Go(G::Idle);
        }
        return;
    }
    case G::StepBack:   // a step that did not come off is no matter: the grab says whether the box can be had from here
        if (g_walk.State() == 0) return;
        if (!g_gBox.Alive()) { GuestMiss(s, Why::NoCopy); return Go(G::Idle); }
        g_grab.emplace(Me(), g_gBox.Get());
        g_grab->OnlyOn(E::RootComponentOf(g_gBox.Get()));
        return Go(G::GrabBox);
    case G::GrabBox: {
        const auto state = g_grab->Tick();
        if (state == coop::director::GrabState::Working) return;
        if (state == coop::director::GrabState::Failed) UE_LOGW("%s the box was not taken up: %s", kTag, g_grab->Why());
        g_grab.reset();
        if (state == coop::director::GrabState::Failed) { GuestMiss(s, Why::NoGrab); return Go(G::Idle); }
        return Go(G::Hold);
    }
    case G::Hold: {   // level ahead, so the box hangs upright and its slots lie open
        void* const me = Me();
        void* const ctrl = me ? E::GetController(me) : nullptr;
        if (!ctrl) return;
        ue_wrap::FRotator view = E::GetControlRotation(ctrl);
        view.Pitch = 0.f;
        E::SetControlRotation(ctrl, view);
        if (g_told) {   // the drive that falls on the box is this box's to take
            if (coop::mirror_slot_entry::Refused() == g_refused0) return;
            GuestFail(s, Why::HeldRefused);
            return Go(G::Idle);
        }
        if (Now() - g_gMs < kHoldMs) return;
        g_told = true;
        g_refused0 = coop::mirror_slot_entry::Refused();
        Send(s, Word::Carried);
        return;
    }
    }
}

void Reset() {
    g_own.Reset();
    g_throw.Reset();
    g_walk.Stop();
    g_grab.reset();
    g_box.Reset();
    g_drive.Reset();
    g_gBox.Reset();
    g_gDrive.Reset();
    g_g = G::Idle;
    g_boxEid = g_want = 0;
    g_told = false;
}

}  // namespace coop::dev::guest_acts_drill::detail::drive

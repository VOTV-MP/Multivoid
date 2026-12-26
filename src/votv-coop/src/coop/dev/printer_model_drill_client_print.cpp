// coop/dev/printer_model_drill_client_print.cpp -- the guest's steps of the print arm: a box on the printer until it says
// yes, the model while it prints, the product a model with no box between; then a second model landing while one box of it
// is in the hand and another flies; then, after the rejoin, the three models with no byte asked. See
// coop/dev/printer_model_drill.h.

#include "printer_model_drill_client.h"

#include "coop/content_fetch/content_fetch.h"
#include "coop/content_policy/offer.h"
#include "coop/content_store/content_store.h"
#include "coop/dev/director/aimed_grab.h"
#include "coop/dev/director/director.h"
#include "coop/printer_model/printer_model.h"
#include "coop/props/printer_models.h"
#include "coop/props/printer_sync.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_physics.h"
#include "ue_wrap/engine/engine_procmesh.h"
#include "ui/native_dialog.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <optional>
#include <sstream>
#include <string>

namespace coop::dev::printer_model_drill::detail::guest {

namespace CF = coop::content_fetch;
namespace CS = coop::content_store;
namespace D  = coop::director;
namespace E  = ue_wrap::engine;
namespace MD = coop::printer_model;
namespace ND = ui::native_dialog;
namespace OF = coop::content_policy::offer;
namespace OI = ue_wrap::object_index;
namespace OP = coop::content_policy::offer_prompt;
namespace PD = ue_wrap::printed_model;
namespace PM = coop::printer_models;
namespace PS = coop::printer_sync::dev;
namespace PX = ue_wrap::engine::procmesh;
namespace R  = ue_wrap::reflection;

namespace {

constexpr int kMirrorTicks = 120;       // the running job's mirror is rebuilt ahead of every queued copy
constexpr float kFlyCmS = 400.f;
constexpr float kFlyFloorCmS = 300.f;   // slower than this at the swap: the flying one was not flying
constexpr float kSpeedTolCmS = 200.f;

uint32_t g_jobEid = 0, g_eidB = 0, g_eidC = 0;
uint64_t g_hash = 0;                    // the printed model's
std::wstring g_name;
int g_wantSections = 0;
float g_wantHalf[3] = {};
std::shared_ptr<D::BackgroundWalk> g_walk;
std::optional<D::AimedGrab> g_grab;
float g_speed = 0.f;
bool g_bLanded = false, g_cLanded = false, g_answeredKept = false;
int g_settled = 0;
int g_unseen = 0;                       // ticks since the host said its objects with one of them not here

// ---- the job ------------------------------------------------------------------------------------------------------------

void Job() {
    if (!JobSaid()) return;
    if (const int boxes = Boxes()) {
        Invalid("%d box(es) stood in the guest's world before the print", boxes);
        return;
    }
    CGo(C::Box);
}

// The mirror on this guest's printer: its mesh's sections and bounds. False when no mirror of the job stands.
bool MirrorMesh(int& sections, ue_wrap::FVector& half, bool& real) {
    PS::MirrorView mv;
    if (!PS::Mirror(mv) || mv.printerEid != g_jobEid) return false;
    void* const mesh = PrinterMesh(ActorOfEid(g_jobEid));
    if (!mesh) return false;
    ue_wrap::FVector centre{};
    sections = PX::Sections(mesh);
    real = mv.real;
    return PX::LocalBounds(mesh, centre, half);
}

void Box() {
    int sections = 0;
    ue_wrap::FVector half{};
    bool real = false;
    if (!MirrorMesh(sections, half, real)) {
        Late("no mirror of the host's job stood on the guest's printer");
        return;
    }
    if (sections < 1) {
        Late("the mirror on the guest's printer never drew its box");
        return;
    }
    if (real || sections > 1) {
        Fail("the model showed on the printer before any yes (%d section(s))", sections);
        return;
    }
    Fact("a box on the printer: %d section(s)", sections);
    CGo(C::Answer);
}

// The job's model and the picture are both named and unanswered: the Players page's button opens the window.
void Answer() {
    if (OF::Button().pending < 2) {
        Late("the model and the picture were never both on offer");
        return;
    }
    if (!OF::Reopen()) {
        Invalid("the offer window could not be opened again");
        return;
    }
    CGo(C::Listed);
}

void Listed() {
    OP::Snapshot snap;
    if (!ListsUp(snap, true)) {
        Late("the window never listed pictures and models");
        return;
    }
    Download(snap, true, true);
    CGo(C::Mirror);
}

void Mirror() {
    if (MirrorShows()) CGo(C::Product);
}

void Product() {
    if (const int boxes = Boxes()) {
        Fail("a box stood between the printing model and its object (%d box(es))", boxes);
        return;
    }
    Object obj;
    Shape shape;
    if (!Here('a', obj, shape) || !Same('a', shape)) {
        if (!Ended()) Late("the print's object never stood as the host's", kPrintBoundMs);
        return;
    }
    void* const me = Me();
    ue_wrap::FVector at{};
    if (!me || !E::TryGetActorLocation(me, at)) return;
    const ue_wrap::FVector f = E::GetActorForwardVector(me);
    char line[160];
    std::snprintf(line, sizeof(line), "at %.1f %.1f %.1f %.3f %.3f", at.X, at.Y, at.Z, f.X, f.Y);
    Say(line);
    CGo(C::HeldFind);
}

// ---- the held and the flying one --------------------------------------------------------------------------------------------

// In play a hint row tells of the second model, never a window (the `late` arm counts the rows). True when one opened.
bool WindowOpened() {
    if (!OP::IsOpen()) return false;
    Fail("a window opened by itself for the second model");
    return true;
}

// The second model's two objects stand here as boxes, its files on offer.
void HeldFind() {
    Object b, c;
    Shape sb, sc;
    if (!Here('b', b, sb) || !Here('c', c, sc)) {
        Late("the second model's objects never stood");
        return;
    }
    if (sb.s.loaded || sc.s.loaded) {
        Fail("a second model showed without a yes covering it");
        return;
    }
    if (!IsBox(sb) || !IsBox(sc) || OF::Button().pending < 1) {
        Late("the second model's copies never stood as boxes with their file on offer");
        return;
    }
    if (WindowOpened()) return;
    g_eidB = b.eid;
    g_eidC = c.eid;
    ue_wrap::FVector at{};
    void* const a = ActorOfEid(g_eidB);
    if (!a || !E::TryGetActorLocation(a, at)) return;
    g_walk = D::StartBackgroundWalk(at, 170.f, 60, false, a);
    CGo(C::Walk);
}

void Walk() {
    if (WindowOpened()) return;
    const int state = g_walk ? g_walk->state.load() : 2;
    if (state == 2) {
        Invalid("the walk to the held box did not reach it");
        return;
    }
    if (state != 1) {
        Late("the walk to the held box never ended");
        return;
    }
    g_walk.reset();
    g_grab.emplace(Me(), ActorOfEid(g_eidB));
    CGo(C::Grab);
}

// The box in the hand, then the other one thrown up with no gravity, then the yes: the files land while both are boxes.
void Grab() {
    if (WindowOpened()) return;
    const D::GrabState g = g_grab->Tick();
    if (g == D::GrabState::Failed) {
        if (g_grab->NoAim()) Invalid("no aim of the guest's took the box: %s", g_grab->Why());
        else Invalid("the box did not come into the hand: %s", g_grab->Why());
        return;
    }
    if (g != D::GrabState::Grabbed) {
        Late("the grab never ended");
        return;
    }
    void* const c = ActorOfEid(g_eidC);
    void* const mesh = c ? PD::Mesh(c) : nullptr;
    if (!mesh || !E::SetComponentEnableGravity(mesh, false) || !E::SetComponentLinearVelocity(mesh, 0.f, 0.f, kFlyCmS) ||
        !OF::Reopen()) {
        Invalid("the second box could not be thrown, or the window could not be opened");
        return;
    }
    CGo(C::HeldListed);
}

void HeldListed() {
    OP::Snapshot snap;
    if (!ListsUp(snap, false)) {
        Late("the window never listed the second model");
        return;
    }
    Download(snap, StartsTicked(snap, kPictures), true);
    CGo(C::Swap);
}

bool HandHolds(void* b) {
    void* const me = Me();
    void* const handle = me ? E::ReadMainPlayerGrabHandle(me) : nullptr;
    return me && handle && E::IsMainPlayerGrabbing(me, b) && E::ReadPhysicsHandleGrabbedComponent(handle) == PD::Mesh(b);
}

void Swap() {
    void* const b = ActorOfEid(g_eidB);
    void* const c = ActorOfEid(g_eidC);
    Shape sb, sc;
    ue_wrap::FVector lin{}, ang{};
    if (!b || !c || !ReadShape(b, sb) || !ReadShape(c, sc) || !E::GetActorRootPhysicsVelocity(c, lin, ang)) {
        Invalid("the held or the flying object could not be read");
        return;
    }
    const float speed = std::sqrt(lin.X * lin.X + lin.Y * lin.Y + lin.Z * lin.Z);
    if (sc.s.loaded && !g_cLanded) {
        g_cLanded = true;
        if (g_speed < kFlyFloorCmS) {
            Invalid("the flying one moved %.0f cm/s when its model landed", g_speed);
            return;
        }
        if (std::fabs(speed - g_speed) > kSpeedTolCmS) {
            Fail("the flying one went from %.0f to %.0f cm/s as its model landed", g_speed, speed);
            return;
        }
        Fact("the flying one's model landed: %.0f cm/s before, %.0f after", g_speed, speed);
    }
    if (!sc.s.loaded) {
        g_speed = speed;
        if (speed < kFlyFloorCmS && E::SetComponentLinearVelocity(PD::Mesh(c), 0.f, 0.f, kFlyCmS)) g_speed = kFlyCmS;
    }
    if (sb.s.loaded && !g_bLanded) {
        g_bLanded = true;
        if (!HandHolds(b)) {
            Fail("the hand lost the box as its model landed");
            return;
        }
        Fact("the held one's model landed in the hand");
    }
    if (!g_bLanded || !g_cLanded) {
        Object ob;
        if (ReadObject('b', ob) && MD::StandingOf(ob.hash, ob.name).where == MD::Standing::Where::Host && Ticks() > kFollowTicks)
            Fail("the second model landed and a box of it stayed (held landed %d, flying %d)", g_bLanded ? 1 : 0,
                 g_cLanded ? 1 : 0);
        else if (!Ended()) Late("the second model's file never landed");
        return;
    }
    if (++g_settled < kSettleTicks) return;
    if (!HandHolds(b)) {
        Fail("the hand lost the object after its model landed");
        return;
    }
    if (!Same('b', sb) || !Same('c', sc)) {
        if (!Ended()) Late("the host's shapes of the second model were never said");
        return;
    }
    PrintCleanup();
    E::SetComponentLinearVelocity(PD::Mesh(c), 0.f, 0.f, 0.f);
    CGo(C::Keep);
}

// The files are on this PC: the drill says it leaves, and the runner kills this process and starts it again.
void Keep() {
    if (CS::Current().writes != 0) {
        Late("the guest's store never finished writing");
        return;
    }
    Say("held-ok");
    UE_LOGI("printer-model-drill: CLIENT leaving");
    Finish();
}

// ---- after the rejoin ---------------------------------------------------------------------------------------------------

void Kept() {
    const char tags[] = {'a', 'b', 'c'};
    Object obj[3];
    Shape shape[3];
    for (int i = 0; i < 3; ++i) {
        if (!Here(tags[i], obj[i], shape[i])) {
            // What the host holds was sent ahead of its word about the last of the three.
            std::string rest;
            if (!Ended() && Rest("tex c ", &rest) && ++g_unseen > kFollowTicks)
                Fail("the host's object %c has no copy here after the rejoin", tags[i]);
            Late("the host never said its three objects again", kJoinBoundMs);
            return;
        }
    }
    bool all = true;
    for (const Shape& s : shape) all = all && s.s.loaded;
    if (!all && !g_answeredKept) {
        OP::Snapshot snap;
        if (ListsUp(snap, false)) {
            const OF::Listing& l = snap.entry[kModels].listing;
            Fact("the window lists %u model file(s), %u on this PC, %llu byte(s) to download", l.count, l.onDisk,
                 static_cast<unsigned long long>(l.bytes));
            Download(snap, StartsTicked(snap, kPictures), true);
            g_answeredKept = true;
        } else if (OF::Button().shown && !ND::IsShown()) {
            OF::Reopen();
            Late("the returned guest's window never listed the models");
        } else if (Ticks() > kFollowTicks) {
            Fail("the kept models did not show and nothing offers them to the returned guest");
        }
        return;
    }
    if (!all) {
        if (Ticks() > kFollowTicks) Fail("the kept models did not show after the returned guest's yes");
        return;
    }
    for (int i = 0; i < 3; ++i)
        if (!Same(tags[i], shape[i])) {
            if (!Ended()) Late("the host's shapes were never said again");
            return;
        }
    const uint32_t asked = CF::TalliesNow().wantsSent;
    if (asked != 0) {
        Fail("the returned guest asked the host for %u file(s), and it keeps them", asked);
        return;
    }
    Say("done kept");
    Finish();
}

}  // namespace

int Boxes() {
    int n = 0;
    if (void* const cls = OI::ClassByName(L"printedObject_C"))
        OI::ForEachInstance(cls, [](void* c, void* obj, int32_t) {
            if (!obj || !R::IsLive(obj) || R::NameStartsWith(R::NameOf(obj), L"Default__")) return;
            PD::State s;
            if (PD::Read(obj, s) && !s.loaded && s.sections >= 1) ++*static_cast<int*>(c);
        }, &n);
    return n;
}

bool JobSaid() {
    std::string job, mesh;
    if (!Rest("job ", &job) || !Rest("pmesh ", &mesh)) {
        Late("the host's job was never said", kPrintBoundMs);
        return false;
    }
    std::istringstream in(job), m(mesh);
    std::string hash, name;
    if (!(in >> g_jobEid >> hash >> name) || !(m >> g_wantSections >> g_wantHalf[0] >> g_wantHalf[1] >> g_wantHalf[2])) {
        Invalid("the host's job line did not parse");
        return false;
    }
    g_hash = std::strtoull(hash.c_str(), nullptr, 16);
    g_name = PM::FromUtf8(name.data(), name.size());
    if (PM::HasModel(g_name)) {
        Invalid("the guest's own library holds the printed model");
        return false;
    }
    return true;
}

bool MirrorShows() {
    int sections = 0;
    ue_wrap::FVector half{};
    bool real = false;
    if (!MirrorMesh(sections, half, real)) {
        Invalid("the job ended before its model could be shown on the guest's printer");
        return false;
    }
    if (MD::StandingOf(g_hash, g_name).where != MD::Standing::Where::Host) {
        Late("the printed model never landed", kPrintBoundMs);
        return false;
    }
    const float off = std::max<float>({std::fabs(half.X - g_wantHalf[0]), std::fabs(half.Y - g_wantHalf[1]),
                                std::fabs(half.Z - g_wantHalf[2])});
    if (sections == g_wantSections && off <= kTolCm) {
        Fact("the model on the printer while it prints: %d section(s), bounds within %.1f cm of the host's", sections, off);
        return true;
    }
    if (Ticks() > kMirrorTicks)
        Fail("the model landed and the printing mesh holds %d section(s), not %d, %.1f cm off the host's bounds", sections,
             g_wantSections, off);
    return false;
}

bool PrintStep(C c) {
    switch (c) {
    case C::Job: Job(); return true;
    case C::Box: Box(); return true;
    case C::Answer: Answer(); return true;
    case C::Listed: Listed(); return true;
    case C::Mirror: Mirror(); return true;
    case C::Product: Product(); return true;
    case C::HeldFind: HeldFind(); return true;
    case C::Walk: Walk(); return true;
    case C::Grab: Grab(); return true;
    case C::HeldListed: HeldListed(); return true;
    case C::Swap: Swap(); return true;
    case C::Keep: Keep(); return true;
    case C::Kept: Kept(); return true;
    default: return false;
    }
}

// The walk, the hand and the thrown box are given back.
void PrintCleanup() {
    if (g_walk) D::CancelBackgroundWalk(*g_walk);
    g_walk.reset();
    g_grab.reset();
    if (void* const b = g_eidB ? ActorOfEid(g_eidB) : nullptr)
        if (void* const me = Me()) E::ReleaseMainPlayerGrabIfHolding(me, b);
    if (void* const c = g_eidC ? ActorOfEid(g_eidC) : nullptr)
        if (void* const mesh = PD::Mesh(c)) E::SetComponentEnableGravity(mesh, true);
}

void PrintReset() {
    g_jobEid = g_eidB = g_eidC = 0;
    g_hash = 0;
    g_name.clear();
    g_wantSections = 0;
    g_speed = 0.f;
    g_bLanded = g_cLanded = g_answeredKept = false;
    g_settled = g_unseen = 0;
}

}  // namespace coop::dev::printer_model_drill::detail::guest

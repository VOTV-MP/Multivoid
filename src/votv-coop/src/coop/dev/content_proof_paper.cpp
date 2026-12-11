// coop/dev/content_proof_paper.cpp -- the paper legs of the content drill: the papers it spawns, the game's own verbs it drives and the
// readback of a paper's render target (see content_proof_detail.h).
//
// The verbs are the game's own, in the order a player runs them. SPAWN: SpawnActor of prop_paper_drawable_C and its initDraw, which
// is what the pencil does to a notebook page (prop_pencil playerHandUse). OPEN: mainGamemode::enterDrawPaper(paper, pencil), which
// takes the draw widget up as the player's interface. STROKE: ui_paperDraw_C::updateDraw, the function the widget's mouse-down and
// mouse-up call: with `isDraw` set it opens the canvas on the paper's `rt` and draws a point at `drawPos`, and with it cleared it
// closes the canvas. CLOSE: mainPlayer::simulateEsc, then the widget's quit, the order a spent pencil closes the screen in.

#include "content_proof_detail.h"

#include "coop/net/crc32.h"
#include "coop/object_content/kinds/paper_drawable.h"
#include "coop/player/players_registry.h"
#include "coop/props/join_membership_sweep.h"   // RecordSelfAuthored

#include "ue_wrap/actors/notebook.h"
#include "ue_wrap/actors/whiteboard.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/desk/device_screen.h"
#include "ue_wrap/engine/engine.h"

#include <cmath>
#include <cstring>

namespace coop::dev::content_proof::detail {
namespace {

namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace N  = ue_wrap::notebook;
namespace WB = ue_wrap::whiteboard_draw;
namespace PD = coop::object_content::paper_drawable;
using ue_wrap::Call;
using ue_wrap::ParamFrame;

constexpr float kRingCm = 150.f;   // a paper this far from the camera, a quarter turn per slot
constexpr float kDegToRad = 3.14159265358979f / 180.f;

ue_wrap::CachedObjRef g_papers[kMaxBoards];   // the host's own spawns
ue_wrap::CachedObjRef g_pencil;
bool g_ring = false;
ue_wrap::FVector g_centre{};
float g_yaw0 = 0.f;

void FixRing() {
    if (g_ring) return;
    g_centre = E::GetCameraLocation();
    g_yaw0 = E::GetCameraRotation().Yaw;
    g_ring = true;
}

// A game function with no parameter on `obj`, by reflection.
bool CallPlain(void* obj, const wchar_t* name) {
    void* const fn = obj ? R::FindDispatchFunctionCached(R::ClassOf(obj), name) : nullptr;
    if (!fn) return false;
    ParamFrame f(fn);
    return f.valid() && Call(obj, f);
}

void* GamemodeOf() {
    for (void* obj : R::FindObjectsByClass(L"mainGamemode_C"))
        if (obj && R::IsLive(obj) && !R::NameStartsWith(R::NameOf(obj), L"Default__")) return obj;
    return nullptr;
}

// The pencil the screen is opened with: `enterDrawPaper` takes its colour and size, and the widget spends its life.
bool EnsurePencil() {
    if (g_pencil.Get()) return true;
    FixRing();
    void* const cls = R::FindClass(L"prop_pencil_C");
    if (!cls) return false;
    void* const pencil = E::SpawnActor(cls, ue_wrap::FVector{g_centre.X, g_centre.Y, g_centre.Z - 100.f});
    if (!pencil) return false;
    E::SetActorSimulatePhysics(pencil, false);
    g_pencil.Set(pencil);
    // As the whiteboard drill's pen: a thing this peer's own drill made, which the join sweep must not doom.
    coop::join_membership_sweep::RecordSelfAuthored(pencil);
    return true;
}

// The widget of the local player's open screen when it is the paper's, else null.
void* OpenWidgetOn(void* paper) {
    void* const local = coop::players::Registry::Get().Local();
    void* const widget = local ? ue_wrap::device_screen::ReadActiveInterface(local) : nullptr;
    return widget && N::PaperOf(widget) == paper ? widget : nullptr;
}

bool SetBool(void* obj, const wchar_t* name, bool v) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!obj || !R::FindBoolProperty(R::ClassOf(obj), name, off, mask)) return false;
    uint8_t* const p = static_cast<uint8_t*>(obj) + off;
    *p = v ? static_cast<uint8_t>(*p | mask) : static_cast<uint8_t>(*p & ~mask);
    return true;
}

bool SetFloats(void* obj, const wchar_t* name, const float* values, size_t n) {
    const int32_t off = obj ? R::FindPropertyOffset(R::ClassOf(obj), name) : -1;
    if (off < 0) return false;
    std::memcpy(static_cast<uint8_t*>(obj) + off, values, n * sizeof(float));
    return true;
}

}  // namespace

bool PaperLeg() {
    switch (CurrentLeg()) {
    case Leg::PaperDraw: case Leg::PaperHost: case Leg::PaperJoin: case Leg::PaperJoinOpen: case Leg::PaperForced: case Leg::PaperStale: return true;
    default: return false;
    }
}

void* PaperOfBoard(int k) {
    const Key key = KeyOfBoard(k);
    return key != 0 ? PD::drill::PaperOf(key) : nullptr;
}

bool SpawnPapers(int n) {
    FixRing();
    void* const cls = R::FindClass(L"prop_paper_drawable_C");
    if (!cls) return false;
    for (int i = 0; i < n && i < kMaxBoards; ++i) {
        if (g_papers[i].Alive()) continue;
        const float yaw = (g_yaw0 + 90.f * static_cast<float>(i)) * kDegToRad;
        void* const paper = E::SpawnActor(cls, ue_wrap::FVector{g_centre.X + std::cos(yaw) * kRingCm, g_centre.Y + std::sin(yaw) * kRingCm,
                                                                g_centre.Z - 50.f});
        if (!paper) return false;
        E::SetActorSimulatePhysics(paper, false);
        // The pencil's own next step on a page it made a paper of: the paper takes an index (and its render target follows).
        if (!CallPlain(paper, L"initDraw")) return false;
        g_papers[i].Set(paper);
    }
    return EnsurePencil();
}

bool PapersKnown(int n) {
    for (int i = 0; i < n && i < kMaxBoards; ++i) {
        void* const paper = g_papers[i].Get();
        Key key = 0;
        if (!paper || !PD::drill::KeyOf(paper, key) || !PD::drill::PaperOf(key)) return false;
        SetKey(i, key);
    }
    return true;
}

bool PaperOpen(int k) {
    void* const paper = PaperOfBoard(k);
    void* const gm = GamemodeOf();
    void* const fn = gm ? R::FindDispatchFunctionCached(R::ClassOf(gm), L"enterDrawPaper") : nullptr;
    if (!paper || !fn || !EnsurePencil()) return false;
    ParamFrame f(fn);
    return f.valid() && f.Set<void*>(L"paperDraw", paper) && f.Set<void*>(L"pencil", g_pencil.Get()) && Call(gm, f);
}

bool PaperOpenOn(int k) { return OpenWidgetOn(PaperOfBoard(k)) != nullptr; }

bool PaperStroke(int k, int variant) {
    void* const widget = OpenWidgetOn(PaperOfBoard(k));
    void* const fn = widget ? R::FindDispatchFunctionCached(R::ClassOf(widget), L"updateDraw") : nullptr;
    if (!fn) return false;
    // One point, the widget's own mouse-down and mouse-up: the first updateDraw opens the canvas and draws at `drawPos`, the
    // second (with `isDraw` cleared) closes it. Black, 6 px: the paper's white would show no white mark.
    const float at[2] = {40.f + 9.f * static_cast<float>(variant % 12), 24.f + 14.f * static_cast<float>(variant % 7)};
    const float black[4] = {0.f, 0.f, 0.f, 1.f};
    const float size = 6.f;
    ParamFrame down(fn), up(fn);
    if (!down.valid() || !up.valid() || !SetFloats(widget, L"drawPos", at, 2) || !SetFloats(widget, L"color", black, 4) ||
        !SetFloats(widget, L"size", &size, 1) || !SetBool(widget, L"erase", false))
        return false;
    if (!SetBool(widget, L"isDraw", true) || !Call(widget, down)) return false;
    return SetBool(widget, L"isDraw", false) && Call(widget, up);
}

bool PaperClose(int k) {
    void* const paper = PaperOfBoard(k);
    void* const widget = OpenWidgetOn(paper);
    void* const local = coop::players::Registry::Get().Local();
    if (!widget || !local) return false;
    // The order a spent pencil closes the screen in: the player leaves the interface, then the widget's own quit.
    return CallPlain(local, L"simulateEsc") && CallPlain(widget, L"quit");
}

bool PaperReadback(int k, std::vector<uint8_t>& png) {
    void* const rt = N::PaperRt(PaperOfBoard(k));
    if (!rt) return false;
    WB::FlushRenderThread();
    return WB::EncodeTarget(rt, 1, 1, png) && !png.empty();
}

}  // namespace coop::dev::content_proof::detail

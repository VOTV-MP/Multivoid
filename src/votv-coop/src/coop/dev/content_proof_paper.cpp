// coop/dev/content_proof_paper.cpp -- the paper legs of the content drill: the papers it spawns, the game's own verbs it drives and the
// readback of a paper's render target (see content_proof_detail.h).
//
// The verbs are the game's own, in the order a player runs them. SPAWN: SpawnActor of prop_paper_drawable_C and its initDraw, which
// is what the pencil does to a notebook page (prop_pencil playerHandUse). OPEN: mainGamemode::enterDrawPaper(paper, pencil), which
// takes the draw widget up as the player's interface. STROKE: ui_paperDraw_C::updateDraw, the function the widget's mouse-down and
// mouse-up call: with `isDraw` set it opens the canvas on the paper's `rt` and draws a point at `drawPos`, and with it cleared it
// closes the canvas. CLOSE: mainPlayer::simulateEsc, then the widget's quit, the order a spent pencil closes the screen in.

#include "content_proof_detail.h"

#include "coop/element/registry.h"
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
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/actors/prop.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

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
ue_wrap::CachedObjRef g_sheet;                // paper_new: the host's torn sheet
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

// The paper's `index`: its place in the save's list of drawings; -2 when it does not read.
int PlaceOf(void* paper) {
    const int32_t off = paper ? R::FindPropertyOffset(R::ClassOf(paper), L"index") : -1;
    return off < 0 ? -2 : *reinterpret_cast<const int32_t*>(static_cast<const uint8_t*>(paper) + off);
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
    case Leg::PaperDraw: case Leg::PaperHost: case Leg::PaperJoin: case Leg::PaperJoinOpen: case Leg::PaperForced: case Leg::PaperStale: case Leg::PaperNew: return true;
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
    if (CurrentLeg() == Leg::PaperNew && !g_sheet.Alive()) {
        void* const sheetCls = R::FindClass(L"prop_notebook_paper_C");
        const float yaw = (g_yaw0 + 180.f) * kDegToRad;
        void* const sheet = sheetCls ? E::SpawnActor(sheetCls, ue_wrap::FVector{g_centre.X + std::cos(yaw) * kRingCm,
                                                                               g_centre.Y + std::sin(yaw) * kRingCm, g_centre.Z - 50.f})
                                     : nullptr;
        if (!sheet) return false;
        E::SetActorSimulatePhysics(sheet, false);
        g_sheet.Set(sheet);
    }
    return EnsurePencil();
}

int PaperMake(int k) {
    // The world has sheets of its own, far off: the host's is the one beside this player, whose copy may not be here yet.
    void* const me = coop::players::Registry::Get().Local();
    void* sheet = nullptr;
    ue_wrap::FVector mine{}, at{};
    if (!me || !E::TryGetActorLocation(me, mine)) return -1;
    for (void* const obj : R::FindObjectsByClass(L"prop_notebook_paper_C")) {
        ue_wrap::FVector there{};
        if (!obj || !R::IsLive(obj) || coop::element::Registry::Get().EidForActor(obj) == coop::element::kInvalidId ||
            !E::TryGetActorLocation(obj, there) || std::hypot(there.X - mine.X, there.Y - mine.Y) > 2.f * kRingCm)
            continue;
        sheet = obj;
        at = there;
    }
    if (!sheet) return 0;
    if (!EnsurePencil()) return -1;
    void* const pencil = g_pencil.Get();
    const std::vector<void*> before = R::FindObjectsByClass(L"prop_paper_drawable_C");
    ParamFrame press(R::FindDispatchFunctionCached(R::ClassOf(pencil), L"playerHandUse_LMB"));
    if (!press.valid() || !press.Set<void*>(L"player", me) ||
        !E::WriteMainPlayerHitResult(me, sheet, ue_wrap::prop::GetStaticMesh(sheet), at) || !Call(pencil, press))
        return -1;
    for (void* const obj : R::FindObjectsByClass(L"prop_paper_drawable_C")) {
        if (!obj || !R::IsLive(obj) || std::find(before.begin(), before.end(), obj) != before.end()) continue;
        Key key = 0;
        if (!PD::drill::ParseClaimKey(ue_wrap::device_screen::PropKey(L"draw_", obj).c_str(), key)) return -1;
        SetKey(k, key);
        Fact("the pencil made a paper of the sheet: place %d in this save, the screen %s", PlaceOf(obj),
             OpenWidgetOn(obj) ? "open" : "not open");
        return 1;
    }
    return -1;
}

const char* NewPaperWrong(int k) {
    void* const paper = PaperOfBoard(k);
    if (!paper) return "the host has no such paper";
    const int place = PlaceOf(paper);
    Fact("the client's paper has place %d in the host's save; the host's own have %d and %d", place, PlaceOf(g_papers[0].Get()),
         PlaceOf(g_papers[1].Get()));
    if (place < 0) return "it has no place in the host's save";
    for (const ue_wrap::CachedObjRef& own : g_papers)
        if (own.Get() && PlaceOf(own.Get()) == place) return "it took the place of another paper's drawing in the host's save";
    if (g_sheet.Alive()) return "the sheet it was made of still lies on the host";
    return nullptr;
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

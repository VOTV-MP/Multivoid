// ue_wrap/actors/whiteboard.cpp -- see ue_wrap/actors/whiteboard.h.
//
// Every game function is found on the class that declares it and called through ProcessEvent with the parameters
// placed by their reflected order (a parameter's name is an FName whose casing varies; its position does not). The
// static library calls run on their class default objects, as the tree's other static calls do (GameplayStatics in
// coop/dev/inventory_pickup_drill_client.cpp).

#include "ue_wrap/actors/whiteboard.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"

#include <cstring>
#include <cwctype>
#include <string>

namespace ue_wrap::whiteboard_draw {
namespace {

namespace OI = ue_wrap::object_index;
namespace R  = ue_wrap::reflection;
using Params = std::vector<R::ParamInfo>;

struct Table {
    void* wbCls = nullptr;
    void* propCls = nullptr;
    void* penCls = nullptr;
    int32_t offSurface = -1, offRt = -1, offPlane = -1, offRes = -1;
    int32_t offLast = -1, offPoint = -1, offVec1 = -1, offVec2 = -1, offMat = -1, offCanvas = -1;
    int32_t activeOff = -1;
    uint8_t activeMask = 0;
    void *initDraw = nullptr, *makeTris = nullptr, *lineTrace = nullptr, *transformPoint = nullptr;
    Params pInit, pMake, pTrace, pXform;
    bool failed = false;
};
Table g;

// The canvas and pixel half: the engine's and LowEntry's own functions, which name no board and need none of the board classes
// loaded. Resolved once, by ResolveEngine, from the engine's own classes (which a world never unloads).
struct Engine {
    void *begin = nullptr, *end = nullptr, *draw = nullptr, *toBytes = nullptr;
    void *krlCdo = nullptr, *leCdo = nullptr, *flush = nullptr, *createRt = nullptr;
    void *toImage = nullptr, *drawTex = nullptr, *releaseRt = nullptr;
    Params pBegin, pEnd, pDraw, pBytes, pCreate, pImage, pDrawTex, pRelease;
    bool resolved = false, failed = false, leDone = false;
    // LowEntry's pixel functions, resolved on first use (ResolvePixelFns): each one's parameter offsets, found by property class.
    struct PixelFn {
        bool tried = false;
        const char* why = nullptr;   // null once resolved
        void* fn = nullptr;
        int32_t obj = -1, arr = -1, w = -1, h = -1, ret = -1;
        bool arrOut = false;
    } toPixels, fromPixels;
    // LowEntry's TextureUpdateResource(UTexture2D*): the call the game makes after it sets a loaded picture's Filter
    // (mainGamemode importAssets); UTexture reflects no UpdateResource of its own.
    struct UpdateFn {
        bool tried = false;
        void* fn = nullptr;
        int32_t obj = -1;
    } update;
};
Engine e;

bool Enough(const Params& p, size_t n) { return p.size() >= n; }

// LowEntry's half of the engine functions (the PNG encode and decode). Its class may load after the engine's own, so a lookup that
// finds it absent is made again at the next call, and only a found class latches. False while it is absent.
bool ResolveLowEntry() {
    if (e.leDone) return true;
    void* const le = R::FindClass(L"LowEntryExtendedStandardLibrary");
    if (!le) return false;
    e.leCdo = R::FindClassDefaultObject(L"LowEntryExtendedStandardLibrary");
    e.toBytes = R::FindFunction(le, L"TextureRenderTarget2DToBytes");
    e.toImage = R::FindFunction(le, L"BytesToImage");
    if (e.toBytes) e.pBytes = R::FunctionParams(e.toBytes);
    if (e.toImage) e.pImage = R::FunctionParams(e.toImage);
    e.leDone = true;
    UE_LOGI("whiteboard_draw: LowEntry calls resolved (toBytes=%s)", e.toBytes ? "yes" : "no");
    return true;
}

// The canvas and pixel functions: the render-target canvas calls the stroke and every picture draw need. LowEntry's encode and
// image functions are optional (each caller checks its own). False while KismetRenderingLibrary or Canvas is not found; a
// function the canvas needs that is missing latches the failure.
bool ResolveEngine() {
    if (e.resolved) {
        if (!e.failed) ResolveLowEntry();
        return !e.failed;
    }
    void* const krl = R::FindClass(L"KismetRenderingLibrary");
    void* const canvas = R::FindClass(L"Canvas");
    if (!krl || !canvas) return false;
    e.resolved = true;
    e.krlCdo = R::FindClassDefaultObject(L"KismetRenderingLibrary");
    e.begin = R::FindFunction(krl, L"BeginDrawCanvasToRenderTarget");
    e.end = R::FindFunction(krl, L"EndDrawCanvasToRenderTarget");
    e.flush = R::FindFunction(krl, L"FlushRenderingCommands");
    e.createRt = R::FindFunction(krl, L"CreateRenderTarget2D");
    e.releaseRt = R::FindFunction(krl, L"ReleaseRenderTarget2D");
    e.draw = R::FindFunction(canvas, L"K2_DrawMaterialTriangle");
    e.drawTex = R::FindFunction(canvas, L"K2_DrawTexture");
    if (e.begin) e.pBegin = R::FunctionParams(e.begin);
    if (e.end) e.pEnd = R::FunctionParams(e.end);
    if (e.draw) e.pDraw = R::FunctionParams(e.draw);
    if (e.createRt) e.pCreate = R::FunctionParams(e.createRt);
    if (e.releaseRt) e.pRelease = R::FunctionParams(e.releaseRt);
    if (e.drawTex) e.pDrawTex = R::FunctionParams(e.drawTex);
    if (!(e.krlCdo && e.begin && e.end && e.draw && Enough(e.pBegin, 5) && Enough(e.pEnd, 2) && Enough(e.pDraw, 2))) {
        e.failed = true;
        UE_LOGW("whiteboard_draw: the canvas calls INCOMPLETE (krl=%d begin=%d end=%d draw=%d)", e.krlCdo ? 1 : 0, e.begin ? 1 : 0,
                e.end ? 1 : 0, e.draw ? 1 : 0);
        return false;
    }
    ResolveLowEntry();
    UE_LOGI("whiteboard_draw: canvas calls resolved");
    return true;
}

// Resolve everything the board's surface needs, on top of the canvas calls.
bool Resolve1() {
    if (!ResolveEngine()) return false;
    void* const wb = OI::ClassByName(L"whiteboard_C");
    void* const prop = OI::ClassByName(L"prop_whiteboard_C");
    void* const pen = OI::ClassByName(L"prop_wbPen_R_C");
    if (!wb || !prop || !pen) return false;   // the world has not loaded them yet
    if (wb == g.wbCls && prop == g.propCls && pen == g.penCls) return !g.failed;
    g = Table{};
    g.wbCls = wb;
    g.propCls = prop;
    g.penCls = pen;
    g.offSurface = R::FindPropertyOffset(prop, L"whiteboardobj");
    g.offRt = R::FindPropertyOffset(wb, L"rt");
    g.offPlane = R::FindPropertyOffset(wb, L"Plane");
    g.offRes = R::FindPropertyOffset(wb, L"resolution");
    g.offLast = R::FindPropertyOffset(wb, L"lastPos");
    g.offPoint = R::FindPropertyOffset(wb, L"pointLoc");
    g.offVec1 = R::FindPropertyOffset(wb, L"vec1");
    g.offVec2 = R::FindPropertyOffset(wb, L"vec2");
    g.offMat = R::FindPropertyOffset(pen, L"mat");
    g.initDraw = R::FindFunction(wb, L"initDraw");
    g.makeTris = R::FindFunction(wb, L"makeTris");
    g.lineTrace = R::FindFunction(wb, L"lineTrace");
    g.transformPoint = R::FindFunction(wb, L"transformPoint");
    g.offCanvas = R::FindPropertyOffset(wb, L"canvas");
    R::FindBoolProperty(wb, L"active", g.activeOff, g.activeMask);
    if (g.initDraw) g.pInit = R::FunctionParams(g.initDraw);
    if (g.makeTris) g.pMake = R::FunctionParams(g.makeTris);
    if (g.lineTrace) g.pTrace = R::FunctionParams(g.lineTrace);
    if (g.transformPoint) g.pXform = R::FunctionParams(g.transformPoint);
    const bool ok = g.offSurface >= 0 && g.offRt >= 0 && g.offPlane >= 0 && g.offRes >= 0 && g.offLast >= 0 &&
                    g.offPoint >= 0 && g.offVec1 >= 0 && g.offVec2 >= 0 && g.offMat >= 0 && g.initDraw &&
                    g.makeTris && g.lineTrace && g.transformPoint && g.offCanvas >= 0 && g.activeOff >= 0 && Enough(g.pTrace, 2) && Enough(g.pXform, 2) && Enough(g.pInit, 2) && Enough(g.pMake, 2);
    if (!ok) {
        g.failed = true;
        UE_LOGW("whiteboard_draw: resolution INCOMPLETE (surface=0x%X rt=0x%X plane=0x%X res=0x%X last=0x%X point=0x%X "
                "vec1=0x%X vec2=0x%X mat=0x%X initDraw=%d makeTris=%d lineTrace=%d)",
                g.offSurface, g.offRt, g.offPlane, g.offRes, g.offLast, g.offPoint, g.offVec1, g.offVec2, g.offMat,
                g.initDraw ? 1 : 0, g.makeTris ? 1 : 0, g.lineTrace ? 1 : 0);
        return false;
    }
    UE_LOGI("whiteboard_draw: resolved");
    return true;
}

uint8_t* Bytes(ParamFrame& f) { return static_cast<uint8_t*>(f.data()); }

bool Put(ParamFrame& f, const Params& ps, size_t i, const void* src, size_t n) {
    if (i >= ps.size() || !f.data()) return false;
    const R::ParamInfo& p = ps[i];
    if (p.offset < 0 || p.offset + static_cast<int32_t>(n) > f.FrameSize() || static_cast<int32_t>(n) > p.size) return false;
    std::memcpy(Bytes(f) + p.offset, src, n);
    return true;
}

bool Take(ParamFrame& f, const Params& ps, size_t i, void* dst, size_t n) {
    if (i >= ps.size() || !f.data()) return false;
    const R::ParamInfo& p = ps[i];
    if (p.offset < 0 || p.offset + static_cast<int32_t>(n) > f.FrameSize()) return false;
    std::memcpy(dst, Bytes(f) + p.offset, n);
    return true;
}

template <class T>
bool ReadField(void* obj, int32_t off, T& out) {
    if (!obj || off < 0 || !R::IsLive(obj)) return false;
    std::memcpy(&out, static_cast<const uint8_t*>(obj) + off, sizeof(T));
    return true;
}

constexpr uint64_t kCpfConst = 0x2, kCpfOut = 0x100, kCpfReturn = 0x400;

// A parameter is an output when it is the return value or a non-const out parameter: a const array passed by reference
// carries the out flag too.
bool IsOutput(uint64_t flags) { return (flags & kCpfReturn) || ((flags & kCpfOut) && !(flags & kCpfConst)); }

bool FrameHas(ParamFrame& f, int32_t off, size_t n) {
    return off >= 0 && f.data() && off + static_cast<int32_t>(n) <= f.FrameSize();
}

bool NameHas(const std::wstring& name, const wchar_t* part) {
    std::wstring lower;
    for (const wchar_t c : name) lower += static_cast<wchar_t>(std::towlower(c));
    return lower.find(part) != std::wstring::npos;
}

// One of LowEntry's pixel functions, its parameters found by property class (an object, an int named width or height, an array
// whose element struct is FColor), once. Null when it is usable, else the reason it is not. `arrayOut`: the array is an
// output (pixels read from a target) and not an input (pixels made into a texture).
const char* ResolvePixelFn(Engine::PixelFn& pf, const wchar_t* name, bool arrayOut) {
    if (pf.tried) return pf.why;
    pf.tried = true;
    void* const le = R::FindClass(L"LowEntryExtendedStandardLibrary");
    if (!le || !e.leCdo) return pf.why = "LowEntryExtendedStandardLibrary is not loaded";
    pf.fn = R::FindFunction(le, name);
    if (!pf.fn) return pf.why = "LowEntry declares no such function";
    for (const R::ParamInfo& p : R::FunctionParams(pf.fn)) {
        int32_t off = -1;
        std::wstring cls;
        R::PropertyOffsetAndClass(pf.fn, p.name.c_str(), off, cls);
        const bool out = IsOutput(p.flags);
        if (cls == L"ObjectProperty") {
            (out ? pf.ret : pf.obj) = p.offset;
        } else if (cls == L"IntProperty") {
            if (NameHas(p.name, L"width")) pf.w = p.offset;
            if (NameHas(p.name, L"height")) pf.h = p.offset;
        } else if (cls == L"ArrayProperty") {
            std::wstring element, structName;
            if (!R::ArrayElementType(pf.fn, p.name.c_str(), element, structName))
                return pf.why = "the pixel array's element type is not readable (the struct slot is not calibrated, or the slot holds no field)";
            if (structName != L"Color") return pf.why = "the pixel array's elements are not FColor";
            pf.arr = p.offset;
            pf.arrOut = out;
        }
    }
    if (pf.arr < 0) return pf.why = "it has no array parameter";
    if (pf.arrOut != arrayOut) return pf.why = arrayOut ? "its pixel array is an input" : "its pixel array is an output";
    if (arrayOut && pf.obj < 0) return pf.why = "it takes no object (a render target)";
    if (!arrayOut && (pf.w < 0 || pf.h < 0 || pf.ret < 0)) return pf.why = "it lacks a width, a height or a returned texture";
    return nullptr;
}

void Why(const char** why, const char* text) {
    if (why) *why = text;
}

// One K2_DrawTexture on an open canvas, with the arguments of the game's own picture draws (prop_paper_drawable,
// d_window): the whole of `texture` (null: the engine's white) over `width` x `height` from (`left`, 0), no rotation.
bool PutTile(const Canvas& canvas, void* texture, int32_t width, int32_t height, const FLinearColor& color, Blend blend,
             int32_t left = 0) {
    const float position[2] = {static_cast<float>(left), 0.f};
    const float origin[2] = {0.f, 0.f};
    const float size[2] = {static_cast<float>(width), static_cast<float>(height)};
    const float unit[2] = {1.f, 1.f};
    const uint8_t blendByte = static_cast<uint8_t>(blend);
    const float rotation = 0.f;
    const float pivot[2] = {0.5f, 0.5f};
    ParamFrame f(e.drawTex);
    return f.valid() && Put(f, e.pDrawTex, 0, &texture, sizeof(texture)) && Put(f, e.pDrawTex, 1, position, sizeof(position)) &&
           Put(f, e.pDrawTex, 2, size, sizeof(size)) && Put(f, e.pDrawTex, 3, origin, sizeof(origin)) &&
           Put(f, e.pDrawTex, 4, unit, sizeof(unit)) && Put(f, e.pDrawTex, 5, &color, sizeof(color)) &&
           Put(f, e.pDrawTex, 6, &blendByte, 1) && Put(f, e.pDrawTex, 7, &rotation, sizeof(rotation)) &&
           Put(f, e.pDrawTex, 8, pivot, sizeof(pivot)) && Call(canvas.canvas, f);
}

// Whether a picture draw has all it needs.
bool CanDraw(void* worldContext, void* rt, void* texture) {
    return ResolveEngine() && e.drawTex && Enough(e.pDrawTex, 9) && worldContext && R::IsLive(worldContext) && rt && texture;
}

// The picture over the whole of `rt` in `color` and, when given, `add` added over that, in one canvas.
DrawResult DrawInOneCanvas(void* worldContext, void* rt, void* texture, int32_t width, int32_t height, Blend blend,
                           const FLinearColor& color, const FLinearColor* add) {
    if (!CanDraw(worldContext, rt, texture)) return DrawResult::Unavailable;
    Canvas canvas;
    if (!BeginCanvasOn(worldContext, rt, canvas)) return DrawResult::NoCanvas;
    const bool drawn = PutTile(canvas, texture, width, height, color, blend) &&
                       (!add || PutTile(canvas, nullptr, width, height, *add, Blend::Additive));
    EndCanvas(worldContext, canvas);  // the canvas opened is always closed
    return drawn ? DrawResult::Drawn : DrawResult::DrawFailed;
}

}  // namespace

void* SurfaceOf(void* prop) {
    void* surface = nullptr;
    if (!Resolve1() || !ReadField(prop, g.offSurface, surface)) return nullptr;
    return surface && R::IsLive(surface) ? surface : nullptr;
}

void* RtOf(void* surface) {
    void* rt = nullptr;
    return Resolve1() && ReadField(surface, g.offRt, rt) ? rt : nullptr;
}

void* PlaneOf(void* surface) {
    void* plane = nullptr;
    return Resolve1() && ReadField(surface, g.offPlane, plane) ? plane : nullptr;
}

void* PenMaterialOf(void* pen) {
    void* mat = nullptr;
    return Resolve1() && ReadField(pen, g.offMat, mat) ? mat : nullptr;
}

bool ResolutionOf(void* surface, int32_t& x, int32_t& y) {
    int32_t xy[2] = {0, 0};
    if (!Resolve1() || !ReadField(surface, g.offRes, xy)) return false;
    x = xy[0];
    y = xy[1];
    return true;
}

bool ReadState(void* surface, StrokeState& out) {
    return Resolve1() && ReadField(surface, g.offLast, out.lastPos) && ReadField(surface, g.offPoint, out.pointLoc) &&
           ReadField(surface, g.offVec1, out.vec1) && ReadField(surface, g.offVec2, out.vec2);
}

bool WriteState(void* surface, const StrokeState& in) {
    if (!Resolve1() || !surface || !R::IsLive(surface)) return false;
    uint8_t* const base = static_cast<uint8_t*>(surface);
    std::memcpy(base + g.offLast, in.lastPos, sizeof(in.lastPos));
    std::memcpy(base + g.offPoint, in.pointLoc, sizeof(in.pointLoc));
    std::memcpy(base + g.offVec1, in.vec1, sizeof(in.vec1));
    std::memcpy(base + g.offVec2, in.vec2, sizeof(in.vec2));
    return true;
}

bool InitDraw(void* surface, bool active, void* pen) {
    if (!Resolve1() || !surface || !R::IsLive(surface)) return false;
    ParamFrame f(g.initDraw);
    const uint8_t flag = active ? 1 : 0;
    return f.valid() && Put(f, g.pInit, 0, &flag, 1) && Put(f, g.pInit, 1, &pen, sizeof(pen)) && Call(surface, f);
}

bool Trace(void* surface, TraceView& out) {
    out = TraceView{};
    if (!Resolve1() || !surface || !R::IsLive(surface)) return false;
    ParamFrame f(g.lineTrace);
    if (!f.valid() || !Call(surface, f)) return false;
    out.hit = f.Get<uint8_t>(L"ReturnValue") != 0;
    if (!Take(f, g.pTrace, 0, out.at, sizeof(out.at))) return false;
    if (!out.hit) return true;
    ParamFrame x(g.transformPoint);
    return x.valid() && Put(x, g.pXform, 0, out.at, sizeof(out.at)) && Call(surface, x) &&
           Take(x, g.pXform, 1, out.board, sizeof(out.board));
}

bool ReadFlags(void* surface, bool& canvasOpen, bool& active) {
    void* canvas = nullptr;
    uint8_t byte = 0;
    if (!Resolve1() || !ReadField(surface, g.offCanvas, canvas) || !ReadField(surface, g.activeOff, byte)) return false;
    canvasOpen = canvas != nullptr;
    active = (byte & g.activeMask) != 0;
    return true;
}

bool MakeTris(void* surface, float size, ue_wrap::field_io::TArrayView& out) {
    out = {};
    if (!Resolve1() || !surface || !R::IsLive(surface)) return false;
    ParamFrame f(g.makeTris);
    if (!f.valid() || !Put(f, g.pMake, 0, &size, sizeof(size)) || !Call(surface, f)) return false;
    return Take(f, g.pMake, 1, &out, sizeof(out));
}

void FreeTris(ue_wrap::field_io::TArrayView& tris) {
    if (tris.data) R::EngineFree(tris.data);
    tris = {};
}

bool BeginCanvas(void* surface, Canvas& out) { return BeginCanvasOn(surface, RtOf(surface), out); }

bool BeginCanvasOn(void* worldContext, void* rt, Canvas& out) {
    out = Canvas{};
    if (!ResolveEngine() || !rt || !worldContext) return false;
    ParamFrame f(e.begin);
    if (!f.valid() || !Put(f, e.pBegin, 0, &worldContext, sizeof(worldContext)) || !Put(f, e.pBegin, 1, &rt, sizeof(rt)) ||
        !Call(e.krlCdo, f))
        return false;
    if (!Take(f, e.pBegin, 2, &out.canvas, sizeof(out.canvas)) || !out.canvas) return false;
    out.context.assign(Bytes(f) + e.pBegin[4].offset, Bytes(f) + e.pBegin[4].offset + e.pBegin[4].size);
    return true;
}

void* CreateTarget(void* worldContext, int32_t width, int32_t height) {
    if (!ResolveEngine() || !e.createRt || !worldContext || !Enough(e.pCreate, 6)) return nullptr;
    // The arguments of the board's own makeRT: format 3, opaque black, no mips.
    const uint8_t format = 3;
    const float black[4] = {0.f, 0.f, 0.f, 1.f};
    const uint8_t mips = 0;
    ParamFrame f(e.createRt);
    if (!f.valid() || !Put(f, e.pCreate, 0, &worldContext, sizeof(worldContext)) || !Put(f, e.pCreate, 1, &width, sizeof(width)) ||
        !Put(f, e.pCreate, 2, &height, sizeof(height)) || !Put(f, e.pCreate, 3, &format, 1) ||
        !Put(f, e.pCreate, 4, black, sizeof(black)) || !Put(f, e.pCreate, 5, &mips, 1) || !Call(e.krlCdo, f))
        return nullptr;
    void* const rt = f.Get<void*>(L"ReturnValue");
    return rt && R::IsLive(rt) ? rt : nullptr;
}

bool ReleaseTarget(void* rt) {
    if (!ResolveEngine() || !e.releaseRt || !rt || !R::IsLive(rt)) return false;
    ParamFrame f(e.releaseRt);
    return f.valid() && Put(f, e.pRelease, 0, &rt, sizeof(rt)) && Call(e.krlCdo, f);
}

bool ResolveCalls() {
    R::FindClass(L"Texture2D");  // TextureSize's classes: a found class is kept
    R::FindClass(L"Texture");
    R::FindClass(L"TextureRenderTarget2D");
    return ResolveEngine();
}

bool DrawTris(const Canvas& canvas, void* material, const ue_wrap::field_io::TArrayView& tris) {
    if (!canvas.canvas || !R::IsLive(canvas.canvas)) return false;
    ParamFrame f(e.draw);
    return f.valid() && Put(f, e.pDraw, 0, &material, sizeof(material)) && Put(f, e.pDraw, 1, &tris, sizeof(tris)) &&
           Call(canvas.canvas, f);
}

bool EndCanvas(void* surface, const Canvas& canvas) {
    ParamFrame f(e.end);
    return f.valid() && Put(f, e.pEnd, 0, &surface, sizeof(surface)) &&
           Put(f, e.pEnd, 1, canvas.context.data(), canvas.context.size()) && Call(e.krlCdo, f);
}

bool ReadTargetPixels(void* rt, std::vector<uint8_t>& out, int32_t& width, int32_t& height, const char** why) {
    out.clear();
    width = height = 0;
    if (!rt) return Why(why, "no render target"), false;
    if (!ResolveEngine()) return Why(why, "the canvas calls do not resolve"), false;
    if (!R::IsLive(rt)) return Why(why, "the render target is not live"), false;
    if (const char* const reason = ResolvePixelFn(e.toPixels, L"TextureRenderTarget2DToPixels", true)) return Why(why, reason), false;
    const Engine::PixelFn& pf = e.toPixels;
    ParamFrame f(pf.fn);
    if (!f.valid() || !FrameHas(f, pf.obj, sizeof(rt))) return Why(why, "TextureRenderTarget2DToPixels has no usable parameter frame"), false;
    std::memcpy(Bytes(f) + pf.obj, &rt, sizeof(rt));
    if (!Call(e.leCdo, f)) return Why(why, "TextureRenderTarget2DToPixels did not run (the ProcessEvent firewall absorbed it)"), false;
    ue_wrap::field_io::TArrayView pixels{};
    if (!FrameHas(f, pf.arr, sizeof(pixels))) return Why(why, "TextureRenderTarget2DToPixels's pixel array is outside its frame"), false;
    std::memcpy(&pixels, Bytes(f) + pf.arr, sizeof(pixels));
    int32_t size[2] = {0, 0};
    if (pf.w >= 0 && FrameHas(f, pf.w, sizeof(int32_t))) std::memcpy(&size[0], Bytes(f) + pf.w, sizeof(int32_t));
    if (pf.h >= 0 && FrameHas(f, pf.h, sizeof(int32_t))) std::memcpy(&size[1], Bytes(f) + pf.h, sizeof(int32_t));
    if (pixels.num < 0 || (pixels.num > 0 && !pixels.data)) return Why(why, "TextureRenderTarget2DToPixels returned a bad pixel array"), false;
    if (pixels.num > 0) out.assign(pixels.data, pixels.data + static_cast<size_t>(pixels.num) * 4u);
    if (pixels.data) R::EngineFree(pixels.data);
    if (out.empty()) return Why(why, "TextureRenderTarget2DToPixels returned no pixels"), false;
    width = size[0];
    height = size[1];
    return true;
}

bool ReadTargetPixel(void* worldContext, void* rt, int32_t x, int32_t y, Pixel& out) {
    static_assert(sizeof(Pixel) == 4, "FColor");
    if (!ResolveEngine() || !worldContext || !rt || !R::IsLive(rt)) return false;
    void* const krl = R::FindClass(L"KismetRenderingLibrary");
    void* const fn = krl ? R::FindFunction(krl, L"ReadRenderTargetPixel") : nullptr;
    if (!fn) return false;
    ParamFrame f(fn);
    if (!f.valid() || !f.Set(L"WorldContextObject", worldContext) || !f.Set(L"TextureRenderTarget", rt) || !f.Set(L"X", x) ||
        !f.Set(L"Y", y) || !Call(e.krlCdo, f))
        return false;
    out = f.Get<Pixel>(L"ReturnValue");
    return true;
}

void* PixelsToTexture(const uint8_t* bgra, int32_t width, int32_t height, const char** why) {
    if (!bgra || width <= 0 || height <= 0) return Why(why, "no pixels or no size"), nullptr;
    if (!ResolveEngine()) return Why(why, "the canvas calls do not resolve"), nullptr;
    if (const char* const reason = ResolvePixelFn(e.fromPixels, L"PixelsToTexture2D", false)) return Why(why, reason), nullptr;
    const Engine::PixelFn& pf = e.fromPixels;
    // The array is ours and the call only reads it: a view of the caller's pixels, never freed by the engine.
    const int32_t count = width * height;
    const ue_wrap::field_io::TArrayView array{const_cast<uint8_t*>(bgra), count, count};
    ParamFrame f(pf.fn);
    if (!f.valid() || !FrameHas(f, pf.w, sizeof(width)) || !FrameHas(f, pf.h, sizeof(height)) || !FrameHas(f, pf.arr, sizeof(array)))
        return Why(why, "PixelsToTexture2D has no usable parameter frame"), nullptr;
    std::memcpy(Bytes(f) + pf.w, &width, sizeof(width));
    std::memcpy(Bytes(f) + pf.h, &height, sizeof(height));
    std::memcpy(Bytes(f) + pf.arr, &array, sizeof(array));
    if (!Call(e.leCdo, f)) return Why(why, "PixelsToTexture2D did not run (the ProcessEvent firewall absorbed it)"), nullptr;
    void* texture = nullptr;
    if (!FrameHas(f, pf.ret, sizeof(texture))) return Why(why, "PixelsToTexture2D's returned texture is outside its frame"), nullptr;
    std::memcpy(&texture, Bytes(f) + pf.ret, sizeof(texture));
    if (!texture || !R::IsLive(texture)) return Why(why, "PixelsToTexture2D returned no texture"), nullptr;
    return texture;
}

bool ReadImage(void* surface, Image& out, uint8_t encoding) {
    out = Image{};
    return RtOf(surface) && EncodeBoard(surface, encoding, 1, out.bytes);
}

bool TextureUpdateResource(void* texture) {
    if (!texture || !R::IsLive(texture) || !ResolveEngine() || !e.leCdo) return false;
    Engine::UpdateFn& u = e.update;
    if (!u.tried) {
        u.tried = true;
        void* const le = R::FindClass(L"LowEntryExtendedStandardLibrary");
        u.fn = le ? R::FindFunction(le, L"TextureUpdateResource") : nullptr;
        if (u.fn) {
            for (const R::ParamInfo& p : R::FunctionParams(u.fn)) {
                int32_t off = -1;
                std::wstring cls;
                R::PropertyOffsetAndClass(u.fn, p.name.c_str(), off, cls);
                if (cls == L"ObjectProperty" && !IsOutput(p.flags)) u.obj = p.offset;
            }
        }
    }
    if (!u.fn || u.obj < 0) return false;
    ParamFrame f(u.fn);
    if (!f.valid() || !FrameHas(f, u.obj, sizeof(texture))) return false;
    std::memcpy(Bytes(f) + u.obj, &texture, sizeof(texture));
    return Call(e.leCdo, f);
}

bool TextureSetFilterNearest(void* texture) {
    if (!texture || !R::IsLive(texture)) return false;
    const int32_t off = R::FindPropertyOffset(R::ClassOf(texture), L"Filter");
    if (off < 0) return false;
    const uint8_t nearest = 0;   // TF_Nearest, the first of TextureFilter (a byte enum)
    std::memcpy(static_cast<uint8_t*>(texture) + off, &nearest, sizeof(nearest));
    return true;
}

bool EncodeBoard(void* surface, uint8_t format, int32_t quality, std::vector<uint8_t>& out) {
    out.clear();
    return EncodeTarget(RtOf(surface), format, quality, out);
}

bool EncodeTarget(void* rt, uint8_t format, int32_t quality, std::vector<uint8_t>& out) {
    out.clear();
    if (!rt || !ResolveEngine() || !R::IsLive(rt) || !e.toBytes || !e.leCdo || !Enough(e.pBytes, 4)) return false;
    // The game's own encoding of a board is whiteboard_C.TextureToString: format 1, quality 1.
    ParamFrame f(e.toBytes);
    ue_wrap::field_io::TArrayView bytes{};
    if (!f.valid() || !Put(f, e.pBytes, 0, &rt, sizeof(rt)) || !Put(f, e.pBytes, 1, &format, 1) ||
        !Put(f, e.pBytes, 3, &quality, sizeof(quality)) || !Call(e.leCdo, f) || !Take(f, e.pBytes, 2, &bytes, sizeof(bytes)) ||
        bytes.num < 0)
        return false;
    if (bytes.data) out.assign(bytes.data, bytes.data + static_cast<size_t>(bytes.num));
    if (bytes.data) R::EngineFree(bytes.data);
    return true;
}

void* DecodeImage(const uint8_t* bytes, size_t len) {
    if (!ResolveEngine() || !e.toImage || !e.leCdo || !Enough(e.pImage, 4) || !bytes || len == 0 || len > static_cast<size_t>(INT32_MAX))
        return nullptr;
    // LowEntry's ELowEntryImageFormat: PNG is 1 (the format the board's own encoder writes, TextureRenderTarget2DToBytes).
    const uint8_t png = 1;
    const int32_t index = 0;
    const int32_t length = static_cast<int32_t>(len);
    // The array is ours and the call only reads it: a view of the caller's bytes, never freed by the engine.
    const ue_wrap::field_io::TArrayView array{const_cast<uint8_t*>(bytes), length, length};
    ParamFrame decode(e.toImage);
    if (!decode.valid() || !Put(decode, e.pImage, 0, &array, sizeof(array)) || !Put(decode, e.pImage, 1, &png, 1) ||
        !Put(decode, e.pImage, 2, &index, sizeof(index)) || !Put(decode, e.pImage, 3, &length, sizeof(length)) ||
        !Call(e.leCdo, decode))
        return nullptr;
    void* const texture = decode.Get<void*>(L"ReturnValue");
    return texture && R::IsLive(texture) ? texture : nullptr;
}

DrawResult DrawTexture(void* worldContext, void* rt, void* texture, int32_t width, int32_t height, Blend blend) {
    // The blend is the caller's: the paper's own redraw of its saved picture is Masked (1); Opaque (0) takes the
    // picture's pixels as they are.
    return DrawInOneCanvas(worldContext, rt, texture, width, height, blend, {1.f, 1.f, 1.f, 1.f}, nullptr);
}

DrawResult DrawTextureWithMask(void* worldContext, void* rt, void* texture, int32_t width, int32_t height) {
    if (!CanDraw(worldContext, rt, texture)) return DrawResult::Unavailable;
    Canvas canvas;
    if (!BeginCanvasOn(worldContext, rt, canvas)) return DrawResult::NoCanvas;
    const FLinearColor white{1.f, 1.f, 1.f, 1.f};
    const FLinearColor black{0.f, 0.f, 0.f, 1.f};
    // Translucent and not Masked: Masked is a cut at alpha 128 (Blend).
    const bool drawn = PutTile(canvas, texture, width, height, white, Blend::Opaque) &&
                       PutTile(canvas, nullptr, width, height, white, Blend::Opaque, width) &&
                       PutTile(canvas, texture, width, height, black, Blend::Translucent, width);
    EndCanvas(worldContext, canvas);  // the canvas opened is always closed
    return drawn ? DrawResult::Drawn : DrawResult::DrawFailed;
}

DrawResult DrawTextureTinted(void* worldContext, void* rt, void* texture, int32_t width, int32_t height, const FLinearColor& keep,
                             const FLinearColor& add) {
    // Opaque keeps the picture's alpha, which a cut-out material reads; the additive draw changes its colour alone.
    return DrawInOneCanvas(worldContext, rt, texture, width, height, Blend::Opaque, keep, &add);
}

DrawResult DrawImage(void* surface, const uint8_t* bytes, size_t len, int32_t width, int32_t height) {
    if (!Resolve1() || !e.toImage || !e.drawTex || !e.leCdo || !Enough(e.pImage, 4) || !Enough(e.pDrawTex, 9) || !surface ||
        !R::IsLive(surface) || !bytes || len == 0 || len > static_cast<size_t>(INT32_MAX))
        return DrawResult::Unavailable;
    void* const rt = RtOf(surface);
    if (!rt) return DrawResult::NoCanvas;
    void* const texture = DecodeImage(bytes, len);
    if (!texture) return DrawResult::NoDecode;
    return DrawTexture(surface, rt, texture, width, height, Blend::Opaque);
}

bool FlushRenderThread() {
    if (!ResolveEngine() || !e.flush) return false;
    ParamFrame f(e.flush);
    return f.valid() && Call(e.krlCdo, f);
}

bool TextureSize(void* texture, int32_t& width, int32_t& height) {
    if (!texture || !R::IsLive(texture)) return false;
    struct Pair {
        const wchar_t* x;
        const wchar_t* y;
        bool isFloat;   // UTexture's GetSurfaceWidth and GetSurfaceHeight answer a float
    };
    static const Pair kPairs[] = {{L"Blueprint_GetSizeX", L"Blueprint_GetSizeY", false}, {L"GetSurfaceWidth", L"GetSurfaceHeight", true}};
    void* const own = R::ClassOf(texture);
    // A render target has no size function: it says its size in its own SizeX and SizeY properties.
    void* targetClass = R::FindClass(L"TextureRenderTarget2D");
    if (targetClass && R::IsDescendantOfAny(own, &targetClass, 1)) {
        static int32_t offX = -1, offY = -1;  // an engine class: its layout holds for the process
        if (offX < 0) offX = R::FindPropertyOffset(targetClass, L"SizeX");
        if (offY < 0) offY = R::FindPropertyOffset(targetClass, L"SizeY");
        int32_t x = 0, y = 0;
        if (!ReadField(texture, offX, x) || !ReadField(texture, offY, y) || x < 1 || y < 1) return false;
        width = x;
        height = y;
        return true;
    }
    for (const wchar_t* className : {L"Texture2D", L"Texture"}) {
        void* const cls = R::FindClass(className);
        // A class's functions run only on its own kind: a render target is no Texture2D, and its native would read
        // another object's memory.
        if (!cls || !R::IsDescendantOfAny(own, &cls, 1)) continue;
        for (const Pair& p : kPairs) {
            void* const fx = R::FindFunction(cls, p.x);
            void* const fy = R::FindFunction(cls, p.y);
            if (!fx || !fy) continue;
            double v[2] = {0, 0};
            bool ran = true;
            for (int k = 0; k < 2 && ran; ++k) {
                ParamFrame f(k ? fy : fx);
                if (!f.valid() || !Call(texture, f)) {
                    ran = false;
                    break;
                }
                v[k] = p.isFloat ? static_cast<double>(f.Get<float>(L"ReturnValue")) : static_cast<double>(f.Get<int32_t>(L"ReturnValue"));
            }
            if (!ran || v[0] < 1 || v[1] < 1) continue;
            width = static_cast<int32_t>(v[0]);
            height = static_cast<int32_t>(v[1]);
            return true;
        }
    }
    return false;
}

}  // namespace ue_wrap::whiteboard_draw

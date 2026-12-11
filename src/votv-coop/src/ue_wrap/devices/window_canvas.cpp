// ue_wrap/devices/window_canvas.cpp -- see ue_wrap/devices/window_canvas.h. Engine access for the
// base's bay window render target (Ad_window_C). Every offset is resolved by name from the live
// classes; the bytecode facts this relies on are in the header.

#include "ue_wrap/devices/window_canvas.h"

#include "ue_wrap/actors/whiteboard.h"   // FlushRenderThread: the engine-wide flush ReadPicture takes
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/gc_pin.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/world/world_singleton.h"

#include <atomic>
#include <cstdint>
#include <cstring>

namespace ue_wrap::window_canvas {
namespace {

namespace R = reflection;

// ---- core: the window and the draw (resolved together; published through g_resolved) ----
std::atomic<bool> g_resolved{false};
void*   g_winCls      = nullptr;  // d_window_C
int32_t g_offCanv     = -1;      // UCanvas* canv -- the world's shared render-target canvas
int32_t g_offSize     = -1;       // FIntPoint size -- the render target's pixels
int32_t g_cvByte      = -1;       // bool cv      -- a stroke session is open
uint8_t g_cvMask      = 0;
void*   g_canvasEvent = nullptr;  // d_window_C::Canvas -- opens/joins the session, re-arms its close
void*   g_drawFn      = nullptr;  // UCanvas::K2_DrawMaterial

template <class T>
T ReadField(void* obj, int32_t off) {
    T v{};
    std::memcpy(&v, static_cast<const char*>(obj) + off, sizeof(T));
    return v;
}

// ---- what a pre hook reads: K2_DrawMaterial's parameters and a material instance's scalar array ----
constexpr int32_t kMaxScalars = 64;   // a corrupt TArray count never drives a runaway loop
std::atomic<bool> g_drawReadOk{false};
int32_t g_pMat = -1, g_pPos = -1, g_pSize = -1, g_pRot = -1;
int32_t g_arrOff = -1, g_elemSize = 0, g_infoOff = -1, g_valOff = -1;
void*   g_midCls = nullptr;       // MaterialInstanceDynamic
void*   g_miCls  = nullptr;       // MaterialInstance: ScalarParameterValues is its member
R::FName g_readOpac{0, 0};        // the names the raw read compares, converted once outside any hook
R::FName g_readCol{0, 0};

// ---- lazily resolved: sponge brush, material parameters, the signal-playback gate ----
void*   g_spongeCls     = nullptr;  // prop_sponge_C (prop_mop_C derives from it)
int32_t g_offDynmat     = -1;       // MaterialInstanceDynamic* dynmat
int32_t g_offDrawmat    = -1;       // MaterialInterface* drawmat (the brush parent material)
void*   g_playerCls     = nullptr;
int32_t g_offHolding    = -1;       // mainPlayer_C::holding_actor -- the item in hand
void*   g_setScalarFn   = nullptr;  // MaterialInstanceDynamic::SetScalarParameterValue
void*   g_matLibCdo     = nullptr;  // Default__KismetMaterialLibrary
void*   g_createMidFn   = nullptr;  // KismetMaterialLibrary::CreateDynamicMaterialInstance
int32_t g_offPanels     = -1;       // mainGamemode_C::analogPanels
void*   g_panelsCls     = nullptr;  // class the isPlayingSignal offset below was resolved on
int32_t g_playingByte   = -1;
uint8_t g_playingMask   = 0;
bool    g_drawSigChecked = false;
bool    g_drawSigOk      = false;
void*   g_splotchMat    = nullptr;  // mat_cleanBrush_glassDirt, the window's own dirt material

ue_wrap::GcPin g_brush;  // our brush MaterialInstanceDynamic (outer = transient package)

bool EnsureSponge() {
    if (g_spongeCls) return true;
    void* cls = R::FindClass(L"prop_sponge_C");
    if (!cls) return false;
    g_offDynmat   = R::FindPropertyOffset(cls, L"dynmat");
    g_offDrawmat  = R::FindPropertyOffset(cls, L"drawmat");
    g_spongeCls = cls;
    UE_LOGI("window_canvas: sponge resolved dynmat@0x%X drawmat@0x%X", g_offDynmat, g_offDrawmat);
    return true;
}

bool EnsureMaterialFns() {
    if (g_setScalarFn) return true;
    void* mid = R::FindClass(L"MaterialInstanceDynamic");
    if (!mid) return false;
    g_setScalarFn = R::FindFunction(mid, L"SetScalarParameterValue");
    return g_setScalarFn != nullptr;
}

// The two parameter names, converted once. StringToFName DISPATCHES ProcessEvent, so converting a
// literal per call would put an engine dispatch in front of every scalar write -- two per dab
// replayed. The drone's dust parameter is cached the same way and for the same reason.
R::FName NameOnce(R::FName& slot, const wchar_t* name) {
    if (slot.ComparisonIndex == 0 && slot.Number == 0) slot = fname_utils::StringToFName(name);
    return slot;
}
R::FName g_nOpac{0, 0};
R::FName g_nCol{0, 0};

bool SetScalar(void* mid, R::FName name, float value) {
    ParamFrame f(g_setScalarFn);
    if (!f.valid()) return false;
    f.Set<R::FName>(L"ParameterName", name);
    f.Set<float>(L"Value", value);
    return Call(mid, f);
}

// The brush parent material: the sponge class default's drawmat, else the asset by name.
void* FindBrushParent() {
    if (EnsureSponge() && g_offDrawmat >= 0) {
        if (void* cdo = R::FindClassDefaultObject(L"prop_sponge_C")) {
            void* m = ReadField<void*>(cdo, g_offDrawmat);
            if (m && R::IsLive(m)) return m;
        }
    }
    return R::FindObject(L"mat_cleanBrush_Inst", L"MaterialInstanceConstant");
}

void* EnsureBrush(void* worldContext) {
    if (g_brush.Held() && R::IsLive(g_brush.Raw())) return g_brush.Raw();
    if (!g_matLibCdo) g_matLibCdo = R::FindClassDefaultObject(L"KismetMaterialLibrary");
    if (!g_createMidFn) {
        if (void* lib = R::FindClass(L"KismetMaterialLibrary"))
            g_createMidFn = R::FindFunction(lib, L"CreateDynamicMaterialInstance");
    }
    void* parent = FindBrushParent();
    if (!g_matLibCdo || !g_createMidFn || !parent) return nullptr;
    ParamFrame f(g_createMidFn);
    if (!f.valid() || f.ParamOffset(L"Parent") < 0 || f.ParamOffset(L"ReturnValue") < 0) return nullptr;
    if (f.ParamOffset(L"WorldContextObject") >= 0) f.Set<void*>(L"WorldContextObject", worldContext);
    f.Set<void*>(L"Parent", parent);
    if (!Call(g_matLibCdo, f)) return nullptr;
    void* mid = f.Get<void*>(L"ReturnValue");
    if (!mid || !g_brush.Pin(mid)) return nullptr;
    UE_LOGI("window_canvas: brush material instance %p created from %p", mid, parent);
    return mid;
}

// The window's own dirt material, the constant instance its `dirty` draws with.
void* SplotchMaterial() {
    if (g_splotchMat && R::IsLive(g_splotchMat)) return g_splotchMat;
    g_splotchMat = R::FindObject(L"mat_cleanBrush_glassDirt", L"MaterialInstanceConstant");
    return g_splotchMat;
}

// K2_DrawMaterial is set up by name; refuse (once, loudly) if the engine's signature differs.
bool DrawSignatureOk() {
    if (g_drawSigChecked) return g_drawSigOk;
    g_drawSigChecked = true;
    ParamFrame f(g_drawFn);
    const wchar_t* const names[] = {L"RenderMaterial", L"ScreenPosition", L"ScreenSize",
                                    L"CoordinatePosition", L"CoordinateSize", L"Rotation", L"PivotPoint"};
    g_drawSigOk = f.valid();
    for (const wchar_t* n : names) {
        if (f.ParamOffset(n) < 0) {
            UE_LOGE("window_canvas: UCanvas::K2_DrawMaterial has no parameter '%ls' -- refusing to draw", n);
            g_drawSigOk = false;
        }
    }
    return g_drawSigOk;
}

bool TargetSize(void* window, int32_t& w, int32_t& h) {
    if (!window || g_offSize < 0) return false;
    w = ReadField<int32_t>(window, g_offSize);
    h = ReadField<int32_t>(window, g_offSize + 4);
    return w > 0 && h > 0;
}

// A TArray as the engine lays it out, for the byte arrays that cross getCode and BytesToImage.
struct ByteArray {
    uint8_t* data;
    int32_t  num, max;
};

}  // namespace

bool EnsureResolved() {
    if (g_resolved.load(std::memory_order_acquire)) return true;
    void* winCls = R::FindClass(L"d_window_C");
    if (!winCls) return false;
    const int32_t offCanv = R::FindPropertyOffset(winCls, L"canv");
    const int32_t offSize = R::FindPropertyOffset(winCls, L"size");
    int32_t cvByte = -1;
    uint8_t cvMask = 0;
    const bool cvOk = R::FindBoolProperty(winCls, L"cv", cvByte, cvMask);
    void* canvasEvent = R::FindFunction(winCls, L"Canvas");
    void* canvasCls = R::FindClass(L"Canvas");
    void* drawFn = canvasCls ? R::FindFunction(canvasCls, L"K2_DrawMaterial") : nullptr;
    if (offCanv < 0 || offSize < 0 || !cvOk || !canvasEvent || !drawFn) {
        static bool warned = false;
        if (!warned) {
            warned = true;
            UE_LOGW("window_canvas: d_window_C incomplete (canv@%d size@%d cv=%d Canvas=%p K2_DrawMaterial=%p)",
                    offCanv, offSize, cvOk ? 1 : 0, canvasEvent, drawFn);
        }
        return false;
    }
    g_winCls = winCls;
    g_offCanv = offCanv;
    g_offSize = offSize;
    g_cvByte = cvByte;
    g_cvMask = cvMask;
    g_canvasEvent = canvasEvent;
    g_drawFn = drawFn;
    g_resolved.store(true, std::memory_order_release);
    UE_LOGI("window_canvas: resolved d_window_C=%p canv@0x%X cv@0x%X/0x%02X Canvas=%p K2_DrawMaterial=%p",
            winCls, offCanv, cvByte, cvMask, canvasEvent, drawFn);
    return true;
}

bool EnsureDrawRead() {
    if (g_drawReadOk.load(std::memory_order_acquire)) return true;
    if (!EnsureResolved()) return false;
    void* const mi  = R::FindClass(L"MaterialInstance");
    void* const mid = R::FindClass(L"MaterialInstanceDynamic");
    if (!mi || !mid) return false;   // loading: the next try finds it
    const int32_t pMat  = R::FindParamOffset(g_drawFn, L"RenderMaterial");
    const int32_t pPos  = R::FindParamOffset(g_drawFn, L"ScreenPosition");
    const int32_t pSize = R::FindParamOffset(g_drawFn, L"ScreenSize");
    const int32_t pRot  = R::FindParamOffset(g_drawFn, L"Rotation");
    const int32_t arrOff = R::FindPropertyOffset(mi, L"ScalarParameterValues");
    int32_t elemSize = 0, infoOff = -1, valOff = -1;
    if (void* const inner = R::PropertyArrayInnerStruct(mi, L"ScalarParameterValues")) {
        elemSize = R::StructSize(inner);
        for (const R::StructFieldInfo& f : R::EnumerateStructFields(inner)) {
            if (f.name == L"ParameterInfo") infoOff = f.offset;
            if (f.name == L"ParameterValue") valOff = f.offset;
        }
    }
    if (pMat < 0 || pPos < 0 || pSize < 0 || pRot < 0 || arrOff < 0 || elemSize <= 0 || infoOff < 0 || valOff < 0) {
        static bool warned = false;
        if (!warned) {
            warned = true;
            UE_LOGW("window_canvas: the draw read did not resolve (RenderMaterial@%d ScreenPosition@%d ScreenSize@%d Rotation@%d "
                    "ScalarParameterValues@%d element %d B info@%d value@%d)", pMat, pPos, pSize, pRot, arrOff, elemSize, infoOff,
                    valOff);
        }
        return false;
    }
    g_pMat = pMat;
    g_pPos = pPos;
    g_pSize = pSize;
    g_pRot = pRot;
    g_arrOff = arrOff;
    g_elemSize = elemSize;
    g_infoOff = infoOff;
    g_valOff = valOff;
    g_miCls = mi;
    g_midCls = mid;
    EnsureSponge();   // a hook reads the sponge's fields: resolved here when the class is loaded, never inside it
    g_readOpac = fname_utils::StringToFName(L"opac");
    g_readCol = fname_utils::StringToFName(L"col");
    g_drawReadOk.store(true, std::memory_order_release);
    UE_LOGI("window_canvas: the draw read resolved: RenderMaterial@%d ScreenPosition@%d ScreenSize@%d Rotation@%d; "
            "ScalarParameterValues@0x%X element %d B, ParameterInfo@%d ParameterValue@%d", pMat, pPos, pSize, pRot, arrOff,
            elemSize, infoOff, valOff);
    return true;
}

bool IsWindow(void* obj) {
    if (!obj || !g_resolved.load(std::memory_order_acquire)) return false;
    void* cls = R::ClassOf(obj);
    void* bases[1] = {g_winCls};
    return cls && R::IsDescendantOfAny(cls, bases, 1);
}

bool IsWindowFrame(void* sourceObject) {
    return sourceObject && g_resolved.load(std::memory_order_acquire) && R::ClassOf(sourceObject) == g_winCls;
}

bool ReadDrawCall(const uint8_t* parms, DrawCall& out) {
    if (!parms || !g_drawReadOk.load(std::memory_order_acquire)) return false;
    FVector2D pos{}, size{};
    std::memcpy(&out.material, parms + g_pMat, sizeof(void*));
    std::memcpy(&pos, parms + g_pPos, sizeof(pos));
    std::memcpy(&size, parms + g_pSize, sizeof(size));
    std::memcpy(&out.rot, parms + g_pRot, sizeof(float));
    out.x = pos.X;
    out.y = pos.Y;
    out.w = size.X;
    out.h = size.Y;
    return true;
}

bool IsDynamicBrush(void* material) {
    return material && g_drawReadOk.load(std::memory_order_acquire) && R::ClassOf(material) == g_midCls;
}

bool ReadBrushScalars(void* material, float& opac, float& col) {
    opac = 0.f;
    col = 0.f;
    if (!material || !g_drawReadOk.load(std::memory_order_acquire)) return false;
    void* const cls = R::ClassOf(material);
    void* bases[1] = {g_miCls};
    if (!cls || !R::IsDescendantOfAny(cls, bases, 1)) return false;
    struct { const uint8_t* data; int32_t num, max; } arr{};
    std::memcpy(&arr, static_cast<const uint8_t*>(material) + g_arrOff, sizeof(arr));
    if (arr.num < 0 || arr.num > kMaxScalars || (arr.num > 0 && !arr.data)) return false;
    for (int32_t i = 0; i < arr.num; ++i) {
        const uint8_t* const e = arr.data + static_cast<size_t>(i) * static_cast<size_t>(g_elemSize);
        R::FName n{};
        std::memcpy(&n, e + g_infoOff, sizeof(n));
        if (n.ComparisonIndex == g_readOpac.ComparisonIndex && n.Number == g_readOpac.Number)
            std::memcpy(&opac, e + g_valOff, sizeof(opac));
        else if (n.ComparisonIndex == g_readCol.ComparisonIndex && n.Number == g_readCol.Number)
            std::memcpy(&col, e + g_valOff, sizeof(col));
    }
    return true;
}

void* SpongeBrush(void* sponge) {
    if (!sponge || !R::IsLive(sponge) || !EnsureSponge() || g_offDynmat < 0) return nullptr;
    void* const mid = ReadField<void*>(sponge, g_offDynmat);
    return mid && R::IsLive(mid) ? mid : nullptr;
}

bool HoldsActor(void* mainPlayer, void* actor) {
    if (!mainPlayer || !actor || !R::IsLive(mainPlayer)) return false;
    if (g_playerCls != R::ClassOf(mainPlayer)) {
        g_playerCls = R::ClassOf(mainPlayer);
        g_offHolding = R::FindPropertyOffset(g_playerCls, L"holding_actor");
    }
    return g_offHolding >= 0 && ReadField<void*>(mainPlayer, g_offHolding) == actor;
}

bool SessionOpen(void* window) {
    if (!window || !g_resolved.load(std::memory_order_acquire)) return false;
    return (ReadField<uint8_t>(window, g_cvByte) & g_cvMask) != 0;
}

bool IsSignalPlaying() {
    void* gm = world_singleton::Gamemode();
    if (!gm) return false;
    if (g_offPanels < 0) g_offPanels = R::FindPropertyOffset(R::ClassOf(gm), L"analogPanels");
    if (g_offPanels < 0) return false;
    void* panels = ReadField<void*>(gm, g_offPanels);
    if (!panels || !R::IsLive(panels)) return false;
    if (g_panelsCls != R::ClassOf(panels)) {
        g_panelsCls = R::ClassOf(panels);
        if (!R::FindBoolProperty(g_panelsCls, L"isPlayingSignal", g_playingByte, g_playingMask))
            g_playingByte = -1;
    }
    if (g_playingByte < 0) return false;
    return (ReadField<uint8_t>(panels, g_playingByte) & g_playingMask) != 0;
}

bool DrawDab(void* window, const Dab& d) {
    if (!window || !R::IsLive(window) || !g_resolved.load(std::memory_order_acquire)) return false;
    if (!DrawSignatureOk() || !EnsureMaterialFns()) return false;
    void* const brush = d.splotch ? SplotchMaterial() : EnsureBrush(window);
    if (!brush) return false;

    ParamFrame open(g_canvasEvent);
    if (!open.valid() || !Call(window, open)) return false;
    void* canv = ReadField<void*>(window, g_offCanv);
    if (!canv || !R::IsLive(canv)) return false;

    if (!d.splotch) {
        SetScalar(brush, NameOnce(g_nOpac, L"opac"), d.opac);
        SetScalar(brush, NameOnce(g_nCol, L"col"), d.col);
    }
    ParamFrame f(g_drawFn);
    f.Set<void*>(L"RenderMaterial", brush);
    f.Set<FVector2D>(L"ScreenPosition", FVector2D{d.x, d.y});
    f.Set<FVector2D>(L"ScreenSize", FVector2D{d.w, d.h});
    f.Set<FVector2D>(L"CoordinatePosition", FVector2D{0.f, 0.f});
    f.Set<FVector2D>(L"CoordinateSize", FVector2D{1.f, 1.f});
    f.Set<float>(L"Rotation", d.rot);
    f.Set<FVector2D>(L"PivotPoint", FVector2D{0.5f, 0.5f});
    return Call(canv, f);
}

bool ReadPicture(void* window, std::vector<uint8_t>& out) {
    out.clear();
    if (!window || !R::IsLive(window) || !g_resolved.load(std::memory_order_acquire)) return false;
    whiteboard_draw::FlushRenderThread();   // the last draw is on the target before it is read
    static void* s_getCode = nullptr;
    if (!s_getCode) s_getCode = R::FindFunction(g_winCls, L"getCode");
    ParamFrame f(s_getCode);
    if (!f.valid() || f.ParamOffset(L"bytearray") < 0 || !Call(window, f)) return false;
    const ByteArray a = f.Get<ByteArray>(L"bytearray");
    if (a.data && a.num > 0) out.assign(a.data, a.data + a.num);
    if (a.data) R::EngineFree(a.data);  // the out copy is ours; the window keeps its own in `gotcode`
    return !out.empty();
}

bool DrawPicture(void* window, const uint8_t* jpeg, size_t len) {
    if (!window || !R::IsLive(window) || !jpeg || len == 0 || len > static_cast<size_t>(INT32_MAX) ||
        !g_resolved.load(std::memory_order_acquire) || IsSignalPlaying())
        return false;
    int32_t w = 0, h = 0;
    if (!TargetSize(window, w, h)) return false;
    static void* s_libCdo = nullptr;
    static void* s_toImage = nullptr;
    static void* s_drawTex = nullptr;
    if (!s_toImage) {
        s_libCdo = R::FindClassDefaultObject(L"LowEntryExtendedStandardLibrary");
        void* lib = R::FindClass(L"LowEntryExtendedStandardLibrary");
        s_toImage = lib ? R::FindFunction(lib, L"BytesToImage") : nullptr;
        void* canvasCls = R::FindClass(L"Canvas");
        s_drawTex = canvasCls ? R::FindFunction(canvasCls, L"K2_DrawTexture") : nullptr;
        if (!s_libCdo || !s_toImage || !s_drawTex)
            UE_LOGE("window_canvas: the picture draw did not resolve (lib=%p BytesToImage=%p K2_DrawTexture=%p)", s_libCdo,
                    s_toImage, s_drawTex);
    }
    if (!s_libCdo || !s_toImage || !s_drawTex) return false;
    struct InArray {
        const uint8_t* data;
        int32_t num, max;
    };
    ParamFrame img(s_toImage);
    if (!img.valid() || img.ParamOffset(L"ByteArray") < 0 || img.ParamOffset(L"ReturnValue") < 0) return false;
    img.Set<InArray>(L"ByteArray", InArray{jpeg, static_cast<int32_t>(len), static_cast<int32_t>(len)});
    img.Set<uint8_t>(L"ImageFormat", 2);   // LowEntry's JPEG, the format getCode encodes
    img.Set<int32_t>(L"Index", 0);
    img.Set<int32_t>(L"Length", 0x7FFFFFFF);
    if (!Call(s_libCdo, img)) return false;
    void* const tex = img.Get<void*>(L"ReturnValue");
    if (!tex || !R::IsLive(tex)) return false;
    // The window's own session, as a stroke opens it: the draw lands in the target the way a dab does, and the session closes
    // itself. Never setCode: it ends the draw, which deletes the canvas the next dab draws into.
    ParamFrame open(g_canvasEvent);
    if (!open.valid() || !Call(window, open)) return false;
    void* const canv = ReadField<void*>(window, g_offCanv);
    if (!canv || !R::IsLive(canv)) return false;
    ParamFrame f(s_drawTex);
    if (!f.valid() || f.ParamOffset(L"RenderTexture") < 0 || f.ParamOffset(L"BlendMode") < 0) return false;
    f.Set<void*>(L"RenderTexture", tex);
    f.Set<FVector2D>(L"ScreenPosition", FVector2D{0.f, 0.f});
    f.Set<FVector2D>(L"ScreenSize", FVector2D{static_cast<float>(w), static_cast<float>(h)});
    f.Set<FVector2D>(L"CoordinatePosition", FVector2D{0.f, 0.f});
    f.Set<FVector2D>(L"CoordinateSize", FVector2D{1.f, 1.f});
    f.Set<FLinearColor>(L"RenderColor", FLinearColor{1.f, 1.f, 1.f, 1.f});
    f.Set<uint8_t>(L"BlendMode", 0);  // opaque: the picture replaces the target
    f.Set<float>(L"Rotation", 0.f);
    f.Set<FVector2D>(L"PivotPoint", FVector2D{0.5f, 0.5f});
    return Call(canv, f);
}

void* RenderTarget(void* window) {
    static int32_t s_offRt = -1;
    if (!window || !R::IsLive(window) || !g_resolved.load(std::memory_order_acquire)) return nullptr;
    if (s_offRt < 0) s_offRt = R::FindPropertyOffset(g_winCls, L"rt_w");
    if (s_offRt < 0) return nullptr;
    void* const rt = ReadField<void*>(window, s_offRt);
    return rt && R::IsLive(rt) ? rt : nullptr;
}

void* BrushMaterial(void* window) {
    if (!window || !R::IsLive(window) || !g_resolved.load(std::memory_order_acquire)) return nullptr;
    return EnsureBrush(window);
}

void ReleaseBrush() {
    g_brush.Release();
}

}  // namespace ue_wrap::window_canvas

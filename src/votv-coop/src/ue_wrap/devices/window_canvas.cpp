// ue_wrap/devices/window_canvas.cpp -- see ue_wrap/devices/window_canvas.h. Engine access for the
// base's bay window render target (Ad_window_C). Every offset is resolved by name from the live
// classes; the bytecode facts this relies on are in the header.

#include "ue_wrap/devices/window_canvas.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/gc_pin.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/world/world_singleton.h"
#include "ue_wrap/core/types.h"

#include <atomic>
#include <vector>
#include <cstdint>
#include <cstring>

namespace ue_wrap::window_canvas {
namespace {

namespace R = reflection;

// ---- core: the window and the draw (resolved together; published through g_resolved) ----
std::atomic<bool> g_resolved{false};
void*   g_winCls      = nullptr;  // d_window_C
int32_t g_offA        = -1;       // FVector2D A  -- the last dab's top-left corner
int32_t g_offCanv     = -1;       // UCanvas* canv -- the world's shared render-target canvas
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

// ---- lazily resolved: sponge brush, material parameters, the signal-playback gate ----
void*   g_spongeCls     = nullptr;  // prop_sponge_C (prop_mop_C derives from it)
int32_t g_offSize       = -1;       // float size
int32_t g_offStrength   = -1;       // float strength
int32_t g_offSoap       = -1;       // float soapAmount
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

ue_wrap::GcPin g_brush;  // our brush MaterialInstanceDynamic (outer = transient package)

// A tile's render targets, one per size, kept for the session (ReadTile).
struct TileTarget {
    int32_t w = 0, h = 0;
    ue_wrap::GcPin rt;
};
std::vector<TileTarget> g_tileTargets;

void* SplotchMaterial() {
    static void* s_mat = nullptr;
    if (s_mat && R::IsLive(s_mat)) return s_mat;
    s_mat = R::FindObject(L"mat_cleanbrush_glassdirt");
    return s_mat && R::IsLive(s_mat) ? s_mat : nullptr;
}

bool EnsureSponge() {
    if (g_spongeCls) return true;
    void* cls = R::FindClass(L"prop_sponge_C");
    if (!cls) return false;
    g_offSize     = R::FindPropertyOffset(cls, L"size");
    g_offStrength = R::FindPropertyOffset(cls, L"strength");
    g_offSoap     = R::FindPropertyOffset(cls, L"soapAmount");
    g_offDynmat   = R::FindPropertyOffset(cls, L"dynmat");
    g_offDrawmat  = R::FindPropertyOffset(cls, L"drawmat");
    g_spongeCls = cls;
    UE_LOGI("window_canvas: sponge resolved size@0x%X strength@0x%X soap@0x%X dynmat@0x%X drawmat@0x%X",
            g_offSize, g_offStrength, g_offSoap, g_offDynmat, g_offDrawmat);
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
// literal per call would put an engine dispatch in front of every scalar read and write -- four per
// dab replayed. The drone's dust parameter is cached the same way and for the same reason.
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

}  // namespace

bool EnsureResolved() {
    if (g_resolved.load(std::memory_order_acquire)) return true;
    void* winCls = R::FindClass(L"d_window_C");
    if (!winCls) return false;
    const int32_t offA    = R::FindPropertyOffset(winCls, L"A");
    const int32_t offCanv = R::FindPropertyOffset(winCls, L"canv");
    int32_t cvByte = -1;
    uint8_t cvMask = 0;
    const bool cvOk = R::FindBoolProperty(winCls, L"cv", cvByte, cvMask);
    void* canvasEvent = R::FindFunction(winCls, L"Canvas");
    void* canvasCls = R::FindClass(L"Canvas");
    void* drawFn = canvasCls ? R::FindFunction(canvasCls, L"K2_DrawMaterial") : nullptr;
    if (offA < 0 || offCanv < 0 || !cvOk || !canvasEvent || !drawFn) {
        static bool warned = false;
        if (!warned) {
            warned = true;
            UE_LOGW("window_canvas: d_window_C incomplete (A@%d canv@%d cv=%d Canvas=%p K2_DrawMaterial=%p)",
                    offA, offCanv, cvOk ? 1 : 0, canvasEvent, drawFn);
        }
        return false;
    }
    g_winCls = winCls;
    g_offA = offA;
    g_offCanv = offCanv;
    g_cvByte = cvByte;
    g_cvMask = cvMask;
    g_canvasEvent = canvasEvent;
    g_drawFn = drawFn;
    g_resolved.store(true, std::memory_order_release);
    UE_LOGI("window_canvas: resolved d_window_C=%p A@0x%X canv@0x%X cv@0x%X/0x%02X Canvas=%p K2_DrawMaterial=%p",
            winCls, offA, offCanv, cvByte, cvMask, canvasEvent, drawFn);
    return true;
}

bool IsWindow(void* obj) {
    if (!obj || !g_resolved.load(std::memory_order_acquire)) return false;
    void* cls = R::ClassOf(obj);
    void* bases[1] = {g_winCls};
    return cls && R::IsDescendantOfAny(cls, bases, 1);
}

bool IsStrokeDraw(void* sourceObject) {
    if (!sourceObject || !g_resolved.load(std::memory_order_acquire)) return false;
    if (R::ClassOf(sourceObject) != g_winCls) return false;
    const uint8_t b = ReadField<uint8_t>(sourceObject, g_cvByte);
    return (b & g_cvMask) != 0;
}

bool ReadStrokeCorner(void* window, float& x, float& y) {
    if (!window || !g_resolved.load(std::memory_order_acquire)) return false;
    const FVector2D a = ReadField<FVector2D>(window, g_offA);
    x = a.X;
    y = a.Y;
    return true;
}

bool ReadHeldBrush(void* mainPlayer, float& size, float& opac, float& col) {
    if (!mainPlayer || !R::IsLive(mainPlayer) || !EnsureSponge()) return false;
    if (g_playerCls != R::ClassOf(mainPlayer)) {
        g_playerCls = R::ClassOf(mainPlayer);
        g_offHolding = R::FindPropertyOffset(g_playerCls, L"holding_actor");
    }
    if (g_offHolding < 0 || g_offSize < 0) return false;
    void* held = ReadField<void*>(mainPlayer, g_offHolding);
    if (!held || !R::IsLive(held)) return false;
    void* bases[1] = {g_spongeCls};
    if (!R::IsDescendantOfAny(R::ClassOf(held), bases, 1)) return false;

    size = ReadField<float>(held, g_offSize);
    // The sponge rewrote its material's opac right before the dab; read it back. If the material
    // cannot be read, fall back to the held-sponge formula: 0.4 x strength, doubled with soap.
    void* mid = g_offDynmat >= 0 ? ReadField<void*>(held, g_offDynmat) : nullptr;
    if (mid && R::IsLive(mid) &&
        ue_wrap::engine::GetScalarParameterValue(mid, NameOnce(g_nOpac, L"opac"), opac) &&
        ue_wrap::engine::GetScalarParameterValue(mid, NameOnce(g_nCol, L"col"), col)) {
        return true;
    }
    const float strength = g_offStrength >= 0 ? ReadField<float>(held, g_offStrength) : 1.5f;
    const float soap = g_offSoap >= 0 ? ReadField<float>(held, g_offSoap) : 0.f;
    opac = 0.4f * strength * (soap > 0.f ? 2.f : 1.f);
    col = 0.f;
    return true;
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
    f.Set<FVector2D>(L"ScreenSize", FVector2D{d.size, d.size});
    f.Set<FVector2D>(L"CoordinatePosition", FVector2D{0.f, 0.f});
    f.Set<FVector2D>(L"CoordinateSize", FVector2D{1.f, 1.f});
    f.Set<float>(L"Rotation", d.splotch ? d.rot : 0.f);
    f.Set<FVector2D>(L"PivotPoint", FVector2D{0.5f, 0.5f});
    return Call(canv, f);
}

bool SessionOpen(void* window) { return IsStrokeDraw(window); }

void* SplotchFunction() {
    static void* s_fn = nullptr;
    if (!s_fn && g_resolved.load(std::memory_order_acquire)) s_fn = R::FindFunction(g_winCls, L"dirty");
    return s_fn;
}

bool TargetSize(void* window, int32_t& w, int32_t& h) {
    static int32_t s_offSize = -1;
    if (!window || !g_resolved.load(std::memory_order_acquire)) return false;
    if (s_offSize < 0) s_offSize = R::FindPropertyOffset(g_winCls, L"size");
    if (s_offSize < 0) return false;
    w = ReadField<int32_t>(window, s_offSize);
    h = ReadField<int32_t>(window, s_offSize + 4);
    return w > 0 && h > 0;
}

bool ReadTile(void* window, int32_t x, int32_t y, int32_t w, int32_t h, std::vector<uint8_t>& out) {
    out.clear();
    int32_t tw = 0, th = 0;
    if (!window || !R::IsLive(window) || w <= 0 || h <= 0 || !TargetSize(window, tw, th)) return false;
    static void* s_render = nullptr;   // Default__KismetRenderingLibrary
    static void* s_create = nullptr;
    static void* s_begin = nullptr;
    static void* s_end = nullptr;
    static void* s_drawTex = nullptr;
    static void* s_lowEntry = nullptr;
    static void* s_toBytes = nullptr;
    static int32_t s_offRt = -1;
    if (!s_toBytes) {
        s_render = R::FindClassDefaultObject(L"KismetRenderingLibrary");
        void* const rl = R::FindClass(L"KismetRenderingLibrary");
        s_create = rl ? R::FindFunction(rl, L"CreateRenderTarget2D") : nullptr;
        s_begin = rl ? R::FindFunction(rl, L"BeginDrawCanvasToRenderTarget") : nullptr;
        s_end = rl ? R::FindFunction(rl, L"EndDrawCanvasToRenderTarget") : nullptr;
        void* const canvasCls = R::FindClass(L"Canvas");
        s_drawTex = canvasCls ? R::FindFunction(canvasCls, L"K2_DrawTexture") : nullptr;
        s_lowEntry = R::FindClassDefaultObject(L"LowEntryExtendedStandardLibrary");
        void* const le = R::FindClass(L"LowEntryExtendedStandardLibrary");
        s_toBytes = le ? R::FindFunction(le, L"TextureRenderTarget2DToBytes") : nullptr;
        s_offRt = R::FindPropertyOffset(g_winCls, L"rt_w");
        if (!s_render || !s_create || !s_begin || !s_end || !s_drawTex || !s_lowEntry || !s_toBytes || s_offRt < 0)
            UE_LOGE("window_canvas: the tile read did not resolve (render=%p create=%p begin=%p end=%p drawTex=%p "
                    "lowEntry=%p toBytes=%p rt_w@%d)", s_render, s_create, s_begin, s_end, s_drawTex, s_lowEntry,
                    s_toBytes, s_offRt);
    }
    if (!s_render || !s_create || !s_begin || !s_end || !s_drawTex || !s_lowEntry || !s_toBytes || s_offRt < 0)
        return false;
    void* const src = ReadField<void*>(window, s_offRt);
    if (!src || !R::IsLive(src)) return false;
    // The tile's target: one per size, made in the window's own format and kept for the session.
    void* rt = nullptr;
    for (TileTarget& t : g_tileTargets)
        if (t.w == w && t.h == h && t.rt.Held() && R::IsLive(t.rt.Raw())) rt = t.rt.Raw();
    if (!rt) {
        static int32_t s_offFormat = -1;
        if (s_offFormat < 0) s_offFormat = R::FindPropertyOffset(R::ClassOf(src), L"RenderTargetFormat");
        ParamFrame c(s_create);
        if (!c.valid()) return false;
        c.Set<void*>(L"WorldContextObject", window);
        c.Set<int32_t>(L"Width", w);
        c.Set<int32_t>(L"Height", h);
        if (s_offFormat >= 0) c.Set<uint8_t>(L"Format", ReadField<uint8_t>(src, s_offFormat));
        c.Set<FLinearColor>(L"ClearColor", FLinearColor{0.f, 0.f, 0.f, 1.f});
        if (!Call(s_render, c)) return false;
        rt = c.Get<void*>(L"ReturnValue");
        if (!rt || !R::IsLive(rt)) return false;
        TileTarget t;
        t.w = w;
        t.h = h;
        if (!t.rt.Pin(rt)) return false;
        g_tileTargets.push_back(std::move(t));
        UE_LOGI("window_canvas: a %dx%d tile target %p made", w, h, rt);
    }
    // The window's pixels x..x+w, y..y+h, copied whole into the tile's target.
    struct Context {
        void* target;
        void* drawEvent;
    };
    ParamFrame b(s_begin);
    if (!b.valid()) return false;
    b.Set<void*>(L"WorldContextObject", window);
    b.Set<void*>(L"TextureRenderTarget", rt);
    if (!Call(s_render, b)) return false;
    void* const canv = b.Get<void*>(L"Canvas");
    const Context ctx = b.Get<Context>(L"Context");
    bool drew = false;
    if (canv && R::IsLive(canv)) {
        ParamFrame f(s_drawTex);
        if (f.valid()) {
            f.Set<void*>(L"RenderTexture", src);
            f.Set<FVector2D>(L"ScreenPosition", FVector2D{0.f, 0.f});
            f.Set<FVector2D>(L"ScreenSize", FVector2D{static_cast<float>(w), static_cast<float>(h)});
            f.Set<FVector2D>(L"CoordinatePosition",
                             FVector2D{static_cast<float>(x) / static_cast<float>(tw), static_cast<float>(y) / static_cast<float>(th)});
            f.Set<FVector2D>(L"CoordinateSize",
                             FVector2D{static_cast<float>(w) / static_cast<float>(tw), static_cast<float>(h) / static_cast<float>(th)});
            f.Set<FLinearColor>(L"RenderColor", FLinearColor{1.f, 1.f, 1.f, 1.f});
            f.Set<uint8_t>(L"BlendMode", 0);
            f.Set<float>(L"Rotation", 0.f);
            f.Set<FVector2D>(L"PivotPoint", FVector2D{0.5f, 0.5f});
            drew = Call(canv, f);
        }
    }
    ParamFrame e(s_end);
    if (!e.valid()) return false;
    e.Set<void*>(L"WorldContextObject", window);
    e.Set<Context>(L"Context", ctx);
    if (!Call(s_render, e) || !drew) return false;
    // Its bytes as getCode encodes the window's: image format 2 (JPEG), quality 90.
    struct Arr {
        uint8_t* data;
        int32_t num, max;
    };
    ParamFrame j(s_toBytes);
    if (!j.valid() || j.ParamOffset(L"ByteArray") < 0) return false;
    j.Set<void*>(L"TextureRenderTarget2D", rt);
    j.Set<uint8_t>(L"ImageFormat", 2);
    j.Set<int32_t>(L"CompressionQuality", 90);
    if (!Call(s_lowEntry, j)) return false;
    const Arr a = j.Get<Arr>(L"ByteArray");
    if (a.data && a.num > 0) out.assign(a.data, a.data + a.num);
    if (a.data) R::EngineFree(a.data);
    return !out.empty();
}

bool ReadImage(void* window, std::vector<uint8_t>& out) {
    out.clear();
    if (!window || !R::IsLive(window) || !g_resolved.load(std::memory_order_acquire)) return false;
    static void* s_getCode = nullptr;
    if (!s_getCode) s_getCode = R::FindFunction(g_winCls, L"getCode");
    ParamFrame f(s_getCode);
    if (!f.valid() || f.ParamOffset(L"bytearray") < 0 || !Call(window, f)) return false;
    struct Arr {
        uint8_t* data;
        int32_t num, max;
    };
    const Arr a = f.Get<Arr>(L"bytearray");
    if (a.data && a.num > 0) out.assign(a.data, a.data + a.num);
    if (a.data) R::EngineFree(a.data);  // the out copy is ours; the window keeps its own in `gotcode`
    return !out.empty();
}

bool DrawImage(void* window, const std::vector<uint8_t>& bytes) {
    int32_t w = 0, h = 0;
    return TargetSize(window, w, h) && DrawImageAt(window, bytes, 0, 0, w, h);
}

bool DrawImageAt(void* window, const std::vector<uint8_t>& bytes, int32_t x, int32_t y, int32_t w, int32_t h) {
    if (!window || !R::IsLive(window) || bytes.empty() || !g_resolved.load(std::memory_order_acquire)) return false;
    if (IsSignalPlaying()) return false;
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
            UE_LOGE("window_canvas: the image draw did not resolve (lib=%p BytesToImage=%p K2_DrawTexture=%p)", s_libCdo,
                    s_toImage, s_drawTex);
    }
    if (!s_libCdo || !s_toImage || !s_drawTex) return false;
    struct Arr {
        const uint8_t* data;
        int32_t num, max;
    };
    ParamFrame img(s_toImage);
    if (!img.valid() || img.ParamOffset(L"ByteArray") < 0 || img.ParamOffset(L"ReturnValue") < 0) return false;
    img.Set<Arr>(L"ByteArray", Arr{bytes.data(), static_cast<int32_t>(bytes.size()), static_cast<int32_t>(bytes.size())});
    img.Set<uint8_t>(L"ImageFormat", 2);
    img.Set<int32_t>(L"Index", 0);
    img.Set<int32_t>(L"Length", 0x7FFFFFFF);
    if (!Call(s_libCdo, img)) return false;
    void* const tex = img.Get<void*>(L"ReturnValue");
    if (!tex || !R::IsLive(tex)) return false;
    ParamFrame open(g_canvasEvent);
    if (!open.valid() || !Call(window, open)) return false;
    void* const canv = ReadField<void*>(window, g_offCanv);
    if (!canv || !R::IsLive(canv)) return false;
    ParamFrame f(s_drawTex);
    if (!f.valid() || f.ParamOffset(L"RenderTexture") < 0 || f.ParamOffset(L"BlendMode") < 0) return false;
    f.Set<void*>(L"RenderTexture", tex);
    f.Set<FVector2D>(L"ScreenPosition", FVector2D{static_cast<float>(x), static_cast<float>(y)});
    f.Set<FVector2D>(L"ScreenSize", FVector2D{static_cast<float>(w), static_cast<float>(h)});
    f.Set<FVector2D>(L"CoordinatePosition", FVector2D{0.f, 0.f});
    f.Set<FVector2D>(L"CoordinateSize", FVector2D{1.f, 1.f});
    f.Set<FLinearColor>(L"RenderColor", FLinearColor{1.f, 1.f, 1.f, 1.f});
    f.Set<uint8_t>(L"BlendMode", 0);  // opaque: the picture replaces the target
    f.Set<float>(L"Rotation", 0.f);
    f.Set<FVector2D>(L"PivotPoint", FVector2D{0.5f, 0.5f});
    return Call(canv, f);
}

void ReleaseBrush() {
    g_brush.Release();
    g_tileTargets.clear();
}

}  // namespace ue_wrap::window_canvas

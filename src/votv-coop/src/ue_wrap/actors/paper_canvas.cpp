// ue_wrap/actors/paper_canvas.cpp -- see ue_wrap/actors/paper_canvas.h.

#include "ue_wrap/actors/paper_canvas.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"

namespace ue_wrap::paper_canvas {
namespace {

namespace R = ue_wrap::reflection;

// The paper's render target size (setRT's CreateRenderTarget2D, 0.9.0n).
constexpr float kWidth = 210.f, kHeight = 128.f;
// LowEntry's image format for both directions: PNG keeps a pencil line's pixels exact.
constexpr uint8_t kPng = 1;

struct Arr {
    uint8_t* data;
    int32_t num, max;
};

void* RenderTargetOf(void* paper) {
    static int32_t s_off = -1;
    static void* s_cls = nullptr;
    if (!paper || !R::IsLive(paper)) return nullptr;
    if (R::ClassOf(paper) != s_cls) {
        s_cls = R::ClassOf(paper);
        s_off = R::FindPropertyOffset(s_cls, L"rt");
    }
    void* const rt = s_off >= 0 ? *reinterpret_cast<void* const*>(static_cast<const char*>(paper) + s_off) : nullptr;
    return rt && R::IsLive(rt) ? rt : nullptr;
}

struct Fns {
    void* lowEntry = nullptr;   // Default__LowEntryExtendedStandardLibrary
    void* toBytes = nullptr;
    void* toImage = nullptr;
    void* render = nullptr;     // Default__KismetRenderingLibrary
    void* begin = nullptr;
    void* end = nullptr;
    void* drawTex = nullptr;
    bool ok = false;
};
const Fns& Resolve() {
    static Fns f;
    if (f.ok) return f;
    f.lowEntry = R::FindClassDefaultObject(L"LowEntryExtendedStandardLibrary");
    if (void* const le = R::FindClass(L"LowEntryExtendedStandardLibrary")) {
        f.toBytes = R::FindFunction(le, L"TextureRenderTarget2DToBytes");
        f.toImage = R::FindFunction(le, L"BytesToImage");
    }
    f.render = R::FindClassDefaultObject(L"KismetRenderingLibrary");
    if (void* const rl = R::FindClass(L"KismetRenderingLibrary")) {
        f.begin = R::FindFunction(rl, L"BeginDrawCanvasToRenderTarget");
        f.end = R::FindFunction(rl, L"EndDrawCanvasToRenderTarget");
    }
    if (void* const cv = R::FindClass(L"Canvas")) f.drawTex = R::FindFunction(cv, L"K2_DrawTexture");
    f.ok = f.lowEntry && f.toBytes && f.toImage && f.render && f.begin && f.end && f.drawTex;
    if (!f.ok) {
        static bool s_said = false;
        if (!s_said) {
            s_said = true;
            UE_LOGE("paper_canvas: did not resolve (lowEntry=%p toBytes=%p toImage=%p render=%p begin=%p end=%p drawTex=%p)",
                    f.lowEntry, f.toBytes, f.toImage, f.render, f.begin, f.end, f.drawTex);
        }
    }
    return f;
}

}  // namespace

bool ReadPicture(void* paper, std::vector<uint8_t>& out) {
    out.clear();
    void* const rt = RenderTargetOf(paper);
    const Fns& f = Resolve();
    if (!rt || !f.ok) return false;
    ParamFrame j(f.toBytes);
    if (!j.valid() || j.ParamOffset(L"ByteArray") < 0) return false;
    j.Set<void*>(L"TextureRenderTarget2D", rt);
    j.Set<uint8_t>(L"ImageFormat", kPng);
    j.Set<int32_t>(L"CompressionQuality", 100);
    if (!Call(f.lowEntry, j)) return false;
    const Arr a = j.Get<Arr>(L"ByteArray");
    if (a.data && a.num > 0) out.assign(a.data, a.data + a.num);
    if (a.data) R::EngineFree(a.data);   // the out copy is ours
    return !out.empty();
}

bool DrawPicture(void* paper, const std::vector<uint8_t>& png) {
    void* const rt = RenderTargetOf(paper);
    const Fns& f = Resolve();
    if (!rt || !f.ok || png.empty()) return false;
    ParamFrame img(f.toImage);
    if (!img.valid() || img.ParamOffset(L"ByteArray") < 0 || img.ParamOffset(L"ReturnValue") < 0) return false;
    img.Set<Arr>(L"ByteArray", Arr{const_cast<uint8_t*>(png.data()), static_cast<int32_t>(png.size()), static_cast<int32_t>(png.size())});
    img.Set<uint8_t>(L"ImageFormat", kPng);
    img.Set<int32_t>(L"Index", 0);
    img.Set<int32_t>(L"Length", 0x7FFFFFFF);
    if (!Call(f.lowEntry, img)) return false;
    void* const tex = img.Get<void*>(L"ReturnValue");
    if (!tex || !R::IsLive(tex)) return false;
    struct Context {
        void* target;
        void* drawEvent;
    };
    ParamFrame b(f.begin);
    if (!b.valid()) return false;
    b.Set<void*>(L"WorldContextObject", paper);
    b.Set<void*>(L"TextureRenderTarget", rt);
    if (!Call(f.render, b)) return false;
    void* const canv = b.Get<void*>(L"Canvas");
    const Context ctx = b.Get<Context>(L"Context");
    bool drew = false;
    if (canv && R::IsLive(canv)) {
        ParamFrame d(f.drawTex);
        if (d.valid()) {
            d.Set<void*>(L"RenderTexture", tex);
            d.Set<FVector2D>(L"ScreenPosition", FVector2D{0.f, 0.f});
            d.Set<FVector2D>(L"ScreenSize", FVector2D{kWidth, kHeight});
            d.Set<FVector2D>(L"CoordinatePosition", FVector2D{0.f, 0.f});
            d.Set<FVector2D>(L"CoordinateSize", FVector2D{1.f, 1.f});
            d.Set<FLinearColor>(L"RenderColor", FLinearColor{1.f, 1.f, 1.f, 1.f});
            d.Set<uint8_t>(L"BlendMode", 0);   // opaque: the picture replaces the paper's
            d.Set<float>(L"Rotation", 0.f);
            d.Set<FVector2D>(L"PivotPoint", FVector2D{0.5f, 0.5f});
            drew = Call(canv, d);
        }
    }
    ParamFrame e(f.end);
    if (!e.valid()) return false;
    e.Set<void*>(L"WorldContextObject", paper);
    e.Set<Context>(L"Context", ctx);
    return Call(f.render, e) && drew;
}

}  // namespace ue_wrap::paper_canvas

// ue_wrap/chat/emoji_sheet.cpp -- see ue_wrap/chat/emoji_sheet.h.

#include "ue_wrap/chat/emoji_sheet.h"

#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/data_table.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/world/world_singleton.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <wincodec.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>
#include <vector>

namespace ue_wrap::chat_emoji {
namespace {

namespace R = ue_wrap::reflection;
namespace P = ue_wrap::profile;
using Params = std::vector<R::ParamInfo>;

constexpr const wchar_t* kEmojiTablePath = L"/Game/main/datatables/list_emailEmojis.list_emailEmojis";
constexpr const wchar_t* kEmojiSheetPath = L"/Game/textures/ui/emojiSheet.emojiSheet";
constexpr unsigned kSheetW = 121;
constexpr unsigned kSheetH = 121;
constexpr unsigned kCellPx = 20;

struct TArrayRaw {
    uint8_t* Data;
    int32_t  Num;
    int32_t  Max;
};

struct EmojiCell {
    std::string name;
    unsigned    col = 0;
    unsigned    row = 0;
};

// A load that fails is tried again after a wait that doubles, and after kMaxAttempts the sheet is off
// for the run: a permanent failure (a function the game build lacks, a sheet of another size) must not
// post the whole extraction, two asset loads and two render passes, every frame.
constexpr unsigned kMaxAttempts = 5;
constexpr ULONGLONG kFirstBackoffMs = 2000;  // after attempt k, kFirstBackoffMs << (k - 1)
constexpr ULONGLONG kNotReadyMs = 500;       // the world is not up yet: not an attempt, asked again after this

std::mutex g_mu;
std::shared_ptr<const Atlas> g_atlas;
std::atomic<State> g_state{State::Idle};
std::atomic<ULONGLONG> g_notBefore{0};  // GetTickCount64 time before which no load is posted
std::atomic<unsigned> g_attempts{0};
std::atomic<unsigned> g_extracted{0};
std::atomic<bool> g_forcedFailure{false};

enum class Outcome : uint8_t { Loaded, NotReady, Failed };

std::string WideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = ::WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()),
                                        nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string out(static_cast<size_t>(n), '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()),
                          out.data(), n, nullptr, nullptr);
    return out;
}

uint8_t* FrameBytes(ParamFrame& f) { return static_cast<uint8_t*>(f.data()); }

bool PutParam(ParamFrame& f, const Params& ps, size_t i, const void* src, size_t n) {
    if (i >= ps.size() || !f.data()) return false;
    const R::ParamInfo& p = ps[i];
    if (p.offset < 0 || p.offset + static_cast<int32_t>(n) > f.FrameSize() ||
        static_cast<int32_t>(n) > p.size)
        return false;
    std::memcpy(FrameBytes(f) + p.offset, src, n);
    return true;
}

bool TakeParam(ParamFrame& f, const Params& ps, size_t i, void* dst, size_t n) {
    if (i >= ps.size() || !f.data()) return false;
    const R::ParamInfo& p = ps[i];
    if (p.offset < 0 || p.offset + static_cast<int32_t>(n) > f.FrameSize()) return false;
    std::memcpy(dst, FrameBytes(f) + p.offset, n);
    return true;
}

// Balances this call's CoInitializeEx: S_OK and S_FALSE each added a reference on the thread and are
// released; RPC_E_CHANGED_MODE added none (the thread is already in another apartment), so nothing is.
struct ComScope {
    bool owned;
    ComScope() : owned(false) {
        const HRESULT hr = ::CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        owned = (hr == S_OK || hr == S_FALSE);
    }
    ~ComScope() {
        if (owned) ::CoUninitialize();
    }
    ComScope(const ComScope&) = delete;
    ComScope& operator=(const ComScope&) = delete;
};

bool DecodePngMemoryBgra(const uint8_t* png, size_t len, unsigned expectW, unsigned expectH,
                         std::vector<uint8_t>& outBgra) {
    if (!png || len == 0) return false;
    const ComScope com;
    IWICImagingFactory* fac = nullptr;
    if (FAILED(::CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_PPV_ARGS(&fac))) || !fac)
        return false;

    IWICStream* stream = nullptr;
    IWICBitmapDecoder* dec = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICFormatConverter* conv = nullptr;
    bool ok = false;
    do {
        if (FAILED(fac->CreateStream(&stream)) || !stream) break;
        if (FAILED(stream->InitializeFromMemory(const_cast<BYTE*>(png), static_cast<DWORD>(len))))
            break;
        if (FAILED(fac->CreateDecoderFromStream(stream, nullptr, WICDecodeMetadataCacheOnDemand, &dec)) || !dec)
            break;
        if (FAILED(dec->GetFrame(0, &frame)) || !frame) break;
        if (FAILED(fac->CreateFormatConverter(&conv)) || !conv) break;
        if (FAILED(conv->Initialize(frame, GUID_WICPixelFormat32bppBGRA,
                                    WICBitmapDitherTypeNone, nullptr, 0.0,
                                    WICBitmapPaletteTypeCustom)))
            break;
        UINT w = 0, h = 0;
        if (FAILED(conv->GetSize(&w, &h)) || w != expectW || h != expectH) break;
        outBgra.assign(static_cast<size_t>(w) * h * 4, 0);
        ok = SUCCEEDED(conv->CopyPixels(nullptr, w * 4, static_cast<UINT>(outBgra.size()), outBgra.data()));
    } while (false);

    if (conv) conv->Release();
    if (frame) frame->Release();
    if (dec) dec->Release();
    if (stream) stream->Release();
    fac->Release();
    return ok;
}

// Gives a render target back to the engine when a pass ends, however it ends: the readback has copied
// what it needs by then. KismetRenderingLibrary::ReleaseRenderTarget2D(TextureRenderTarget) is the call the
// game's own Blueprints make for a target they created (an import of prop_signalSender), so a build without
// it does not extract (see Extract), and a release that fails here says so.
struct RenderTargetRelease {
    void* krlCdo;
    void* fn;
    const Params& params;
    void* rt;
    ~RenderTargetRelease() {
        if (!rt) return;
        ParamFrame f(fn);
        if (!f.valid() || !PutParam(f, params, 0, &rt, sizeof(rt)) || !Call(krlCdo, f))
            UE_LOGW("emoji_sheet: ReleaseRenderTarget2D failed; a render target is left to the engine's collector");
    }
};

bool RenderSheetPass(void* worldCtx,
                     void* sheetTex,
                     void* krlCdo,
                     void* fnRelease, const Params& pRelease,
                     void* fnCreate, const Params& pCreate,
                     void* fnClear, const Params& pClear,
                     void* fnBegin, const Params& pBegin,
                     void* fnEnd, const Params& pEnd,
                     void* fnDrawTex, const Params& pDrawTex,
                     void* fnFlush,
                     void* fnReadRaw, const Params& pRaw,
                     void* leCdo, void* fnToBytes, const Params& pBytes,
                     unsigned texW, unsigned texH,
                     const float clearColor[4],
                     std::vector<uint8_t>& outBgra) {
    void* rt = nullptr;
    {
        const uint8_t format = 3;  // RTF_RGBA8_SRGB
        const uint8_t mips = 0;
        const int32_t w = static_cast<int32_t>(texW);
        const int32_t h = static_cast<int32_t>(texH);
        ParamFrame f(fnCreate);
        if (!f.valid() ||
            !PutParam(f, pCreate, 0, &worldCtx, sizeof(worldCtx)) ||
            !PutParam(f, pCreate, 1, &w, sizeof(w)) ||
            !PutParam(f, pCreate, 2, &h, sizeof(h)) ||
            !PutParam(f, pCreate, 3, &format, 1) ||
            !PutParam(f, pCreate, 4, clearColor, sizeof(float) * 4) ||
            !PutParam(f, pCreate, 5, &mips, 1) ||
            !Call(krlCdo, f)) {
            UE_LOGW("emoji_sheet: CreateRenderTarget2D call failed");
            return false;
        }
        rt = f.Get<void*>(L"ReturnValue");
    }
    if (!rt || !R::IsLive(rt)) {
        UE_LOGW("emoji_sheet: CreateRenderTarget2D returned null");
        return false;
    }
    const RenderTargetRelease release{krlCdo, fnRelease, pRelease, rt};

    if (fnClear && pClear.size() >= 3) {
        ParamFrame cf(fnClear);
        if (cf.valid() &&
            PutParam(cf, pClear, 0, &worldCtx, sizeof(worldCtx)) &&
            PutParam(cf, pClear, 1, &rt, sizeof(rt)) &&
            PutParam(cf, pClear, 2, clearColor, sizeof(float) * 4)) {
            if (!Call(krlCdo, cf)) UE_LOGW("emoji_sheet: ClearRenderTarget2D failed");
        }
    }

    void* canvas = nullptr;
    std::vector<uint8_t> drawCtx;
    // Closes the draw begun below; every path out of the pass after the begin goes through it.
    auto endDraw = [&]() {
        ParamFrame ef(fnEnd);
        return ef.valid() && PutParam(ef, pEnd, 0, &worldCtx, sizeof(worldCtx)) &&
               PutParam(ef, pEnd, 1, drawCtx.data(), drawCtx.size()) && Call(krlCdo, ef);
    };
    {
        ParamFrame f(fnBegin);
        if (!f.valid() ||
            !PutParam(f, pBegin, 0, &worldCtx, sizeof(worldCtx)) ||
            !PutParam(f, pBegin, 1, &rt, sizeof(rt)) ||
            !Call(krlCdo, f)) {
            UE_LOGW("emoji_sheet: BeginDrawCanvasToRenderTarget failed");
            return false;
        }
        drawCtx.assign(FrameBytes(f) + pBegin[4].offset,
                       FrameBytes(f) + pBegin[4].offset + pBegin[4].size);
        if (!TakeParam(f, pBegin, 2, &canvas, sizeof(canvas)) || !canvas || !R::IsLive(canvas)) {
            UE_LOGW("emoji_sheet: BeginDrawCanvasToRenderTarget yielded null canvas");
            if (!endDraw()) UE_LOGW("emoji_sheet: EndDrawCanvasToRenderTarget failed after it");
            return false;
        }
    }

    {
        const float origin[2] = {0.f, 0.f};
        const float size[2] = {static_cast<float>(texW), static_cast<float>(texH)};
        const float unit[2] = {1.f, 1.f};
        const float white[4] = {1.f, 1.f, 1.f, 1.f};
        const uint8_t translucent = 2;  // EBlendMode::BLEND_Translucent
        const float rot = 0.f;
        const float pivot[2] = {0.5f, 0.5f};
        ParamFrame f(fnDrawTex);
        if (!f.valid() ||
            !PutParam(f, pDrawTex, 0, &sheetTex, sizeof(sheetTex)) ||
            !PutParam(f, pDrawTex, 1, origin, sizeof(origin)) ||
            !PutParam(f, pDrawTex, 2, size, sizeof(size)) ||
            !PutParam(f, pDrawTex, 3, origin, sizeof(origin)) ||
            !PutParam(f, pDrawTex, 4, unit, sizeof(unit)) ||
            !PutParam(f, pDrawTex, 5, white, sizeof(white)) ||
            !PutParam(f, pDrawTex, 6, &translucent, 1) ||
            !PutParam(f, pDrawTex, 7, &rot, sizeof(rot)) ||
            !PutParam(f, pDrawTex, 8, pivot, sizeof(pivot)) ||
            !Call(canvas, f)) {
            UE_LOGW("emoji_sheet: K2_DrawTexture failed");
            if (!endDraw()) UE_LOGW("emoji_sheet: EndDrawCanvasToRenderTarget failed after it");
            return false;
        }
    }

    if (!endDraw()) {
        UE_LOGW("emoji_sheet: EndDrawCanvasToRenderTarget failed");
        return false;
    }

    if (fnFlush) {
        ParamFrame f(fnFlush);
        if (f.valid()) Call(krlCdo, f);
    }

    const size_t expectPixels = static_cast<size_t>(texW) * texH;
    if (fnReadRaw && pRaw.size() >= 3) {
        ParamFrame f(fnReadRaw);
        TArrayRaw samples{};
        if (f.valid() &&
            PutParam(f, pRaw, 0, &worldCtx, sizeof(worldCtx)) &&
            PutParam(f, pRaw, 1, &rt, sizeof(rt)) &&
            Call(krlCdo, f) &&
            TakeParam(f, pRaw, 2, &samples, sizeof(samples)) &&
            samples.Data && samples.Num >= static_cast<int32_t>(expectPixels)) {
            outBgra.assign(samples.Data, samples.Data + expectPixels * 4u);
            R::EngineFree(samples.Data);
            return true;
        }
        if (samples.Data) R::EngineFree(samples.Data);
    }

    if (leCdo && fnToBytes && pBytes.size() >= 4) {
        const uint8_t pngFmt = 1;
        const int32_t quality = 1;
        ParamFrame f(fnToBytes);
        TArrayRaw pngBytes{};
        if (f.valid() &&
            PutParam(f, pBytes, 0, &rt, sizeof(rt)) &&
            PutParam(f, pBytes, 1, &pngFmt, 1) &&
            PutParam(f, pBytes, 3, &quality, sizeof(quality)) &&
            Call(leCdo, f) &&
            TakeParam(f, pBytes, 2, &pngBytes, sizeof(pngBytes)) &&
            pngBytes.Data && pngBytes.Num > 0) {
            const bool decoded = DecodePngMemoryBgra(
                pngBytes.Data, static_cast<size_t>(pngBytes.Num), texW, texH, outBgra);
            R::EngineFree(pngBytes.Data);
            if (decoded) return true;
        } else if (pngBytes.Data) {
            R::EngineFree(pngBytes.Data);
        }
    }

    UE_LOGW("emoji_sheet: readback failed (readRaw=%p toBytes=%p)", fnReadRaw, fnToBytes);
    return false;
}

// One extraction, on the game thread: the two assets, the two render passes and the atlas. `why` names
// the step a failure stopped at.
Outcome Extract(const char*& why) {
    void* worldCtx = ue_wrap::world_singleton::Gamemode();
    if (!worldCtx) return Outcome::NotReady;

    const unsigned attempt = g_attempts.fetch_add(1, std::memory_order_relaxed) + 1;
    if (g_forcedFailure.load(std::memory_order_relaxed)) {
        why = "failure forced by the developer row chat_emoji_fail";
        return Outcome::Failed;
    }

    void* table = ue_wrap::asset_load::LoadObjectByPath(kEmojiTablePath);
    void* sheetTex = ue_wrap::asset_load::LoadObjectByPath(kEmojiSheetPath);
    if (!table || !sheetTex) {
        why = "the emoji table or the sheet texture did not load";
        return Outcome::Failed;
    }

    void* rowStruct = ue_wrap::data_table::RowStruct(table);
    const int32_t brushOff = rowStruct ? R::FindPropertyOffset(rowStruct, L"Brush") : -1;
    if (brushOff < 0) {
        why = "list_emailEmojis RowStruct has no Brush field";
        return Outcome::Failed;
    }

    std::vector<ue_wrap::data_table::RowRef> rows;
    if (!ue_wrap::data_table::Rows(table, rows, "emoji_sheet") || rows.empty()) {
        why = "the emoji table has no readable rows";
        return Outcome::Failed;
    }

    void* const krl       = R::FindClass(L"KismetRenderingLibrary");
    void* const krlCdo    = R::FindClassDefaultObject(L"KismetRenderingLibrary");
    void* const canvasCls = R::FindClass(L"Canvas");
    void* const le        = R::FindClass(L"LowEntryExtendedStandardLibrary");
    void* const leCdo     = le ? R::FindClassDefaultObject(L"LowEntryExtendedStandardLibrary") : nullptr;

    void* const fnCreate  = krl ? R::FindFunction(krl, L"CreateRenderTarget2D") : nullptr;
    void* const fnClear   = krl ? R::FindFunction(krl, L"ClearRenderTarget2D") : nullptr;
    void* const fnBegin   = krl ? R::FindFunction(krl, L"BeginDrawCanvasToRenderTarget") : nullptr;
    void* const fnEnd     = krl ? R::FindFunction(krl, L"EndDrawCanvasToRenderTarget") : nullptr;
    void* const fnReadRaw = krl ? R::FindFunction(krl, L"ReadRenderTargetRaw") : nullptr;
    void* const fnFlush   = krl ? R::FindFunction(krl, L"FlushRenderingCommands") : nullptr;
    void* const fnDrawTex = canvasCls ? R::FindFunction(canvasCls, L"K2_DrawTexture") : nullptr;
    void* const fnToBytes = le ? R::FindFunction(le, L"TextureRenderTarget2DToBytes") : nullptr;
    void* const fnRelease = krl ? R::FindFunction(krl, L"ReleaseRenderTarget2D") : nullptr;

    if (!krlCdo || !fnCreate || !fnBegin || !fnEnd || !fnDrawTex || (!fnReadRaw && !fnToBytes)) {
        UE_LOGW("emoji_sheet: render functions unavailable (krlCdo=%p create=%p begin=%p end=%p "
                "drawTex=%p readRaw=%p toBytes=%p)",
                krlCdo, fnCreate, fnBegin, fnEnd, fnDrawTex, fnReadRaw, fnToBytes);
        why = "the render functions are not in this game build";
        return Outcome::Failed;
    }
    if (!fnRelease) {
        UE_LOGW("emoji_sheet: ReleaseRenderTarget2D not found");
        why = "ReleaseRenderTarget2D is not in this game build";
        return Outcome::Failed;
    }

    const Params pCreate  = R::FunctionParams(fnCreate);
    const Params pClear   = fnClear ? R::FunctionParams(fnClear) : Params{};
    const Params pBegin   = R::FunctionParams(fnBegin);
    const Params pEnd     = R::FunctionParams(fnEnd);
    const Params pDrawTex = R::FunctionParams(fnDrawTex);
    const Params pRaw     = fnReadRaw ? R::FunctionParams(fnReadRaw) : Params{};
    const Params pBytes   = fnToBytes ? R::FunctionParams(fnToBytes) : Params{};
    const Params pRelease = R::FunctionParams(fnRelease);
    if (pCreate.size() < 6 || pBegin.size() < 5 || pEnd.size() < 2 || pDrawTex.size() < 9 ||
        pRelease.empty()) {
        UE_LOGW("emoji_sheet: unexpected param count");
        why = "a render function's parameters are not what this build declares";
        return Outcome::Failed;
    }

    const float clearBlack[4] = {0.f, 0.f, 0.f, 1.f};
    const float clearWhite[4] = {1.f, 1.f, 1.f, 1.f};
    std::vector<uint8_t> blackPass;
    std::vector<uint8_t> whitePass;
    if (!RenderSheetPass(worldCtx, sheetTex, krlCdo, fnRelease, pRelease, fnCreate, pCreate, fnClear, pClear,
                         fnBegin, pBegin, fnEnd, pEnd, fnDrawTex, pDrawTex, fnFlush,
                         fnReadRaw, pRaw, leCdo, fnToBytes, pBytes, kSheetW, kSheetH,
                         clearBlack, blackPass)) {
        why = "the black render pass failed";
        return Outcome::Failed;
    }
    if (!RenderSheetPass(worldCtx, sheetTex, krlCdo, fnRelease, pRelease, fnCreate, pCreate, fnClear, pClear,
                         fnBegin, pBegin, fnEnd, pEnd, fnDrawTex, pDrawTex, fnFlush,
                         fnReadRaw, pRaw, leCdo, fnToBytes, pBytes, kSheetW, kSheetH,
                         clearWhite, whitePass)) {
        why = "the white render pass failed";
        return Outcome::Failed;
    }

    auto atlas = std::make_shared<Atlas>();
    atlas->width = kSheetW;
    atlas->height = kSheetH;
    atlas->bgra.assign(blackPass.size(), 0);

    for (size_t i = 0; i < blackPass.size(); i += 4) {
        const float bB = static_cast<float>(blackPass[i + 0]) / 255.f;
        const float bG = static_cast<float>(blackPass[i + 1]) / 255.f;
        const float bR = static_cast<float>(blackPass[i + 2]) / 255.f;
        const float wB = static_cast<float>(whitePass[i + 0]) / 255.f;
        const float wG = static_cast<float>(whitePass[i + 1]) / 255.f;
        const float wR = static_cast<float>(whitePass[i + 2]) / 255.f;
        const float diff = ((wR - bR) + (wG - bG) + (wB - bB)) / 3.0f;
        const float a = std::clamp(1.0f - diff, 0.0f, 1.0f);
        if (a > 0.015f) {
            atlas->bgra[i + 0] = static_cast<uint8_t>(std::clamp(bB / a, 0.f, 1.f) * 255.f + 0.5f);
            atlas->bgra[i + 1] = static_cast<uint8_t>(std::clamp(bG / a, 0.f, 1.f) * 255.f + 0.5f);
            atlas->bgra[i + 2] = static_cast<uint8_t>(std::clamp(bR / a, 0.f, 1.f) * 255.f + 0.5f);
            atlas->bgra[i + 3] = static_cast<uint8_t>(a * 255.f + 0.5f);
        }
    }

    const R::FName fnCropX = ue_wrap::fname_utils::StringToFName(L"crop_locationX");
    const R::FName fnCropY = ue_wrap::fname_utils::StringToFName(L"crop_locationY");

    atlas->entries.reserve(rows.size());
    for (const auto& r : rows) {
        void* mat = *reinterpret_cast<void* const*>(
            r.row + brushOff + P::off::FSlateBrush_ResourceObject);
        const std::string name = WideToUtf8(R::ToString(r.key));
        if (!mat || name.empty()) continue;

        float cx = 0.f, cy = 0.f;
        if (!ue_wrap::engine::GetScalarParameterValue(mat, fnCropX, cx) ||
            !ue_wrap::engine::GetScalarParameterValue(mat, fnCropY, cy)) {
            continue;
        }
        const int col = static_cast<int>(std::lround(cx));
        const int row = static_cast<int>(std::lround(cy));
        if (col < 0 || row < 0) continue;
        const unsigned tx = static_cast<unsigned>(col) * kCellPx;
        const unsigned ty = static_cast<unsigned>(row) * kCellPx;
        if (tx + kCellPx > kSheetW || ty + kCellPx > kSheetH) continue;

        bool hasPixels = false;
        for (unsigned y = 0; y < kCellPx && !hasPixels; ++y) {
            for (unsigned x = 0; x < kCellPx; ++x) {
                const uint8_t a = atlas->bgra[(static_cast<size_t>(ty + y) * kSheetW + (tx + x)) * 4 + 3];
                if (a > 12) { hasPixels = true; break; }
            }
        }
        if (!hasPixels) continue;

        Entry e;
        e.name = name;
        e.u0 = static_cast<float>(tx) / static_cast<float>(kSheetW);
        e.v0 = static_cast<float>(ty) / static_cast<float>(kSheetH);
        e.u1 = static_cast<float>(tx + kCellPx) / static_cast<float>(kSheetW);
        e.v1 = static_cast<float>(ty + kCellPx) / static_cast<float>(kSheetH);
        atlas->entries.push_back(std::move(e));
    }

    if (atlas->entries.empty()) {
        why = "the sheet gave no emoji with pixels";
        return Outcome::Failed;
    }
    {
        std::lock_guard<std::mutex> lk(g_mu);
        g_atlas = atlas;
    }
    UE_LOGI("emoji_sheet: extracted %zu VotV emojis directly from %ux%u emojiSheet (attempt %u)",
            atlas->entries.size(), atlas->width, atlas->height, attempt);
    g_extracted.fetch_add(1, std::memory_order_relaxed);
    return Outcome::Loaded;
}

// The posted task: one extraction, then the state its outcome decides.
void LoadOnGameThread() {
    const char* why = "";
    const Outcome o = Extract(why);
    const ULONGLONG now = ::GetTickCount64();
    switch (o) {
    case Outcome::Loaded:
        g_state.store(State::Ready, std::memory_order_release);
        return;
    case Outcome::NotReady:
        g_notBefore.store(now + kNotReadyMs, std::memory_order_relaxed);
        g_state.store(State::Idle, std::memory_order_release);
        return;
    case Outcome::Failed: {
        const unsigned n = g_attempts.load(std::memory_order_relaxed);
        if (n >= kMaxAttempts) {
            UE_LOGW("emoji_sheet: OFF after %u attempts (last: %s); the emoji stay unavailable this run", n, why);
            g_state.store(State::Off, std::memory_order_release);
            return;
        }
        const ULONGLONG wait = kFirstBackoffMs << (n - 1);
        UE_LOGW("emoji_sheet: attempt %u of %u failed (%s); the next is %llu ms away", n, kMaxAttempts, why,
                static_cast<unsigned long long>(wait));
        g_notBefore.store(now + wait, std::memory_order_relaxed);
        g_state.store(State::Idle, std::memory_order_release);
        return;
    }
    }
}

}  // namespace

void RequestLoad() {
    State s = g_state.load(std::memory_order_acquire);
    if (s != State::Idle) return;
    if (::GetTickCount64() < g_notBefore.load(std::memory_order_relaxed)) return;
    if (!g_state.compare_exchange_strong(s, State::Loading, std::memory_order_acq_rel)) return;
    ue_wrap::game_thread::Post(&LoadOnGameThread);
}

State GetState() { return g_state.load(std::memory_order_acquire); }

unsigned LoadAttempts() { return g_attempts.load(std::memory_order_relaxed); }

unsigned LoadsDone() { return g_extracted.load(std::memory_order_relaxed); }

void SetForcedFailure(bool on) { g_forcedFailure.store(on, std::memory_order_relaxed); }

std::shared_ptr<const Atlas> Snapshot() {
    std::lock_guard<std::mutex> lk(g_mu);
    return g_atlas;
}

}  // namespace ue_wrap::chat_emoji

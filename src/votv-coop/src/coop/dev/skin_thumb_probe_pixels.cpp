// coop/dev/skin_thumb_probe_pixels.cpp -- see skin_thumb_probe_pixels.h.

#include "skin_thumb_probe_pixels.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <wincodec.h>

#include <cstdint>
#include <vector>

namespace coop::dev::skin_thumb_probe::detail {
namespace {

// Balances this call's CoInitializeEx: S_OK and S_FALSE each added a reference on the thread and are released;
// RPC_E_CHANGED_MODE added none (the thread is already in another apartment), so nothing is.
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

}  // namespace

bool ReadPixelStats(const std::wstring& path, PixelStats& out) {
    const ComScope com;
    IWICImagingFactory* fac = nullptr;
    if (FAILED(::CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&fac))) || !fac) return false;

    IWICBitmapDecoder* dec = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICFormatConverter* conv = nullptr;
    bool ok = false;
    do {
        if (FAILED(fac->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &dec)) || !dec) break;
        if (FAILED(dec->GetFrame(0, &frame)) || !frame) break;
        if (FAILED(fac->CreateFormatConverter(&conv)) || !conv) break;
        if (FAILED(conv->Initialize(frame, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0.0,
                                    WICBitmapPaletteTypeCustom)))
            break;
        UINT w = 0, h = 0;
        if (FAILED(conv->GetSize(&w, &h)) || w == 0 || h == 0 || w > 4096 || h > 4096) break;
        std::vector<uint8_t> px(static_cast<size_t>(w) * h * 4, 0);
        if (FAILED(conv->CopyPixels(nullptr, w * 4, static_cast<UINT>(px.size()), px.data()))) break;
        double lum = 0.0, alpha = 0.0;
        for (size_t i = 0; i < px.size(); i += 4) {
            lum += 0.114 * px[i] + 0.587 * px[i + 1] + 0.299 * px[i + 2];   // BGRA
            alpha += px[i + 3];
        }
        const double n = static_cast<double>(w) * h;
        out.meanLuminance = lum / n;
        out.meanAlpha = alpha / n;
        ok = true;
    } while (false);

    if (conv) conv->Release();
    if (frame) frame->Release();
    if (dec) dec->Release();
    fac->Release();
    return ok;
}

}  // namespace coop::dev::skin_thumb_probe::detail

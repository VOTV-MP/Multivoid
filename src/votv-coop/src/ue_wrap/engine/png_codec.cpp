// ue_wrap/engine/png_codec.cpp -- see ue_wrap/engine/png_codec.h.

#include "ue_wrap/engine/png_codec.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <wincodec.h>

#include <utility>

#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "windowscodecs.lib")

namespace ue_wrap::png_codec {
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

template <class T>
void Release(T*& p) {
    if (p) p->Release();
    p = nullptr;
}

}  // namespace

bool DecodeBgra(const uint8_t* data, size_t size, int& outWidth, int& outHeight, std::vector<uint8_t>& outBgra) {
    if (!data || size == 0) return false;
    const ComScope com;
    IWICImagingFactory* fac = nullptr;
    if (FAILED(::CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&fac))) || !fac) return false;

    IWICStream* stream = nullptr;
    IWICBitmapDecoder* dec = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICFormatConverter* conv = nullptr;
    bool ok = false;
    do {
        if (FAILED(fac->CreateStream(&stream)) || !stream) break;
        if (FAILED(stream->InitializeFromMemory(const_cast<BYTE*>(data), static_cast<DWORD>(size)))) break;
        if (FAILED(fac->CreateDecoderFromStream(stream, nullptr, WICDecodeMetadataCacheOnDemand, &dec)) || !dec) break;
        if (FAILED(dec->GetFrame(0, &frame)) || !frame) break;
        if (FAILED(fac->CreateFormatConverter(&conv)) || !conv) break;
        if (FAILED(conv->Initialize(frame, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0.0,
                                    WICBitmapPaletteTypeCustom)))
            break;
        UINT w = 0, h = 0;
        if (FAILED(conv->GetSize(&w, &h)) || w == 0 || h == 0 || w > static_cast<UINT>(kMaxSide) || h > static_cast<UINT>(kMaxSide)) break;
        std::vector<uint8_t> px(static_cast<size_t>(w) * h * 4, 0);
        if (FAILED(conv->CopyPixels(nullptr, w * 4, static_cast<UINT>(px.size()), px.data()))) break;
        outWidth = static_cast<int>(w);
        outHeight = static_cast<int>(h);
        outBgra = std::move(px);
        ok = true;
    } while (false);

    Release(conv);
    Release(frame);
    Release(dec);
    Release(stream);
    Release(fac);
    return ok;
}

bool EncodePng(const uint8_t* bgra, int width, int height, std::vector<uint8_t>& outPng) {
    if (!bgra || width <= 0 || height <= 0 || width > kMaxSide || height > kMaxSide) return false;
    const ComScope com;
    IWICImagingFactory* fac = nullptr;
    if (FAILED(::CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&fac))) || !fac) return false;

    IStream* mem = nullptr;
    IWICBitmapEncoder* enc = nullptr;
    IWICBitmapFrameEncode* frame = nullptr;
    IPropertyBag2* props = nullptr;
    bool ok = false;
    do {
        if (FAILED(::CreateStreamOnHGlobal(nullptr, TRUE, &mem)) || !mem) break;
        if (FAILED(fac->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc)) || !enc) break;
        if (FAILED(enc->Initialize(mem, WICBitmapEncoderNoCache))) break;
        if (FAILED(enc->CreateNewFrame(&frame, &props)) || !frame) break;
        if (FAILED(frame->Initialize(props))) break;
        if (FAILED(frame->SetSize(static_cast<UINT>(width), static_cast<UINT>(height)))) break;
        WICPixelFormatGUID format = GUID_WICPixelFormat32bppBGRA;
        if (FAILED(frame->SetPixelFormat(&format)) || format != GUID_WICPixelFormat32bppBGRA) break;
        const UINT stride = static_cast<UINT>(width) * 4;
        const UINT bytes = stride * static_cast<UINT>(height);
        if (FAILED(frame->WritePixels(static_cast<UINT>(height), stride, bytes, const_cast<BYTE*>(bgra)))) break;
        if (FAILED(frame->Commit()) || FAILED(enc->Commit())) break;

        STATSTG stat{};
        if (FAILED(mem->Stat(&stat, STATFLAG_NONAME)) || stat.cbSize.QuadPart <= 0) break;
        HGLOBAL global = nullptr;
        if (FAILED(::GetHGlobalFromStream(mem, &global)) || !global) break;
        const void* const src = ::GlobalLock(global);
        if (!src) break;
        outPng.assign(static_cast<const uint8_t*>(src), static_cast<const uint8_t*>(src) + static_cast<size_t>(stat.cbSize.QuadPart));
        ::GlobalUnlock(global);
        ok = true;
    } while (false);

    Release(props);
    Release(frame);
    Release(enc);
    Release(mem);
    Release(fac);
    return ok;
}

}  // namespace ue_wrap::png_codec

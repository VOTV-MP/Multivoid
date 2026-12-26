// coop/voice/noise_model.cpp -- the noise suppressor's weights, embedded in this DLL (coop/voice/noise_suppressor.h).

#include "coop/voice/noise_suppressor.h"

#include <windows.h>

namespace coop::voice {

bool EmbeddedNoiseModel(const void*& weights, size_t& size) {
    HMODULE self = nullptr;
    ::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                         reinterpret_cast<LPCWSTR>(&EmbeddedNoiseModel), &self);
    HRSRC res = self ? ::FindResourceW(self, L"NOISE_MODEL", reinterpret_cast<LPCWSTR>(RT_RCDATA)) : nullptr;
    HGLOBAL glob = res ? ::LoadResource(self, res) : nullptr;
    weights = glob ? ::LockResource(glob) : nullptr;   // the image's own bytes: nothing to free
    size = weights ? ::SizeofResource(self, res) : 0;
    return size != 0;
}

}  // namespace coop::voice

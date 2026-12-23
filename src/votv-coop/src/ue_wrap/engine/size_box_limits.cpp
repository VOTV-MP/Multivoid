// ue_wrap/engine/size_box_limits.cpp -- see ue_wrap/engine/size_box_limits.h.

#include "ue_wrap/engine/size_box_limits.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"

namespace ue_wrap::umg {
namespace {

namespace R = reflection;

struct Setter {
    const wchar_t* fn;
    const wchar_t* param;
    void*          ptr;
    bool           tried;
};

bool Set(Setter& s, void* box, float value) {
    if (!box) return false;
    if (!s.tried) {
        s.tried = true;
        void* const cls = R::FindClass(L"SizeBox");
        s.ptr = cls ? R::FindFunction(cls, s.fn) : nullptr;
        if (!s.ptr) UE_LOGE("size_box_limits: SizeBox::%ls does not resolve -- the bound is not applied", s.fn);
    }
    if (!s.ptr) return false;
    ParamFrame f(s.ptr);
    return f.Set<float>(s.param, value) && Call(box, f);
}

Setter g_minWidth{L"SetMinDesiredWidth", L"InMinDesiredWidth", nullptr, false};
Setter g_minHeight{L"SetMinDesiredHeight", L"InMinDesiredHeight", nullptr, false};
Setter g_maxHeight{L"SetMaxDesiredHeight", L"InMaxDesiredHeight", nullptr, false};

}  // namespace

bool SetSizeBoxMinWidth(void* sizeBox, float width) { return Set(g_minWidth, sizeBox, width); }
bool SetSizeBoxMinHeight(void* sizeBox, float height) { return Set(g_minHeight, sizeBox, height); }
bool SetSizeBoxMaxHeight(void* sizeBox, float height) { return Set(g_maxHeight, sizeBox, height); }

}  // namespace ue_wrap::umg

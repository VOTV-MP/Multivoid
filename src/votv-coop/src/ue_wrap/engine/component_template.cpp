// ue_wrap/engine/component_template.cpp -- see ue_wrap/engine/component_template.h.

#include "ue_wrap/engine/component_template.h"

#include "ue_wrap/core/log.h"

#include <cstdint>

namespace ue_wrap::component_template {

namespace R = ue_wrap::reflection;

void* Find(void* contextObject, const R::FName& name) {
    static int32_t s_off = -1;
    static void* s_bpgc = nullptr;   // the class object of Blueprint classes, whose property the offset is
    static bool s_said = false;
    constexpr int32_t kMaxTemplates = 4096;
    void* cls = contextObject ? R::ClassOf(contextObject) : nullptr;
    for (int hop = 0; cls && hop < 16; ++hop, cls = R::SuperStructOf(cls)) {
        void* const kind = R::ClassOf(cls);
        if (!s_bpgc) {
            const int32_t off = kind ? R::FindPropertyOffset(kind, L"ComponentTemplates") : -1;
            if (off < 0) continue;   // a native class: no templates of its own
            s_off = off;
            s_bpgc = kind;
        }
        if (kind != s_bpgc) continue;
        void** const data = *reinterpret_cast<void** const*>(static_cast<const uint8_t*>(cls) + s_off);
        const int32_t num = *reinterpret_cast<const int32_t*>(static_cast<const uint8_t*>(cls) + s_off + sizeof(void*));
        for (int32_t i = 0; data && i < num && i < kMaxTemplates; ++i) {
            void* const t = data[i];
            if (!t || !R::IsLive(t)) continue;
            const R::FName& n = R::NameOf(t);
            if (n.ComparisonIndex == name.ComparisonIndex && n.Number == name.Number) return t;
        }
    }
    if (!s_bpgc && !s_said && contextObject) {
        s_said = true;
        UE_LOGW("component_template: no Blueprint class on %ls's chain reflects ComponentTemplates -- no template is found",
                R::ClassNameOf(contextObject).c_str());
    }
    return nullptr;
}

}  // namespace ue_wrap::component_template

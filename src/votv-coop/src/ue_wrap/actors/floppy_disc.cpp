// ue_wrap/actors/floppy_disc.cpp -- see ue_wrap/actors/floppy_disc.h. Offsets resolved live via
// reflection; the Alpha 0.9.0-n fallbacks come from the CXX header dump.

#include "ue_wrap/actors/floppy_disc.h"

#include "ue_wrap/core/class_ready.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"

namespace ue_wrap::floppy_disc {
namespace {

namespace R = reflection;

using field_io::ReadFStringArrayField;
using field_io::WriteFStringArrayField;

// All of it is the class's: set when prop_floppyDisc_C is ready, dropped when it is unlisted (class_ready).
void*   g_cls          = nullptr;  // prop_floppyDisc_C
int32_t g_offData      = -1;
int32_t g_offReadWrites = -1;
int32_t g_defaultReadWrites = -1;  // the class default, read from the default object on the first ask of a listing
class_ready::Group* g_group = nullptr;

bool OnReady(void*, void* const* classes) {
    void* const cls = classes[0];
    g_offData       = R::FindPropertyOffset(cls, L"Data");
    g_offReadWrites = R::FindPropertyOffset(cls, L"readWrites");
    if (g_offData < 0)       { UE_LOGW("floppy_disc: data offset -- fallback 0x368");       g_offData = 0x368; }
    if (g_offReadWrites < 0) { UE_LOGW("floppy_disc: readWrites offset -- fallback 0x37C"); g_offReadWrites = 0x37C; }
    g_cls = cls;
    UE_LOGI("floppy_disc: resolved (data=0x%X readWrites=0x%X)", g_offData, g_offReadWrites);
    return true;
}

void OnGone(void*) {
    g_cls = nullptr;
    g_offData = g_offReadWrites = g_defaultReadWrites = -1;
}

}  // namespace

bool EnsureResolved() {
    if (!g_group) {
        static const wchar_t* const kNames[] = {L"prop_floppyDisc_C"};
        g_group = class_ready::Watch(kNames, 1, &OnReady, &OnGone, nullptr);
    }
    return class_ready::IsReady(g_group);
}

bool IsDiscClass(void* cls) {
    if (!cls || !EnsureResolved()) return false;
    if (cls == g_cls) return true;
    void* base[1] = { g_cls };
    return R::IsDescendantOfAny(cls, base, 1);
}

bool ReadDiscContent(void* discActor, DiscContent& out) {
    if (!discActor || !EnsureResolved()) return false;
    const uint8_t* p = reinterpret_cast<const uint8_t*>(discActor);
    out.readWrites = *reinterpret_cast<const int32_t*>(p + g_offReadWrites);
    out.data       = ReadFStringArrayField(discActor, g_offData);
    return true;
}

bool ReadDefaultReadWrites(int32_t& out) {
    if (!EnsureResolved()) return false;
    if (g_defaultReadWrites < 0) {
        // The default object is an instance, so it keeps its own ask (a miss answers false and the caller asks again).
        void* cdo = object_index::DefaultObjectOf(g_cls);
        if (!cdo) return false;
        g_defaultReadWrites = *reinterpret_cast<const int32_t*>(reinterpret_cast<const uint8_t*>(cdo) + g_offReadWrites);
    }
    out = g_defaultReadWrites;
    return true;
}

bool DiscLeafOk(const save_record::SaveRecord& r, int32_t maxReadWrites, const char** why) {
    if (r.ints.empty() || r.ints[0].empty()) {
        if (why) *why = "record has no readWrites";
        return false;
    }
    if (r.ints[0][0] < 0 || r.ints[0][0] > maxReadWrites) {
        if (why) *why = "record readWrites is past what a disc holds";
        return false;
    }
    if (r.strings.empty()) {
        if (why) *why = "record has no data array";
        return false;
    }
    return true;
}

bool WriteDiscContent(void* discActor, const DiscContent& in) {
    if (!discActor || !EnsureResolved()) return false;
    uint8_t* p = reinterpret_cast<uint8_t*>(discActor);
    *reinterpret_cast<int32_t*>(p + g_offReadWrites) = in.readWrites;
    return WriteFStringArrayField(discActor, g_offData, in.data);
}

}  // namespace ue_wrap::floppy_disc

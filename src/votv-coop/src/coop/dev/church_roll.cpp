// coop/dev/church_roll.cpp -- see coop/dev/church_roll.h.

#include "coop/dev/church_roll.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/world/world_singleton.h"

#include <cstdint>

namespace coop::dev::church_roll {
namespace {

namespace OI = ue_wrap::object_index;
namespace R  = ue_wrap::reflection;

bool ReadFlag(void* obj, const wchar_t* name, bool& out) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!R::FindBoolProperty(R::ClassOf(obj), name, off, mask)) return false;
    out = (*(static_cast<uint8_t*>(obj) + off) & mask) != 0;
    return true;
}

bool WriteFlag(void* obj, const wchar_t* name, bool value) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!R::FindBoolProperty(R::ClassOf(obj), name, off, mask)) return false;
    uint8_t& byte = *(static_cast<uint8_t*>(obj) + off);
    byte = value ? static_cast<uint8_t>(byte | mask) : static_cast<uint8_t>(byte & ~mask);
    return true;
}

}  // namespace

void* Church() { return ue_wrap::world_singleton::Find(L"outsideChurch_C"); }

bool ReadStorm(void* church, bool& superstorm, bool& angry) {
    return ReadFlag(church, L"superstorm", superstorm) && ReadFlag(church, L"angry", angry);
}

bool RollInStorm(void* church) {
    void* const fn = R::FindDispatchFunctionCached(R::ClassOf(church), L"fireLightningAtPlayer");
    bool was = false;
    if (!fn || !ReadFlag(church, L"superstorm", was) || !WriteFlag(church, L"superstorm", true)) return false;
    ue_wrap::ParamFrame f(fn);
    const bool called = ue_wrap::Call(church, f);
    WriteFlag(church, L"superstorm", was);
    return called;
}

int CountAnalyzers() {
    OI::DrainAll();
    void* const cls = OI::ClassByName(L"lightningHeightAnalyzer_C");
    int n = 0;
    if (cls)
        OI::ForEachInstance(cls, [](void* ctx, void* o, int32_t) {
            if (R::IsLive(o) && !R::NameStartsWith(R::NameOf(o), L"Default__")) ++*static_cast<int*>(ctx);
        }, &n);
    return n;
}

}  // namespace coop::dev::church_roll

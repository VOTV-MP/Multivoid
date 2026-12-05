// coop/building/building_laid.cpp -- see coop/building/building_laid.h.

#include "coop/building/building_laid.h"

#include "coop/dev/building_laid_drill.h"
#include "coop/props/prop_key_index.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/world/keyed_objects.h"

#include <cstring>
#include <cwchar>

namespace coop::building_laid {
namespace {

namespace R = ue_wrap::reflection;

bool ReadFlag(void* obj, const wchar_t* name, bool& out) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!obj || !R::FindBoolProperty(R::ClassOf(obj), name, off, mask) || off < 0) return false;
    out = (static_cast<const uint8_t*>(obj)[off] & mask) != 0;
    return true;
}

void WriteFlag(void* obj, const wchar_t* name, bool v) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!obj || !R::FindBoolProperty(R::ClassOf(obj), name, off, mask) || off < 0) return;
    uint8_t& b = static_cast<uint8_t*>(obj)[off];
    b = v ? static_cast<uint8_t>(b | mask) : static_cast<uint8_t>(b & ~mask);
}

// The actor a key names in this world: a keyed prop, then whatever the game's own map holds.
void* ByKey(const std::wstring& key) {
    if (key.empty() || key == L"None") return nullptr;
    if (void* p = coop::prop_key_index::Find(key)) return p;
    void* const a = ue_wrap::keyed_objects::Available() ? ue_wrap::keyed_objects::Resolve(key.c_str()) : nullptr;
    return a && R::IsLive(a) ? a : nullptr;
}

}  // namespace

Kind KindOfName(const std::wstring& cls) {
    const wchar_t* const c = cls.c_str();
    if (_wcsicmp(c, L"rug_C") == 0 || _wcsicmp(c, L"rug_c_C") == 0) return Kind::Rug;
    if (_wcsicmp(c, L"sticker_C") == 0) return Kind::Sticker;
    if (_wcsicmp(c, L"xmaslight_C") == 0) return Kind::Lights;
    if (_wcsicmp(c, L"faucet_C") == 0) return Kind::Faucet;
    if (_wcsicmp(c, L"candle_C") == 0) return Kind::Candle;
    return Kind::None;
}

Kept Before(void* actor, Kind kind) {
    Kept k;
    if (kind == Kind::Lights) ReadFlag(actor, L"fin", k.skip);
    if (kind == Kind::Faucet) {
        ReadFlag(actor, L"active", k.tap);
        const int32_t off = R::FindPropertyOffset(R::ClassOf(actor), L"hose_key");
        if (off >= 0) {
            std::memcpy(&k.hoseKey, static_cast<const uint8_t*>(actor) + off, sizeof(k.hoseKey));
            k.keyed = true;
        }
    }
    return k;
}

void After(void* actor, Kind kind, const ue_wrap::save_record::SaveRecord& rec, const Kept& kept) {
    switch (kind) {
    case Kind::Rug: {
        void* const fn = R::FindDispatchFunctionCached(R::ClassOf(actor), L"setSkin");
        if (fn) R::CallFunction(actor, fn, nullptr);
        return;
    }
    case Kind::Sticker: {
        // The save's own load sticks a sticker to the actor its key names; a copy built from the wire is stuck here.
        void* const surface = !rec.names.empty() && !rec.names[0].empty() ? ByKey(rec.names[0][0]) : nullptr;
        void* parent = nullptr;
        if (surface && !(ue_wrap::engine::GetAttachParentActor(actor, parent) && parent == surface))
            ue_wrap::engine::AttachActorToActorKeepWorld(actor, surface, false);
        return;
    }
    case Kind::Faucet: {
        WriteFlag(actor, L"active", kept.tap);
        const int32_t off = kept.keyed ? R::FindPropertyOffset(R::ClassOf(actor), L"hose_key") : -1;
        if (off >= 0) std::memcpy(static_cast<uint8_t*>(actor) + off, &kept.hoseKey, sizeof(kept.hoseKey));
        return;
    }
    default:
        return;
    }
}

void KeyIfNone(void* actor) {
    if (KindOfName(R::ToString(R::NameOf(R::ClassOf(actor)))) == Kind::None) return;
    const int32_t off = R::FindPropertyOffset(R::ClassOf(actor), L"Key");
    if (off < 0) return;
    const std::wstring key = R::ToString(*reinterpret_cast<const R::FName*>(static_cast<const uint8_t*>(actor) + off));
    if (!key.empty() && key != L"None") return;
    void* const fn = R::FindDispatchFunctionCached(R::ClassOf(actor), L"getData");
    ue_wrap::save_record::SaveRecord rec;
    if (fn) ue_wrap::save_record::CaptureRecordVia(actor, fn, rec);
}

bool Silenced(const std::wstring& cls) {
    return KindOfName(cls) != Kind::None && coop::dev::building_laid_drill::FamilyOff();
}

bool Unfinished(void* actor) {
    bool fin = true;
    return KindOfName(R::ToString(R::NameOf(R::ClassOf(actor)))) == Kind::Lights && ReadFlag(actor, L"fin", fin) && !fin;
}

}  // namespace coop::building_laid

// ue_wrap/actors/ground_hose.cpp -- see ue_wrap/actors/ground_hose.h.
// Adapted from Watchers of the Void (ElvardFIC/WatchersOfTheVoid, MIT); see THIRD-PARTY-NOTICES.md.

#include "ue_wrap/actors/ground_hose.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"

#include <cstdint>
#include <cstring>

namespace ue_wrap::ground_hose {
namespace {

namespace R = reflection;
namespace SR = save_record;

// Each field is looked up once per class object (R::InstanceOffset), so a read is a cached offset and a copy. One cache
// per (class, field): a cache asked of two classes in turn would look the offset up each time.
R::InstanceOffset g_hoseKey{L"Key"};
R::InstanceOffset g_faucetKey{L"Key"};
R::InstanceOffset g_hoseFaucet{L"faucet"};
R::InstanceOffset g_hoseSprinkler{L"sprinkler"};
R::InstanceOffset g_faucetHose{L"hose"};
R::InstanceOffset g_sprinklerHose{L"hose"};
R::InstanceOffset g_faucetConnect{L"connect"};

template <class T>
bool ReadAt(void* obj, R::InstanceOffset& field, T& out) {
    const int32_t off = obj ? field.Of(obj) : -1;
    if (off < 0) return false;
    std::memcpy(&out, static_cast<const uint8_t*>(obj) + off, sizeof(out));
    return true;
}

template <class T>
bool WriteAt(void* obj, R::InstanceOffset& field, const T& v) {
    const int32_t off = obj ? field.Of(obj) : -1;
    if (off < 0) return false;
    std::memcpy(static_cast<uint8_t*>(obj) + off, &v, sizeof(v));
    return true;
}

void* LiveObj(void* obj, R::InstanceOffset& field) {
    void* v = nullptr;
    return ReadAt(obj, field, v) && v && R::IsLive(v) ? v : nullptr;
}

bool CallNoArgs(void* obj, const wchar_t* name) {
    void* fn = obj ? R::FindDispatchFunctionCached(R::ClassOf(obj), name) : nullptr;
    if (!fn) return false;
    ParamFrame f(fn);
    return f.valid() && Call(obj, f);
}

std::wstring SaveKey(void* actor, R::InstanceOffset& field) {
    R::FName key{};
    return ReadAt(actor, field, key) ? R::ToString(key) : std::wstring();
}

bool Default(void* obj) { return R::NameStartsWith(R::NameOf(obj), L"Default__"); }

}  // namespace

void* HoseClass() { return object_index::ClassByName(L"groundHose_C"); }

void* LoadHoseClass() {
    if (void* cls = HoseClass()) return cls;
    // The name is fixed here, in no record or message, so the load is of the game's own class, as for any class a fixed
    // table names (class_resolve::Load).
    const class_resolve::Resolved r =
        class_resolve::ResolveClass(L"groundHose_C", class_resolve::AnyFamily(), class_resolve::Load::Immediate);
    return r.state == class_resolve::ClassState::Found ? r.cls : nullptr;
}

void ListHoses(std::vector<void*>& out) {
    out.clear();
    void* cls = HoseClass();
    if (!cls) return;
    object_index::ForEachInstance(cls, [](void* ctx, void* obj, int32_t) {
        if (R::IsLive(obj) && !Default(obj)) static_cast<std::vector<void*>*>(ctx)->push_back(obj);
    }, &out);
}

bool IsLaying(void* hose) { return engine::IsActorTickEnabled(hose); }

std::wstring KeyOf(void* hose) { return SaveKey(hose, g_hoseKey); }

void* FaucetOf(void* hose) { return LiveObj(hose, g_hoseFaucet); }
void* SprinklerOf(void* hose) { return LiveObj(hose, g_hoseSprinkler); }

bool Capture(void* hose, SR::SaveRecord& out) {
    void* fn = hose ? R::FindDispatchFunctionCached(R::ClassOf(hose), L"getData") : nullptr;
    if (!fn || !SR::CaptureRecordVia(hose, fn, out)) return false;
    // getData refreshes a key only from a tied end, so an end cut since keeps its old key: the record says None.
    if (!out.names.empty() && out.names[0].size() == 2) {
        if (!FaucetOf(hose)) out.names[0][0] = L"None";
        if (!SprinklerOf(hose)) out.names[0][1] = L"None";
    }
    return true;
}

void* FindFaucet(const std::wstring& key) {
    void* cls = object_index::ClassByName(L"faucet_C");
    if (!cls || key.empty() || key == L"None") return nullptr;
    struct Find {
        const std::wstring* key;
        void* found;
    } find{&key, nullptr};
    object_index::ForEachInstance(cls, [](void* ctx, void* obj, int32_t) {
        auto* f = static_cast<Find*>(ctx);
        if (!f->found && R::IsLive(obj) && !Default(obj) && SaveKey(obj, g_faucetKey) == *f->key) f->found = obj;
    }, &find);
    return find.found;
}

void* Spawn(const FVector& loc) {
    void* cls = HoseClass();
    if (!cls) return nullptr;
    void* actor = engine::BeginDeferredSpawn(cls, loc, {});
    if (!actor) return nullptr;
    if (!engine::FinishDeferredSpawn(actor, loc, {})) {
        engine::DestroyActor(actor);
        return nullptr;
    }
    return actor;
}

bool Apply(void* hose, const SR::SaveRecord& r, void* faucet, void* sprinkler, SR::ClassLoad load) {
    void* loadFn = hose ? R::FindDispatchFunctionCached(R::ClassOf(hose), L"loadData") : nullptr;
    if (!loadFn || !SR::ApplyRecordVia(hose, loadFn, r, load)) return false;
    void* had = SprinklerOf(hose);
    if (had && had != sprinkler) CallDetachSprinkler(hose);
    WriteAt(hose, g_hoseFaucet, faucet);
    if (faucet) WriteAt(faucet, g_faucetHose, hose);
    if (sprinkler) {
        WriteAt(hose, g_hoseSprinkler, sprinkler);
        WriteAt(sprinkler, g_sprinklerHose, hose);
    }
    // Finish: the tick off, the meshes built from the points, collision on and the faucet refreshed, which refreshes
    // the sprinkler through the hose.
    return CallNoArgs(hose, L"Finish");
}

bool CallDetachSprinkler(void* hose) { return CallNoArgs(hose, L"detachSprinkler"); }

void* FaucetHose(void* faucet) { return LiveObj(faucet, g_faucetHose); }
void* SprinklerHose(void* sprinkler) { return LiveObj(sprinkler, g_sprinklerHose); }

bool IsSprinkler(void* actor) {
    static void* s_cls = nullptr;
    static uint64_t s_listing = 0;
    // The class pointer is kept while the index lists the same class object under it; a class unloaded and loaded again
    // answers another listing id, and the name is asked again.
    if (!s_cls || object_index::ClassListingId(s_cls) != s_listing) {
        s_cls = object_index::ClassByName(L"prop_sprinkler_C");
        s_listing = s_cls ? object_index::ClassListingId(s_cls) : 0;
    }
    return actor && s_cls && R::ClassOf(actor) == s_cls;
}

bool FaucetConnector(void* faucet, FVector& out) {
    void* connect = LiveObj(faucet, g_faucetConnect);
    return connect && engine::TryGetComponentLocation(connect, out);
}

bool RecordKeys(const SR::SaveRecord& r, std::wstring& faucetKey, std::wstring& sprinklerKey) {
    if (r.names.empty() || r.names[0].size() != 2) return false;
    faucetKey = r.names[0][0];
    sprinklerKey = r.names[0][1];
    return true;
}

}  // namespace ue_wrap::ground_hose

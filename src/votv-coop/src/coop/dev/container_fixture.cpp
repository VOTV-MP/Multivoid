// coop/dev/container_fixture.cpp -- see coop/dev/container_fixture.h.

#include "coop/dev/container_fixture.h"

#include "coop/dev/container_route_census.h"
#include "coop/props/container_slice_wire.h"
#include "ue_wrap/actors/container_inventory.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

#include <vector>

namespace coop::dev::container_fixture {
namespace {

namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace ci = ue_wrap::container_inventory;
namespace cw = coop::props::container_slice_wire;

}  // namespace

Spawned Spawn(const wchar_t* path, const ue_wrap::FVector& at, void*& out) {
    out = nullptr;
    void* cls = ue_wrap::asset_load::LoadObjectByPath(path);
    if (!cls) return Spawned::NoClass;
    void* actor = E::SpawnActor(cls, at);
    if (!actor || !ci::IsContainer(actor)) return Spawned::NotContainer;
    out = actor;
    return Spawned::Ok;
}

bool SlotBound(void* container) {
    void* inv = container ? ci::InventoryOf(container) : nullptr;
    return inv && ci::ContentsSlot(inv);
}

bool AddObject(void* container, void* item) {
    void* inv = ci::InventoryOf(container);
    void* fn = inv ? R::FindDispatchFunctionCached(R::ClassOf(inv), L"addObject") : nullptr;
    ue_wrap::ParamFrame f(fn);
    if (!fn || !f.valid() || !f.Set<void*>(L"actor", item) || !f.Set<int32_t>(L"insertIndex1", -1) ||
        !ue_wrap::Call(inv, f))
        return false;
    return f.Get<bool>(L"return");
}

bool TakeRecord(void* container) {
    void* inv = ci::InventoryOf(container);
    void* fn = inv ? R::FindDispatchFunctionCached(R::ClassOf(inv), L"takeObj") : nullptr;
    ue_wrap::ParamFrame f(fn);
    if (!fn || !f.valid() || !f.Set<int32_t>(L"index", 0) || !f.Set<bool>(L"removeVol", false) || !ue_wrap::Call(inv, f))
        return false;
    return f.Get<bool>(L"return");
}

int Fill(void* container, void* itemCls, int count) {
    ue_wrap::FVector put{};
    if (!itemCls || !E::TryGetActorLocation(container, put)) return -1;
    coop::dev::container_route_census::Quiet quiet;   // a fixture's fill is no route the census counts
    int added = 0;
    for (int i = 0; i < count; ++i) {
        void* item = E::SpawnActor(itemCls, {put.X, put.Y, put.Z + 60.f + 30.f * i});
        if (item && AddObject(container, item)) {
            ++added;
            E::DestroyActor(item);
        }
    }
    return added;
}

bool Contents(void* container, size_t* count, uint64_t* digest) {
    void* inv = container ? ci::InventoryOf(container) : nullptr;
    std::vector<ue_wrap::save_record::SaveRecord> recs;
    if (!inv || !ci::ReadContents(inv, recs, cw::kMaxRecords)) return false;
    *count = recs.size();
    *digest = cw::RecordsHash(0, recs);
    return true;
}

}  // namespace coop::dev::container_fixture

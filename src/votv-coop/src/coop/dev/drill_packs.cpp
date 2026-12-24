// coop/dev/drill_packs.cpp -- see coop/dev/drill_packs.h.

#include "coop/dev/drill_packs.h"

#include "coop/dev/container_fixture.h"
#include "coop/dev/container_route_census.h"
#include "coop/dev/director/input_stub.h"
#include "coop/element/registry.h"

#include "ue_wrap/actors/container_inventory.h"
#include "ue_wrap/actors/container_view.h"
#include "ue_wrap/actors/prop_use.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"

#include <algorithm>
#include <cstdio>
#include <utility>

namespace coop::dev::drill_packs {
namespace {

namespace E  = ue_wrap::engine;
namespace SR = ue_wrap::save_record;
namespace ci = ue_wrap::container_inventory;
namespace CF = coop::dev::container_fixture;

}  // namespace

uint32_t EidOf(void* actor) {
    const auto eid = coop::element::Registry::Get().EidForActor(actor);
    return eid == coop::element::kInvalidId ? 0u : static_cast<uint32_t>(eid);
}

std::wstring Tree(const std::vector<SR::SaveRecord>& recs) {
    std::vector<std::pair<std::wstring, int>> kinds;
    for (const auto& r : recs) {
        std::wstring k = r.className;
        if (r.nestedCarried) k += L"{" + Tree(r.nested) + L"}";
        const auto it = std::find_if(kinds.begin(), kinds.end(), [&k](const auto& v) { return v.first == k; });
        if (it == kinds.end()) kinds.emplace_back(std::move(k), 1);
        else ++it->second;
    }
    std::wstring out;
    for (const auto& k : kinds) {
        if (!out.empty()) out += L", ";
        out += std::to_wstring(k.second) + L"x " + k.first;
    }
    return out.empty() ? std::wstring(L"nothing") : out;
}

ue_wrap::FVector SpotBefore(const ue_wrap::FVector& at, const ue_wrap::FVector& fwd, float ahead, float side, float up) {
    return {at.X + fwd.X * ahead + fwd.Y * side, at.Y + fwd.Y * ahead - fwd.X * side, at.Z + up};
}

bool PressOption(void* player, void* pack, uint8_t option) {
    ue_wrap::FVector at{};
    E::TryGetActorLocation(pack, at);
    return ue_wrap::prop_use::CallActionOptionIndex(pack, player, nullptr, at, option, nullptr);
}

bool PressWithRun(void* player, void* pack, const char*& why) {
    static coop::director::InputStub down{L"InpActEvt_run_K2Node_InputActionEvent_8"};
    static coop::director::InputStub up{L"InpActEvt_run_K2Node_InputActionEvent_9"};
    if (!coop::director::PressInputEvent(player, down)) { why = "the run key's input event did not run"; return false; }
    bool run = false;
    E::ReadInputRun(player, run);
    const bool ran = run && PressOption(player, pack, kOptionOpen);
    coop::director::PressInputEvent(player, up);
    if (!run) why = "the run key did not set input_run";
    else if (!ran) why = "the pack's option did not run";
    return ran;
}

FillStep FillOwnList(ListFill& fill, int perCall, int cap, const char* tag) {
    void* own = ue_wrap::container_view::OwnInventory();
    void* boxCls = ue_wrap::asset_load::LoadObjectByPath(kBoxPath);
    ue_wrap::FVector at{};
    if (!own || !boxCls || !E::TryGetActorLocation(own, at)) {
        std::snprintf(fill.why, sizeof(fill.why), "the player's own inventory or the gem box class is missing");
        return FillStep::Failed;
    }
    for (int i = 0; i < perCall; ++i) {
        ci::PutTerms before{}, after{};
        if (!ci::ReadPutTerms(own, before)) {
            std::snprintf(fill.why, sizeof(fill.why), "the inventory's volume does not read");
            return FillStep::Failed;
        }
        bool took = false;
        {
            coop::dev::container_route_census::Quiet quiet;
            void* box = E::SpawnActor(boxCls, {at.X, at.Y, at.Z + 200.f});
            if (!box) {
                std::snprintf(fill.why, sizeof(fill.why), "a gem box did not spawn");
                return FillStep::Failed;
            }
            took = CF::AddObject(own, box);
            E::DestroyActor(box);
        }
        if (!ci::ReadPutTerms(own, after)) {
            std::snprintf(fill.why, sizeof(fill.why), "the inventory's volume does not read");
            return FillStep::Failed;
        }
        if (took) {
            fill.boxVol = after.currVol - before.currVol;
            if (++fill.boxes % 20 == 0)
                UE_LOGI("%s filling: %d gem boxes, volume %.0f of %.0f", tag, fill.boxes, after.currVol, after.maxVol);
            if (fill.boxes >= cap) {
                std::snprintf(fill.why, sizeof(fill.why), "the list still took gem boxes at the drill's cap");
                return FillStep::Failed;
            }
            continue;
        }
        if (fill.boxes == 0 || before.currVol + fill.boxVol <= before.maxVol) {
            std::snprintf(fill.why, sizeof(fill.why), "addObject refused a gem box with room left (%d in, volume %.0f of %.0f)",
                          fill.boxes, before.currVol, before.maxVol);
            return FillStep::Failed;
        }
        fill.fullVol = before.currVol;
        return FillStep::Full;
    }
    return FillStep::More;
}

}  // namespace coop::dev::drill_packs

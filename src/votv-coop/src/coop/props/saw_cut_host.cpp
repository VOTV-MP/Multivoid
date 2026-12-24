// coop/props/saw_cut_host.cpp -- see coop/props/saw_cut_host.h.

#include "coop/props/saw_cut_host.h"

#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/props/remote_prop.h"   // EndJudged
#include "coop/props/prop_hold.h"
#include "prop_act_kit.h"   // SpawnRow: the host's spawn of a prop row, which reaches every player

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/prop_events.h"   // ReadNotSawable
#include "ue_wrap/actors/prop_gather.h"   // ReadPropData
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine_attach.h"      // RootComponentOf
#include "ue_wrap/engine/engine_component.h"   // TryGetComponentBounds
#include "ue_wrap/engine/static_mesh_asset.h"

#include <algorithm>
#include <cmath>
#include <cwchar>
#include <random>

namespace coop::props::saw_cut_host {
namespace {

// The scrap row by the name of the sawn mesh's surface, as prop_hacksaw's processMat has them. Another surface is not sawn.
struct Surface {
    const wchar_t* name;
    const wchar_t* scrap;
};
constexpr Surface kSurfaces[] = {
    {L"metal", L"scrap_metal"},        {L"metal_barrel", L"scrap_metal"},     {L"metal_grate", L"scrap_metal"},
    {L"metal_hollow", L"scrap_metal"}, {L"metal_sheet", L"scrap_metal"},      {L"metal_small", L"scrap_metal"},
    {L"vehicle", L"scrap_metal"},      {L"wood", L"scrap_wood"},              {L"wood_crate", L"scrap_wood"},
    {L"wood_log", L"scrap_wood"},      {L"plastic", L"scrap_plastic"},        {L"plastic_hollow", L"scrap_plastic"},
};

const wchar_t* ScrapOf(const std::wstring& surface) {
    for (const Surface& s : kSurfaces)
        if (_wcsicmp(surface.c_str(), s.name) == 0) return s.scrap;   // an FName's casing is whichever was registered first
    return nullptr;
}

// The Blueprint's count: a scrap for each 200000 cubic cm of the mesh, rounded, at least one.
int AmountOf(float cm3) { return std::max(1, static_cast<int>(std::floor(cm3 / 100000.f / 2.f + 0.5f))); }

// A random point of the box the Blueprint scatters the scraps in: the prop's origin, half its extent to each side.
ue_wrap::FVector ScatterPoint(const ue_wrap::FVector& origin, const ue_wrap::FVector& extent) {
    static std::mt19937 rng{std::random_device{}()};
    std::uniform_real_distribution<float> unit(-0.5f, 0.5f);
    ue_wrap::FVector at = origin;
    at.X += unit(rng) * extent.X;
    at.Y += unit(rng) * extent.Y;
    at.Z += unit(rng) * extent.Z;
    return at;
}

// Why the game's saw would not start on the host's copy, or null: the gates of playerHandUse_LMB beside the material's.
// The game asks the mesh whether it simulates, which a static or frozen prop does not; here the two flags say it, and
// never the mesh, which a copy a client placed may leave at rest. A fact that does not read is a refusal.
const char* NotStarted(void* prop) {
    if (ue_wrap::prop::IsStatic(prop) || ue_wrap::prop::IsFrozen(prop)) return "static or frozen";
    ue_wrap::prop_gather::PropDataFlags data{};
    if (!ue_wrap::prop_gather::ReadPropData(prop, data) || !data.heavy) return "not heavy, or its data did not read";
    bool notSawable = false;
    if (!ue_wrap::prop::ReadNotSawable(prop, notSawable) || notSawable) return "its class cannot be sawn, or did not answer";
    return nullptr;
}

}  // namespace

uint8_t Cut(coop::net::Session& session, int slot, void* prop, const std::wstring& key) {
    const coop::prop_hold::Holder holder = coop::prop_hold::WhoHolds(prop, slot);
    if (holder != coop::prop_hold::Holder::None) {
        UE_LOGW("saw_cut_host: '%ls' is %s -- slot %d's cut of it is not made", key.c_str(),
                coop::prop_hold::HolderWhy(holder), slot);
        return coop::net::kContainerBreakNotFound;
    }
    void* mesh = ue_wrap::prop::GetStaticMesh(prop);   // null for an actor that is no prop: none of its flags is read
    if (const char* why = mesh ? NotStarted(prop) : "not a prop with a mesh") {
        UE_LOGW("saw_cut_host: slot %d's cut of '%ls' is not made: %s", slot, key.c_str(), why);
        return coop::net::kContainerBreakNotTaken;
    }
    const std::wstring surface = ue_wrap::static_mesh_asset::SurfaceName(mesh);
    const wchar_t* scrap = ScrapOf(surface);
    void* root = ue_wrap::engine::RootComponentOf(prop);
    ue_wrap::FVector origin{}, extent{};
    float cm3 = 0.f;
    if (!scrap || !ue_wrap::static_mesh_asset::ConvexVolume(mesh, cm3) || !root ||
        !ue_wrap::engine::TryGetComponentBounds(root, origin, extent)) {
        UE_LOGW("saw_cut_host: slot %d's cut of '%ls' is not made: surface '%ls'%s", slot, key.c_str(), surface.c_str(),
                scrap ? ", and its volume or its box did not read" : " is not one the saw takes");
        return coop::net::kContainerBreakNotTaken;
    }
    const coop::remote_prop::JudgedEnding ending = coop::remote_prop::ReadEnding(prop);
    const int amount = AmountOf(cm3);
    int born = 0;
    for (int i = 0; i < amount; ++i)
        if (coop::prop_act_kit::SpawnRow(scrap, ScatterPoint(origin, extent))) ++born;
    if (born == 0) {
        UE_LOGW("saw_cut_host: slot %d's cut of '%ls' is not made: no %ls could be spawned", slot, key.c_str(), scrap);
        return coop::net::kContainerBreakNotTaken;
    }
    // The prop's own `broken`: a container spills what it holds, and the spill is the host's.
    if (!ue_wrap::component_calls::CallParamlessNamed(prop, L"broken"))
        UE_LOGW("saw_cut_host: the `broken` of '%ls' did not run", key.c_str());
    if (!coop::remote_prop::EndJudged(session, ending, slot, coop::net::PropActFamily::Use))
        UE_LOGE("saw_cut_host: '%ls' stands after its cut, beside its scraps", key.c_str());
    UE_LOGI("saw_cut_host: slot %d's saw cut '%ls' (surface %ls): %d of %d %ls born", slot, key.c_str(), surface.c_str(),
            born, amount, scrap);
    return 0;
}

}  // namespace coop::props::saw_cut_host

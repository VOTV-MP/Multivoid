// coop/items/signal_module.cpp -- see coop/items/signal_module.h.

#include "coop/items/signal_module.h"

#include "l10n/l10n.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/items/item_tables.h"
#include "coop/net/protocol.h"
#include "coop/player/hand_item.h"
#include "coop/props/prop_wire_parity.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/gc_pin.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/devices/coord_tower.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"

#include <cmath>
#include <vector>

namespace coop::signal_module {
namespace {

namespace CT = ue_wrap::coord_tower;
namespace IT = coop::item_tables;
namespace R  = ue_wrap::reflection;

constexpr int32_t kPrice = 300;
constexpr int32_t kLampSlot = 1;
constexpr const wchar_t* kClass = L"prop_wallsign_C";
constexpr IT::PropRow kRow = {
    L"signalmodule", L"sign_0", L"signalmodule", L10N_MARK("Signal module"),
    L10N_MARK("Carries walkie-talkies from a triangulation tower: a good signal around it, and a little past the fence.\n\n"
              "Climb the tower and hold the module against anything on the top platform until it sticks. The lamp is green while it "
              "works. A broken tower stops it. One for each tower."),
    true, 0.25f};

enum class Rows : uint8_t { Owed, Added, Refused };
Rows g_rows = Rows::Owed;
ue_wrap::GcPin g_mesh, g_lampOn, g_lampOff;

// The top platform, from the tower's own origin at its foot: the floor's half width with the rail, and the floor's height.
constexpr float kPlatformHalf = 480.f, kPlatformZ = 3300.f, kPlatformUnder = 150.f, kPlatformOver = 500.f;

bool Red() {
    static const bool red = coop::config::ResolveEnum(::coop::config_registry::rows::signal_module_drill) == "red";
    return red;
}

void Light(void* module, bool on) {
    if (void* const lamp = on ? g_lampOn.Raw() : g_lampOff.Raw())
        ue_wrap::engine::SetComponentMaterial(ue_wrap::prop::GetStaticMesh(module), kLampSlot, lamp);
}

struct Module {
    void*            actor;
    ue_wrap::FVector at;
};

// Every module that hangs somewhere. One that lies or is carried has a red lamp; one shown in a hand is no item of the world.
void TakeHung(void* ctx, void* obj, int32_t) {
    if (!R::IsLive(obj) || ue_wrap::prop::GetPropNameString(obj) != kRow.name || coop::hand_item::IsHandAxisActor(obj)) return;
    constexpr uint8_t kHung = coop::net::propspawn_flags::kStatic | coop::net::propspawn_flags::kFrozen;
    ue_wrap::FVector at{};
    if ((coop::prop_wire_parity::FlagBitsOf(obj) & kHung) && ue_wrap::engine::TryGetActorLocation(obj, at))
        static_cast<std::vector<Module>*>(ctx)->push_back({obj, at});
    else
        Light(obj, false);
}

bool OnPlatform(const ue_wrap::FVector& module, const ue_wrap::FVector& tower) {
    const float up = module.Z - tower.Z - kPlatformZ;
    return std::fabs(module.X - tower.X) <= kPlatformHalf && std::fabs(module.Y - tower.Y) <= kPlatformHalf && up >= -kPlatformUnder &&
           up <= kPlatformOver;
}

}  // namespace

void Install() {
    IT::Tables t;
    if (g_rows != Rows::Owed || !IT::Open(t)) return;
    const bool ok = IT::AddProp(t, kRow, g_mesh) && IT::AddStore(t, kRow, kPrice);
    if (void* const on = IT::LoadOurs(L"inst_signalmodule_lampon")) g_lampOn.Pin(on);
    if (void* const off = IT::LoadOurs(L"inst_signalmodule_lampoff")) g_lampOff.Pin(off);
    g_rows = ok ? Rows::Added : Rows::Refused;
    if (ok)
        UE_LOGI("signal_module: the signal module is in the item tables (assets %s, price %d)",
                g_mesh.Raw() && g_lampOn.Raw() && g_lampOff.Raw() ? "ours" : "MISSING", kPrice);
    else
        UE_LOGE("signal_module: the item tables did not take the signal module; there is none to buy");
}

bool Installed() { return g_rows == Rows::Added; }

void OnLanguageChanged() {
    IT::Tables t;
    if (Installed() && IT::Open(t)) IT::WriteTexts(t, kRow);
}

int Working(Place (&out)[kTowers]) {
    void* const cls = Installed() ? ue_wrap::object_index::ClassByName(kClass) : nullptr;
    if (!cls) return 0;
    std::vector<Module> hung;
    ue_wrap::object_index::ForEachInstance(cls, &TakeHung, &hung);
    if (hung.empty()) return 0;
    void* towers[kTowers] = {};
    const int32_t n = CT::ReadAll(towers, kTowers);
    std::vector<bool> lit(hung.size(), false);
    int working = 0;
    for (int32_t i = 0; i < n; ++i) {
        ue_wrap::FVector at{};
        CT::State st;
        if (!ue_wrap::engine::TryGetActorLocation(towers[i], at) || !CT::Read(towers[i], st) || (st.isBroken && !Red())) continue;
        bool has = false;
        for (size_t k = 0; k < hung.size(); ++k)
            if (OnPlatform(hung[k].at, at)) has = lit[k] = true;
        if (has) out[working++] = {at.X, at.Y};
    }
    for (size_t k = 0; k < hung.size(); ++k) Light(hung[k].actor, lit[k]);
    return working;
}

bool PlatformOf(void* tower, ue_wrap::FVector& out) {
    if (!ue_wrap::engine::TryGetActorLocation(tower, out)) return false;
    out.Z += kPlatformZ;
    return true;
}

}  // namespace coop::signal_module

// coop/dev/dish_server_drill_alone.cpp -- the repair arm with no guest (value repair_alone): a host alone presses the
// three buttons, which do the game's own work, saves, leaves to the menu, loads the written slot again and reads that
// the work held. See dish_server_drill_repair.h.

#include "dish_server_drill_repair.h"

#include "dish_server_drill_detail.h"  // the farm's rows (src-local)
#include "drill_turns.h"               // OnGT, Poll and the verdict (src-local)

#include "coop/interactables/world_repair.h"
#include "coop/player/players_registry.h"
#include "coop/session/host_world_settle.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/desk/dish.h"
#include "ue_wrap/engine/engine_save.h"
#include "ue_wrap/engine/save_to_slot_hook.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/world/world_singleton.h"

#include <windows.h>

#include <cwchar>
#include <mutex>
#include <string>
#include <vector>

namespace coop::dev::dish_server_drill::repair {
namespace {

namespace D  = detail;
namespace E  = ue_wrap::engine;
namespace OI = ue_wrap::object_index;
namespace R  = ue_wrap::reflection;
namespace TU = coop::dev::drill_turns;
namespace WI = ue_wrap::world_identity;
namespace WR = coop::world_repair;
using TU::Fail;
using TU::Invalid;
using TU::OnGT;
using TU::Poll;

std::mutex g_slotMu;
std::wstring g_slot;  // the story slot the game's save wrote

void OnSlotWritten(void*, const wchar_t* slot) {
    UE_LOGI("%hs: the game wrote slot %ls", TU::Tag(), slot ? slot : L"(none)");
    if (!slot || std::wcsncmp(slot, L"s_", 2) != 0) return;
    std::lock_guard<std::mutex> lock(g_slotMu);
    g_slot = slot;
}

std::wstring WrittenSlot() {
    std::lock_guard<std::mutex> lock(g_slotMu);
    return g_slot;
}

// The save key of a box or of a prop: the two keep it in fields of their own, and each reader answers for its own kind.
std::string SaveKeyOf(void* actor) {
    const std::wstring key = ue_wrap::prop::IsDescendantOfProp(actor) ? ue_wrap::prop::GetKeyString(actor)
                                                                      : ue_wrap::prop::GetActorSaveKeyString(actor);
    return D::Narrow(key);
}

// How many of the keys a live actor of exactly this class in the current world holds, asked of the object index: the
// session's key store is not there once the session ended with the world, and a dish may link its box late. Game
// thread.
int LiveWithKeys(const wchar_t* cls, const std::set<std::string>& keys) {
    struct Look {
        const std::set<std::string>* keys;
        void* world;
        std::set<std::string> found;
    } look{&keys, WI::CurrentWorld(), {}};
    if (void* const c = OI::ClassByName(cls))
        OI::ForEachInstance(c, [](void* p, void* o, int32_t) {
            auto& l = *static_cast<Look*>(p);
            if (!R::IsLive(o) || R::NameStartsWith(R::NameOf(o), L"Default__") || WI::WorldOf(o) != l.world) return;
            const std::string key = SaveKeyOf(o);
            if (l.keys->count(key)) l.found.insert(key);
        }, &look);
    return static_cast<int>(look.found.size());
}

// Every live actor of the class in the current world, its key said. Game thread.
int LiveOf(const wchar_t* cls) {
    struct Look {
        void* world;
        int n;
    } look{WI::CurrentWorld(), 0};
    if (void* const c = OI::ClassByName(cls))
        OI::ForEachInstance(c, [](void* p, void* o, int32_t) {
            auto& l = *static_cast<Look*>(p);
            if (!R::IsLive(o) || R::NameStartsWith(R::NameOf(o), L"Default__") || WI::WorldOf(o) != l.world) return;
            ++l.n;
            UE_LOGI("%hs: a live disc holds the key %hs", TU::Tag(), SaveKeyOf(o).c_str());
        }, &look);
    return look.n;
}

bool KeyLive(const wchar_t* cls, const std::string& key) { return LiveWithKeys(cls, {key}) == 1; }

// The game's own save, as its save button makes it.
bool CallSave() {
    void* const gm = ue_wrap::world_singleton::Gamemode();
    void* const fn = gm ? R::FindFunction(R::ClassOf(gm), L"save") : nullptr;
    if (!fn) return false;
    ue_wrap::ParamFrame f(fn);
    f.Set<bool>(L"quicksave", false);
    f.Set<bool>(L"bypassEvent", false);
    f.Set<bool>(L"overwriteSubsave", false);
    return f.valid() && ue_wrap::Call(gm, f);
}

// The save left to the menu and loaded again in this process. False with the verdict said.
bool Reload(const std::wstring& slot) {
    void* gameplay = nullptr;
    bool left = false;
    OnGT([&] {
        gameplay = WI::CurrentWorld();
        left = E::ReturnToMainMenu();
    });
    if (!left || !Poll("the menu's world", 120, [] { return WI::CurrentWorldKind() == WI::WorldKind::Other; }))
        return Invalid("the game did not return to the main menu"), false;
    OnGT([] { E::ResetCachedSave(); });
    bool loading = false, refused = false;
    for (int i = 0; i < 80 && !loading && !refused; ++i) {
        OnGT([&] {
            loading = E::LoadStorySave(slot.c_str());
            refused = E::LoadRefused();
        });
        if (!loading) ::Sleep(1500);
        if (i % 10 == 9) UE_LOGI("%hs: waiting for the load of the written slot", TU::Tag());
    }
    if (!loading) return Invalid("the written slot did not load (refused %d)", refused ? 1 : 0), false;
    if (!Poll("the loaded world", 240, [gameplay] {
            return WI::CurrentWorldKind() == WI::WorldKind::Gameplay && WI::CurrentWorld() != gameplay;
        }))
        return Invalid("the loaded world never came"), false;
    return true;
}

}  // namespace

void RunAlone() {
    TU::StepIs("stage");
    if (!Poll("this host's settled world, its player and the drill's readers", 600, [] {
            return coop::host_world_settle::Settled() && coop::players::Registry::Get().Local() && D::ReadersReady();
        })) {
        Invalid("the host's world never settled");
        return;
    }
    std::string error, mark;
    ue_wrap::FVector spot{};
    bool staged = false;
    OnGT([&] {
        ue_wrap::FVector err{}, at{};
        if (!Spot(0.f, spot) || !Spot(150.f, err) || !Spot(-150.f, at)) return;
        error = SpawnErrorProp(err);
        mark = SpawnDisc(at);
        staged = !error.empty() && !mark.empty() && SpawnWall(spot);
    });
    if (!staged || !Poll("the ERROR prop, the wall and the marker disc to stand", 30, [&] {
            return PropLive(error) && PropLive(mark) && WallsNear(spot) >= 1;
        })) {
        Invalid("the ERROR prop, the wall or the marker disc did not stage");
        return;
    }
    UE_LOGI("%hs: the marker disc holds the key %hs", TU::Tag(), mark.c_str());
    TU::StepPassed();

    TU::StepIs("press");
    std::vector<Ident> was;
    int dishes = 0;
    OnGT([&] {
        was = DishBoxes();
        dishes = ue_wrap::dish::Count();
    });
    if (was.empty() || static_cast<int>(was.size()) != dishes) {
        Invalid("%zu of %d dishes hold a live box before the press", was.size(), dishes);
        return;
    }
    std::string why;
    if (!OpenSettings(why)) {
        Invalid("the settings screen: %hs", why.c_str());
        return;
    }
    bool ran = false, errorLeft = true;
    int changed = 0, walls = -1;
    WR::Counts counts{};
    OnGT([&] {
        ran = Press("respawnServers");
        changed = Changed(was);
        ran = Press("deleteErrors") && ran;
        ran = Press("deleteWalls") && ran;
        errorLeft = PropLive(error);
        walls = WallsNear(spot);
        counts = WR::LaneCounts();
    });
    CloseSettings();
    if (!ran) {
        Invalid("a button did not run");
        return;
    }
    uint64_t refused = 0;
    for (const uint64_t n : counts.refused) refused += n;
    if (changed != dishes || errorLeft || walls != 0 || refused != 0) {
        Fail("row 7: a host alone pressed and got %d of %d new dish boxes, ERROR prop %d, walls %d, %llu calls refused",
             changed, dishes, errorLeft ? 1 : 0, walls, static_cast<unsigned long long>(refused));
        return;
    }
    UE_LOGI("%hs: a host alone: %d of %d dish boxes new, ERROR prop 0, walls 0, 0 calls refused", TU::Tag(), changed,
            dishes);
    TU::StepPassed();

    TU::StepIs("save");
    bool saved = false;
    OnGT([&] {
        saved = ue_wrap::save_to_slot_hook::AddWritten(&OnSlotWritten) && CallSave();
    });
    const bool written = saved && Poll("the game to write its story slot", 120, [] { return !WrittenSlot().empty(); });
    OnGT([] { ue_wrap::save_to_slot_hook::RemoveWritten(&OnSlotWritten); });
    if (!written) {
        Invalid("the game wrote no story slot");
        return;
    }
    TU::StepPassed();

    TU::StepIs("reload");
    if (!Reload(WrittenSlot())) return;
    bool settled = false, readers = false, disc = false;
    int loadedDishes = 0;
    if (!Poll("the loaded world settled, its marker disc and its dishes", 120, [&] {
            settled = coop::host_world_settle::TrueSettledNow();
            readers = D::ReadersReady();
            loadedDishes = ue_wrap::dish::Count();
            disc = KeyLive(L"prop_floppyDisc_R_C", mark);
            return settled && readers && loadedDishes > 0 && disc;
        })) {
        int discs = 0;
        OnGT([&] { discs = LiveOf(L"prop_floppyDisc_R_C"); });
        Invalid("the loaded world: settled %d, readers %d, dishes %d, marker disc %d of %d such discs", settled ? 1 : 0,
                readers ? 1 : 0, loadedDishes, disc ? 1 : 0, discs);
        return;
    }
    std::set<std::string> keys;
    for (const Ident& d : was) keys.insert(d.key);
    int live = 0, count = 0;
    bool errorBack = false;
    int wallsBack = 0;
    OnGT([&] {
        live = LiveWithKeys(L"serverBox_dish_C", keys);
        count = ue_wrap::dish::Count();
        errorBack = KeyLive(L"prop_C", error);
        wallsBack = WallsNear(spot);
    });
    if (live != dishes || count != dishes || errorBack || wallsBack != 0) {
        Fail("row 7: after the save and the reload %d of the %d dish boxes live by key, %d dishes, ERROR prop %d, "
             "walls %d", live, dishes, count, errorBack ? 1 : 0, wallsBack);
        return;
    }
    UE_LOGI("%hs: after the reload %d of %d dish boxes live, ERROR prop 0, walls 0", TU::Tag(), live, dishes);
    TU::StepPassed();
    TU::PassAll();
}

}  // namespace coop::dev::dish_server_drill::repair

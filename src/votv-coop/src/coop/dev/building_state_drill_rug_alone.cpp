// coop/dev/building_state_drill_rug_alone.cpp -- rug_alone: a host with no guest lays, takes up, lays again, saves and
// reloads, and its rugs are as they were; see coop/dev/building_state_drill.h.
// It runs on a thread of its own and reaches the engine through the game thread only. An own act that did not work is
// INVALID, as is a peer that connects or a bound that passes; a rug that is not the one laid is FAIL.

#include "building_state_drill_detail.h"
#include "drill_turns.h"  // OnGT, Poll and the verdict (src-local)

#include "coop/dev/rig_asset_folder.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/host_world_settle.h"
#include "harness/session_runtime.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_save.h"
#include "ue_wrap/engine/save_to_slot_hook.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/world/game_mode.h"
#include "ue_wrap/world/world_singleton.h"

#include <windows.h>

#include <cwchar>
#include <mutex>
#include <string>
#include <vector>

namespace coop::dev::building_state_drill::detail::rug {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace OI = ue_wrap::object_index;
namespace TU = coop::dev::drill_turns;
namespace WI = ue_wrap::world_identity;

std::mutex g_slotMu;
std::wstring g_slot;  // the story slot the game's save wrote

void OnSlotWritten(void*, const wchar_t* slot) {
    UE_LOGI("%hs: the game wrote slot %ls", TU::Tag(), slot ? slot : L"(none)");
    // A story save, or the one a rig's fresh game saves under (engine_save's fresh slot), which carries no mode in its name.
    if (!slot || (std::wcsncmp(slot, L"s_", 2) != 0 && std::wcscmp(slot, L"coop_client_fresh") != 0)) return;
    std::lock_guard<std::mutex> lock(g_slotMu);
    g_slot = slot;
}

std::wstring WrittenSlot() {
    std::lock_guard<std::mutex> lock(g_slotMu);
    return g_slot;
}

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
    TU::OnGT([&] {
        gameplay = WI::CurrentWorld();
        left = E::ReturnToMainMenu();
    });
    if (!left || !TU::Poll("the menu's world", 120, [] { return WI::CurrentWorldKind() == WI::WorldKind::Other; }))
        return TU::Invalid("the game did not return to the main menu"), false;
    TU::OnGT([] { E::ResetCachedSave(); });
    bool loading = false, refused = false;
    for (int i = 0; i < 80 && !loading && !refused; ++i) {
        TU::OnGT([&] {
            loading = E::LoadStorySave(slot.c_str(), ue_wrap::game_mode::kStory);
            refused = E::LoadRefused();
        });
        if (!loading) ::Sleep(1500);
        if (i % 10 == 9) UE_LOGI("%hs: waiting for the load of the written slot", TU::Tag());
    }
    if (!loading) return TU::Invalid("the written slot did not load (refused %d)", refused ? 1 : 0), false;
    if (!TU::Poll("the loaded world", 240, [gameplay] {
            return WI::CurrentWorldKind() == WI::WorldKind::Gameplay && WI::CurrentWorld() != gameplay;
        }))
        return TU::Invalid("the loaded world never came"), false;
    return true;
}

// What one laid rug was before the save, to be found again after the load.
struct Laid {
    std::wstring key;
    std::string  facts;
    Pose         pose;
};

bool Remember(void* rug, Laid& out) {
    out.key = ue_wrap::prop::GetInteractableKeyString(rug);
    out.facts = FactsOf(rug);
    return !out.key.empty() && out.key != L"None" && ReadPose(rug, out.pose);
}

// The rugs of the current world that carry `key`.
std::vector<void*> RugsWithKey(const std::wstring& key) {
    std::vector<void*> all, mine;
    if (Rugs(all))
        for (void* rug : all)
            if (ue_wrap::prop::GetInteractableKeyString(rug) == key) mine.push_back(rug);
    return mine;
}

// Whether the loaded world holds `was` once, as it was; the verdict said when it does not.
bool Kept(const Laid& was, const char* which) {
    const std::vector<void*> now = RugsWithKey(was.key);
    Pose pose;
    if (now.size() != 1 || !ReadPose(now.front(), pose)) {
        TU::Fail("after the save and the reload the %s rug stands %zu time(s)", which, now.size());
        return false;
    }
    const float dx = pose.loc.X - was.pose.loc.X, dy = pose.loc.Y - was.pose.loc.Y, dz = pose.loc.Z - was.pose.loc.Z;
    const std::string diff = FactsDiff(now.front(), was.facts);
    if (dx * dx + dy * dy + dz * dz > 1.f || AngleDiff(pose.yaw, was.pose.yaw) > 0.5f || !diff.empty()) {
        TU::Fail("after the save and the reload the %s rug is not the one laid: moved (%.2f,%.2f,%.2f), yaw %.2f from %.2f, %s",
                 which, static_cast<double>(dx), static_cast<double>(dy), static_cast<double>(dz),
                 static_cast<double>(pose.yaw), static_cast<double>(was.pose.yaw), diff.c_str());
        return false;
    }
    return true;
}

}  // namespace

void RunAlone() {
    TU::Open(kTag, "bsrug");
    const auto alone = [] {
        const coop::net::Session& s = harness::session_runtime::Session();
        return s.connectedPeerCount() + s.pendingPeerCount() == 0;
    };
    const auto lone = [&](const char* step) {
        bool ok = false;
        TU::OnGT([&] { ok = alone(); });
        if (!ok) TU::Invalid("rug_alone: a peer connected before %hs", step);
        return ok;
    };

    TU::StepIs("stage");
    if (!TU::Poll("this host's settled world, its player and the object index", 600, [] {
            return coop::host_world_settle::Settled() && coop::players::Registry::Get().Local() && OI::IsSeeded();
        })) {
        TU::Invalid("the host's world never settled");
        return;
    }
    if (!lone("the staging")) return;
    void* plain = nullptr;
    void* custom = nullptr;
    int rule = 0;
    TU::OnGT([&] {
        rule = coop::dev::rig_asset_folder::CustomContentRule();
        if (rule != 1) return;
        plain = SpawnRoll(false, -1, 3, nullptr);
        custom = SpawnRoll(true, 1, 0, kPickedName);
    });
    if (rule != 1) {
        TU::Invalid("the game shows no custom pictures (start the host with new_game_rules=customContent=1)");
        return;
    }
    if (!plain || !custom) {
        TU::Invalid("the host could not stand its two rolls on the floor");
        return;
    }
    TU::StepPassed();

    TU::StepIs("lay");
    if (!lone("the lay")) return;
    Laid was[2];
    bool laid = false;
    std::string why;
    TU::OnGT([&] {
        void* const first = LayOwn(plain, false, why);
        void* const painted = first ? LayOwn(custom, true, why) : nullptr;
        void* const again = painted ? TakeOwn(first, why) : nullptr;
        void* const relaid = again ? LayOwn(again, false, why) : nullptr;
        if (!relaid) return;
        laid = Remember(relaid, was[0]) && Remember(painted, was[1]);
        if (!laid) why = "a laid rug carries no key";
        // The name is pinned here: a lay that lost it would compare "none" with "none" after the reload.
        const std::string& facts = was[1].facts;
        if (laid && facts.substr(facts.rfind(' ') + 1) != HexOf(kPickedName)) {
            laid = false;
            why = "the custom rug does not carry its picture's name: " + facts;
        }
    });
    if (!laid) {
        TU::Invalid("the host's own lay or take-up did not work: %hs", why.c_str());
        return;
    }
    TU::StepPassed();

    TU::StepIs("save");
    if (!lone("the save")) return;
    bool saved = false;
    TU::OnGT([&] { saved = ue_wrap::save_to_slot_hook::AddWritten(&OnSlotWritten) && CallSave(); });
    const bool written = saved && TU::Poll("the game to write its story slot", 120, [] { return !WrittenSlot().empty(); });
    TU::OnGT([] { ue_wrap::save_to_slot_hook::RemoveWritten(&OnSlotWritten); });
    if (!written) {
        TU::Invalid("the game wrote no story slot");
        return;
    }
    TU::StepPassed();

    TU::StepIs("reload");
    if (!Reload(WrittenSlot())) return;
    if (!TU::Poll("the loaded world settled, and its player", 240, [] {
            return coop::host_world_settle::TrueSettledNow() && coop::players::Registry::Get().Local() && OI::IsSeeded();
        })) {
        TU::Invalid("the loaded world never settled");
        return;
    }
    if (!lone("the reload's judgement")) return;
    bool kept = false;
    TU::OnGT([&] { kept = Kept(was[0], "plain") && Kept(was[1], "custom"); });
    if (!kept) {
        if (!TU::Over()) TU::Invalid("the loaded rugs could not be judged");
        return;
    }
    TU::StepPassed();

    TU::StepIs("take");
    if (!lone("the take-up")) return;
    bool taken = false;
    TU::OnGT([&] {
        const std::vector<void*> rugs = RugsWithKey(was[0].key);
        taken = rugs.size() == 1 && TakeOwn(rugs.front(), why) && RugsWithKey(was[0].key).empty();
    });
    if (!taken) {
        TU::Fail("after the reload the take-up of the plain rug did not give one roll and no rug: %hs", why.c_str());
        return;
    }
    TU::StepPassed();
    TU::PassAll();
}

}  // namespace coop::dev::building_state_drill::detail::rug

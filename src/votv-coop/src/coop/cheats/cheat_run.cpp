// coop/cheats/cheat_run.cpp -- see coop/cheats/cheat_run.h.

#include "coop/cheats/cheat_run.h"

#include "coop/cheats/item_spawn.h"
#include "coop/cheats/world_cheats.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/creatures/creature_class.h"
#include "coop/dev/event_trigger.h"
#include "coop/player/level_visit.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/text/utf8_codec.h"
#include "coop/world/shared_births.h"  // IsShared: what counts against the guests' limit
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/world/economy.h"
#include "ue_wrap/world/game_mode.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <iterator>
#include <string_view>
#include <vector>

namespace coop::cheats {
namespace {

using coop::net::CheatOp;
using coop::net::CheatReason;
namespace ET = coop::dev::event_trigger;
namespace R = ue_wrap::reflection;

// The host's own act may spawn more at once than a player's request, still bounded: a prop each is a physics body.
constexpr int kHostMaxCount = 50;

const ET::EventInfo* FindEvent(const std::string& name) {
    for (const ET::EventInfo& ev : ET::Events())
        if (name == ev.name) return &ev;
    return nullptr;
}

Outcome Done(CheatReason r, int done = 0) { return Outcome{r, done}; }

// The rows a player may not spawn because they explode. The game has no family to test and no function they share is
// called to blow them. The list is the rows of the game's decompiled Blueprints that exist to detonate: each spawns the
// game's explosion actor as its own act (a search for objects/misc/explosion*) and is a bomb, grenade, mine, rocket,
// shell or the like by name. Left out on purpose: a prop that explodes only when misused (a battery, a lemonade, a vending
// machine), the gas can (fuel), the poop and soap grenades (they react to a blast), and the sticky launcher (it fires the
// bomb). Lower case, as the item catalog matches names.
constexpr std::string_view kExplosiveItems[] = {
    "bombbarrel", "bombbottle", "bombbox", "pipebomb", "stickybomb", "drive_explosive", "grenade", "grenade_a",
    "landmine", "rocket", "saltrocket", "explotano", "explodvehicle", "wirecomponent_dynamite", "flaregren",
    "crystal_explode", "comet", "artillery", "mortar",
};

// The rows whose own script quits the game, by touch or as they appear, by name and by the class each names.
constexpr std::string_view kGameEndingItems[] = {"wisp_w", "wisp_bl", "birch", "drythrongler", "unwiseariral", "bigeat"};
constexpr const wchar_t* kGameEndingClasses[] = {L"wisp_w_C", L"wisp_bl_C", L"birch_C", L"theDryThrongler_C",
                                                 L"prop_unwiseArir_C", L"bigEat_C"};

std::string Lower(const std::string& name) {
    std::string lower = name;
    for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return lower;
}

bool IsExplosive(const std::string& name) {
    const std::string lower = Lower(name);
    return std::find(std::begin(kExplosiveItems), std::end(kExplosiveItems), lower) != std::end(kExplosiveItems);
}

bool IsGameEnding(const std::string& name) {
    const std::string lower = Lower(name);
    return std::find(std::begin(kGameEndingItems), std::end(kGameEndingItems), lower) != std::end(kGameEndingItems);
}

// Judged by the class the row names, its parents with it: a game ender, or a character no lane shows to the others, which
// is a Pawn that is neither a creature nor a vehicle (the ATV and the witch broom, its child).
bool KindOpenToPlayers(void* cls) {
    void* c = cls;
    for (int hops = 0; c && hops < 16; c = R::SuperStructOf(c), ++hops)
        for (const wchar_t* const ending : kGameEndingClasses)
            if (R::NameEquals(R::NameOf(c), ending)) return false;
    void* pawn = ue_wrap::object_index::ClassByName(L"Pawn");
    if (!pawn || !R::IsDescendantOfAny(cls, &pawn, 1) || coop::creature_class::IsCreature(cls)) return true;
    void* atv = ue_wrap::object_index::ClassByName(L"ATV_C");
    return atv && R::IsDescendantOfAny(cls, &atv, 1);
}

// The class a prop would spawn as is judged by its name too: prop_<name>_C of a list name. A class named otherwise is
// tested whole.
bool ClassOpenToPlayers(const std::wstring& className) {
    std::string name;
    for (const wchar_t c : className) name.push_back(c > 0 && c < 0x80 ? static_cast<char>(c) : '?');
    constexpr std::string_view kPre = "prop_", kSuf = "_C";
    if (name.size() > kPre.size() + kSuf.size() && name.compare(0, kPre.size(), kPre) == 0 &&
        name.compare(name.size() - kSuf.size(), kSuf.size(), kSuf) == 0)
        name = name.substr(kPre.size(), name.size() - kPre.size() - kSuf.size());
    return !IsExplosive(name);
}

// The red arm: a player's request is judged open without the check (dev row cheat_open_check_off).
bool OpenCheckOff() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::cheat_open_check_off);
    return off;
}

// The red arms of the guests' limit and of the point's check (dev rows cheat_creature_limit_off, cheat_point_check_off).
bool LimitOff() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::cheat_creature_limit_off);
    return off;
}
bool PointCheckOff() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::cheat_point_check_off);
    return off;
}

// HOST: the creatures and world actors guests asked for, held weakly: the engine's own destroy is what ends one here.
std::vector<ue_wrap::CachedObjRef> g_guestShared;

void RememberShared(const std::vector<void*>& made) {
    for (void* const actor : made) {
        if (!coop::shared_births::IsShared(R::ClassOf(actor))) continue;
        ue_wrap::CachedObjRef ref;
        ref.Set(actor);
        g_guestShared.push_back(ref);
    }
}

// What the host knows of a guest's ask, put to DecidePointAsk. An ask at a point is for one, and is measured from his body.
// Source traces the asker's aim on the server (ai_concommands.cpp:457-528); here his own game chose the point, bounded.
CheatReason JudgeGuestAsk(const Request& r, int slot, bool shared) {
    bool finite = true;
    float distanceCm = 0.f;
    if (r.target == coop::net::kCheatAtPoint && !PointCheckOff()) {
        if (r.count != 1) return CheatReason::BadRequest;
        finite = std::isfinite(r.at.X) && std::isfinite(r.at.Y) && std::isfinite(r.at.Z) && std::isfinite(r.yaw);
        coop::RemotePlayer* const body = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(slot));
        ue_wrap::FVector from{};
        if (!body || !body->valid() || !body->HasPose() || !body->TryGetLocation(from)) return CheatReason::NotReady;
        const float x = r.at.X - from.X, y = r.at.Y - from.Y, z = r.at.Z - from.Z;
        distanceCm = std::sqrt(x * x + y * y + z * z);
    }
    return DecidePointAsk(coop::level_visit::SlotBelow(slot), coop::level_visit::Visiting(), finite, distanceCm,
                          shared && !LimitOff() ? r.count : 0, GuestSharedAlive());
}

Outcome RunSpawn(const Request& r, int senderSlot) {
    const int maxCount = senderSlot == 0 ? kHostMaxCount : coop::net::kCheatMaxCount;
    if (r.count < 1 || r.count > maxCount) return Done(CheatReason::BadRequest);
    // By its name, and by the class the name spawns as: a list row can name another prop's class.
    std::wstring spawnClass;
    void* cls = nullptr;
    const bool named = coop::cheats::item_spawn::SpawnClassName(r.name, spawnClass, &cls,
                                                                 r.target == coop::net::kCheatAtPoint);
    if (named && RefusedByMode(cls)) {
        Outcome o = Done(CheatReason::Refused);
        o.modeRefused = true;
        return o;
    }
    if (senderSlot != 0) {
        if (!OpenCheckOff() &&
            (!ItemOpenToPlayers(r.name) || (named && !(ClassOpenToPlayers(spawnClass) && KindOpenToPlayers(cls)))))
            return Done(CheatReason::Refused);
        const CheatReason judged = JudgeGuestAsk(r, senderSlot, named && coop::shared_births::IsShared(cls));
        if (judged != CheatReason::Ok) return Done(judged);
    }
    // Where: at the asker's point, in front of the asker, or at a player who is in the session. The asker's own body is its
    // slot.
    const bool inFront = r.target == coop::net::kCheatInFront;
    const int slot = inFront ? senderSlot : r.target;
    std::vector<void*> made;
    std::wstring listed;
    const auto result = r.target == coop::net::kCheatAtPoint
                            ? coop::cheats::item_spawn::SpawnAt(r.name, r.at, r.yaw, made, &listed)
                            : coop::cheats::item_spawn::Spawn(r.name, r.count, slot, inFront, made, &listed);
    if (senderSlot != 0) RememberShared(made);
    switch (result) {
        case coop::cheats::item_spawn::Result::Ok: {
            Outcome ok = Done(CheatReason::Ok, static_cast<int>(made.size()));
            ok.name = coop::text::ToUtf8(listed);
            return ok;
        }
        case coop::cheats::item_spawn::Result::NotReady: return Done(CheatReason::NotReady);
        case coop::cheats::item_spawn::Result::UnknownItem: return Done(CheatReason::UnknownItem);
        case coop::cheats::item_spawn::Result::NoPlace: return Done(inFront ? CheatReason::NotReady : CheatReason::NoTarget);
        case coop::cheats::item_spawn::Result::Failed: return Done(CheatReason::Failed);
    }
    return Done(CheatReason::Failed);
}

Outcome RunPoints(const Request& r, int senderSlot) {
    if (r.amount == 0) return Done(CheatReason::BadRequest);
    if (senderSlot != 0 && (r.amount > coop::net::kCheatMaxPoints || r.amount < -coop::net::kCheatMaxPoints))
        return Done(CheatReason::BadRequest);
    int amount = r.amount;
    // The read, the clamp and the add happen here, in one game-thread step: a burst of removals cannot each read the
    // same balance. A removal stops at zero (the balance is never taken below what the game's own shop could leave it);
    // one that would change nothing is Failed, not a done.
    int32_t now = 0;
    if (!ue_wrap::economy::ReadPoints(&now)) return Done(CheatReason::NotReady);
    if (amount < 0 && now + amount < 0) amount = -now;
    if (amount == 0) return Done(CheatReason::Failed);
    if (!ue_wrap::economy::AddPoints(amount)) return Done(CheatReason::Failed);
    Outcome moved = Done(CheatReason::Ok);
    moved.points = amount;
    return moved;
}

Outcome RunEvent(const Request& r, int senderSlot) {
    const ET::EventInfo* ev = FindEvent(r.name);
    if (!ev) return Done(CheatReason::UnknownEvent);
    if (senderSlot != 0 && !OpenCheckOff() && !OpenToPlayers(*ev)) return Done(CheatReason::Refused);
    return Done(ET::Trigger(*ev) ? CheatReason::Ok : CheatReason::Failed);
}

}  // namespace

CheatReason DecidePointAsk(bool visits, bool hostVisits, bool finite, float distanceCm, int count, int alive) {
    if (visits || hostVisits) return CheatReason::NotReady;
    if (!finite || !(distanceCm <= kPointReachCm)) return CheatReason::BadRequest;
    if (count > 0 && alive + count > kGuestSharedMax) return CheatReason::TooMany;
    return CheatReason::Ok;
}

int GuestSharedAlive() {
    UE_ASSERT_GAME_THREAD("cheat_run::GuestSharedAlive");
    g_guestShared.erase(std::remove_if(g_guestShared.begin(), g_guestShared.end(),
                                          [](const ue_wrap::CachedObjRef& c) { return !c.Alive(); }),
                           g_guestShared.end());
    return static_cast<int>(g_guestShared.size());
}

void ForgetGuestShared() { g_guestShared.clear(); }

bool RunSpawnRulesSelftest() {
    static const bool s_passed = [] {
        struct Row {
            bool visits, hostVisits, finite;
            float cm;
            int count, alive;
            CheatReason want;
            const char* what;
        };
        constexpr Row kRows[] = {
            {false, false, true, 0.f, 1, 0, CheatReason::Ok, "an ask with nothing against it"},
            {true, false, true, 0.f, 1, 0, CheatReason::NotReady, "the asker in another map"},
            {false, true, true, 0.f, 1, 0, CheatReason::NotReady, "the host in another map"},
            {false, false, true, kPointReachCm, 1, 0, CheatReason::Ok, "a point at the reach"},
            {false, false, true, kPointReachCm + 1.f, 1, 0, CheatReason::BadRequest, "a point past the reach"},
            {false, false, false, 0.f, 1, 0, CheatReason::BadRequest, "a point that is no number"},
            {false, false, true, 0.f, 1, kGuestSharedMax - 1, CheatReason::Ok, "the last one of the limit"},
            {false, false, true, 0.f, 10, kGuestSharedMax - 1, CheatReason::TooMany, "ten with room for one"},
            {false, false, true, 0.f, 1, kGuestSharedMax, CheatReason::TooMany, "one past the limit"},
            {false, false, true, 0.f, 0, kGuestSharedMax, CheatReason::Ok, "a prop at the limit"},
        };
        int failed = 0;
        for (const Row& row : kRows) {
            if (DecidePointAsk(row.visits, row.hostVisits, row.finite, row.cm, row.count, row.alive) == row.want) continue;
            ++failed;
            UE_LOGE("cheat_run selftest: FAIL -- %s", row.what);
        }
        if (failed == 0) UE_LOGI("cheat_run selftest: ALL PASS (%zu checks)", std::size(kRows));
        else UE_LOGE("cheat_run selftest: %d/%zu checks FAILED", failed, std::size(kRows));
        return failed == 0;
    }();
    return s_passed;
}

Outcome Run(const Request& r, int senderSlot) {
    UE_ASSERT_GAME_THREAD("cheat_run::Run");
    // The host's own run. A guest's request is judged where it arrives, by his rights, which ask the switch.
    if (senderSlot == 0 && !world_cheats::On()) {
        world_cheats::Refuse("the host's own cheat");
        return Done(CheatReason::Off);
    }
    switch (r.op) {
        case CheatOp::SpawnItem: return RunSpawn(r, senderSlot);
        case CheatOp::Points:    return RunPoints(r, senderSlot);
        case CheatOp::Event:     return RunEvent(r, senderSlot);
    }
    return Done(CheatReason::BadRequest);
}

bool OpenToPlayers(const ET::EventInfo& ev) {
    return ev.risk == ET::Risk::Safe && ev.cat != ET::Category::Story;
}

bool ItemOpenToPlayers(const std::string& name) { return !IsExplosive(name) && !IsGameEnding(name); }

bool RefusedByMode(void* cls) {
    void* c = cls;
    for (int hops = 0; c && hops < 16; c = R::SuperStructOf(c), ++hops)
        if (R::NameEquals(R::NameOf(c), L"prop_physgun_s_C")) break;
    bool weapons = false;
    if (!c || !ue_wrap::game_mode::HasWeapon(weapons) || weapons) return false;
    // The red arm (dev row quit_red=spawner): the gun is made as before.
    static const bool off = coop::config::ResolveEnum(coop::config_registry::rows::quit_red) == "spawner";
    if (off) return false;
    UE_LOGI("cheats: %ls is not made here -- the game allows it only in Sandbox mode", R::ToString(R::NameOf(cls)).c_str());
    return true;
}

}  // namespace coop::cheats

// coop/dev/walkie_away_drill.cpp -- see coop/dev/walkie_away_drill.h.

#include "coop/dev/walkie_away_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_hand.h"
#include "coop/items/player_inventory_sync.h"
#include "coop/items/walkie_behind.h"
#include "coop/items/walkie_rows.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/level_visit.h"
#include "coop/player/players_registry.h"
#include "coop/player/sleep_sync.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/voice/voice_chat.h"
#include "coop/voice/walkie.h"

#include "ue_wrap/actors/inventory.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/sleep.h"
#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/devices/radio_tower.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/world/world_singleton.h"

#include <windows.h>

#include <string>
#include <utility>
#include <vector>

namespace coop::dev::walkie_away_drill {
namespace {

namespace INV = ue_wrap::inventory;
namespace LV  = coop::level_visit;
namespace R   = ue_wrap::reflection;
namespace RV  = coop::rig_verdict;
namespace SLP = ue_wrap::sleep;
namespace VC  = coop::voice_chat;
namespace WK  = coop::voice::walkie;
namespace WR  = coop::walkie_rows;

constexpr const char*    kTag = "walkie-away";
constexpr const wchar_t* kMap = L"sl_backroomsObsolete";
constexpr const wchar_t* kKeyKept = L"walkie_away_kept";
constexpr const wchar_t* kKeyHeld = L"walkie_away_held";
constexpr float     kCharge = 63.f, kSlack = 3.f;
constexpr unsigned  kFrames = 50;          // a second of the other's voice judges a leg
constexpr ULONGLONG kSettleMs = 15000, kStepMs = 1500, kQuietMs = 4000, kBoundMs = 280000;

const std::string& Mode() {
    static const std::string mode = coop::config::ResolveEnum(::coop::config_registry::rows::walkie_away_drill);
    return mode;
}

int       g_step = 0, g_failed = 0;
bool      g_heard = false;   // CLIENT: the host was heard before the trip
ULONGLONG g_start = 0, g_at = 0;

void Judge(bool ok, const char* step, const std::wstring& saw = {}) {
    if (!ok) ++g_failed;
    UE_LOGI("walkie-away-drill: %s %s%s%ls", ok ? "ok" : "FAIL", step, saw.empty() ? "" : ": ", saw.c_str());
}

void* Me() { return coop::players::Registry::Get().Local(); }

// ---- what is carried ----

struct Seen {
    int    walkies = 0;       // in the hand and the inventory
    int    kept = 0;          // of kKeyKept
    size_t at = 99;           // its place
    float  charge = -1.f;
    bool   on = false;
    int    all = -1;          // records in the inventory
};
Seen Look() {
    Seen s;
    s.all = INV::LivePersonalStoreCount();
    for (const INV::NamedItem& i : INV::ItemsNamed(WR::Names(), WR::kCount)) {
        ++s.walkies;
        if (i.key != kKeyKept) continue;
        ++s.kept;
        s.charge = i.charge;
        s.on = WR::StateAt(i.name).look == WR::Look::On;
        ue_wrap::save_record::SaveRecord rec;
        INV::ReadByKey(i.key, rec, &s.at);
    }
    return s;
}
std::wstring Say(const Seen& s) {
    return std::to_wstring(s.walkies) + L" on the player, the kept one " + std::to_wstring(s.kept) + L" time(s) at place " +
           std::to_wstring(s.at) + L" with " + std::to_wstring(s.charge) + (s.on ? L" on, " : L" off, ") + std::to_wstring(s.all) + L" records";
}
Seen g_before;

bool Take(const wchar_t* key) { return drill_hand::TakeIntoHandNow(L"walkie_acc", L"prop_scubaTank_C", &kCharge, key); }

// The one in the hand into the inventory, between two batteries.
bool Pocket() {
    INV::EquipRecord held;
    if (!INV::ReadHeldRecord(held) || held.data.key != kKeyKept) return false;
    ue_wrap::save_record::SaveRecord battery;
    battery.className = L"prop_batts_C";
    battery.names.assign(1, std::vector<std::wstring>{L"batts"});
    battery.key = L"walkie_away_before";
    if (!INV::PutIn(battery, 0) || !INV::PutIn(held.data, 1)) return false;
    battery.key = L"walkie_away_after";
    return INV::PutIn(battery, 2) && drill_hand::TakeIntoHandNow(L"None", nullptr);
}

void CountOnGround(void* ctx, void* obj, int32_t) {
    if (R::IsLive(obj) && !coop::hand_item::IsHandAxisActor(obj) && ue_wrap::prop::GetPropNameString(obj) == L"walkie_acc") ++*static_cast<int*>(ctx);
}
int OnGround() {
    int n = 0;
    if (void* const cls = ue_wrap::object_index::ClassByName(L"prop_scubaTank_C")) ue_wrap::object_index::ForEachInstance(cls, &CountOnGround, &n);
    return n;
}

void JudgeBack(const char* step) {
    const Seen s = Look();
    Judge(s.kept == 1 && s.at == g_before.at && s.on == g_before.on && s.charge <= g_before.charge + 0.01f &&
              s.charge >= g_before.charge - kSlack && s.all == g_before.all,
          step, Say(s));
}

void LeaveDream() { ue_wrap::component_calls::CallParamlessNamed(ue_wrap::world_singleton::Gamemode(), L"leaveDream"); }

// ---- a host alone ----

// True at the end.
// A dream that lasts: the game's own choice may be one that ends within two seconds.
bool Dream() {
    void* const calm = ue_wrap::object_index::ClassByName(L"dream_room_C");
    return calm && SLP::BeginNightmare(calm);
}

bool AloneStep() {
    switch (g_step++) {
    case 0:
        Judge(Take(kKeyKept), "one taken into the hand");
        return false;
    case 1:
        Judge(Pocket(), "and put into the inventory");
        Judge(Take(kKeyHeld), "another taken into the hand");
        return false;
    case 2:
        g_before = Look();
        Judge(g_before.walkies == 2 && g_before.kept == 1 && g_before.at == 1 && g_before.all >= 3 && g_before.on, "both are on the player", Say(g_before));
        Judge(Dream(), "a nightmare begins");
        return false;
    case 3: {
        const Seen s = Look();
        Judge(SLP::IsDreaming(), "the player dreams");
        Judge(s.walkies == 0 && s.all == g_before.all - 1, "no walkie-talkie in the dream, everything else is", Say(s));
        Judge(OnGround() == 1, "the one in the hand was put down where the player slept", std::to_wstring(OnGround()));
        Judge(!WK::OnAir(), "none is on the air");
        INV::PlayerInventory own;
        Judge(INV::ReadAll(own), "the inventory reads");
        coop::walkie_behind::AddTo(own);
        Judge(own.inventory.size() > 1 && own.inventory[1].key == kKeyKept, "what is told of the inventory has it in its place");
        coop::walkie_behind::OnDisconnect();
        JudgeBack("the session's end in the dream gives it back");
        return false;
    }
    case 4:
        Judge(SLP::IsDreaming() && Look().walkies == 0, "in a session it stays behind again");
        LeaveDream();
        return false;
    case 5:
        Judge(!SLP::IsDreaming(), "the dream is over");
        JudgeBack("after the dream it is back, once, as it was");
        return false;
    default:
        return true;
    }
}

// ---- the pair ----

// The other's voice since a leg began: how many frames came by radio, and what they lost.
struct Ear {
    int                     slot = 0;
    coop::voice::ChannelCounts base;
    void Restart() { base = VC::DrillCountsOf(slot); }
    unsigned long long Radio() const { return VC::DrillCountsOf(slot).radioFrames - base.radioFrames; }
    float Loss() const { return VC::DrillRadioLoss(slot); }
};
Ear g_ear;

bool BelowTheWorld() {
    ue_wrap::FVector at{};
    return Me() && ue_wrap::engine::TryGetActorLocation(Me(), at) && at.Z < LV::kVisitFloorZ;
}

bool Travel() {
    void* const lib = R::FindClassDefaultObject(L"lib_C");
    void* const fn = lib ? R::FindFunction(R::ClassOf(lib), L"loadLevel") : nullptr;
    ue_wrap::ParamFrame f(fn);
    return fn && f.valid() && f.Set<R::FName>(L"level", ue_wrap::fname_utils::StringToFName(kMap)) && f.Set<bool>(L"clearSubArea", true) &&
           f.Set<void*>(L"__WorldContext", Me()) && ue_wrap::Call(lib, f);
}

// HOST: the other map is open for the trip alone. The client is put from place to place, and the game takes a view that jumps
// through a wall for a clip: with the map open that is a trip nobody asked for.
void OpenTheOther(bool open) { coop::config::SetValue(::coop::config_registry::rows::world_backrooms, open ? "1" : "0"); }
bool OtherOpen() { return coop::config::ResolveFlag(::coop::config_registry::rows::world_backrooms); }

// At the base, where little is lost: a client joins, and wakes after a death, at the fence.
bool GoToBase() {
    // The base's door, where the game itself puts a player: beside the tower one may stand inside a wall, and the game answers
    // that with a trip to the other map.
    return ue_wrap::engine::TeleportTo(Me(), {-535.f, 310.f, 6665.f}, ue_wrap::FRotator{});
}

std::wstring Heard() { return std::to_wstring(g_ear.Radio()) + L" frames by radio, the loss reads " + std::to_wstring(g_ear.Loss()); }

void Next(ULONGLONG wait = 0) {
    ++g_step;
    g_at = ::GetTickCount64() + wait;
    g_ear.Restart();
}

// True at the end.
bool ClientStep(coop::net::Session* session) {
    switch (g_step) {
    case 0:
        if (Take(kKeyKept)) Next(kStepMs);
        return false;
    case 1:
        Judge(GoToBase(), "the client stands at the base");
        Judge(Pocket(), "a walkie-talkie in the client's inventory");
        Next(kStepMs);
        return false;
    case 2:
        if (!g_heard) {
            if (!WK::OnAir() || g_ear.Radio() < kFrames || g_ear.Loss() >= 0.9f) return false;   // its ears are on their way from the fence
            Judge(true, "in the world the client hears the host", Heard());
            g_heard = true;
        }
        if (!OtherOpen()) return false;   // the host opens it once it heard this client
        Judge(Travel(), "the client goes to another map");
        Next();
        return false;
    case 3:
        if (!LV::CurrentLevel() || !BelowTheWorld()) return false;
        Next(kStepMs);
        return false;
    case 4:
        if (g_ear.Radio() < kFrames) return false;
        Judge(g_ear.Loss() >= 1.f, "there it hears nothing but static", Heard());
        ue_wrap::engine::InvokeAddPlayerDamage(Me(), 1000.f, /*blood=*/true);
        Next();
        return false;
    case 5: {
        float health = 0.f;
        if (LV::Visiting() || LV::ReturnPending() || BelowTheWorld() || !ue_wrap::vitals::Read(ue_wrap::vitals::Field::Health, &health) ||
            health <= 0.f)
            return false;
        Judge(GoToBase(), "after a death there the client stands at the base again");
        Next(kQuietMs);
        return false;
    }
    case 6:
        if (g_ear.Radio() < kFrames) return false;
        g_before = Look();
        Judge(g_before.walkies == 1 && g_before.kept == 1 && g_before.on, "after a death there the client has it still", Say(g_before));
        Judge(g_ear.Loss() < 0.9f, "back in the world it hears the host again", Heard());
        Judge(Dream(), "a nightmare begins");
        Next(kStepMs);
        return false;
    case 7: {
        const Seen s = Look();
        Judge(SLP::IsDreaming() && s.walkies == 0 && !WK::OnAir(), "no walkie-talkie in the client's dream", Say(s));
        Judge(coop::player_inventory_sync::SendProfileNow(session), "the client's profile goes to the host");
        Next(kQuietMs);
        return false;
    }
    case 8:
        Judge(SLP::IsDreaming() && g_ear.Radio() == 0, "in the dream the client hears no radio", Heard());
        LeaveDream();
        Next(kStepMs);
        return false;
    case 9:
        JudgeBack("after the dream it is back, once, as it was");
        Next(kQuietMs);
        return false;
    default:
        if (g_ear.Radio() < kFrames) return false;
        Judge(g_ear.Loss() < 0.9f, "and the client hears the host again", Heard());
        return true;
    }
}

int g_told = -1;   // how often the profile that came in the client's dream has the walkie-talkie; -1 before one came

void OnProfile(uint8_t slot, const std::string&, coop::player_profile_store::PutOutcome, const coop::player_profile::Profile& profile,
               const std::vector<uint8_t>&) {
    if (slot != 1 || coop::sleep_sync::PeerState(1) != coop::net::SleepPeerState::Dreaming) return;
    g_told = 0;
    for (const auto& r : profile.items.inventory) g_told += r.key == kKeyKept;
}

bool HostStep() {
    const bool dreams = coop::sleep_sync::PeerState(1) == coop::net::SleepPeerState::Dreaming;
    switch (g_step) {
    case 0:
        if (!Take(kKeyHeld)) return false;
        coop::player_inventory_sync::SubscribeProfileArrived(&OnProfile);
        Next();
        return false;
    case 1:
        if (g_ear.Radio() < kFrames || g_ear.Loss() >= 0.9f) return false;   // the client is on its way from the fence
        Judge(true, "in the world the host hears the client", Heard());
        OpenTheOther(true);
        Next();
        return false;
    case 2:
        if (!LV::SlotBelow(1)) return false;
        OpenTheOther(false);   // who is there finishes the visit, and is put to the base after it
        Next(kStepMs);
        return false;
    case 3:
        if (g_ear.Radio() < kFrames) return false;
        Judge(g_ear.Loss() >= 1.f, "from another map the host hears nothing but static", Heard());
        Next();
        return false;
    case 4:
        if (!dreams) return false;
        Next(kStepMs);
        return false;
    case 5:
        if (dreams && g_told < 0) return false;
        Judge(g_told == 1, "what the host keeps of the client in the dream has it once", std::to_wstring(g_told));
        Judge(g_ear.Radio() == 0, "from a dream the host hears no radio", Heard());
        ++g_step;
        return false;
    case 6:
        if (dreams) return false;
        Next(kStepMs);
        return false;
    default:
        if (g_ear.Radio() < kFrames) return false;
        Judge(g_ear.Loss() < 0.9f, "after the dream the host hears the client", Heard());
        return true;
    }
}

}  // namespace

void Tick(coop::net::Session* session) {
    static bool sDone = false;
    if (Mode() == "off" || sDone || !session || !session->running() || !Me()) return;
    const bool pair = Mode().rfind("pair", 0) == 0;
    const bool host = session->role() == coop::net::Role::Host;
    if (pair && (host ? !session->AnyWorldReadyPeer() : !coop::net_pump::HasAnnouncedWorldReady())) return;
    const ULONGLONG now = ::GetTickCount64();
    if (!g_start) {
        g_start = now;
        g_at = now + kSettleMs;
        g_ear.slot = host ? 1 : 0;
        void* const tower = host ? ue_wrap::radio_tower::Instance() : nullptr;
        if (tower) ue_wrap::radio_tower::SetBroken(tower, false, false);
        if (pair && host) OpenTheOther(false);
    }
    if (now < g_at) return;
    if (!pair) g_at = now + kStepMs;
    const bool late = now - g_start > kBoundMs;
    if (!late && !(pair ? host ? HostStep() : ClientStep(session) : AloneStep())) return;
    sDone = true;
    RV::Say(pair && host ? "walkie-away-host" : kTag, late ? RV::Outcome::Invalid : g_failed ? RV::Outcome::Fail : RV::Outcome::Pass,
            "%d failed, at step %d", g_failed, g_step);
}

}  // namespace coop::dev::walkie_away_drill

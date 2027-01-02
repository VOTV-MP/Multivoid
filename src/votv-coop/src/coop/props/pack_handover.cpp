// coop/props/pack_handover.cpp -- see coop/props/pack_handover.h.

#include "coop/props/pack_handover.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"  // the hand-over drill's rows
#include "coop/element/registry.h"
#include "coop/items/inventory_wire.h"
#include "coop/items/item_contents.h"
#include "coop/items/money_counts.h"
#include "coop/items/player_inventory_sync.h"
#include "coop/items/player_profile.h"
#include "coop/items/player_profile_stream.h"
#include "coop/net/session.h"
#include "coop/notice/hint_feed.h"
#include "coop/player/player_profile_store.h"
#include "coop/player/players_registry.h"
#include "coop/props/container_act_host.h"
#include "coop/props/container_act_request.h"
#include "coop/props/container_act_state.h"
#include "coop/props/container_birth.h"
#include "coop/props/prop_drop_intent.h"
#include "coop/props/prop_hold.h"
#include "coop/session/net_pump.h"
#include "coop/session/player_handshake.h"

#include "l10n/l10n.h"

#include "ue_wrap/actors/begin_equipment.h"
#include "ue_wrap/actors/container_inventory.h"
#include "ue_wrap/actors/container_view.h"
#include "ue_wrap/actors/inventory.h"
#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/facts/function_row.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace coop::props::pack_handover {
namespace {

namespace caw = coop::props::container_act_wire;
namespace PP  = coop::player_profile;
namespace PS  = coop::player_profile_store;
namespace PST = coop::player_profile_stream;
namespace IW  = coop::inventory_wire;
namespace EL  = coop::element;
namespace R   = ue_wrap::reflection;
namespace ci  = ue_wrap::container_inventory;
namespace cv  = ue_wrap::container_view;
namespace inv = ue_wrap::inventory;
namespace sg  = ue_wrap::script_gate;
namespace SR  = ue_wrap::save_record;
using coop::net::ContainerActFamily;
using coop::net::ContainerActReason;
using Clock = std::chrono::steady_clock;

UE_FACT_FN(kRowEquip, "pack_handover", L"prop_backpack_C", L"equip", Declared);
constexpr int kTagEquip = 0x50484F31;  // "PHO1"

constexpr int kFileTries = 3;
constexpr auto kTryAgain = std::chrono::seconds(1);

coop::net::Session* g_session = nullptr;

// Guest: the pack of a hand-over, in memory until it is filed or kept.
struct Held {
    uint32_t serial = 0;
    SR::SaveRecord record;
    int tries = 0;
    Clock::time_point nextTry{};
};
std::optional<Held> g_held;
std::vector<SR::SaveRecord> g_kept;  // packs this world could not take: added to every profile sent
uint32_t g_eid = 0;                  // the prop last asked for, for the log
bool g_holding = false;              // [dev] the profile is held back from the ask on

bool IsPackClass(void* cls) {
    void* const base = R::FindClass(L"prop_backpack_C");  // a hit is cached
    return cls && base && R::IsDescendantOfAny(cls, &base, 1);
}

// ---- the guest's ask ------------------------------------------------------------------------------------------

enum class Worn : uint8_t { Room, NoRoom, Unread };

// Whether the game would put a pack on: a free equipment slot, and no pack worn.
Worn ReadWorn() {
    inv::PlayerInventory own;
    if (!inv::ReadAll(own)) return Worn::Unread;
    bool room = false;
    for (const inv::EquipRecord& e : own.equipment) {
        if (e.data.className.empty()) room = true;
        else if (IsPackClass(R::FindClass(e.data.className.c_str()))) return Worn::NoRoom;
    }
    return room ? Worn::Room : Worn::NoRoom;
}

sg::Verdict NotYet() {
    coop::hint_feed::Say(std::string(l10n::T("Not ready yet, try again in a moment.")), coop::hint_feed::Kind::Refusal);
    return sg::Verdict::Cancel;
}

// A guest's equip() on a shared backpack is not run: the host is asked. The game's own body runs where it would only say
// no (no free place, or a pack worn already), so its own hint shows.
sg::Verdict PreEquip(const sg::Call& c) {
    if (!g_session || !g_session->connected() || g_session->role() != coop::net::Role::Client) return sg::Verdict::Run;
    // [dev] the red of the whole lane.
    static const bool s_off = coop::config::ResolveFlag(::coop::config_registry::rows::pack_gate_off);
    if (s_off) return sg::Verdict::Run;
    const uint32_t eid = EL::Registry::Get().EidForActor(c.object);
    if (eid == EL::kInvalidId)   // the guest's own in an announced world; a host's pack not yet bound otherwise
        return coop::net_pump::IsInAnnouncedWorld(c.object) ? sg::Verdict::Run : NotYet();
    const Worn worn = ReadWorn();
    if (worn == Worn::NoRoom) return sg::Verdict::Run;
    if (worn == Worn::Unread || coop::props::container_birth::IsBirthSlice(eid)) return NotYet();
    if (!coop::player_inventory_sync::ProfileReported()) {   // passes when the player's items fit again, if at all
        coop::hint_feed::Say(std::string(l10n::T("Your items are not being saved right now, so this backpack "
                                                 "stays here.")),
                             coop::hint_feed::Kind::Refusal);
        return sg::Verdict::Cancel;
    }
    caw::Request r;
    r.family = static_cast<uint8_t>(ContainerActFamily::Equip);
    r.eid = eid;
    if (coop::props::container_act_request::Ask(r)) {
        // [dev] the profile is held back from here on.
        static const bool s_hold = coop::config::ResolveFlag(::coop::config_registry::rows::pack_hold_profile);
        g_holding = s_hold;
        g_eid = eid;
        UE_LOGI("pack_handover: ask eid=%u serial=0", eid);
    }
    return sg::Verdict::Cancel;  // a refused ask has shown its own line, and an open act shows nothing
}

// ---- the guest's filing ---------------------------------------------------------------------------------------

// One try, on a copy: the contents given a slot of this world's save object, then the pack worn, or else written into
// the inventory list as a join's apply writes one. PlaceNested consumes what it is given, even when it fails.
bool File(SR::SaveRecord r) {
    void* const save = inv::ResolveSaveSlot();
    if (!save) return false;
    if (r.nestedCarried) {
        // [dev] the cannotfile arm.
        static const bool s_fail = coop::config::ResolveFlag(::coop::config_registry::rows::pack_file_fail);
        std::unordered_set<int32_t> given;  // a second container of one key takes its own slot, as at a join's apply
        if (s_fail || !ci::PlaceNested(save, r, SR::ClassLoad::Immediate, &given)) return false;
        r.nestedCarried = false;  // placed: the record writer must not place it a second time
        r.nested.clear();
    }
    bool added = false;
    if (ue_wrap::begin_equipment::GiveRecord(r, added) && added) return true;
    inv::PlayerInventory all;
    if (!inv::ReadAll(all)) return false;
    all.inventory.push_back(std::move(r));
    if (!inv::ApplyToSaveObject(save, all)) return false;
    if (void* const own = cv::OwnInventory())
        ci::RederiveShownState(own, ci::InventoryOf(own));  // the names and the volume a raw write leaves behind
    return true;
}

// The news of a hand-over: one pack in the list of the profile it came in. Held from here on; Tick files it.
bool OnNews(uint32_t serial, PST::Arrived& arrived) {
    auto& list = arrived.profile.items.inventory;
    if (g_held || list.size() != 1) return false;
    g_held = Held{serial, std::move(list.front())};
    return true;
}

// Every profile about to be sent; false holds it.
bool CompleteOutgoing(inv::PlayerInventory& items) {
    if (g_holding) return false;
    // [dev] the cannotfile arm's red.
    static const bool s_drop = coop::config::ResolveFlag(::coop::config_registry::rows::pack_file_fail_drop);
    if (!s_drop) items.inventory.insert(items.inventory.end(), g_kept.begin(), g_kept.end());
    return true;
}

// ---- the host's step ------------------------------------------------------------------------------------------

// Whether every container in `r`, the pack itself among them, brought its contents along.
bool AllCarried(const SR::SaveRecord& r) {
    if (ci::IsContainerRecord(r) && !r.nestedCarried) return false;
    return std::all_of(r.nested.begin(), r.nested.end(), AllCarried);
}

// The hand-over of `eid` to the guest in `slot`, in one call, nothing changed unless Granted: the pack read with all its
// contents, added to the inventory list of the guest's stored profile (a worn entry has a name, key and tag that only the
// game's AddEquipment writes), the news sent under a new serial, the prop ended, its counted items seeded as the guest's.
ContainerActReason HandOver(uint8_t slot, uint32_t eid, uint32_t& serial, const char*& why) {
    if (coop::players::Registry::Get().LifeOf(slot) == coop::players::PuppetLife::Dead) {
        why = "the asker is down";
        return ContainerActReason::Dead;
    }
    if (PST::GuidHeldByNewerJoin(slot)) {
        why = "a later join holds the identity";
        return ContainerActReason::NotNow;
    }
    void* const actor = EL::LivePropActor(eid);
    if (!actor) {
        why = "the pack is gone";
        return ContainerActReason::Gone;
    }
    const coop::prop_hold::Holder holder = coop::prop_hold::WhoHolds(actor, slot);
    // [dev] the red of the holder's check.
    static const bool s_anyHolder = coop::config::ResolveFlag(::coop::config_registry::rows::pack_holder_off);
    if (holder != coop::prop_hold::Holder::None && !s_anyHolder) {
        why = coop::prop_hold::HolderWhy(holder);
        return ContainerActReason::NotNow;
    }
    SR::SaveRecord pack;
    if (!SR::CaptureRecord(actor, pack) || ci::AttachNested(pack) != ci::NestRead::Whole || !AllCarried(pack)) {
        why = "the pack does not read whole";
        return ContainerActReason::CannotCarry;
    }
    if (PST::Uncovered(slot)) {
        why = "the last hand-over is not covered yet";
        return ContainerActReason::NotNow;
    }
    const std::string& guid = coop::player_handshake::GuidForSlot(slot);
    std::vector<uint8_t> stored;
    PP::Profile profile;
    if (guid.empty() || PS::Get(guid, stored) != PS::Found::Yes || !IW::Deserialize(stored, profile)) {
        why = "no stored profile of this version";
        return ContainerActReason::NotNow;
    }
    profile.items.inventory.push_back(pack);
    const std::vector<uint8_t> next = IW::Serialize(profile);
    PP::Profile back;
    if (IW::NestedCount(profile.items) > IW::kMaxNestedRecords || next.size() > IW::kMaxProfileBytes ||
        !IW::Deserialize(next, back)) {
        why = "the profile with the pack is past its bounds";
        return ContainerActReason::CannotCarry;
    }
    if (PS::Put(guid, std::vector<uint8_t>(next), PS::NickForJson(coop::player_handshake::NicknameForSlot(slot))) !=
        PS::PutOutcome::Stored) {
        why = "the store did not take the profile";
        return ContainerActReason::NotNow;
    }
    coop::money_counts::AddRecord(slot, pack, "a backpack handed over");
    PP::Profile news;
    news.items.inventory.push_back(std::move(pack));
    serial = PST::SendNews(slot, eid, IW::Serialize(news));
    if (cv::Viewed() == actor) cv::Close();  // the host's own screen on it
    ue_wrap::engine::DestroyActor(actor);    // the destroy seam tells the guests
    coop::item_contents::SeedFromStoredProfile(slot, guid, next);
    return ContainerActReason::Granted;
}

// The host granted the ask. Only the dev row pack_hold_profile acts on it: the last profile sent before the ask goes once
// more, and 'pack_handover: held profile answered' follows when the host has taken it.
void OnGranted() {
    if (!g_holding) return;  // [dev] pack_hold_profile alone
    const uint32_t eid = g_eid;
    const bool sent = PST::ResendLast([eid](bool done, uint32_t serial) {
        if (done) UE_LOGI("pack_handover: held profile answered eid=%u serial=%u", eid, serial);
        else UE_LOGW("pack_handover: the held profile was not taken eid=%u serial=%u", eid, serial);
    });
    if (!sent) UE_LOGW("pack_handover: no held profile to send eid=%u", eid);
}

// Whether the ask for the pack `eid` waits: a hold or a slot's reservation stands on it, a record is still owed back into
// it, or its contents have not arrived.
bool Waits(uint32_t eid) {
    for (int slot = 1; slot < coop::net::kMaxPeers; ++slot)
        if (coop::prop_hold::ReservedEid(slot) == eid) return true;
    return coop::props::container_act_state::Live().HoldOn(eid) || coop::props::container_act_host::OwesRestore(eid) ||
           coop::props::container_birth::Awaited(EL::LivePropActor(eid), 0);
}

bool IsPack(uint32_t eid) {
    void* const actor = EL::LivePropActor(eid);
    return actor && IsPackClass(R::ClassOf(actor));
}

// The end of one judged ask, before its reply goes: on a grant the pack is handed over in this call. True when that could
// not be done and `reply`, a grant, was turned into a refusal.
bool Judged(uint8_t slot, uint32_t eid, coop::net::ContainerActReplyPayload& reply) {
    const bool granted = reply.granted != 0;
    uint32_t serial = 0;
    const char* why = "the ask did not pass";
    if (granted) {
        const ContainerActReason reason = HandOver(slot, eid, serial, why);
        if (reason == ContainerActReason::Granted) {
            UE_LOGI("pack_handover: granted eid=%u serial=%u (slot %u)", eid, serial, static_cast<unsigned>(slot));
            return false;
        }
        reply.granted = 0;
        reply.reason = static_cast<uint8_t>(reason);
    }
    UE_LOGI("pack_handover: refused eid=%u serial=0 (slot %u reason %u: %s)", eid, static_cast<unsigned>(slot),
            static_cast<unsigned>(reply.reason), why);
    return granted;
}

}  // namespace

void Install(coop::net::Session* session) {
    g_session = session;
    PST::SetNewsHandler(&OnNews);
    PST::SetOutgoingFn(&CompleteOutgoing);
    coop::props::container_act_request::SetEquipGranted(&OnGranted);
    coop::props::container_act_host::SetEquipFamily({&Waits, &IsPack, &Judged});
    static bool s_watched = false;
    if (s_watched) return;
    s_watched = true;
    if (!sg::WatchName(kRowEquip, kTagEquip, &PreEquip, nullptr))
        UE_LOGE("pack_handover: the equip() watch did not register -- a guest puts a backpack on unasked");
}

void Tick() {
    if (!g_held) return;
    const Clock::time_point now = Clock::now();
    if (now < g_held->nextTry) return;
    const uint32_t serial = g_held->serial;
    if (File(g_held->record)) {
        UE_LOGI("pack_handover: filed eid=%u serial=%u", g_eid, serial);
        // As for a pack taken natively: taken off with full pockets, it is placed by a drop intent under this key.
        coop::prop_drop_intent::NoteClientKeyedDestroy(g_held->record.key);
    } else if (++g_held->tries < kFileTries) {
        g_held->nextTry = now + kTryAgain;
        return;
    } else {
        UE_LOGW("pack_handover: kept eid=%u serial=%u", g_eid, serial);
        coop::hint_feed::Say(std::string(l10n::T("The backpack will be in your inventory when you join again.")),
                             coop::hint_feed::Kind::Notice);
        g_kept.push_back(std::move(g_held->record));
    }
    g_held.reset();
    PST::Cover(serial);
    coop::player_inventory_sync::SendProfileNow(g_session);
}

void OnDisconnect() {
    g_held.reset();
    g_kept.clear();
    g_eid = 0;
    g_holding = false;
}

}  // namespace coop::props::pack_handover

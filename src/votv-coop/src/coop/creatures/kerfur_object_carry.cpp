// coop/creatures/kerfur_object_carry.cpp -- see coop/creatures/kerfur_object_carry.h.

#include "coop/creatures/kerfur_object_carry.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/creatures/kerfur_command_answer.h"
#include "coop/element/registry.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_drive_host.h"
#include "coop/props/prop_key_index.h"
#include "coop/requester_feedback/requester_feedback.h"

#include "ue_wrap/actors/container_inventory.h"
#include "ue_wrap/actors/kerfur.h"
#include "ue_wrap/actors/kerfur_hold.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/prop_gather.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine_mainplayer.h"

#include <cstddef>
#include <string>
#include <vector>

namespace coop::kerfur_object_carry {
namespace {

namespace EL = coop::element;
namespace HC = coop::hand_carry;
namespace KA = coop::kerfur_command_answer;
namespace KH = ue_wrap::kerfur_hold;
namespace R  = ue_wrap::reflection;
using KR = coop::net::kerfur_command_answer::KerfurRefusal;

constexpr uint64_t kRestWaitMs = 10000;   // the dropped prop's id and its fall: the game pockets nothing whose body is driven
constexpr uint64_t kCopyWaitMs = 10000;   // the returned prop's copy, loose: its spawn and its fall's end left the host first

// HOST: a take back whose dropped prop has no id yet, or still falls. The game's drop keeps the record's key, which names the prop.
struct Owed {
    uint8_t slot;
    uint32_t requestId;
    std::wstring key;
    uint64_t sinceMs;
};
std::vector<Owed> g_owed;

// CLIENT: a returned prop with no loose copy here yet.
struct Returned {
    uint32_t eid;
    uint64_t sinceMs;
};
std::vector<Returned> g_returned;

void Refuse(coop::net::Session* s, uint8_t slot, uint32_t requestId, KR why) {
    KA::SendRefused(s, slot, requestId, static_cast<uint8_t>(why));
}

void TakeBack(coop::net::Session* s, uint32_t eid, void* omega, void* held, uint8_t slot, uint32_t requestId) {
    const std::wstring key = ue_wrap::prop::GetInteractableKeyString(held);
    void* left = nullptr;
    if (!KH::CallDropObject(omega) || !KH::ReadHeld(omega, left) || left) {
        UE_LOGW("kerfur_object: HOST Omega eid=%u did not let go of what it carries for slot %u", eid,
                static_cast<unsigned>(slot));
        Refuse(s, slot, requestId, KR::Unavailable);
        return;
    }
    UE_LOGI("kerfur_object: HOST Omega eid=%u let go of '%ls' for slot %u", eid, key.c_str(), static_cast<unsigned>(slot));
    if (key.empty() || key == L"None") {
        UE_LOGW("kerfur_object: HOST what it let go has no key to name it by -- it stays at the Omega's feet");
        return;
    }
    g_owed.push_back(Owed{slot, requestId, key, coop::net::NowMs()});
}

void Give(coop::net::Session* s, uint32_t eid, void* omega, uint8_t slot, uint32_t requestId,
          const ue_wrap::save_record::SaveRecord& given) {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(slot);
    void* const puppet = rp && rp->valid() ? rp->GetActor() : nullptr;
    HC::HandScope hand(slot, given);
    if (!puppet || !hand.ok()) {
        Refuse(s, slot, requestId, KR::Unavailable);
        return;
    }
    {
        coop::requester_feedback::Scope feedback(slot, 0);
        ue_wrap::kerfur::RunActionName(omega, puppet, L"take_object");
    }
    void* held = nullptr;
    const bool taken = hand.Consumed() && KH::ReadHeld(omega, held) && held;
    hand.Close();
    UE_LOGI("kerfur_object: HOST slot %u's %ls %s Omega eid=%u", static_cast<unsigned>(slot), given.className.c_str(),
            taken ? "is carried by" : "was not taken by", eid);
    if (taken) KA::SendConsumed(s, slot, requestId);
    else Refuse(s, slot, requestId, KR::Unavailable);
}

}  // namespace

std::optional<HC::Capture> CaptureHeld() {
    void* const held = HC::LocalHeld();
    if (!held || !R::IsLive(held)) return std::nullopt;
    if (ue_wrap::container_inventory::IsContainer(held)) {
        UE_LOGI("kerfur_object: CLIENT the held %ls is a container -- take_object goes without it", R::ClassNameOf(held).c_str());
        return std::nullopt;
    }
    std::optional<HC::Capture> c = HC::CaptureHeld(held);
    if (!c)
        UE_LOGW("kerfur_object: CLIENT the held %ls has no record the host would take -- take_object goes without it",
                R::ClassNameOf(held).c_str());
    return c;
}

HC::TailVerdict JudgeTail(const ue_wrap::save_record::SaveRecord& tail, uint8_t slot, uint64_t arrivalMs, const char** why) {
    if (ue_wrap::container_inventory::IsContainerRecord(tail)) {
        if (why) *why = "tail is a container's record";
        return HC::TailVerdict::Malformed;   // no client's press sends one
    }
    return HC::JudgeTail(tail, slot, arrivalMs, nullptr, why);
}

void Run(coop::net::Session* session, uint32_t eid, void* omega, uint8_t slot, uint32_t requestId,
         const ue_wrap::save_record::SaveRecord* given) {
    void* held = nullptr;
    if (!KH::ReadHeld(omega, held)) Refuse(session, slot, requestId, KR::Unavailable);
    else if (held) TakeBack(session, eid, omega, held, slot, requestId);
    else if (given) Give(session, eid, omega, slot, requestId, *given);
    else if (!coop::hand_item::HeldItem(slot).empty()) Refuse(session, slot, requestId, KR::Unavailable);   // it holds what cannot travel
    else UE_LOGI("kerfur_object: HOST slot %u's take_object on Omega eid=%u: empty hands on both sides, as in the game nothing "
                 "happens", static_cast<unsigned>(slot), eid);
}

void OnReturned(uint32_t propEid) {
    static const bool off = coop::config::ResolveEnum(coop::config_registry::rows::kerfur_hold_red) == "pocket";
    if (off) {
        UE_LOGW("kerfur_object: kerfur_hold_red=pocket -- CLIENT leaves the returned prop eid=%u where it lies", propEid);
        return;
    }
    g_returned.push_back(Returned{propEid, coop::net::NowMs()});
}

void Tick(coop::net::Session* session) {
    if (g_owed.empty() && g_returned.empty()) return;
    const uint64_t now = coop::net::NowMs();
    for (size_t i = 0; i < g_owed.size();) {
        const Owed& o = g_owed[i];
        void* const prop = coop::prop_key_index::Find(o.key);
        const EL::ElementId id = prop ? EL::Registry::Get().EidForActor(prop) : EL::kInvalidId;
        const bool named = id != EL::kInvalidId && id != 0;
        if ((!named || coop::prop_drive_host::IsDriven(prop)) && now - o.sinceMs < kRestWaitMs) { ++i; continue; }
        if (named) KA::SendReturned(session, o.slot, o.requestId, static_cast<uint32_t>(id));
        else UE_LOGW("kerfur_object: HOST '%ls' got no element id -- it stays at the Omega's feet", o.key.c_str());
        g_owed.erase(g_owed.begin() + static_cast<std::ptrdiff_t>(i));
    }
    for (size_t i = 0; i < g_returned.size();) {
        const Returned r = g_returned[i];
        void* const prop = EL::LivePropActor(static_cast<EL::ElementId>(r.eid));
        if ((!prop || !ue_wrap::prop_gather::IsGatherable(prop)) && now - r.sinceMs < kCopyWaitMs) { ++i; continue; }
        g_returned.erase(g_returned.begin() + static_cast<std::ptrdiff_t>(i));
        bool taken = false;
        const bool ran = prop && ue_wrap::engine::CallPutObjectInventory2(coop::players::Registry::Get().Local(), prop, false, taken);
        UE_LOGI("kerfur_object: CLIENT the Omega's prop eid=%u came back -- %s", r.eid,
                ran ? "pocketed as any prop is" : prop ? "the pocket could not run" : "no copy of it came");
    }
}

void OnDisconnect() {
    g_owed.clear();
    g_returned.clear();
}

}  // namespace coop::kerfur_object_carry

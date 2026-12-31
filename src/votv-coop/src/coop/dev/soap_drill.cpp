// coop/dev/soap_drill.cpp -- see coop/dev/soap_drill.h.

#include "coop/dev/soap_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_hand.h"
#include "coop/dev/drill_marker.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/roster.h"
#include "coop/props/prop_act_request.h"
#include "coop/props/prop_act_state.h"
#include "coop/props/prop_snapshot.h"
#include "coop/save/join_window_baseline.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/actors/prop_use.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"

#include <windows.h>

#include <cstdint>
#include <cstring>

namespace coop::dev::soap_drill {
namespace {

namespace DM = coop::dev::drill_marker;
namespace E  = ue_wrap::engine;
namespace PU = ue_wrap::prop_use;
namespace R  = ue_wrap::reflection;
namespace RV = coop::rig_verdict;

constexpr const wchar_t* kBarPath = L"/Game/objects/prop_food_soap.prop_food_soap_C";
constexpr const wchar_t* kSpongeCls = L"prop_sponge_C";
constexpr uint64_t kBoundMs = 60000;    // a step that ends on no event is INVALID after this
constexpr int32_t kStart = 2;           // the uses the bar stands with
constexpr uint32_t kGone = 0xFF;        // a count's word for a bar that is not there
constexpr float kBesideCm = 90.f;       // the bar stands this far ahead of the client's body

// The host's two markers: the bar's element id, then its go for the second use. The client's two: the use's number in the top
// byte, the count its copy reads once the use has settled below it.
enum class St { Start, Named, Copy, Hand, Use, Settle, Go, Answer1, Answer2, Done };
St g_st = St::Start;
uint64_t g_at = 0;
uint32_t g_markBase = 0, g_eid = 0, g_use = 0;
size_t g_expiredAt = 0;       // CLIENT: the asks ended by their time bound before the use
uint32_t g_lateAt = 0;        // CLIENT: the replies that came too late, before the use
bool g_enabled = false;
ue_wrap::CachedObjRef g_bar;   // HOST: the bar it stood

uint64_t Now() { return ::GetTickCount64(); }
void Go(St s) {
    g_st = s;
    g_at = Now();
}

bool On() {
    static const bool on = coop::config::ResolveFlag(::coop::config_registry::rows::soap_drill);
    return on;
}
uint32_t Markers() { return DM::Count(DM::Tag::kSoap) - g_markBase; }
uint32_t Token() { return DM::Last(DM::Tag::kSoap); }

void Verdict(RV::Outcome o, const char* why) {
    RV::Say("soap", o, "%s", why);
    Go(St::Done);
}
void Late(const char* why) {
    if (Now() - g_at > kBoundMs) Verdict(RV::Outcome::Invalid, why);
}

// The count a bar reads, kGone for none.
uint32_t CountOf(void* bar) {
    int32_t left = 0;
    return bar && PU::ReadSoapAmount(bar, left) && left >= 0 ? static_cast<uint32_t>(left) : kGone;
}

bool WriteFloat(void* obj, const wchar_t* name, float v) {
    const int32_t off = obj ? R::FindPropertyOffset(R::ClassOf(obj), name) : -1;
    if (off < 0) return false;
    std::memcpy(static_cast<char*>(obj) + off, &v, sizeof(v));
    return true;
}
bool WriteInt(void* obj, const wchar_t* name, int32_t v) {
    const int32_t off = obj ? R::FindPropertyOffset(R::ClassOf(obj), name) : -1;
    if (off < 0) return false;
    std::memcpy(static_cast<char*>(obj) + off, &v, sizeof(v));
    return true;
}

void HostTick(coop::net::Session& s) {
    switch (g_st) {
    case St::Start: {
        if (!s.IsSlotWorldReady(1) || !coop::prop_snapshot::IsBracketClosed(1) || coop::join_window_baseline::IsLateWindowOpen(1)) {
            g_at = Now();
            return;
        }
        coop::RemotePlayer* const guest = coop::players::Registry::Get().Puppet(1);
        void* const body = guest ? guest->GetActor() : nullptr;
        ue_wrap::FVector at{};
        if (!body || !E::TryGetActorLocation(body, at)) return Late("the client's body is not there");
        const ue_wrap::FVector f = E::GetActorForwardVector(body);
        void* const cls = ue_wrap::asset_load::LoadObjectByPath(kBarPath);
        g_bar.Set(cls ? E::SpawnActor(cls, {at.X + f.X * kBesideCm, at.Y + f.Y * kBesideCm, at.Z}) : nullptr);
        if (!WriteInt(g_bar.Get(), L"soapAmount", kStart)) return Verdict(RV::Outcome::Invalid, "the soap bar did not spawn");
        Go(St::Named);
        return;
    }
    case St::Named: {
        void* const bar = g_bar.Get();
        const coop::element::ElementId eid = bar ? coop::element::Registry::Get().EidForActor(bar) : coop::element::kInvalidId;
        if (eid == coop::element::kInvalidId) return Late("the soap bar took no element id");
        g_eid = static_cast<uint32_t>(eid);
        coop::prop_act_state::Changed(bar);   // the count written by hand is told
        DM::Send(s, DM::Tag::kSoap, g_eid);
        UE_LOGI("[SOAP] the host stands a soap bar with %d uses, eid %u", kStart, g_eid);
        Go(St::Answer1);
        return;
    }
    case St::Answer1: {
        if (Markers() < 1) return Late("the client did not use the bar");
        const uint32_t theirs = Token() & 0xFFFFFFu, mine = CountOf(g_bar.Get());
        UE_LOGI("[SOAP] after the first use: the host's bar reads %u, the client's %u (%u is no bar)", mine, theirs, kGone);
        if (mine != kStart - 1 || theirs != kStart - 1)
            return Verdict(RV::Outcome::Fail, mine == kStart ? "the host's bar still reads 2 after the client's use"
                                                              : "the first use did not leave 1 on both");
        DM::Send(s, DM::Tag::kSoap, 1);
        Go(St::Answer2);
        return;
    }
    case St::Answer2: {
        if (Markers() < 2) return Late("the client did not use the bar again");
        const uint32_t theirs = Token() & 0xFFFFFFu;
        const bool mineGone = !g_bar.Get();
        UE_LOGI("[SOAP] after the second use: the host's bar is %s, the client's reads %u (%u is no bar)",
                mineGone ? "gone" : "there", theirs, kGone);
        return mineGone && theirs == kGone ? Verdict(RV::Outcome::Pass, "two uses asked of the host took the bar on both")
                                           : Verdict(RV::Outcome::Fail, "the last use did not take the bar on both");
    }
    default:
        return;
    }
}

// The player's own use of the bar, on the sponge in its hand.
bool UseBar(void* me, void* bar) {
    static R::InstanceOffset sHoldName{L"holding_name"};
    void* const hand = coop::hand_item::LocalHandActor();
    const int32_t off = sHoldName.Of(me);
    ue_wrap::FVector at{};
    if (!hand || off < 0 || !E::TryGetActorLocation(bar, at) || !WriteFloat(hand, L"soapAmount", 0.f)) return false;
    R::FName name{};
    std::memcpy(&name, static_cast<const char*>(me) + off, sizeof(name));
    return PU::CallPlayerUsedOn(bar, me, nullptr, at, nullptr, hand, name);
}

void ClientTick(coop::net::Session& s) {
    void* const me = coop::players::Registry::Get().Local();
    if (!me || !R::IsLive(me)) return;
    void* const bar = g_eid ? coop::element::LivePropActor(static_cast<coop::element::ElementId>(g_eid)) : nullptr;
    switch (g_st) {
    case St::Start:
        if (!coop::net_pump::HasAnnouncedWorldReady() || coop::join_progress::CurrentPhase() != coop::join_progress::Phase::Idle ||
            Markers() == 0)
            return;
        g_eid = Token();
        Go(St::Copy);
        return;
    case St::Copy:
        if (CountOf(bar) != kStart) return Late("the client's copy of the bar never showed 2 uses");
        if (!coop::dev::drill_hand::TakeIntoHandNow(L"sponge", kSpongeCls))
            return Verdict(RV::Outcome::Invalid, "the client could not take a sponge into its hand");
        Go(St::Hand);
        return;
    case St::Hand: {
        void* const hand = coop::hand_item::LocalHandActor();
        if (!hand || R::ClassNameOf(hand) != kSpongeCls) return Late("the sponge never showed in the client's hand");
        Go(St::Use);
        return;
    }
    case St::Use:
        g_expiredAt = coop::prop_act_request::dev::ExpiredPending();
        g_lateAt = coop::prop_act_request::dev::LastStaleReply().count;
        if (!bar || !UseBar(me, bar)) return Verdict(RV::Outcome::Invalid, "the client's use of the bar could not be called");
        ++g_use;
        Go(St::Settle);
        return;
    case St::Settle: {
        // The ask answered and its replay done, or no ask at all.
        if (coop::prop_act_request::dev::PendingId() != 0) return Late("the client's ask was not answered");
        if (coop::prop_act_request::dev::ExpiredPending() > g_expiredAt || coop::prop_act_request::dev::LastStaleReply().count != g_lateAt)
            return Verdict(RV::Outcome::Invalid, "the client's ask ended by its time bound, unanswered");
        const uint32_t reads = CountOf(bar);
        UE_LOGI("[SOAP] the client's use %u has settled; its copy reads %u (%u is no bar)", g_use, reads, kGone);
        DM::Send(s, DM::Tag::kSoap, (g_use << 24) | reads);
        Go(g_use == 1 ? St::Go : St::Done);
        return;
    }
    case St::Go:
        if (Markers() < 2) return;   // the host's verdict ends the run when the first use was wrong
        Go(St::Use);
        return;
    default:
        return;
    }
}

}  // namespace

void Tick(coop::net::Session* session) {
    if (!session || !On()) return;
    if (!g_enabled) {
        g_enabled = true;
        DM::Enable();
        g_markBase = DM::Count(DM::Tag::kSoap);
        g_at = Now();
    }
    if (coop::roster::LocalIsHost()) HostTick(*session);
    else ClientTick(*session);
}

void OnDisconnect() {
    if (!On()) return;
    g_enabled = false;
    g_st = St::Start;
    g_eid = 0;
    g_use = 0;
    g_bar.Set(nullptr);
}

}  // namespace coop::dev::soap_drill

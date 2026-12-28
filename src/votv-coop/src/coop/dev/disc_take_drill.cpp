// coop/dev/disc_take_drill.cpp -- see coop/dev/disc_take_drill.h.

#include "coop/dev/disc_take_drill.h"

#include "coffee_drill_detail.h"  // co-located private header: SpawnProp

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/director/aimed_grab.h"
#include "coop/dev/drill_marker.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/roster.h"
#include "coop/props/prop_save_data.h"
#include "coop/props/prop_snapshot.h"
#include "coop/save/join_window_baseline.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/actors/floppy_disc.h"
#include "ue_wrap/actors/inventory.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"

#include <windows.h>

#include <cstdint>
#include <memory>
#include <string>

namespace coop::dev::disc_take_drill {
namespace {

namespace DM = coop::dev::drill_marker;
namespace E  = ue_wrap::engine;
namespace FD = ue_wrap::floppy_disc;
namespace PSD = coop::prop_save_data;
namespace R  = ue_wrap::reflection;
namespace RV = coop::rig_verdict;

constexpr uint64_t kBoundMs = 40000;   // a step that ends on no event is INVALID after this
constexpr uint64_t kStandMs = 2500;    // the disc comes to rest and the client's body stands by it first
constexpr size_t   kRows    = 3;
constexpr uint32_t kGripped = 1, kPocketed = 100;   // the client's words: it grips the disc; the rows it pocketed, over kPocketed

enum class St { Start, Named, Stand, Grip, Wait, Pocket, Done };
St g_st = St::Start;
uint64_t g_at = 0;
uint32_t g_markBase = 0, g_eid = 0;
bool g_enabled = false;
ue_wrap::CachedObjRef g_disc;   // HOST: the disc it stood
std::wstring g_key;
std::unique_ptr<coop::director::AimedGrab> g_grab;

uint64_t Now() { return ::GetTickCount64(); }
void Go(St s) { g_st = s; g_at = Now(); }

void Verdict(RV::Outcome o, const char* why) {
    RV::Say("disc_take", o, "%s", why);
    Go(St::Done);
}
void Late(const char* why) { if (Now() - g_at > kBoundMs) Verdict(RV::Outcome::Invalid, why); }

bool On() {
    static const bool on = coop::config::ResolveFlag(::coop::config_registry::rows::disc_take_drill);
    return on;
}
uint32_t Markers() { return DM::Count(DM::Tag::kDiscTake) - g_markBase; }
uint32_t Token() { return DM::Last(DM::Tag::kDiscTake); }

void HostTick(coop::net::Session& s) {
    switch (g_st) {
    case St::Start: {
        if (!s.IsSlotWorldReady(1) || !coop::prop_snapshot::IsBracketClosed(1) || coop::join_window_baseline::IsLateWindowOpen(1)) return;
        // Before the client's body: a client moved to the host's side is taken for a clipped player, and the game sends it to
        // another map.
        coop::RemotePlayer* const guest = coop::players::Registry::Get().Puppet(1);
        void* const body = guest ? guest->GetActor() : nullptr;
        ue_wrap::FVector at{};
        if (!body || !E::TryGetActorLocation(body, at)) return;
        const ue_wrap::FVector f = E::GetActorForwardVector(body);
        g_disc.Set(coop::dev::coffee_drill::detail::SpawnProp(L"prop_floppyDisc_G_C", {at.X + f.X * 90.f, at.Y + f.Y * 90.f, at.Z}, nullptr));
        if (!g_disc.Get()) return Verdict(RV::Outcome::Invalid, "the disc did not spawn");
        Go(St::Named);
        return;
    }
    case St::Named: {
        void* const d = g_disc.Get();
        const coop::element::ElementId e = d ? coop::element::Registry::Get().EidForActor(d) : coop::element::kInvalidId;
        if (e == coop::element::kInvalidId) return Late("the disc took no element id");
        g_key = ue_wrap::prop::GetKeyString(d);
        DM::Send(s, DM::Tag::kDiscTake, static_cast<uint32_t>(e));
        Go(St::Grip);
        return;
    }
    case St::Grip: {
        if (Markers() < 1) return Late("the client did not grip the disc");
        void* const d = g_disc.Get();
        FD::DiscContent c;
        if (!d || !FD::ReadDiscContent(d, c)) return Verdict(RV::Outcome::Invalid, "the host's disc could not be read");
        c.data.clear();
        for (size_t i = 0; i < kRows; ++i) c.data.push_back(L"disc take drill row " + std::to_wstring(i));
        if (!FD::WriteDiscContent(d, c) || !PSD::Publish(&s, d, g_key))
            return Verdict(RV::Outcome::Invalid, "the host's disc could not be written and published");
        UE_LOGI("[DISC-TAKE] the client grips the disc; the host wrote %zu rows and published them", kRows);
        Go(St::Pocket);
        return;
    }
    case St::Pocket: {
        if (Markers() < 2) return Late("the client did not pocket the disc");
        const uint32_t rows = Token() - kPocketed;
        UE_LOGI("[DISC-TAKE] the client pocketed the disc with %u row(s) of %zu", rows, kRows);
        return rows == kRows ? Verdict(RV::Outcome::Pass, "a disc gripped before its files arrived was pocketed with them")
                             : Verdict(RV::Outcome::Fail, "a disc gripped before its files arrived was pocketed without them");
    }
    default:
        return;
    }
}

void ClientTick(coop::net::Session& s) {
    void* const me = coop::players::Registry::Get().Local();
    if (!me || !R::IsLive(me)) return;
    void* const d = g_eid ? coop::element::LivePropActor(static_cast<coop::element::ElementId>(g_eid)) : nullptr;
    switch (g_st) {
    case St::Start:
        if (!coop::net_pump::HasAnnouncedWorldReady() || coop::join_progress::CurrentPhase() != coop::join_progress::Phase::Idle ||
            Markers() == 0)
            return;
        g_eid = Token();
        Go(St::Named);
        return;
    case St::Named:
        if (!d) return Late("the host's disc does not show on the client");
        if (Now() - g_at < kStandMs) return;
        g_key = ue_wrap::prop::GetKeyString(d);
        Go(St::Stand);
        return;
    case St::Stand:
        if (Now() - g_at < kStandMs) return;
        if (!d) return Verdict(RV::Outcome::Invalid, "the disc left the client's world");
        g_grab = std::make_unique<coop::director::AimedGrab>(me, d);
        Go(St::Grip);
        return;
    case St::Grip: {
        const coop::director::GrabState g = g_grab->Tick();
        if (g == coop::director::GrabState::Working) return Late("the grip did not end");
        if (g == coop::director::GrabState::Failed) {
            UE_LOGW("[DISC-TAKE] the grip failed: %s", g_grab->Why());
            return Verdict(RV::Outcome::Invalid, "the client could not grip the disc");
        }
        DM::Send(s, DM::Tag::kDiscTake, kGripped);
        Go(St::Wait);
        return;
    }
    case St::Wait: {
        if (!PSD::dev::Unsettled(g_key)) return Late("the disc's record did not wait for the grip");
        bool taken = false;
        if (!d || !E::CallPutObjectInventory2(me, d, true, taken)) return Verdict(RV::Outcome::Invalid, "the client could not pocket the disc");
        UE_LOGI("[DISC-TAKE] the record waits for the grip; the client pockets the disc");
        Go(St::Pocket);
        return;
    }
    case St::Pocket: {
        ue_wrap::save_record::SaveRecord rec;
        if (!ue_wrap::inventory::ReadByKey(g_key, rec)) return Late("the disc did not reach the client's inventory");
        const uint32_t rows = rec.strings.empty() ? 0u : static_cast<uint32_t>(rec.strings[0].size());
        UE_LOGI("[DISC-TAKE] the client's inventory holds the disc with %u row(s)", rows);
        DM::Send(s, DM::Tag::kDiscTake, kPocketed + rows);
        Go(St::Done);
        return;
    }
    case St::Done:
        return;
    }
}

}  // namespace

void Tick(coop::net::Session* session) {
    if (!session || !On()) return;
    if (!g_enabled) {
        g_enabled = true;
        DM::Enable();
        g_markBase = DM::Count(DM::Tag::kDiscTake);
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
    g_key.clear();
    g_grab.reset();
    g_disc.Set(nullptr);
}

}  // namespace coop::dev::disc_take_drill

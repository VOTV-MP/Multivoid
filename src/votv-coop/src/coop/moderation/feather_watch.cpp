// coop/moderation/feather_watch.cpp -- see coop/moderation/feather_watch.h.

#include "coop/moderation/feather_watch.h"

#include "coop/commands/command_sync.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/moderation/lightning_list.h"
#include "coop/moderation/lightning_verdict.h"
#include "coop/net/net_clock.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster_ledger.h"
#include "coop/props/prop_drop_intent.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/facts/function_row.h"

#include <algorithm>
#include <string>

namespace coop::feather_watch {
namespace {

namespace LL = coop::lightning_list;
namespace LV = coop::lightning_verdict;
namespace N  = coop::net;
namespace PD = coop::prop_drop_intent;
namespace R  = ue_wrap::reflection;
namespace SG = ue_wrap::script_gate;

constexpr const wchar_t* kNest = L"prop_birdnest_C";

// The two bodies that write the player's droppedItem, the actor a drop put into the world.
UE_FACT_FN(kRowSimulateDrop, "feather_watch", L"mainPlayer_C", L"simulateDrop", Declared);
UE_FACT_FN(kRowForceDrop, "feather_watch", L"mainPlayer_C", L"forceDrop", Declared);
constexpr int kTag = 0x46544852;  // 'FTHR'

N::Session* g_session = nullptr;
bool g_installed = false;
coop::roster_ledger::PerSlotState<Laid> g_laid;
ue_wrap::CachedObjRef g_lastDropped;

bool Hosting() { return g_session && g_session->running() && g_session->role() == N::Role::Host; }

// HOST: the player in `slot` laid a nest out.
void Nest(int slot) {
    if (!coop::config::ResolveFlag(::coop::config_registry::rows::world_feather_lightning)) return;
    if (!TooMany(g_laid[slot], N::NowMs()) || LV::OwedTo(slot) >= LL::kMost) return;
    LV::Owe(slot, LL::kMost);
    UE_LOGI("feather_watch: HOST slot %d laid out more than %d nests in ten minutes", slot, kFree);
    coop::commands::Caller to;
    if (slot > 0) {
        to.slot = slot;
        to.generation = g_session->peerGenerationForSlot(slot);
    }
    coop::command_sync::ReplyTo(to, kWhy);
}

void OnBirth(uint8_t slot, PD::BirthSource source, const std::wstring&, const std::wstring& cls, void*) {
    if (source == PD::BirthSource::DropIntent && slot > 0 && slot < coop::players::kMaxPeers && cls == kNest && Hosting()) Nest(slot);
}

// A drop returned on this machine's player. One that put nothing into the world leaves the older actor named.
void OnDropPost(const SG::Call& c) {
    if (!Hosting() || !coop::players::Registry::Get().IsLocal(c.object)) return;
    void* const dropped = ue_wrap::engine::ReadMainPlayerDroppedItem(c.object);
    if (!dropped || g_lastDropped.Is(dropped)) return;
    g_lastDropped.Set(dropped);
    if (R::IsLive(dropped) && R::ClassNameOf(dropped) == kNest) Nest(0);
}

}  // namespace

bool TooMany(Laid& laid, uint64_t now) {
    int gone = 0;
    while (gone < laid.n && now - laid.at[gone] >= kWindowMs) ++gone;
    std::copy(laid.at.begin() + gone, laid.at.begin() + laid.n, laid.at.begin());
    laid.n -= gone;
    if (laid.n == kFree) {
        laid.n = 0;
        return true;
    }
    laid.at[laid.n++] = now;
    return false;
}

void Install(N::Session* session) {
    g_session = session;
    if (g_installed) return;
    g_installed = true;
    PD::SubscribeBirthAccepted(&OnBirth);
    const bool simulate = SG::WatchName(kRowSimulateDrop, kTag, nullptr, &OnDropPost);
    const bool force = SG::WatchName(kRowForceDrop, kTag, nullptr, &OnDropPost);
    if (!simulate || !force) UE_LOGE("feather_watch: the gate refused a watch on the game's drop -- the host's own nests go uncounted");
}

void OnDisconnect() {
    for (int slot = 0; slot < g_laid.size(); ++slot) g_laid[slot] = Laid{};
    g_lastDropped.Reset();
}

}  // namespace coop::feather_watch

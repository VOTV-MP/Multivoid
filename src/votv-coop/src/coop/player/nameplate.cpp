#include "coop/player/nameplate.h"

#include "coop/comms/chat_bubbles.h"
#include "coop/comms/chat_feed.h"
#include "coop/notice/hint_feed.h"
#include "coop/player/nick_color.h"
#include "coop/player/plate_right.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/roster_ledger.h"
#include "coop/session/player_handshake.h"
#include "coop/voice/voice_chat.h"
#include "coop/config/config.h"
#include "l10n/l10n.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/trace.h"   // LineBlockedStatDyn -- the occlusion (gray plate) check
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/world_identity.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <mutex>

namespace coop::nameplate {

namespace E = ue_wrap::engine;

namespace {

// Published snapshot (written by Update on the game thread, read by ui::nameplate_widget on
// the game thread, with the bubble inside it).
std::mutex        g_mu;
Snapshot          g_snap;

// Per-player plate visibility. ALL of it is atomic, any-thread by construction: the local pref
// is read by the render thread (the Settings > Multiplayer: Profile row), and the per-slot store is written by game-thread
// wire handlers AND by the bringup-thread session-start reset -- player_handshake::Reset runs
// on the TimelineThread, so a game-thread assert here would trip on every session start, the
// one-shot-session-start-helper trap hot_path_guard.h describes. Stored INVERTED as
// hidden-by-slot, so the zero-init default is the correct one and absent information never
// hides a plate.
std::atomic<coop::net::Session*> g_session{nullptr};
std::atomic<bool>                g_localVisible{true};
std::array<std::atomic<bool>, coop::players::kMaxPeers> g_hiddenBySlot{};       // what is drawn
std::array<std::atomic<bool>, coop::players::kMaxPeers> g_askedHiddenBySlot{};  // host: what each peer asked

// Distance fade (MTA nametag shape): fully opaque close up, fading to nothing far away so a
// distant peer's label does not clutter the screen. Opaque within a room and gone just beyond
// it, rather than trailing some 90 m across the whole base and outdoors.
float DistanceAlpha(float distCm) {
    constexpr float kFullCm = 1500.f;  // fully opaque within ~15 m
    constexpr float kGoneCm = 4000.f;  // invisible beyond ~40 m
    if (distCm <= kFullCm) return 1.f;
    if (distCm >= kGoneCm) return 0.f;
    return 1.f - (distCm - kFullCm) / (kGoneCm - kFullCm);
}

// Distance SIZE scale (MTA nametag billboard shape). The whole plate scales like a
// world-anchored billboard, roughly 1/distance, so it stays proportional to the peer's
// shrinking on-screen body instead of looming larger as they recede: a fixed-size plate "grew"
// against a far, tiny character. Capped at 1.0 up close so a peer right beside you never gets
// a screen-filling label, and floored so a mid-range plate stays legible while DistanceAlpha
// fades it out.
float DistanceScale(float distCm) {
    // kRefCm is 900, not the 600 this started at: names became hard to read well before the plate
    // was small, so full size holds to ~9 m, every farther plate is 1.5x its old size, and the
    // legibility floor is reached at ~22.5 m instead of ~15 m.
    constexpr float kRefCm    = 900.f;  // at/under ~9 m the plate is at base (full) size
    constexpr float kMinScale = 0.40f;  // floor, reached ~22.5 m as the alpha fade progresses
    if (distCm <= kRefCm) return 1.f;
    return std::max(kRefCm / distCm, kMinScale);
}

void Publish(const Snapshot& s) {
    std::lock_guard<std::mutex> lk(g_mu);
    g_snap = s;
}

// Where `p`'s plate is now: its anchor projected, and what the distance to the head alone makes of it. `head` takes the point
// over the head at the base lift, the one the distance and the occlusion are read to, however high the worn skin lifts the
// plate. False, with `pl` untouched, when the puppet gives no anchor.
bool PlaceOne(Plate& pl, const RemotePlayer& p, void* pc, const ue_wrap::FVector& viewer, ue_wrap::FVector& head) {
    ue_wrap::FVector anchor{};
    if (!p.TryGetPlateAnchor(anchor, &head)) return false;
    ue_wrap::FVector2D screen{};
    const bool inFront = E::ProjectWorldToScreen(pc, anchor, screen, false);
    const float dx = head.X - viewer.X, dy = head.Y - viewer.Y, dz = head.Z - viewer.Z;
    const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
    pl.distCm = dist;
    pl.alpha = DistanceAlpha(dist);
    pl.scale = DistanceScale(dist);
    pl.onScreen = inFront && pl.alpha > 0.02f;
    pl.x = screen.X;
    pl.y = screen.Y;
    return true;
}

}  // namespace

void Update() {
    Snapshot snap;  // default count=0; built locally then published (auto-clears at menu)
    auto& reg = coop::players::Registry::Get();
    void* lp = nullptr;                 // local player -- resolved lazily WITH pc below: at the
                                        // menu (no puppets) this never touches Registry::Local(),
                                        // so the per-tick body can't trigger rescans there
                                        // (menu-window balloon fix; the TTL bounds the rest)
    void* pc = nullptr;                 // local PlayerController -- resolved lazily (only if a puppet exists)
    ue_wrap::FVector viewer{};
    ue_wrap::FVector camera{};          // view camera world point -- the occlusion-trace origin

    // Iterate ALL peer slots (0..kMaxPeers-1), not 1.. -- the slot a peer's puppet
    // sits in is the PEER's slot, and which slot is "remote" depends on who WE are:
    // on the host the client puppet is slot 1, but on the client the HOST puppet is
    // slot 0. Puppet(ourOwnSlot) returns null (you have no puppet of yourself), so a
    // plain 0.. sweep labels every remote and skips self -- same pattern event_feed
    // uses. (Starting at 1 silently hid the host's nameplate on every client.)
    for (int slot = 0; slot < static_cast<int>(coop::players::kMaxPeers); ++slot) {
        if (g_hiddenBySlot[slot].load(std::memory_order_relaxed))
            continue;  // that peer hid its own plate (synced pref)
        RemotePlayer* p = reg.Puppet(static_cast<uint8_t>(slot));
        if (!p || !p->valid()) continue;

        if (!pc) {
            // First live puppet: we need the local controller to project (this machine's, not the
            // body's: a seated body has none, the ATV holds it). No local
            // player (e.g. at the menu) -> nothing to draw; bail to an empty snapshot.
            lp = reg.Local();
            if (!lp) break;
            pc = ue_wrap::world_identity::LocalController();
            if (!pc) break;
            if (!E::TryGetActorLocation(lp, viewer)) break;   // no viewer position: an empty snapshot, as no player
            // The occlusion trace starts at the actual VIEW camera (correct in freecam /
            // vehicle cams too); the actor's eye height is the fallback if no camera
            // manager is live yet (a zeroed read this early is the menu/possess window).
            camera = E::GetCameraLocation();
            if (camera.X == 0.f && camera.Y == 0.f && camera.Z == 0.f)
                camera = ue_wrap::FVector{viewer.X, viewer.Y, viewer.Z + 60.f};
        }

        Plate& pl = snap.plates[snap.count];
        ue_wrap::FVector head{};
        if (!PlaceOne(pl, *p, pc, viewer, head)) continue;   // no anchor: no plate this pass
        // Occlusion, in the minecraft nametag shape: world geometry between the camera and the head
        // grays the plate. The {WorldStatic, WorldDynamic} set means level geometry, closed doors
        // and props block, while pawns are NEITHER type, so the local body and the puppet itself
        // never self-block. Unresolved (-1) counts as not occluded, since a missing primitive must
        // never gray every plate. Traced only while the plate is actually drawable: nought to three
        // one-line traces per tick.
        pl.occluded = pl.onScreen &&
                      ue_wrap::trace::LineBlockedStatDyn(lp, camera, head) == 1;
        pl.flash = p->IsHurtFlashing();
        const float h = std::clamp(p->GetHealth(), 0.f, 1.f);
        // A living peer never reads 0: the fraction decides alive, and a living peer shows at least 1.
        pl.alive = p->GetHealth() > 0.f;
        pl.healthPct = std::max(pl.alive ? 1 : 0, static_cast<int>(std::lround(h * 100.f)));
        pl.foodPct = static_cast<int>(std::lround(std::clamp(p->GetFood(), 0.f, 1.f) * 100.f));
        pl.sleepPct = static_cast<int>(std::lround(std::clamp(p->GetSleep(), 0.f, 1.f) * 100.f));
        // The ledger, not a per-tick fan-out through RemotePlayer. The old path pushed
        // session.rttMsForSlot(slot) into every puppet each tick, but a client only owns
        // peerConns_[0], so on a client another client's plate got -1 and rendered no ms at all
        // while the host's plate showed a real one -- the same defect as the Players page's, one
        // surface over. The host measures every link and publishes it, so every plate now agrees.
        // DisplayLink rather than Get(): row 0 is the host, whose own row carries Local/-1 because
        // the host cannot measure a link to itself, so a client read the host's plate as a bare
        // name with no ms. See roster_ledger.h.
        const auto link = coop::roster_ledger::DisplayLink(slot);
        pl.ping = link.pingMs;
        pl.linkKind = link.kind;
        pl.voiceIcon = static_cast<uint8_t>(coop::voice_chat::IconForSlot(slot));  // badge
        pl.away = p->Away();
        pl.colorRGB = coop::nick_color::PackedForSlot(slot);  // custom nick color
        pl.slot = slot;
        pl.bubbleAlpha = coop::chat_bubbles::BubbleForSlot(slot, pl.bubble, &pl.bubbleAgeSec);  // 12g overhead bubble
        coop::text::CopyUtf8ToBuffer(pl.nick, p->GetNickname());

        ++snap.count;
        if (snap.count >= static_cast<int>(coop::players::kMaxPeers)) break;
    }

    Publish(snap);
}

void PlaceShown() {
    Snapshot snap;
    GetSnapshot(snap);
    if (snap.count <= 0) return;
    auto& reg = coop::players::Registry::Get();
    void* const lp = reg.Local();
    void* const pc = lp ? ue_wrap::world_identity::LocalController() : nullptr;
    ue_wrap::FVector viewer{};
    if (!pc || !E::TryGetActorLocation(lp, viewer)) return;
    for (int i = 0; i < snap.count; ++i) {
        Plate& pl = snap.plates[i];
        const RemotePlayer* const p = reg.Puppet(static_cast<uint8_t>(pl.slot));
        ue_wrap::FVector head{};
        if (p && p->valid()) PlaceOne(pl, *p, pc, viewer, head);
    }
    Publish(snap);
}

void GetSnapshot(Snapshot& out) {
    std::lock_guard<std::mutex> lk(g_mu);
    out = g_snap;
}

// ---- the per-player visibility pref (see header) ----

void SetInitialLocalVisible(bool visible) {
    g_localVisible.store(visible, std::memory_order_relaxed);
}

bool LocalVisible() {
    return g_localVisible.load(std::memory_order_relaxed);
}

namespace {

// The `nameplate` row changed (a pane's SetValue, a ResetValue): re-resolve it, apply it locally
// and announce it to the session (host: broadcast; client: to host for rebroadcast). Game thread
// -- the config notifier runs every subscriber there.
void OnNameplateRowChanged() {
    const bool visible = coop::config::ResolveFlag(::coop::config_registry::rows::nameplate);
    g_localVisible.store(visible, std::memory_order_relaxed);
    UE_LOGI("nameplate: local plate -> %s (row applied; announcing)",
            visible ? "VISIBLE" : "HIDDEN");
    if (coop::net::Session* s = g_session.load(std::memory_order_acquire))
        coop::player_handshake::AnnounceLocalNameplate(*s, visible);
    // A client the server denies hiding is told that, never that the plate is hidden.
    if (!visible && coop::plate_right::DeniedHere()) {
        coop::plate_right::SayDenied();
        return;
    }
    // This player's own UI confirmation, not the lobby's record (Transient, in the chat).
    coop::hint_feed::Style st;
    st.keep = coop::hint_feed::Keep::Transient;
    coop::hint_feed::Say(std::string(visible ? l10n::T("Nameplate: shown to other players")
                                             : l10n::T("Nameplate: hidden from other players")),
                         coop::hint_feed::Kind::Notice, st);
}

}  // namespace

void SubscribeRow() {
    coop::config::Subscribe(::coop::config_registry::rows::nameplate, &OnNameplateRowChanged);
}

void StoreVisibleForSlot(int slot, bool visible) {
    if (slot < 0 || slot >= static_cast<int>(coop::players::kMaxPeers)) return;
    const bool hidden = !visible;
    if (g_hiddenBySlot[slot].exchange(hidden, std::memory_order_relaxed) != hidden)
        UE_LOGI("nameplate: slot %d plate -> %s", slot, visible ? "VISIBLE" : "HIDDEN");
}

bool VisibleForSlot(int slot) {
    if (slot < 0 || slot >= static_cast<int>(coop::players::kMaxPeers)) return true;
    return !g_hiddenBySlot[slot].load(std::memory_order_relaxed);
}

void StoreAskedForSlot(int slot, bool visible) {
    if (slot < 0 || slot >= static_cast<int>(coop::players::kMaxPeers)) return;
    g_askedHiddenBySlot[slot].store(!visible, std::memory_order_relaxed);
}

bool AskedVisibleForSlot(int slot) {
    if (slot < 0 || slot >= static_cast<int>(coop::players::kMaxPeers)) return true;
    return !g_askedHiddenBySlot[slot].load(std::memory_order_relaxed);
}

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
}

void ResetSlots() {
    // Two callers, on two threads, and the stores are atomic so neither needs a hop:
    // event_feed::OnSessionStart on the BRINGUP thread, and the leave-world funnel in
    // net_pump on the game thread. The bringup one is the correctness edge -- a peer's pref
    // arrives with its Join, before its roster row exists, so a slot that never became
    // occupied would otherwise carry the pref into the next session.
    for (auto& h : g_hiddenBySlot) h.store(false, std::memory_order_relaxed);
    for (auto& h : g_askedHiddenBySlot) h.store(false, std::memory_order_relaxed);
}

void OnSlotDisconnected(int slot) {
    if (slot < 0 || slot >= static_cast<int>(coop::players::kMaxPeers)) return;
    // A reused slot must not inherit the departed peer's pref.
    g_hiddenBySlot[slot].store(false, std::memory_order_relaxed);
    g_askedHiddenBySlot[slot].store(false, std::memory_order_relaxed);
}

}  // namespace coop::nameplate

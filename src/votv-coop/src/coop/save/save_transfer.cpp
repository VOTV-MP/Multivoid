// coop/save/save_transfer.cpp -- the host's world to a joining client: a live capture of the host's
// world into a scratch slot (or the on-disk slot behind a torn-read guard), sent as one bulk transfer
// of the Save type (coop/net/bulk), CRC-checked there and written to the client's coop slot by the
// Save's sink. The photograph only; what the world did while it travelled is
// coop/save/join_window_baseline, captured in the same breath here and flushed from this tick.
// The client's end (the Save's sink and the join's state) is coop/save/save_receive. See coop/save/save_transfer.h.

#include "coop/save/save_transfer.h"

#include "save_receive.h"  // co-located: the client's end, the Save sink, the Begin's meta

#include "coop/comms/chat_feed.h"  // the join-window cue, behind the pile_delta_probe flag
#include "coop/notice/hint_feed.h"
#include "coop/element/element.h"   // Element::GetActor
#include "coop/element/registry.h"  // the host's eid-to-actor lookup
#include "coop/config/config.h"  // the test-cue flag
#include "coop/config/config_registry.h"  // [dev] stall_world_stream_at_pct, the stalled-download drill
#include "coop/dev/atv_spawn_drill.h"  // [dev] the ATV spawn drill's divergence arm acts as a stream ends
#include "coop/dev/host_settle_drill.h"  // [dev] the settle drill's hold and capture readings
#include "coop/interactables/meadow_db_sync.h"  // the join-seed multiset snapshot at the blob instant
#include "coop/interactables/download_arm_sync.h"  // the armed state at the capture
#include "coop/interactables/signal_sync.h"  // the seed snapshot capture and cancel
#include "coop/photo/album_sync.h"
#include "coop/world/email_sync.h"           // the seed snapshot capture and cancel
#include "coop/net/bulk/bulk_send.h"     // the host's stream
#include "coop/net/session.h"
#include "coop/player/roster_ledger.h"  // PerSlotState: g_asked, the once-per-occupancy request latch
#include "coop/props/prop_element_tracker.h"  // the blob-versus-live key diff
#include "coop/props/save_identity_map.h"  // the host's keyless index-to-eid map
#include "coop/session/join_beacon.h"  // the joiner hears which phase this stream is in
#include "coop/session/host_world_settle.h"  // whether the host's world has finished starting
#include "coop/save/join_window_baseline.h"  // the capture instant's baselines and their flush
#include "coop/save/join_capture.h"  // everything the join's reconcile records at the cut
#include "coop/save/save_indicator_suppress.h"  // detect the SAVED HUD across the join scratch save
#include "coop/save/slot_file_read.h"  // the torn-read guard
#include "l10n/l10n.h"                  // the host's too-large notice
#include "ue_wrap/engine/save_browser.h"
#include "ue_wrap/engine/engine.h"      // the host's current prop position
#include "ue_wrap/core/log.h"
#include "ue_wrap/actors/prop.h"        // IsChipPile: a grabbed clump belongs to the convert stream
#include "ue_wrap/core/reflection.h"  // IsLive
#include "ue_wrap/engine/save_capture.h"
#include "ue_wrap/engine/world_identity.h"  // whether a world is coming in
#include "ue_wrap/world/game_mode.h"   // the host's own mode, for the begin
#include "ue_wrap/world/world_singleton.h"  // the gamemode that owns the world's save

#include <windows.h>

#include <atomic>
#include <chrono>
#include <cmath>     // the drift log
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace fs = std::filesystem;

namespace coop::save_transfer {

namespace {

namespace B = coop::net::bulk;

coop::net::Session* g_session = nullptr;  // set once at Install (boot), read thereafter
dev::SentFn g_sentObserver = nullptr;      // the content drill's share leg
dev::BeginFn g_beginObserver = nullptr;    // the same leg, at a Save's start

// The most a joiner may be sent: the Save type's bound (it does not deflate). A capture past it is refused before any
// Begin (RefuseTooLarge_).
constexpr uint32_t kSaveMaxBytes = 128u << 20;

// The host side, game thread only: OnRequest, TickHost, CancelForSlot.

std::wstring g_hostSlot;  // the slot the host's world was loaded from
std::atomic<uint32_t> g_hostSlotSerial{0};  // one per SetHostSlot, i.e. per world loaded to host (the boot load names it off the game thread)

struct HostStream {
    // The joiner asked while the host's world was still coming in: TickHost captures it once it is in.
    bool     waitWorld = false;
    int      probeTicks = 0;  // [dev] save_wait_probe: the ticks the wait is held after the world is in
    uint32_t heldNoteMs = 0;  // the hold's last progress note, so a world change never lowers it
    bool     active = false;
    bool     blobReady = false;
    // The captured stream ([identity sidecar][.sav]; empty for "no save") until the bulk sender holds it, which frees
    // it once every chunk is handed over.
    B::BytesPtr bytes;
    uint32_t totalBytes = 0;    // the stream's size, kept after `bytes` is handed over
    uint32_t sidecarBytes = 0;  // the leading bytes of it that are the identity sidecar
    uint8_t  gameMode = 0;      // the host's own mode, which the joiner's load forces
    B::Handle handle;           // the stream, once handed over: the beacon, the timing line and the end read it
    bool     begun = false;     // the Begin is in the transport: beginAt is set
    std::chrono::steady_clock::time_point beginAt{};  // when the pump first saw it; times the stream
    bool     sentSaid = false;  // the "sent N bytes" line is out
    coop::slot_file_read::StableRead read;  // the canonical slot's read under the torn-read guard
};
HostStream g_host[coop::net::kMaxPeers];
// Whether this occupancy already asked for the world save. A second request in one visit is a protocol
// error and the host ends the client (MV-H33). A PerSlotState, so the ledger clears it at the successor's
// row birth -- a raw array cleared only at CancelForSlot would miss a slot whose occupant left before its
// row was born (net_pump.cpp:178) and then wrongly end the successor's first request.
coop::roster_ledger::PerSlotState<bool> g_asked;
// Per slot, whether its world was taken for this connection's join (WorldTakenFor).
bool g_worldTaken[coop::net::kMaxPeers] = {};
// Per slot, the captures begun since the process started: never cleared, so a reader names one capture by its count.
uint32_t g_worldCaptures[coop::net::kMaxPeers] = {};

// The mode byte the host announces. The header has no "unknown" encoding, so an unreadable mode
// can only be sent as story -- but the GameInstance is immortal and the property is resolved by
// name, so on a host serving a world the read is a substrate fault, not a state, and says so.
uint8_t HostModeByte_(int slot) {
    const int mode = ue_wrap::game_mode::ReadLocal();
    if (!ue_wrap::game_mode::IsValid(mode)) {
        UE_LOGE("save_transfer: slot %d -- the host's own game mode did not read (%d); "
                "the joiner is told story", slot, mode);
        return static_cast<uint8_t>(ue_wrap::game_mode::kStory);
    }
    UE_LOGI("save_transfer: slot %d -- the joiner loads in the host's mode %d (%s)", slot, mode,
            ue_wrap::game_mode::NameOrOrdinal(mode).c_str());
    return static_cast<uint8_t>(mode);
}

// A "no save" announce (an empty stream) as a pump stream, so TickHost hands it over with retry.
// The mode rides it too: the guest fresh-boots, and a fresh world of the host's mode is still the
// host's world.
void ArmBeginNoSave_(int slot) {
    HostStream& hs = g_host[slot];
    hs = HostStream{};
    hs.active = true;
    hs.blobReady = true;
    hs.bytes = std::make_shared<const B::Bytes>();
    hs.gameMode = HostModeByte_(slot);
    UE_LOGW("save_transfer: no readable host save for slot %d -- client will fresh-boot", slot);
}

// A captured blob into the host stream, ready to hand to the sender; shared by the live-capture path
// and the torn-read fallback. The bulk worker takes the CRC, which the Begin carries.
void BeginStreamFromBlob_(int slot, HostStream& hs, std::vector<uint8_t>&& bytes, uint32_t sidecarBytes = 0) {
    hs.active = true;
    hs.totalBytes = static_cast<uint32_t>(bytes.size());
    hs.bytes = std::make_shared<const B::Bytes>(std::move(bytes));  // already framed (sidecar prepended) by the caller
    hs.blobReady = true;
    g_worldTaken[slot] = true;
    ++g_worldCaptures[slot];
    // The host's own mode, which the joiner's load forces: the slot's zcoop_ prefix names no mode.
    hs.gameMode = HostModeByte_(slot);
    hs.sidecarBytes = sidecarBytes;  // the framed identity map leads the stream
}

// One stable-read attempt for a slot still capturing; true once the blob is captured.
bool TryCaptureBlob_(int slot, HostStream& hs) {
    namespace SR = coop::slot_file_read;
    const fs::path file = fs::path(ue_wrap::save_browser::SaveGamesDir()) / (g_hostSlot + L".sav");
    std::vector<uint8_t> bytes;
    uint32_t crc = 0;
    switch (SR::PollStable(hs.read, file, slot, bytes, crc)) {
    case SR::Poll::Waiting:
        return false;
    case SR::Poll::Unreadable:
        ArmBeginNoSave_(slot);  // R-4b: retried by the pump
        return false;
    case SR::Poll::Ready:
        break;
    }
    BeginStreamFromBlob_(slot, hs, std::move(bytes));
    UE_LOGI("save_transfer: slot %d streaming CANONICAL slot '%s' (stale fallback; %u bytes, crc=0x%08X)",
            slot, ue_wrap::log::Text(g_hostSlot).c_str(), hs.totalBytes, crc);
    return true;
}

// The host's world is still coming in: the gamemode that owns its save is not there yet (the host is
// loading the gameplay map, or between worlds on the way), or it is there and the world has not finished
// starting up (host_world_settle: the prop processor's passes and the containers' inventories). A world
// the identity layer cannot read at all (Degraded) and a world of another kind (the menu) wait for nothing.
bool HostWorldComingIn_() {
    namespace WI = ue_wrap::world_identity;
    if (WI::Degraded()) return false;
    if (WI::CurrentWorldKind() == WI::WorldKind::Other) return false;
    return !ue_wrap::world_singleton::Gamemode() || !coop::host_world_settle::Settled();
}

// The host's stream, once handed to the bulk sender.

// The Begin is in the transport: the timing line starts here. Once.
void NoteBegun_(int slot, HostStream& hs) {
    if (hs.begun) return;
    hs.begun = true;
    hs.beginAt = std::chrono::steady_clock::now();
    if (g_beginObserver) g_beginObserver(slot, hs.totalBytes);
}

// "sent N bytes in T ms": the Begin handed over to the last chunk handed over, both read from the handle's states
// (Sending, Sent). Once. A span with an end this host never saw (the stream went from Sending to Done inside one tick)
// or no start is not printed as if it were that span: the line says there is no timing.
void NoteSent_(int slot, HostStream& hs, bool sentSeen) {
    if (hs.sentSaid) return;
    hs.sentSaid = true;
    if (!sentSeen || !hs.begun) {
        UE_LOGI("save_transfer: slot %d sent %u bytes (the %s state was never observed: no timing)", slot, hs.totalBytes,
                hs.begun ? "Sent" : "Sending");
        if (g_sentObserver) g_sentObserver(slot, hs.totalBytes, -1);
        return;
    }
    const long long ms = static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - hs.beginAt).count());
    UE_LOGI("save_transfer: slot %d sent %u bytes in %lld ms", slot, hs.totalBytes, ms);
    if (g_sentObserver) g_sentObserver(slot, hs.totalBytes, ms);
}

// The sender's end callback (game thread, from the bulk tick): the joiner applied the world, or the stream ended
// without it (the joiner refused it, left, or the session stopped), or this host's own sender refused it before any Begin
// went out (no worker, no Save type, a wire form past the bound), which the joiner cannot hear about from its own
// receiver: it is ended at once with the reason that names it, instead of waiting out the phase watchdog.
void OnStreamEnd_(int slot, B::Handle handle, const B::SendStatus& st) {
    if (slot < 1 || slot >= coop::net::kMaxPeers || !(g_host[slot].handle == handle)) return;
    HostStream& hs = g_host[slot];
    if (st.state != B::SendState::Done) {
        UE_LOGW("save_transfer: slot %d's world stream ended without the joiner applying it (%s)", slot,
                B::ReasonName(st.reason));
        hs = HostStream{};
        // The Begin never went out (no stream id) and the joiner is still there: only this host knows it failed.
        if (st.state == B::SendState::Refused && st.id == 0 && st.reason != B::Reason::Leaving) {
            const bool tooLarge = st.reason == B::Reason::Bound;
            g_session->Kick(slot, tooLarge ? coop::net::EndReason::WorldTooLarge : coop::net::EndReason::WorldNotSent,
                            tooLarge ? "the host's world is too large to download"
                                     : "the host's transfer refused to send the world");
        }
        return;
    }
    NoteSent_(slot, hs, false);  // Sent was seen by PumpStream_ first, which said it: this runs only when it did not
    hs = HostStream{};
    coop::dev::atv_spawn_drill::OnSlotStreamComplete(slot);   // [dev] a no-op unless that drill's arm asks
}

// A capture past the Save type's bound is refused before any Begin: the host's player is told in plain words and the
// joiner is ended with MV-H36, never left to wait.
void RefuseTooLarge_(int slot, HostStream& hs) {
    const size_t size = hs.bytes->size();
    UE_LOGE("save_transfer: slot %d -- the world's save is %zu bytes, past the %u the Save type allows -- refusing "
            "it before any Begin; the joiner is ended", slot, size, kSaveMaxBytes);
    char line[320];
    if (l10n::Fmt(line, sizeof(line),
                  l10n::T("Your world's save is too large for a friend to download (%1$u MB; the limit is 128 MB). "
                          "Players can't join this world. Remove some placed objects or start a new world to host."),
                  static_cast<uint32_t>((size + (1u << 20) - 1) >> 20)) >= 0) {
        coop::hint_feed::Style st;
        st.level = 2;
        coop::hint_feed::Say(std::string(line), coop::hint_feed::Kind::HostNotice, st);
    }
    hs = HostStream{};
    g_session->Kick(slot, coop::net::EndReason::WorldTooLarge, "the host's world is too large to download");
}

// The capture to the bulk sender. False: not handed over (no sender is up: retried next tick), or refused here.
bool SendSave_(int slot, HostStream& hs) {
    if (hs.bytes->size() > kSaveMaxBytes) {
        RefuseTooLarge_(slot, hs);
        return false;
    }
    uint8_t meta[B::kMetaBytes] = {};
    const SaveMeta m{hs.gameMode, {}, hs.sidecarBytes};
    std::memcpy(meta, &m, sizeof(m));
    B::SendOptions opts;
    opts.onEnd = [slot](B::Handle h, const B::SendStatus& st) { OnStreamEnd_(slot, h, st); };
    // [dev] stall_world_stream_at_pct: the stream stops handing chunks over at this share and keeps the link alive -- a
    // download that STOPS on a healthy link. The sender reads it only while its dev options are on (the same row).
    static const long sStallPct = coop::config::ResolveInt(::coop::config_registry::rows::stall_world_stream_at_pct);
    if (sStallPct > 0) opts.holdAtPct = static_cast<uint8_t>(sStallPct);
    hs.handle = B::Send(slot, B::kTypeSave, meta, hs.bytes, opts);
    if (!hs.handle.Valid()) return false;
    hs.bytes.reset();  // the sender holds the bytes now
    return true;
}

// One tick of a handed-over stream: its begin, its sent line and the beacon, all read from the handle.
void PumpStream_(int slot, HostStream& hs) {
    const B::SendStatus st = B::Status(hs.handle);
    if (st.state == B::SendState::Sending) NoteBegun_(slot, hs);
    // The sender said the dev hold (bulk: [dev] holdAtPct); the beacon is skipped too: a stalled stream reports no new
    // number.
    if (st.held) return;
    if (st.state == B::SendState::Sent) NoteSent_(slot, hs, true);
    // The bytes this host has handed to the transport for this joiner: its own quantity, not the joiner's, which differs
    // by whatever is in flight.
    coop::join_beacon::NotePhase(slot, coop::net::HostJoinPhase::StreamingWorld,
                                 static_cast<uint32_t>(st.sentBytes < st.totalBytes ? st.sentBytes : st.totalBytes),
                                 static_cast<uint32_t>(st.totalBytes));
}

}  // namespace

const std::wstring& HostSlot() { return g_hostSlot; }

uint32_t HostSlotSerial() { return g_hostSlotSerial.load(std::memory_order_acquire); }

namespace dev {
void SetSentObserver(SentFn fn) { g_sentObserver = fn; }
void SetBeginObserver(BeginFn fn) { g_beginObserver = fn; }

int64_t SentBytesFor(int peerSlot) {
    if (peerSlot < 1 || peerSlot >= coop::net::kMaxPeers || !g_host[peerSlot].handle.Valid()) return -1;
    const B::SendStatus st = B::Status(g_host[peerSlot].handle);
    return static_cast<int64_t>(st.sentBytes < st.totalBytes ? st.sentBytes : st.totalBytes);
}
}  // namespace dev

void Install(coop::net::Session* session) {
    g_session = session;
    SetClientSession(session);
    // The world save as a bulk type: host to client, received before the world is up, empty when the host has no
    // save, top priority, never deflated.
    const B::TypeSpec spec{.type = B::kTypeSave, .maxBytes = kSaveMaxBytes, .maxRawBytes = kSaveMaxBytes,
                           .allowDeflate = false, .directions = B::kHostToClient, .emptyAllowed = true,
                           .preWorld = true, .priority = 0, .sink = &SaveSink()};
    if (!B::RegisterType(spec)) UE_LOGE("save_transfer: the Save type did not register -- no world can cross");
}

// The host.

void SetHostSlot(const std::wstring& slot) {
    g_hostSlot = slot;
    g_hostSlotSerial.fetch_add(1, std::memory_order_release);
    UE_LOGI("save_transfer: host slot = '%s'", ue_wrap::log::Text(slot).c_str());
}

// The throwaway slot the live host world is serialised into: the zcoop_ prefix means the boot
// sweep removes a crash leftover, and it is deleted the instant it is read. Never the host's
// canonical slot.
constexpr const wchar_t* kHostXferSlot = L"zcoop_hostxfer";

namespace {

// The live capture and the begin of its stream, or the canonical slot when the capture cannot run. Runs at
// the joiner's request, or once the host's world it waited for is in.
void CaptureAndBegin_(int peerSlot, HostStream& hs) {
    // The host's world is serialised live, now, into a scratch slot instead of shipping the stale
    // on-disk save: an entity the host changed since its last autosave (a kerfur turned on, now an
    // NPC) is captured in its live state, so the joiner's loadObjects builds a correct world and
    // the reconcile has nothing to fix. The canonical slot is never named or written. On the game
    // thread (net_pump::Tick asserts it), so the save UFunctions are legal; the scratch file is
    // read synchronously, then deleted. The bracket around the capture DETECTS the native SAVED
    // HUD rather than suppressing it -- nothing suppresses it yet: the bracket spans the
    // synchronous capture, and a manual save uses a BP path the mod never calls, so a fire inside
    // it belongs to the join save.
    coop::dev::host_settle_drill::NoteCapture();  // [dev] the real settle conditions at the capture (a no-op when off)
    coop::save_indicator_suppress::Begin();
    const bool captured = ue_wrap::save_capture::CaptureLiveWorldToScratchSlot(kHostXferSlot);
    coop::save_indicator_suppress::End();
    if (captured) {
        const fs::path scratchFile =
            fs::path(ue_wrap::save_browser::SaveGamesDir()) / (std::wstring(kHostXferSlot) + L".sav");
        std::vector<uint8_t> bytes;
        bool got = coop::slot_file_read::ReadWholeFile(scratchFile, bytes) && !bytes.empty();
        // A second opinion, not the primary check, which is the producer's: save_capture refuses a
        // capture whose objectsData came back empty. This size ratio discriminates only a big
        // canonical against a small capture; a stale gamemode's full container serialises a
        // complete world that is not the host's, and nothing here sees that.
        if (got && !g_hostSlot.empty()) {
            std::error_code sizeEc;
            const uint64_t canonical =
                fs::file_size(fs::path(ue_wrap::save_browser::SaveGamesDir()) / (g_hostSlot + L".sav"), sizeEc);
            if (!sizeEc && canonical > 0 && bytes.size() * 8 < canonical) {
                UE_LOGW("save_transfer: slot %d -- live capture produced %zu B against a canonical "
                        "'%s.sav' of %llu B: the game had not finished writing it. REFUSING to "
                        "stream a world we cannot vouch for; falling back to the canonical slot.",
                        peerSlot, bytes.size(), ue_wrap::log::Text(g_hostSlot).c_str(),
                        static_cast<unsigned long long>(canonical));
                got = false;
            }
        }
        DeleteFileLogged(scratchFile);  // transient -- gone the instant it is read
        if (got) {
            // The identity sidecar, dev-gated: the index-to-eid map of the keyless save-loaded
            // natives, prepended to the blob so it travels inside the same CRC'd stream the client
            // loads and cannot desync from the blob it indexes. Without the flag the stream is
            // byte-identical to one with no sidecar. Built before the send, so the framing is part
            // of the CRC the bulk worker takes.
            std::vector<uint8_t> sidecar;  // empty unless the dev flag is on (then 12B header + 9B/entry)
            static const bool s_idMapLog =
                coop::config::ResolveFlag(::coop::config_registry::rows::save_identity_map_log);
            if (s_idMapLog) {
                coop::save_identity_map::IdMap idMap;
                coop::save_identity_map::BuildHostMap(idMap);              // logs its own per-family summary
                coop::save_identity_map::SerializeSidecar(idMap, sidecar);
                UE_LOGI("save_transfer: slot %d -- identity sidecar serialized: %zu entries -> %zu bytes "
                        "(prepended to the blob stream)", peerSlot, idMap.size(), sidecar.size());
            }
            const uint32_t sidecarBytes = static_cast<uint32_t>(sidecar.size());
            if (sidecarBytes) {
                std::vector<uint8_t> framed;
                framed.reserve(sidecar.size() + bytes.size());
                framed.insert(framed.end(), sidecar.begin(), sidecar.end());
                framed.insert(framed.end(), bytes.begin(), bytes.end());
                bytes.swap(framed);  // bytes := [sidecar][.sav blob]
            }
            BeginStreamFromBlob_(peerSlot, hs, std::move(bytes), sidecarBytes);
            UE_LOGI("save_transfer: slot %d streaming LIVE host world (%u bytes, sidecar=%u B)", peerSlot, hs.totalBytes,
                    sidecarBytes);
            // THE CAPTURE INSTANT. Every baseline the join reconcile reads is taken here, in the
            // same breath as the blob, by whoever owns it (coop/save/join_capture).
            coop::join_capture::TakeAtCut(peerSlot);
            return;
        }
        // Only when the read itself failed: the plausibility gate above has already said why.
        if (bytes.empty())
        UE_LOGW("save_transfer: slot %d -- live scratch '%ls.sav' unreadable after capture; "
                "falling back to the canonical slot", peerSlot, kHostXferSlot);
    }

    // The live capture is unavailable (no live gamemode, unresolved save UFunctions, an unreadable
    // scratch): the canonical on-disk slot goes out behind the torn-read guard, since a stale world
    // still beats no world and the reconcile covers it.
    coop::join_capture::NoteStale(peerSlot);  // this join keeps no capture of the host's pieces
    if (g_hostSlot.empty()) { ArmBeginNoSave_(peerSlot); return; }
    hs.active = true;  // TickHost::TryCaptureBlob_ captures the canonical slot
    UE_LOGW("save_transfer: slot %d -- LIVE capture unavailable; falling back to canonical "
            "slot '%s' (stale; torn-read guard)", peerSlot, ue_wrap::log::Text(g_hostSlot).c_str());
}

}  // namespace

void OnRequest(int peerSlot) {
    if (!g_session || peerSlot < 1 || peerSlot >= coop::net::kMaxPeers) return;
    // A joined peer asks for the world save exactly once (ClientNoteConnected sends it once per arm).
    // A second request in one visit is a protocol error: end the client (MV-H33), from the game thread
    // as the version gate kicks (Kick is thread-safe). MTA ends a repeated initial-data-stream request
    // the same way (CRPCFunctions.cpp:110-124, InitialDataStream, IsJoined-guarded); no flood history,
    // MTA's protocol-error disconnect bans nothing.
    if (g_asked[peerSlot]) {
        UE_LOGI("save_transfer: slot %d asked for the world save twice in one visit -- ending it (MV-H33)",
                peerSlot);
        g_session->Kick(peerSlot, coop::net::EndReason::RepeatedRequest, "repeated world-save request");
        return;
    }
    g_asked[peerSlot] = true;
    HostStream& hs = g_host[peerSlot];
    // Reset any prior stream state for this slot. A rejoin is a new occupancy (g_asked cleared by the
    // ledger), but a stream can also outlive an occupant that left before its row was born, so reset here.
    hs = HostStream{};

    // The join-window cue, behind the pile_delta_probe flag: the joiner requested the save, so a
    // pile moved from here until the joiner's world-ready is in-window and reconciles by its
    // save-time key.
    static const bool s_pileProbe =
        coop::config::ResolveFlag(::coop::config_registry::rows::pile_delta_probe);
    if (s_pileProbe)
        coop::chat_feed::Push(L"[1c-test] JOIN-WINDOW OPEN -- joiner loading; move/drop test piles NOW (close at 'JOIN-WINDOW CLOSED')",
                              coop::chat_feed::Keep::Transient);

    // A joiner that asks while the host's world is still coming in -- a world is current but not yet the
    // gamemode that owns its save, or the gamemode is up and the world has not finished starting (its prop
    // processor's passes, its containers' inventories): the seconds after a load that a quick rejoin lands
    // in -- waits for it rather than taking the canonical slot: the live capture carries what the host
    // changed since its save, and the lanes' join snapshots are taken in the same breath, so their seeds
    // run. The joiner hears it as the host capturing its world. With no gamemode the note renews its wait at
    // the first note only, so a world that never comes in ends the join as the host never preparing it;
    // once there is a gamemode the note's progress rises, bounded by the host's own settle ceiling.
    // MTA opens its port before the rest of Start (`CGame.cpp:982, 1021`) and processes no packet until
    // Start returns and its pulse runs; here the world finishes starting after Start, so a join's capture
    // waits for it.
    // [dev] save_wait_probe holds every request on this path a second longer, so a drill reaches it without
    // racing a rehost's load.
    static const bool s_waitProbe =
        coop::config::ResolveFlag(::coop::config_registry::rows::save_wait_probe);
    if (HostWorldComingIn_() || s_waitProbe) {
        hs.waitWorld = true;
        hs.probeTicks = s_waitProbe ? 60 : 0;
        coop::dev::host_settle_drill::NoteHold();  // [dev] a request met the host's start-up (a no-op when off)
        UE_LOGI("save_transfer: slot %d -- the host's world is still coming in%s; the transfer waits for it",
                peerSlot, s_waitProbe ? " (or the wait probe holds it)" : "");
        return;
    }
    CaptureAndBegin_(peerSlot, hs);
}

void TickHost() {
    if (!g_session) return;
    bool captured = false;  // one waiting capture a tick: each is a whole save written and read
    for (int slot = 1; slot < coop::net::kMaxPeers; ++slot) {
        HostStream& hs = g_host[slot];
        if (hs.waitWorld) {
            // Progress only while there is a gamemode: the milliseconds since the world began, against the
            // settle ceiling that bounds this hold, so the joiner's wait renews while the host's world is
            // starting. With no gamemode the note stays 0/0 and renews the wait once.
            // The numerator never falls within one request: a world change during the hold restarts the
            // clock, and the joiner renews on a rise only.
            if (ue_wrap::world_singleton::Gamemode()) {
                const uint32_t ms = coop::host_world_settle::MsSinceWorldBegan();
                if (ms > hs.heldNoteMs) hs.heldNoteMs = ms;
                coop::join_beacon::NotePhase(slot, coop::net::HostJoinPhase::CapturingWorld, hs.heldNoteMs,
                                             coop::host_world_settle::kCeilingMs);
            } else
                coop::join_beacon::NotePhase(slot, coop::net::HostJoinPhase::CapturingWorld, 0, 0);
            if (captured || hs.probeTicks-- > 0 || HostWorldComingIn_()) continue;
            captured = true;
            hs.waitWorld = false;
            UE_LOGI("save_transfer: slot %d -- the host's world is in; capturing it", slot);
            CaptureAndBegin_(slot, hs);
            continue;
        }
        if (!hs.active) continue;
        if (!hs.blobReady) {
            TryCaptureBlob_(slot, hs);
            // The joiner is on a cover with nothing else to read: a capture that retries for its
            // stable read is working, and only this says so. No numerator -- the read restarts
            // whenever the file moves under it, so there is no honest fraction to report.
            coop::join_beacon::NotePhase(slot, coop::net::HostJoinPhase::CapturingWorld, 0, 0);
            continue;
        }
        // The capture goes to the bulk sender once (retried while none is up); the beacon says it is waiting.
        if (!hs.handle.Valid() && !SendSave_(slot, hs)) {
            if (hs.active)
                coop::join_beacon::NotePhase(slot, coop::net::HostJoinPhase::StreamingWorld, 0, hs.totalBytes);
            continue;
        }
        PumpStream_(slot, hs);
    }
    // The late flush of authoritative positions through each joiner's tail: its cadence is
    // this tick, so the join window's corrections ride the same pump as its blob.
    coop::join_window_baseline::TickLateArm();
}

void CancelForSlot(int peerSlot) {
    if (peerSlot < 1 || peerSlot >= coop::net::kMaxPeers) return;
    if (g_host[peerSlot].active)
        UE_LOGI("save_transfer: slot %d left mid-stream -- cancelled", peerSlot);
    else if (g_host[peerSlot].waitWorld)
        UE_LOGI("save_transfer: slot %d left while its transfer waited for the host's world", peerSlot);
    const B::Handle stream = g_host[peerSlot].handle;
    g_host[peerSlot] = HostStream{};  // before the cancel: its end callback finds no stream of this slot's to act on
    if (stream.Valid()) B::Cancel(stream);
    g_worldTaken[peerSlot] = false;
    coop::meadow_db_sync::CancelJoinSnapshot(peerSlot);  // drop the seed baseline and the pending masks
    coop::signal_sync::CancelJoinSnapshot(peerSlot);
    coop::email_sync::CancelJoinSnapshot(peerSlot);
    coop::album_sync::CancelJoinSnapshot(peerSlot);
    coop::download_arm_sync::CancelJoinSnapshot(peerSlot);
    coop::join_window_baseline::ClearForSlot(peerSlot);  // the unconsumed baseline and its late flush
}

void OnDisconnect() {
    ResetClient();  // the client half (coop/save/save_receive)
    for (int slot = 0; slot < coop::net::kMaxPeers; ++slot) {
        g_host[slot] = HostStream{};
        g_worldTaken[slot] = false;
        coop::join_window_baseline::ClearForSlot(slot);  // no baseline survives a session end
    }
}

bool WorldTakenFor(int peerSlot) {
    return peerSlot >= 1 && peerSlot < coop::net::kMaxPeers && g_worldTaken[peerSlot];
}

bool SaveStreaming() {
    for (const HostStream& hs : g_host)
        if (hs.handle.Valid() && !hs.sentSaid) return true;
    return false;
}

uint32_t WorldCapturesFor(int peerSlot) {
    return peerSlot >= 1 && peerSlot < coop::net::kMaxPeers ? g_worldCaptures[peerSlot] : 0;
}

}  // namespace coop::save_transfer

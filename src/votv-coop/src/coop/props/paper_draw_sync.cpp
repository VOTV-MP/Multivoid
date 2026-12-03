// coop/props/paper_draw_sync.cpp -- see coop/props/paper_draw_sync.h.

#include "coop/props/paper_draw_sync.h"

#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/blob_chunks.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "ue_wrap/actors/notebook.h"
#include "ue_wrap/actors/paper_canvas.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/desk/device_screen.h"
#include "ue_wrap/engine/engine.h"

#include <chrono>
#include <cstring>
#include <unordered_map>
#include <vector>
#include <windows.h>

namespace coop::paper_draw_sync {
namespace {

namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;
namespace EL = coop::element;
namespace N = coop::net;
namespace BC = coop::blob_chunks;

constexpr size_t kHead = 8;               // [u32 paper eid][u32 picture length]
constexpr float kReachCm = 800.f;         // HOST: a drawer's body within this of the paper
constexpr uint64_t kGapMs = 250;          // HOST: one sender's pictures, at most four a second
constexpr auto kAssemblyTtl = std::chrono::seconds(20);

coop::net::Session* g_session = nullptr;
BC::Assembler g_asm;
uint32_t g_seq = 1;
void* g_drawing = nullptr;                // the paper this player's drawing screen is open on
EL::ElementId g_drawingEid = EL::kInvalidId;
std::unordered_map<uint32_t, std::vector<uint8_t>> g_pictures;   // HOST: each paper drawn this session, by eid
uint64_t g_lastAt[N::kMaxPeers] = {};
uint64_t g_nextSweep = 0;

bool IsHost() { return g_session && g_session->role() == N::Role::Host; }
bool IsClient() { return g_session && g_session->role() == N::Role::Client; }
void* PaperOf(uint32_t eid) { return eid ? EL::LiveActorOfType(static_cast<EL::ElementId>(eid), EL::ElementType::Prop) : nullptr; }

std::vector<uint8_t> Blob(uint32_t eid, const std::vector<uint8_t>& png) {
    std::vector<uint8_t> blob(kHead + png.size());
    const uint32_t len = static_cast<uint32_t>(png.size());
    std::memcpy(blob.data(), &eid, 4);
    std::memcpy(blob.data() + 4, &len, 4);
    std::memcpy(blob.data() + kHead, png.data(), png.size());
    return blob;
}

// This player's finished drawing: a client's to the host, the host's to every client.
void SendFinished(void* paper, EL::ElementId eid) {
    std::vector<uint8_t> png;
    if (!paper || !R::IsLive(paper) || eid == EL::kInvalidId || !ue_wrap::paper_canvas::ReadPicture(paper, png)) {
        UE_LOGW("paper_draw_sync: a finished drawing did not read -- not sent");
        return;
    }
    const std::vector<uint8_t> blob = Blob(static_cast<uint32_t>(eid), png);
    if (!BC::FitsWire(blob)) {
        UE_LOGW("paper_draw_sync: paper eid %u's picture is %zu bytes and does not fit the wire", static_cast<unsigned>(eid), png.size());
        return;
    }
    if (IsHost()) g_pictures[static_cast<uint32_t>(eid)] = png;
    const bool ok = BC::SendBlob(g_session, N::ReliableKind::PaperImage, g_seq++, blob);
    UE_LOGI("paper_draw_sync: %s drawing on paper eid %u (%zu bytes) -- %s", IsHost() ? "HOST" : "CLIENT",
            static_cast<unsigned>(eid), png.size(), ok ? (IsHost() ? "sent to every client" : "sent to the host") : "did not send");
}

}  // namespace

void Install(coop::net::Session* session) { g_session = session; }

void Tick(coop::net::Session& session) {
    if (!session.connected()) return;
    // The drawing screen this player has open now, and the paper it draws on.
    void* const me = coop::players::Registry::Get().Local();
    void* const ui = me ? ue_wrap::device_screen::ReadActiveInterface(me) : nullptr;
    void* const paper = ui && R::IsLive(ui) && ue_wrap::notebook::IsPaperDrawWidget(ui) ? ue_wrap::notebook::PaperOf(ui) : nullptr;
    if (paper != g_drawing) {
        if (g_drawing) SendFinished(g_drawing, g_drawingEid);   // the screen closed (or moved to another paper)
        g_drawing = paper;
        g_drawingEid = paper ? EL::Registry::Get().EidForActor(paper) : EL::kInvalidId;
    }
    const uint64_t now = ::GetTickCount64();
    if (now >= g_nextSweep) {
        g_nextSweep = now + 1000;
        g_asm.Sweep(std::chrono::steady_clock::now(), kAssemblyTtl);
    }
}

void OnChunk(const N::BlobChunkPayload& chunk, int senderSlot) {
    if (IsClient() ? senderSlot != 0 : (!IsHost() || senderSlot <= 0 || senderSlot >= static_cast<int>(N::kMaxPeers))) return;
    std::vector<uint8_t> blob;
    if (!g_asm.OnChunk(chunk, static_cast<uint8_t>(senderSlot), blob) || blob.size() <= kHead) return;
    uint32_t eid = 0, len = 0;
    std::memcpy(&eid, blob.data(), 4);
    std::memcpy(&len, blob.data() + 4, 4);
    if (len == 0 || len != blob.size() - kHead) return;
    void* const paper = PaperOf(eid);
    if (!paper || !ue_wrap::notebook::IsDrawablePaper(paper)) {
        UE_LOGW("paper_draw_sync: slot %d's picture names paper eid %u, which this world does not hold -- dropped", senderSlot, eid);
        return;
    }
    if (IsHost()) {
        coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(senderSlot));
        ue_wrap::FVector body{}, at{};
        const bool reach = rp && rp->valid() && E::TryGetActorLocation(rp->GetActor(), body) && E::TryGetActorLocation(paper, at) &&
                           (body.X - at.X) * (body.X - at.X) + (body.Y - at.Y) * (body.Y - at.Y) + (body.Z - at.Z) * (body.Z - at.Z) <=
                               kReachCm * kReachCm;
        const uint64_t now = ::GetTickCount64();
        if (!reach || (g_lastAt[senderSlot] && now < g_lastAt[senderSlot] + kGapMs)) {
            UE_LOGI("paper_draw_sync: HOST refused slot %d's drawing on paper eid %u (%s)", senderSlot, eid, reach ? "too soon" : "not within reach");
            return;
        }
        g_lastAt[senderSlot] = now;
    }
    const std::vector<uint8_t> png(blob.begin() + kHead, blob.end());
    const bool drawn = ue_wrap::paper_canvas::DrawPicture(paper, png);
    UE_LOGI("paper_draw_sync: paper eid %u took slot %d's drawing (%u bytes, drawn=%d)", eid, senderSlot, len, drawn ? 1 : 0);
    if (!IsHost()) return;
    g_pictures[eid] = png;
    // Every other client gets the same bytes.
    for (int slot = 1; slot < static_cast<int>(N::kMaxPeers); ++slot)
        if (slot != senderSlot && g_session->IsSlotWorldReady(slot)) BC::SendBlobToSlot(g_session, slot, N::ReliableKind::PaperImage, g_seq++, blob);
}

void SendJoin(int slot) {
    if (!IsHost()) return;
    int sent = 0;
    for (const auto& [eid, png] : g_pictures) {
        if (!PaperOf(eid)) continue;
        if (BC::SendBlobToSlot(g_session, slot, N::ReliableKind::PaperImage, g_seq++, Blob(eid, png))) ++sent;
    }
    if (sent) UE_LOGI("paper_draw_sync: %d drawn paper(s) sent to joiner slot %d", sent, slot);
}

void OnDisconnect() {
    g_asm.Clear();
    g_pictures.clear();
    g_drawing = nullptr;
    g_drawingEid = EL::kInvalidId;
    for (auto& t : g_lastAt) t = 0;
}

}  // namespace coop::paper_draw_sync

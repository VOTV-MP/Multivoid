// coop/object_content/kinds/whiteboard_reach.cpp -- who may reach a board (see whiteboard.h): the host's published view of
// where each client's player stands and where each board stands, and the judgement of it that the lane's admit (the net
// thread) and the claim class's validator (the game thread) both ask.
//
// A client's picture and a client's claim of a board are judged by the HOST against its own view of that player: the pose
// stream's place of the puppet (read from the puppet object, no engine call) and the board prop's location. Neither is
// announced by the engine, so the view is read again at most every kRefreshMs, only while a client's world is ready, and when
// a board becomes known; the net thread reads the copy under its mutex and never the engine. A player or a board the view
// does not hold is out of reach: the judgement fails closed. The host's own slot is never judged (bounds apply to clients).

#include "coop/object_content/kinds/whiteboard.h"
#include "whiteboard_detail.h"

#include "coop/net/session.h"
#include "coop/object_content/content_dev.h"
#include "coop/object_content/content_detail.h"  // IsHost, Sess
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/slot_count.h"
#include "ue_wrap/engine/engine.h"

#include <mutex>
#include <utility>
#include <vector>

namespace coop::object_content::whiteboard::impl {

bool WithinReach(const ue_wrap::FVector* body, const ue_wrap::FVector* board) {
    if (!body || !board) return false;
    const float dx = body->X - board->X, dy = body->Y - board->Y, dz = body->Z - board->Z;
    return dx * dx + dy * dy + dz * dz <= kReachCm * kReachCm;
}

namespace {

// How often the view is read again while a client is in the world: a step is a metre or two, the reach eight.
constexpr uint64_t kRefreshMs = 250;

struct BodyAt {
    bool              known = false;
    ue_wrap::FVector  at;
};
struct BoardAt {
    Key               key = 0;
    ue_wrap::FVector  at;
};

std::mutex           g_mu;                                   // guards the two tables below: the net thread reads them
BodyAt               g_body[coop::players::kMaxPeers];
std::vector<BoardAt> g_boardAt;

// Game thread only.
uint64_t                          g_nextMs = 0;
bool                              g_stale = true;
std::vector<std::pair<Key, void*>> g_props;                  // scratch, kept between reads
std::vector<BoardAt>              g_scratch;

void Publish(const BodyAt* bodies, const std::vector<BoardAt>& boards) {
    std::lock_guard<std::mutex> lk(g_mu);
    for (int i = 0; i < coop::players::kMaxPeers; ++i) g_body[i] = bodies ? bodies[i] : BodyAt{};
    g_boardAt = boards;
}

}  // namespace

void NoteReachStale() { g_stale = true; }

void ReachTick(uint64_t nowMs) {
    if (!coop::object_content::detail::IsHost()) return;
    if (!g_stale && nowMs < g_nextMs) return;
    g_stale = false;
    g_nextMs = nowMs + kRefreshMs;
    coop::net::Session* const s = coop::object_content::detail::Sess();
    if (!s) return;
    BodyAt bodies[coop::players::kMaxPeers];
    bool any = false;
    for (int slot = 1; slot < coop::players::kMaxPeers; ++slot) {
        if (!s->IsSlotWorldReady(slot)) continue;
        coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(slot));
        ue_wrap::FVector at;
        if (rp && rp->valid() && rp->TryGetStreamedLocation(at)) {
            bodies[slot].known = true;
            bodies[slot].at = at;
            any = true;
        }
    }
    g_scratch.clear();
    if (any) {
        g_props.clear();
        PublishedProps(g_props);
        for (const auto& p : g_props) {
            ue_wrap::FVector at;
            if (ue_wrap::engine::TryGetActorLocation(p.second, at)) g_scratch.push_back(BoardAt{p.first, at});
        }
    }
    Publish(bodies, g_scratch);
}

bool ViewReaches(int slot, Key key) {
    if (slot < 0 || slot >= coop::players::kMaxPeers) return false;
    if (slot == 0) return true;
    std::lock_guard<std::mutex> lk(g_mu);
    const BodyAt& body = g_body[slot];
    for (const BoardAt& b : g_boardAt)
        if (b.key == key) return WithinReach(body.known ? &body.at : nullptr, &b.at);
    return false;
}

bool Reaches(int slot, Key key) {
    if (dev::Red().reachOff) return true;   // the drill's red (never set in play): every client is within reach
    return ViewReaches(slot, key);
}

void ReachSelfTest(const std::function<void(bool, const char*)>& check) {
    const ue_wrap::FVector origin{0.f, 0.f, 0.f}, inside{799.f, 0.f, 0.f}, edge{800.f, 0.f, 0.f}, outside{801.f, 0.f, 0.f},
        corner{500.f, 500.f, 500.f};
    check(WithinReach(&origin, &inside) && WithinReach(&origin, &edge), "a player within 8 m of a board reaches it");
    check(!WithinReach(&origin, &outside), "a player past 8 m does not");
    check(!WithinReach(&origin, &corner), "the reach is measured in all three axes");
    check(!WithinReach(nullptr, &origin) && !WithinReach(&origin, nullptr), "a place the view does not hold is out of reach");

    constexpr Key kBoard = 0x77, kOther = 0x78;
    constexpr int kSlot = 3, kNoBody = 4;
    std::vector<BoardAt> boards{BoardAt{kBoard, ue_wrap::FVector{700.f, 0.f, 0.f}}};
    BodyAt bodies[coop::players::kMaxPeers];
    bodies[kSlot].known = true;
    Publish(bodies, boards);
    check(ViewReaches(kSlot, kBoard), "a client in the host's view within reach of a known board reaches it");
    check(!ViewReaches(kNoBody, kBoard), "a client the view has no place for does not");
    check(!ViewReaches(kSlot, kOther), "a board the view does not hold is out of reach");
    check(ViewReaches(0, kOther), "the host's own slot is never judged");
    boards[0].at = ue_wrap::FVector{900.f, 0.f, 0.f};
    Publish(bodies, boards);
    check(!ViewReaches(kSlot, kBoard), "a board that has moved out of reach is out of reach");
    Publish(nullptr, std::vector<BoardAt>{});   // the view is the host's to refill: the test leaves none
    g_stale = true;
}

}  // namespace coop::object_content::whiteboard::impl

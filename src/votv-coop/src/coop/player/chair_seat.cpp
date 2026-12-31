// coop/player/chair_seat.cpp -- see coop/player/chair_seat.h.
// MTA confirms before the ped moves (CGame.cpp:3018, :3135, :3196). The game's sit cannot wait: a refusal undoes it.

#include "coop/player/chair_seat.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/intent_authority.h"
#include "coop/net/latest_wins.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/refusal_tally.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/puppet_seat.h"
#include "coop/player/roster_ledger.h"
#include "coop/props/prop_act_lines.h"
#include "coop/props/prop_element_tracker.h"
#include "coop/props/prop_hold.h"
#include "coop/props/remote_prop.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/devices/atv.h"
#include "ue_wrap/devices/atv_passenger_seat.h"
#include "ue_wrap/devices/sit_box.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/facts/function_row.h"

#include <cctype>
#include <cstring>
#include <cwchar>
#include <string>

namespace coop::chair_seat {
namespace {

namespace E  = ue_wrap::engine;
namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace SB = ue_wrap::sit_box;
namespace sg = ue_wrap::script_gate;
using N::PropActReason;

UE_FACT_FN(kRowSit, "chair_seat", L"mainPlayer_C", L"sit", Declared);
UE_FACT_FN(kRowUnsit, "chair_seat", L"mainPlayer_C", L"unsit", Declared);
constexpr int kTagSit = 0x43485354, kTagUnsit = 0x43485553;   // 'CHST', 'CHUS'

constexpr int kSlots = coop::players::kMaxPeers;
constexpr wchar_t kKeyPrefix[] = L"chair:";
constexpr float kReachCm = 400.f;                    // the game's use reaches 250 cm, and a sofa's root is not its cushion
constexpr N::IntentBudget kBudget{8.f, 2.f};         // a hand's pace of sits; past it the newest one waits

// HOST: a client's newest sit and its pace, one struct so both clear with the slot's occupant.
struct PendingAsk { Seat seat; N::LatestWins pace; };

N::Session* g_session = nullptr;
bool g_watched = false;
Seat g_seats[kSlots];         // the host's word on each slot, on every peer
Seat g_mine;                  // this player's own seat, as it was last told to the host
ue_wrap::CachedObjRef g_mineActor;   // the player g_mine was read on; another one has told nothing
bool g_standOwed = false;     // this player is to be stood up once the game's sit has placed it
coop::roster_ledger::PerSlotState<PendingAsk> g_asks;
N::RefusalTally g_refusals{"chair_seat"};

// [dev] the chair drill's red arms (chair_red).
bool Red(uint32_t bit) { return (dev::ArmedReds() & bit) != 0; }

bool Connected() { return g_session && g_session->running() && g_session->connected(); }
bool Hosting() { return g_session && g_session->role() == N::Role::Host; }
int Me() { return coop::players::Registry::Get().LocalPeerId(); }
void* ActorOf(uint32_t eid) { return eid ? coop::remote_prop::ResolveLiveActorByEid(eid) : nullptr; }
std::wstring KeyOf(uint32_t eid) { return kKeyPrefix + std::to_wstring(eid); }

uint32_t EidOf(void* prop) {
    auto eid = coop::prop_element_tracker::GetPropElementIdForActor(prop);
    if (eid == coop::element::kInvalidId) eid = coop::remote_prop::ResolveMirrorEidByActor(prop);
    return eid == coop::element::kInvalidId ? 0u : static_cast<uint32_t>(eid);
}

Seat SeatAt(void* prop, void* box) {
    Seat s;
    if (!prop || !box || ue_wrap::atv::IsAtv(prop)) return s;
    const int index = SB::IndexOf(prop, box);
    if (index < 0 || (s.eid = EidOf(prop)) == 0) return Seat{};
    s.box = Red(dev::kBox) ? uint8_t{0} : static_cast<uint8_t>(index);
    return s;
}

// The seat this player sits on now; none on foot, on an ATV and on a prop the host has no id for.
Seat Sitting(void* me) {
    void* on = nullptr;
    return me && E::ReadMainPlayerSittingOn(me, on) && on ? SeatAt(on, SB::PlaceOf(me)) : Seat{};
}

bool TakenByOther(const Seat& seat, int slot) {
    if (Red(dev::kTaken)) return false;
    for (int i = 0; i < kSlots; ++i)
        if (i != slot && g_seats[i] == seat) return true;
    return false;
}

// puppet_seat's resolver for a chair's key.
bool Resolve(const std::wstring& key, uint8_t box, void*& prop, R::SlotId& propIdx, ue_wrap::FVector& loc, ue_wrap::FRotator& rot) {
    prop = ActorOf(static_cast<uint32_t>(std::wcstoul(key.c_str() + std::wcslen(kKeyPrefix), nullptr, 10)));
    if (!prop || !SB::BodyAt(SB::At(prop, box), loc, rot)) return false;
    propIdx = R::SlotOf(prop);
    return true;
}

// Seats `slot`'s body here, when this peer has the prop; OnBound tries again for a copy that comes later.
void Show(int slot) {
    const Seat& s = g_seats[slot];
    if (slot != Me() && ActorOf(s.eid) && !Red(dev::kShow)) coop::puppet_seat::Set(static_cast<uint8_t>(slot), KeyOf(s.eid), s.box);
}

void Note(int slot, const Seat& now) {
    const Seat was = g_seats[slot];
    if (was == now) return;
    g_seats[slot] = now;
    if (now.eid) Show(slot);
    if (was.eid && !(now.eid && ActorOf(now.eid))) coop::puppet_seat::Clear(static_cast<uint8_t>(slot), KeyOf(was.eid), was.box);
}

N::ChairSeatPayload Message(uint8_t op, int slot, const Seat& s) {
    N::ChairSeatPayload p{};
    p.eid = s.eid;
    p.box = s.box;
    p.slot = static_cast<uint8_t>(slot);
    p.op = op;
    return p;
}

// HOST: `slot` sits on `now`, or on nothing.
void File(int slot, const Seat& now) {
    if (g_seats[slot] == now) return;
    UE_LOGI("chair_seat: HOST slot %d %s (prop eid=%u, seat %u)", slot, now.eid ? "sits" : "stands",
            now.eid ? now.eid : g_seats[slot].eid, static_cast<unsigned>(now.eid ? now.box : g_seats[slot].box));
    Note(slot, now);
    const N::ChairSeatPayload p = Message(now.eid ? N::kChairSit : N::kChairStand, slot, now);
    if (Connected()) g_session->SendReliable(N::ReliableKind::ChairSeatState, &p, sizeof(p));
}

// This player stands up once the game's sit has placed it, attached to the prop: a stand before that would be undone.
void StandMe() {
    void* const me = coop::players::Registry::Get().Local();
    void* on = nullptr;
    void* parent = nullptr;
    g_standOwed = me && E::ReadMainPlayerSittingOn(me, on) && on && !ue_wrap::atv::IsAtv(on);
    if (!g_standOwed || !E::GetAttachParentActor(me, parent) || parent != on) return;
    g_standOwed = false;
    const bool ran = ue_wrap::atv_passenger_seat::Unsit(me);
    UE_LOGI("chair_seat: this player is stood up (ran=%d)", ran ? 1 : 0);
}

// The line this player reads when its sit is refused. Held is the reason both for a seat another is on and for a prop in
// another's hand, so the seat table tells them apart: the other sitter's word comes ahead of the refusal on one lane.
void SayRefused(const Seat& seat, uint8_t reason) {
    if (reason == static_cast<uint8_t>(PropActReason::Held) && TakenByOther(seat, Me())) coop::prop_act_lines::ShowSeatTaken();
    else coop::prop_act_lines::ShowRefusal(reason);
}

// HOST: `slot` may not sit, or sit on, at `seat`. Said once: the host's own by a log line, a guest's by the tally.
void Refuse(int slot, const Seat& seat, PropActReason why, const char* told) {
    File(slot, Seat{});
    if (slot == Me()) {
        UE_LOGI("chair_seat: HOST slot %d may not sit on prop eid=%u, seat %u: %s", slot, seat.eid,
                static_cast<unsigned>(seat.box), told);
        SayRefused(seat, static_cast<uint8_t>(why));
        StandMe();
        return;
    }
    g_refusals.Note(static_cast<uint8_t>(slot), told, N::RefusalTally::Clock::now());
    N::ChairSeatPayload p = Message(N::kChairRefused, slot, seat);
    p.reason = static_cast<uint8_t>(why);
    if (Connected()) g_session->SendReliableToSlot(slot, N::ReliableKind::ChairSeatState, &p, sizeof(p));
}

// HOST: `slot` sat down on `seat`.
void Judge(int slot, const Seat& seat) {
    void* const prop = ActorOf(seat.eid);
    if (!prop || !SB::At(prop, seat.box)) return Refuse(slot, seat, PropActReason::Gone, "no such seat");
    if (TakenByOther(seat, slot)) return Refuse(slot, seat, PropActReason::Held, "the seat is another's");
    if (coop::prop_hold::HeldByOther(prop, slot))
        return Refuse(slot, seat, PropActReason::Held, "the prop is in another's hand");
    if (slot != Me()) {
        const auto s = static_cast<uint8_t>(slot);
        if (coop::players::Registry::Get().LifeOf(s) == coop::players::PuppetLife::Dead)
            return Refuse(slot, seat, PropActReason::Dead, "the player is dead");
        if (!Red(dev::kReach) && !coop::element::IntentTarget::ForClientIntent(*g_session, s, kReachCm).Authorize(prop))
            return Refuse(slot, seat, PropActReason::Reach, "out of reach");
    }
    File(slot, seat);
}

// This player's own seat, read as it stands: the host files it, a client tells the host. The same seat again is no news,
// unless it is a sit of another player actor than the one last told of.
// A host with nobody connected files it unjudged: there is no other sitter and no other hand to judge it against.
void TellMine(void* me) {
    if (!g_session || !g_session->running()) return;
    const Seat now = Sitting(me);
    if (now == g_mine && (!now.eid || g_mineActor.Is(me))) return;
    const Seat was = g_mine;
    g_mine = now;
    g_mineActor.Set(me);
    g_standOwed = false;
    if (Red(dev::kTell)) return;
    if (Hosting()) {
        if (now.eid && Connected()) Judge(Me(), now);
        else File(Me(), now);
        return;
    }
    if (!now.eid && Red(dev::kStand)) return;
    const N::ChairSeatPayload p = Message(now.eid ? N::kChairSit : N::kChairStand, Me(), now.eid ? now : was);
    if (Connected()) g_session->SendReliable(N::ReliableKind::ChairSeatAsk, &p, sizeof(p));
}

bool IsMe(const sg::Call& c) { return c.object && c.object == coop::players::Registry::Get().Local(); }

// This player's sit on a seat known to be another's does not run.
sg::Verdict OnSitPre(const sg::Call& c) {
    UE_ASSERT_GAME_THREAD("chair_seat::OnSitPre");
    if (!Connected() || !IsMe(c) || !c.locals) return sg::Verdict::Run;
    static R::ParamOffset sActor{L"actor"}, sPlace{L"place"};
    const int32_t a = sActor.Of(c.function), b = sPlace.Of(c.function);
    if (a < 0 || b < 0) return sg::Verdict::Run;
    void* prop = nullptr;
    void* box = nullptr;
    std::memcpy(&prop, c.locals + a, sizeof(prop));
    std::memcpy(&box, c.locals + b, sizeof(box));
    const Seat seat = SeatAt(prop, box);
    if (!seat.eid || !TakenByOther(seat, Me())) return sg::Verdict::Run;
    UE_LOGI("chair_seat: this player's press on prop eid=%u, seat %u refused, another sits there", seat.eid, static_cast<unsigned>(seat.box));
    coop::prop_act_lines::ShowSeatTaken();
    return sg::Verdict::Cancel;
}

void OnSeatPost(const sg::Call& c) {
    UE_ASSERT_GAME_THREAD("chair_seat::OnSeatPost");
    if (g_session && IsMe(c)) TellMine(c.object);
}

}  // namespace

void Install(N::Session* session) {
    g_session = session;
    coop::puppet_seat::SetChairResolver(&Resolve, kKeyPrefix);
    if (g_watched) return;
    g_watched = true;
    if (!sg::WatchName(kRowSit, kTagSit, &OnSitPre, &OnSeatPost) || !sg::WatchName(kRowUnsit, kTagUnsit, nullptr, &OnSeatPost))
        UE_LOGE("chair_seat: a watch on the player's sit or unsit was refused -- a seat reaches nobody");
}

void Tick() {
    if (!Connected()) return;
    if (g_refusals.Open()) g_refusals.Flush(N::RefusalTally::Clock::now());
    if (g_standOwed) StandMe();
    if (!Hosting()) return;
    for (int i = 0; i < kSlots; ++i) {
        // A sit past its sender's pace is judged when its token comes, the prop looked for again then.
        if (g_asks[i].pace.Owed() && g_asks[i].pace.Due(kBudget, N::NowMs())) Judge(i, g_asks[i].seat);
        const Seat s = g_seats[i];
        if (!s.eid) continue;
        // "Held" has four sources and no one event announces it (coop/props/prop_hold), so each taken seat is asked every
        // tick; the prop is looked up for that test anyway, so its end needs no listener.
        void* const prop = ActorOf(s.eid);
        if (!prop) File(i, Seat{});   // the game's own stand-up runs where the sitter is
        else if (!Red(dev::kHand) && coop::prop_hold::HeldByOther(prop, i)) Refuse(i, s, PropActReason::Held, "another took the prop in hand");
    }
}

void OnAsk(int slot, const N::ChairSeatPayload& p) {
    UE_ASSERT_GAME_THREAD("chair_seat::OnAsk");
    if (!Hosting() || slot <= 0 || slot >= kSlots) return;
    const Seat seat{p.eid, p.box};
    PendingAsk& ask = g_asks[slot];
    if (p.op == N::kChairStand) {   // never refused: it frees, and withdraws a sit still waiting
        ask.pace.Withdraw();
        if (g_seats[slot] == seat) File(slot, Seat{});
        return;
    }
    ask.seat = seat;
    if (ask.pace.Offer(kBudget, N::NowMs())) Judge(slot, seat);
    else if (Red(dev::kPace)) ask.pace.Withdraw();   // [dev] the drill's red: an ask past the pace is dropped
}

void OnState(const N::ChairSeatPayload& p) {
    UE_ASSERT_GAME_THREAD("chair_seat::OnState");
    if (p.slot >= kSlots) return;
    const Seat seat{p.eid, p.box};
    if (p.op != N::kChairRefused) return Note(p.slot, p.op == N::kChairSit ? seat : Seat{});
    if (p.slot != Me() || !(g_mine == seat)) return;   // it has left that seat since
    // g_mine stays, so the stand is told like any other: it withdraws a later sit still waiting at the host, or frees
    // one the host has filed since.
    SayRefused(seat, p.reason);
    StandMe();
}

void OnBound(uint32_t eid) {
    if (!eid || Red(dev::kBind)) return;
    for (int i = 0; i < kSlots; ++i)
        if (g_seats[i].eid == eid) Show(i);
}

void SendJoin(int slot) {
    if (!Hosting() || Red(dev::kJoin)) return;
    TellMine(coop::players::Registry::Get().Local());   // a host that sat down before anyone could be told
    for (int i = 0; i < kSlots; ++i) {
        if (!g_seats[i].eid || i == slot) continue;
        const N::ChairSeatPayload p = Message(N::kChairSit, i, g_seats[i]);
        g_session->SendReliableToSlot(slot, N::ReliableKind::ChairSeatState, &p, sizeof(p));
    }
}

void OnPeerLeft(uint8_t slot) {
    if (slot >= kSlots) return;
    if (Hosting()) File(slot, Seat{});
    g_seats[slot] = Seat{};
    g_asks[slot] = PendingAsk{};
}

void OnDisconnect(coop::subsystems::DisconnectEdge edge) {
    // The host lives on after its last guest, and its own seat with it.
    const bool hostStays = edge == coop::subsystems::DisconnectEdge::LastPeerLeft;
    for (int i = 0; i < kSlots; ++i) {
        if (!hostStays || i != coop::players::kPeerIdHost) g_seats[i] = Seat{};
        g_asks[i] = PendingAsk{};
    }
    if (!hostStays) {
        g_mine = Seat{};
        g_standOwed = false;
    }
    g_refusals.Clear();
}

Seat SeatOf(int slot) { return slot >= 0 && slot < kSlots ? g_seats[slot] : Seat{}; }

namespace dev {
namespace {
constexpr const char* kRedWordNames[kRedWords] = {"tell",  "show", "box",   "taken", "hand",
                                                  "reach", "stand", "join", "bind",  "pace"};
}  // namespace

const char* RedWord(int i) { return i >= 0 && i < kRedWords ? kRedWordNames[i] : ""; }

uint32_t ArmedReds() {
    static const uint32_t mask = [] {
        uint32_t bits = 0;
        std::string word;
        for (const char c : coop::config::ResolveString(::coop::config_registry::rows::chair_red) + "+") {
            if (c != '+') {
                if (!std::isspace(static_cast<unsigned char>(c)))
                    word += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                continue;
            }
            int i = 0;
            while (i < kRedWords && word != kRedWordNames[i]) ++i;
            if (i < kRedWords) bits |= 1u << i;
            else if (!word.empty() && word != "off") UE_LOGW("chair_seat: chair_red names no red '%s'", word.c_str());
            word.clear();
        }
        return bits;
    }();
    return mask;
}

bool Ask(const Seat& seat, bool stand) {
    const N::ChairSeatPayload p = Message(stand ? N::kChairStand : N::kChairSit, Me(), seat);
    return Connected() && !Hosting() && g_session->SendReliable(N::ReliableKind::ChairSeatAsk, &p, sizeof(p));
}
}  // namespace dev

}  // namespace coop::chair_seat

// coop/dev/pile_take_probe_guest.cpp -- the guest's takes from piles: by hand, by the vacuum, until a pile ends and from a pile
// written empty. Each act calls the game's own verb on the pile with the local player and prints what is born and what the
// hands hold. No peer is moved. See coop/dev/pile_take_probe.h.

#include "pile_take_probe_detail.h"

#include "coop/dev/drill_peer.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/rig_verdict.h"

#include "coop/element/registry.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/trash_pile.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace coop::dev::pile_take_probe::detail {
namespace {

namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;
namespace OI = ue_wrap::object_index;
namespace UP = ue_wrap::prop;
namespace TP = ue_wrap::trash_pile;

constexpr uint64_t kSettleBoundMs = 180000;   // the join never settles: INVALID
constexpr uint64_t kPickBoundMs = 120000;     // too few piles after the join settled: INVALID
constexpr uint64_t kLookEveryMs = 500;
constexpr uint64_t kNoIdMs = 10000;           // a hand take whose piece got no id: printed, the leg goes on
constexpr uint64_t kReleaseBoundMs = 10000;
constexpr int      kSettleFrames = 30;
constexpr float    kAimAheadCm = 120.f;
constexpr size_t   kWanted = 5;

enum class Leg { Ready, Clear, Hand, Vacuum, Last, Empty, HostBorn, Done };
enum class Step { Act, Watch, Release };
enum class Verb { Hand, Vacuum };

struct Pick {
    ue_wrap::CachedObjRef pile;
    std::wstring key;
    int a = 0, b = 0;
    float distCm = 0.f;
};
struct Watch {
    int frame = 0;
    uint64_t startMs = 0;
    ue_wrap::CachedObjRef piece;
    bool born = false;
    uint32_t eid = 0;
    int eidFrame = 0;
    void* grab = nullptr;   // compared only, to print a change
    void* hold = nullptr;
};

std::unordered_set<std::wstring> g_used;       // piles taken from by this process: a rejoin takes others
Leg g_leg = Leg::Ready;
Step g_step = Step::Act;
Pick g_hand, g_vacuum, g_last, g_empty;
Watch g_watch;
TakeTimes g_times;
uint64_t g_since = 0, g_settledAt = 0, g_nextLook = 0, g_releaseAt = 0;
bool g_releasing = false;
int g_takes = 0;

void GoLeg(Leg leg) {
    g_leg = leg;
    g_step = Step::Act;
    g_takes = 0;
}

std::wstring HeldText(void* held, void* piece) {
    std::wstring t = ClassOrNone(held);
    if (held && held == piece) t += L" (the piece born)";
    return t;
}

// ---- the choice of piles ----

void CollectPile(void* ctx, void* obj, int32_t) { static_cast<std::vector<void*>*>(ctx)->push_back(obj); }

void PickPiles(void* me, uint64_t now) {
    void* const cls = UP::TrashBitsPileClass();
    std::vector<void*> piles;
    if (cls) OI::ForEachInstanceOfKind(cls, &CollectPile, &piles);
    ue_wrap::FVector mine{};
    E::TryGetActorLocation(me, mine);
    // A key two piles share names neither of them on the wire: such piles are left out.
    std::unordered_map<std::wstring, int> holders;
    for (void* obj : piles)
        if (R::IsLive(obj) && !R::NameStartsWith(R::NameOf(obj), L"Default__")) ++holders[PileKey(obj)];
    int seen = 0, two = 0, named = 0;
    std::vector<Pick> fit;
    for (void* obj : piles) {
        if (!R::IsLive(obj) || R::NameStartsWith(R::NameOf(obj), L"Default__")) continue;
        Pick p;
        p.key = PileKey(obj);
        if (p.key.empty() || holders[p.key] != 1 || !TP::ReadAmounts(obj, p.a, p.b)) continue;
        ++seen;
        if (p.a + p.b < 2) continue;
        ++two;
        const uint32_t eid = EidOf(obj);   // a shared copy of the host's: the guest takes only from those
        if (!eid || !coop::element::Registry::IsAllowedHostAllocatedEid(static_cast<coop::element::ElementId>(eid))) continue;
        ++named;
        ue_wrap::FVector at{};
        if (g_used.count(p.key) || !E::TryGetActorLocation(obj, at)) continue;
        const ue_wrap::FVector d{at.X - mine.X, at.Y - mine.Y, at.Z - mine.Z};
        p.distCm = std::sqrt(d.X * d.X + d.Y * d.Y + d.Z * d.Z);
        p.pile.Set(obj);
        fit.push_back(p);
    }
    if (fit.size() < kWanted) {
        if (now - g_settledAt > kPickBoundMs)
            Invalid("ready", "%zu piles fit, five are needed (with a key of their own %d, with two or more %d, of those named "
                    "the host's %d)", fit.size(), seen, two, named);
        return;
    }
    std::sort(fit.begin(), fit.end(), [](const Pick& x, const Pick& y) { return x.distCm < y.distCm; });
    fit.resize(kWanted);
    // The pile taken until it ends is the one of the five with the least in it.
    const auto least = std::min_element(fit.begin(), fit.end(), [](const Pick& x, const Pick& y) { return x.a + x.b < y.a + y.b; });
    g_last = *least;
    fit.erase(least);
    g_hand = fit[0];
    g_vacuum = fit[1];
    g_empty = fit[2];
    for (const Pick* p : {&g_hand, &g_vacuum, &g_last, &g_empty}) g_used.insert(p->key);
    Say("ready: keys hand=%ls vacuum=%ls last=%ls empty=%ls", g_hand.key.c_str(), g_vacuum.key.c_str(), g_last.key.c_str(),
        g_empty.key.c_str());
    Say("ready: A/B hand=%d/%d vacuum=%d/%d last=%d/%d empty=%d/%d", g_hand.a, g_hand.b, g_vacuum.a, g_vacuum.b, g_last.a,
        g_last.b, g_empty.a, g_empty.b);
    Say("ready: cm from the player hand=%.0f vacuum=%.0f last=%.0f empty=%.0f", g_hand.distCm, g_vacuum.distCm, g_last.distCm,
        g_empty.distCm);
    GoLeg(Leg::Clear);
}

// ---- one take and the frames after it ----

void WatchFrame(const char* leg, void* me, bool first) {
    if (!first) ++g_watch.frame;
    Hands h;
    if (!ReadHands(me, h)) return;
    void* const piece = g_watch.piece.Get();
    if (first || h.grab != g_watch.grab || h.hold != g_watch.hold)
        Say("%s: frame %d grabbing_actor=%ls holding_actor=%ls", leg, g_watch.frame, HeldText(h.grab, piece).c_str(),
            HeldText(h.hold, piece).c_str());
    g_watch.grab = h.grab;
    g_watch.hold = h.hold;
    if (g_leg == Leg::Hand && h.grab && !g_times.grabbed) {
        g_times.grabbed = true;
        g_times.grabbedMs = NowMs();
    }
    if (!g_watch.eid && piece) {
        g_watch.eid = EidOf(piece);
        if (g_watch.eid) {
            g_watch.eidFrame = g_watch.frame;
            Say("%s: frame %d the piece has %ls", leg, g_watch.frame, EidText(g_watch.eid).c_str());
        }
    }
}

bool Take(const char* leg, Verb verb, Pick& pick, void* me) {
    void* const pile = pick.pile.Get();
    int a0 = 0, b0 = 0;
    if (!pile || !TP::ReadAmounts(pile, a0, b0)) {
        Invalid(leg, "the pile %ls is gone before the take", pick.key.c_str());
        return false;
    }
    std::vector<ue_wrap::CachedObjRef> born;
    std::vector<std::wstring> gone;
    const bool heard = BeginBirths();
    g_watch = Watch{};
    g_watch.startMs = NowMs();
    const bool ran = verb == Verb::Vacuum ? TP::CallVacuumed(pile)
                                          : SetLooking(me) && CallPlayerGrabbed(pile, me, CameraPoint(kAimAheadCm));
    EndBirths(born, gone);
    if (!ran) {
        Invalid(leg, "the game's verb on the pile %ls could not run", pick.key.c_str());
        return false;
    }
    int a1 = 0, b1 = 0;
    void* const after = pick.pile.Get();
    if (after && TP::ReadAmounts(after, a1, b1))
        Say("%s: pile %ls A=%d B=%d before, A=%d B=%d after", leg, pick.key.c_str(), a0, b0, a1, b1);
    else
        Say("%s: pile %ls A=%d B=%d before, the pile ended", leg, pick.key.c_str(), a0, b0);
    if (!heard) Say("%s: born: not read, the object index could not be drained", leg);
    else if (born.empty() && gone.empty()) Say("%s: born: none", leg);
    for (const auto& cls : gone) Say("%s: born and ended inside the call: class=%ls", leg, cls.c_str());
    for (const auto& ref : born) {
        void* const actor = ref.Get();
        if (!actor) continue;
        Say("%s: born %ls %ls", leg, PieceText(actor).c_str(), EidText(EidOf(actor)).c_str());
        // The piece is the first prop born; another actor only where no prop was.
        if (!g_watch.born || (UP::IsDescendantOfProp(actor) && !UP::IsDescendantOfProp(g_watch.piece.Get()))) {
            g_watch.piece = ref;
            g_watch.born = true;
        }
    }
    WatchFrame(leg, me, true);
    return true;
}

void SayEnd(const char* leg, void* me) {
    Hands h;
    ReadHands(me, h);
    void* const piece = g_watch.piece.Get();
    if (g_watch.born && !piece) {
        Say("%s: at frame %d the piece is gone, grabbing_actor=%ls holding_actor=%ls", leg, g_watch.frame,
            ClassOrNone(h.grab).c_str(), ClassOrNone(h.hold).c_str());
        return;
    }
    Say("%s: at frame %d grabbing_actor=%ls holding_actor=%ls piece %ls %ls", leg, g_watch.frame, HeldText(h.grab, piece).c_str(),
        HeldText(h.hold, piece).c_str(), PieceText(piece).c_str(), EidText(EidOf(piece)).c_str());
    if (h.grab && h.grab == piece) Say("%s: the piece to the hold point %.0f cm", leg, HoldGap(me, piece));
}

// ---- the legs ----

void HandLeg(coop::net::Session& s, void* me) {
    if (g_step == Step::Act) {
        g_times = TakeTimes{};
        g_times.pingMs = s.rttMsForSlot(0);
        if (!Take("hand", Verb::Hand, g_hand, me)) return;
        g_times.callMs = g_watch.startMs;
        g_step = Step::Watch;
        return;
    }
    if (g_step == Step::Watch) {
        WatchFrame("hand", me, false);
        const bool named = g_watch.eid && g_watch.frame - g_watch.eidFrame >= kSettleFrames;
        const bool nothing = !g_watch.born && g_watch.frame >= kSettleFrames;
        if (!named && !nothing) {
            if (NowMs() - g_watch.startMs < kNoIdMs) return;
            Say("hand: no id in 10 s");
        }
        SayEnd("hand", me);
        g_step = Step::Release;
        return;
    }
    if (!HandsReleased("hand", me)) return;
    Say("hand done");
    GoLeg(Leg::Vacuum);
}

void VacuumLeg(void* me) {
    if (g_step == Step::Act) {
        if (Take("vacuum", Verb::Vacuum, g_vacuum, me)) g_step = Step::Watch;
        return;
    }
    if (g_step == Step::Watch) {
        WatchFrame("vacuum", me, false);
        if (g_watch.frame < kSettleFrames) return;
        SayEnd("vacuum", me);
        g_step = Step::Release;
        return;
    }
    if (!HandsReleased("vacuum", me)) return;   // empty hands pass at once
    Say("vacuum done");
    GoLeg(Leg::Last);
}

void LastLeg(void* me) {
    if (g_step == Step::Act) {
        // A pile gives at most what it held; more takes than that and it is not going to end.
        if (g_takes > g_last.a + g_last.b + 2)
            return Invalid("last", "the pile %ls did not end after %d takes", g_last.key.c_str(), g_takes);
        ++g_takes;
        Say("last: take %d", g_takes);
        if (Take("last", Verb::Hand, g_last, me)) g_step = Step::Watch;
        return;
    }
    if (g_step == Step::Watch) {
        WatchFrame("last", me, false);
        if (g_watch.frame < kSettleFrames) return;
        SayEnd("last", me);
        g_step = Step::Release;
        return;
    }
    if (!HandsReleased("last", me)) return;
    if (g_last.pile.Get()) {
        g_step = Step::Act;
        return;
    }
    Say("last: the pile %ls ended after %d takes", g_last.key.c_str(), g_takes);
    Say("last done");
    GoLeg(Leg::Empty);
}

void EmptyLeg(void* me) {
    if (g_step == Step::Act) {
        void* const pile = g_empty.pile.Get();
        if (!pile || !TP::WriteAmounts(pile, 0, 0))
            return Invalid("empty", "the pile %ls could not be written to 0 and 0", g_empty.key.c_str());
        Say("empty: wrote A=0 B=0 on the pile %ls", g_empty.key.c_str());
        if (Take("empty", Verb::Hand, g_empty, me)) g_step = Step::Watch;
        return;
    }
    if (g_step == Step::Watch) {
        WatchFrame("empty", me, false);
        if (g_watch.frame < kSettleFrames) return;
        SayEnd("empty", me);
        Say("empty: the pile ended=%d", g_empty.pile.Get() ? 0 : 1);
        g_step = Step::Release;
        return;
    }
    if (!HandsReleased("empty", me)) return;
    Say("empty done");
    GoLeg(Leg::HostBorn);
}

}  // namespace

const TakeTimes& HandTimes() { return g_times; }

bool HandsReleased(const char* leg, void* me) {
    Hands h;
    if (!ReadHands(me, h)) {
        Invalid(leg, "the player's hands could not be read");
        return false;
    }
    if (!h.grab && !h.hold) {
        if (g_releasing) Say("%s: released, grabbing_actor=none holding_actor=none", leg);
        g_releasing = false;
        return true;
    }
    if (!g_releasing) {
        g_releasing = true;
        g_releaseAt = NowMs();
        Say("%s: releasing grabbing_actor=%ls holding_actor=%ls", leg, ClassOrNone(h.grab).c_str(), ClassOrNone(h.hold).c_str());
        ReleaseHands(me);
    } else if (NowMs() - g_releaseAt > kReleaseBoundMs) {
        Invalid(leg, "the release left grabbing_actor=%ls holding_actor=%ls", ClassOrNone(h.grab).c_str(),
                ClassOrNone(h.hold).c_str());
    }
    return false;
}

void GuestTick(coop::net::Session& s) {
    BrickPoll(s);
    if (Stopped() || g_leg == Leg::Done) return;
    const uint64_t now = NowMs();
    if (!g_since) g_since = now;
    void* const me = coop::players::Registry::Get().Local();
    switch (g_leg) {
    case Leg::Ready:
        if (!me || !coop::dev::drill_peer::ClientSettled()) {
            if (now - g_since > kSettleBoundMs)
                Invalid("ready", "the join never settled (joined, world ready, join progress idle)");
            return;
        }
        if (!g_settledAt) g_settledAt = now;
        if (now < g_nextLook) return;
        g_nextLook = now + kLookEveryMs;
        return PickPiles(me, now);
    case Leg::Clear:
        if (me && HandsReleased("ready", me)) GoLeg(Leg::Hand);
        return;
    case Leg::Hand: if (me) HandLeg(s, me); return;
    case Leg::Vacuum: if (me) VacuumLeg(me); return;
    case Leg::Last: if (me) LastLeg(me); return;
    case Leg::Empty: if (me) EmptyLeg(me); return;
    case Leg::HostBorn:
        if (!me || !BrickStep(me)) return;
        g_leg = Leg::Done;
        coop::rig_verdict::Say("pile_take", coop::rig_verdict::Outcome::Pass, "every leg has printed its fact");
        return;
    case Leg::Done: return;
    }
}

void GuestReset() {
    g_leg = Leg::Ready;
    g_step = Step::Act;
    g_hand = g_vacuum = g_last = g_empty = Pick{};
    g_watch = Watch{};
    g_times = TakeTimes{};
    g_since = g_settledAt = g_nextLook = g_releaseAt = 0;
    g_releasing = false;
    g_takes = 0;
    BrickReset();
}

}  // namespace coop::dev::pile_take_probe::detail

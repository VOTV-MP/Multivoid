// coop/dev/story_drill_halloween.cpp -- the arm `halloween` of coop/dev/story_drill: the level's pumpkins on a guest, a
// take by each player, a quiet count, the thirteenth and the guest that comes again. A take is of a pumpkin the host
// spawns beside the taker, so the level's own stay for the guest to come back to. Each player's hint and laugh are
// counted where the game makes them: lib_C's addHint and GameplayStatics' PlaySound2D.

#include "drill_creature_stage.h"  // the players stood ready (src-local)
#include "drill_turns.h"           // the turns and the verdict (src-local)
#include "story_drill_internal.h"  // what the parts share (src-local)

#include "coop/element/mirror_managers.h"  // WaMirrors
#include "coop/element/registry.h"
#include "coop/element/world_actor.h"
#include "coop/world/event_show_sync.h"
#include "coop/world/halloween_sync.h"
#include "coop/world/shared_births.h"
#include "harness/autotest.h"  // IsClientRole

#include "ue_wrap/actors/prop_use.h"
#include "ue_wrap/core/ftext_utils.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/ufunction_hook.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/halloween.h"
#include "ue_wrap/world/world_instances.h"

#include <string>
#include <vector>

namespace coop::dev::story_drill::halloween {
namespace {

namespace DS = coop::dev::drill_stage;
namespace E  = ue_wrap::engine;
namespace ES = coop::event_show_sync;
namespace H  = ue_wrap::halloween;
namespace HS = coop::halloween_sync;
namespace PS = harness::autotest::peer_signal;
namespace R  = ue_wrap::reflection;
namespace TU = coop::dev::drill_turns;
namespace UH = ue_wrap::ufunction_hook;
namespace sg = ue_wrap::script_gate;
using ue_wrap::FVector;

constexpr float kBesideCm = 100.f;  // inside the game's use reach
constexpr const wchar_t* kPumpkin = L"halloweenPumpkin_C";
constexpr const wchar_t* kPumpkinPath = L"/Game/objects/misc/halloweenPumpkin.halloweenPumpkin_C";
constexpr const wchar_t* kHorde = L"zombieHordeController_C";

UE_FACT_FN(kRowHint, "story_drill", nullptr, L"addHint", AnyClass);
UE_FACT_FN(kRowSound, "story_drill", L"GameplayStatics", L"PlaySound2D", Declared);
constexpr int kTagHint = 0x53324801;  // 'S2H'

bool g_watching = false;
bool g_walkHeld = false;  // HOST: the standing walk was held before it ran
bool g_soundSettled = false;
bool g_soundHooked = false;
int32_t g_soundOff = -1;
R::ParamOffset g_textOff{L"InText"};
int g_hints = 0;   // the pumpkins' hints this machine's game has shown
int g_laughs = 0;  // and the laughs it has played

sg::Verdict OnHintPre(const sg::Call& c) {
    const int32_t off = g_textOff.Of(c.function);
    if (off >= 0 && c.locals &&
        ue_wrap::ftext_utils::FTextToString(c.locals + off).find(L"pumpkins collected") != std::wstring::npos)
        ++g_hints;
    return sg::Verdict::Run;
}

sg::Verdict OnSoundPre(void*, void*, const uint8_t* parms) {
    void* const sound = parms ? *reinterpret_cast<void* const*>(parms + g_soundOff) : nullptr;
    if (sound && R::IsLive(sound) && R::NameStartsWith(R::NameOf(sound), L"g_laugh")) ++g_laughs;
    return sg::Verdict::Run;
}

// False while PlaySound2D is not resolved yet. Game thread.
bool HookSound() {
    if (g_soundSettled) return true;
    const ue_wrap::facts::Resolved fn = ue_wrap::facts::Resolve(kRowSound);
    if (!fn) return false;
    g_soundSettled = true;
    g_soundOff = R::FindParamOffset(fn.Fn(), L"Sound");
    g_soundHooked = g_soundOff >= 0 && UH::InstallPreHook(fn, &OnSoundPre, /*armed=*/true);
    return true;
}

// ---- both peers, game thread ----

void Collect(void* out, void* obj) { static_cast<std::vector<void*>*>(out)->push_back(obj); }

std::vector<void*> All(const wchar_t* cls) {
    std::vector<void*> found;
    ue_wrap::world_instances::ForEach(cls, &Collect, &found);
    return found;
}

int32_t Count() {
    int32_t n = -1;
    return H::ReadCount(H::Master(), n) ? n : -1;
}

bool Use(void* pumpkin) {
    return pumpkin && ue_wrap::prop_use::CallActionOptionIndex(pumpkin, Me(), nullptr, FVector{}, 0, nullptr);
}

// How many of the listed elements this guest holds a pumpkin for.
int Held(const std::vector<std::string>& ids) {
    int held = 0;
    for (const std::string& id : ids)
        held += Copies(kPumpkin, static_cast<uint32_t>(std::stoul(id)));
    return held;
}

// ---- the guest ----

struct Tally {
    int count = -1, hints = 0, laughs = 0, hordes = 0;
};
Tally g_base;  // GUEST: at the last snap

Tally Now() { return {Count(), g_hints, g_laughs, Instances(kHorde)}; }

// The list of a command, each of its copies' classes waited for. False when a wait never ended.
bool ReadIds(std::istringstream& in, std::vector<std::string>& ids) {
    std::string list;
    in >> list;
    ids = list == "-" ? std::vector<std::string>{} : TU::Split(list);
    for (const std::string& id : ids)
        if (!Landed(static_cast<uint32_t>(std::stoul(id)))) return false;
    return true;
}

// ---- the host ----

// Every pumpkin standing, by its element, once each has one.
bool PumpkinIds(std::string& list, int& n) {
    const bool came = TU::Poll("every pumpkin's element", kBound, [&] {
        list.clear();
        n = 0;
        for (void* p : All(kPumpkin)) {
            const coop::element::ElementId id = coop::element::Registry::Get().EidForActor(p);
            if (id == coop::element::kInvalidId) return false;
            if (n++) list += ',';
            list += std::to_string(static_cast<uint32_t>(id));
        }
        return true;
    });
    if (!came) TU::Invalid("a pumpkin of the host's was never enrolled");
    return came;
}

bool GuestTally(Tally& t) {
    std::string answer;
    if (!Tell("counts", answer)) return false;
    std::istringstream in(answer);
    if (in >> t.count >> t.hints >> t.laughs >> t.hordes) return true;
    return TU::Invalid("the guest's counts did not read: %s", answer.c_str()), false;
}

// A pumpkin of the host's beside its own player or the guest's puppet, with its element; null with INVALID said.
void* PumpkinBy(bool guest, uint32_t& eid) {
    void* actor = nullptr;
    TU::OnGT([&] {
        void* const who = guest ? DS::Puppet() : Me();
        FVector at{};
        if (!who || !E::TryGetActorLocation(who, at)) return;
        const FVector ahead = E::GetActorForwardVector(who);
        actor = SpawnAt(kPumpkin, kPumpkinPath, {at.X + ahead.X * kBesideCm, at.Y + ahead.Y * kBesideCm, at.Z});
    });
    if (!actor) return TU::Invalid("the host's pumpkin did not spawn"), nullptr;
    return Born(actor, false, eid) ? actor : nullptr;
}

// One take of a pumpkin by the guest or by the host, which brings the host's count to `count`.
bool Take(bool guest, int count) {
    uint32_t eid = 0;
    void* const pumpkin = PumpkinBy(guest, eid);
    std::string answer;
    if (!pumpkin) return false;
    uint32_t fired = 0;
    TU::OnGT([&] { fired = HS::DevFired(); });
    if (guest) {
        if (!Tell("take " + std::to_string(eid), answer)) return false;
    } else {
        bool used = false;
        TU::OnGT([&] { used = Use(pumpkin); });
        if (!used) return TU::Invalid("the host's take did not run"), false;
    }
    if (TU::Poll("the take on the host", kBound, [&] { return HS::DevFired() > fired && Count() == count; }))
        return true;
    return TU::Invalid("the host's count never came to %d", count), false;
}

bool TakeLeg(bool guest, bool held, int count) {
    const char* const who = guest ? "guest" : "host";
    TU::OnGT([&] { HS::DevHold(held); });
    std::string answer;
    if (!Tell("snap", answer)) return false;
    Tally before;
    TU::OnGT([&] { before = Now(); });
    if (!Take(guest, count)) return false;
    Tally mine, theirs;
    TU::OnGT([&] { mine = Now(); });
    if (!GuestTally(theirs)) return false;
    if (mine.hints - before.hints != 1 || mine.laughs - before.laughs != 1)
        return TU::Fail("the %s's take, held=%d: the host hinted %d and laughed %d times", who, held ? 1 : 0,
                        mine.hints - before.hints, mine.laughs - before.laughs),
               false;
    const int want = held ? count - 1 : count, plays = held ? 0 : 1;
    if (theirs.count != want || theirs.hints != plays || theirs.laughs != plays)
        return TU::Fail("the %s's take, held=%d: the guest's count is %d, hinted %d, laughed %d", who, held ? 1 : 0,
                        theirs.count, theirs.hints, theirs.laughs),
               false;
    // The held take is taken back from the host's count, which the guest's still matches.
    if (held) TU::OnGT([count] { H::WriteCount(H::Master(), count - 1); });
    return true;
}

// The count written and checked, as a spooky pumpkin does it.
bool Write(int count) {
    bool fired = false;
    TU::OnGT([&] {
        const uint32_t before = HS::DevFired();
        fired = H::WriteCount(H::Master(), count) && H::Check(H::Master()) && HS::DevFired() > before;
    });
    if (!fired) TU::Invalid("the host's count of %d never reached its seam", count);
    return fired;
}

bool QuietLeg(bool held) {
    TU::OnGT([&] { HS::DevHold(held); });
    std::string answer;
    Tally t;
    if (!Tell("snap", answer) || !Write(7) || !GuestTally(t)) return false;
    if (t.count != (held ? 2 : 7) || t.hints != 0 || t.laughs != 0)
        return TU::Fail("the quiet count, held=%d: the guest's is %d, hinted %d, laughed %d", held ? 1 : 0, t.count,
                        t.hints, t.laughs),
               false;
    return true;
}

void EndHordes() {  // game thread
    for (void* horde : All(kHorde)) E::DestroyActor(horde);
}

bool ThirteenthLeg(bool held) {
    TU::OnGT([&] { HS::DevHold(held); });
    std::string answer;
    Tally t;
    int events = -1, after = -1;
    TU::OnGT([&] { events = Events(); });
    if (!Write(12) || !Tell("snap", answer) || !Take(false, 13)) return false;
    if (!TU::Poll("the host's horde", kBound, [] { return Instances(kHorde) > 0; }))
        return TU::Invalid("no horde came on the host at the thirteenth"), false;
    if (!GuestTally(t)) return false;
    // The master's horde counts its event 300 s after its birth, so one ended here has begun none to take back.
    TU::OnGT([&] {
        EndHordes();
        after = Events();
    });
    if (t.count != (held ? 7 : 13) || t.hordes != 0)
        return TU::Fail("the thirteenth, held=%d: the guest's count is %d with %d hordes", held ? 1 : 0, t.count,
                        t.hordes),
               false;
    if (events < 0 || after != events)
        return TU::Invalid("the host's count of active events was %d, and %d with the horde ended", events, after),
               false;
    return true;
}

// The level's pumpkins, minted before the session: none on the guest while the walk is held, then all of them.
bool Pumpkins() {
    TU::StepIs("pumpkins held");
    int n = 0;
    TU::OnGT([&] { n = static_cast<int>(All(kPumpkin).size()); });
    if (n == 0) return TU::Invalid("the host's world has no pumpkins"), false;
    std::string answer, list;
    if (!Tell("pumpkins -", answer)) return false;
    std::istringstream in(answer);
    int held = 0, instances = 0;
    unsigned refused = 0;
    if (!(in >> held >> instances >> refused) || instances != 0 || refused == 0)
        return TU::Fail("with the walk held the guest's pumpkins read: %s", answer.c_str()), false;
    TU::StepPassed();

    TU::StepIs("pumpkins");
    TU::OnGT([] { ES::DevHoldWalk(false); });
    if (!PumpkinIds(list, n) || !Tell("pumpkins " + list, answer)) return false;
    std::istringstream after(answer);
    if (!(after >> held >> instances >> refused) || held != n || instances != n)
        return TU::Fail("the host has %d pumpkins, the guest reads: %s", n, answer.c_str()), false;
    TU::StepPassed();
    return true;
}

// The guest comes again to a count of 5 and the pumpkins that are left.
bool Join() {
    std::string answer, list;
    int n = 0;
    TU::OnGT([] { HS::DevHold(false); });
    if (!Write(5) || !PumpkinIds(list, n)) return false;
    if (n == 0) return TU::Invalid("no pumpkins are left"), false;
    if (!RejoinGuest() || !Tell("joined " + list, answer)) return false;
    std::istringstream in(answer);
    int held = 0, instances = 0, count = 0;
    unsigned quiet = 0;
    if (!(in >> held >> instances >> count >> quiet))
        return TU::Invalid("the joiner's state did not read: %s", answer.c_str()), false;
    if (held != n || instances != n || count != 5 || quiet == 0)
        return TU::Fail("the guest that came again holds %d of %d pumpkins (%d stand), count %d, told it %u times", held,
                        n, instances, count, quiet),
               false;
    return true;
}

bool Legs() {
    if (!Pumpkins()) return false;
    struct Leg {
        const char* name;
        bool (*run)();
    };
    static constexpr Leg kLegs[] = {
        {"guest take held", [] { return TakeLeg(true, true, 1); }},
        {"guest take", [] { return TakeLeg(true, false, 1); }},
        {"host take held", [] { return TakeLeg(false, true, 2); }},
        {"host take", [] { return TakeLeg(false, false, 2); }},
        {"quiet count held", [] { return QuietLeg(true); }},
        {"quiet count", [] { return QuietLeg(false); }},
        {"thirteenth held", [] { return ThirteenthLeg(true); }},
        {"thirteenth", [] { return ThirteenthLeg(false); }},
        {"join", &Join},
    };
    for (const Leg& leg : kLegs) {
        TU::StepIs(leg.name);
        if (!leg.run()) return false;
        TU::StepPassed();
    }
    return true;
}

}  // namespace

void Register() {
    g_watching = sg::WatchName(kRowHint, kTagHint, &OnHintPre, nullptr);
    HookSound();
    if (!harness::autotest::IsClientRole()) g_walkHeld = ES::DevHoldWalk(true);
}

bool GuestReady() { return HookSound() && DS::GuestReady(); }

std::string Command(const std::string& verb, std::istringstream& in) {
    std::string answer = "INVALID the guest did not read it";
    if (verb == "ready") {
        TU::OnGT([&] {
            answer = g_watching && g_soundHooked && H::Master() ? "ok"
                                                                : "INVALID no Halloween master, or no counter";
        });
        return answer;
    }
    if (verb == "pumpkins") {
        std::vector<std::string> ids;
        if (!ReadIds(in, ids)) return "INVALID a pumpkin's class never loaded";
        TU::OnGT([&] {
            answer = TU::Text("ok %d %d %u", Held(ids), Instances(kPumpkin),
                              coop::shared_births::RefusalsOf(kPumpkin));
        });
        return answer;
    }
    if (verb == "snap") {
        TU::OnGT([] { g_base = Now(); });
        return "ok";
    }
    if (verb == "counts") {
        TU::OnGT([&] {
            const Tally t = Now();
            answer = TU::Text("ok %d %d %d %d", t.count, t.hints - g_base.hints, t.laughs - g_base.laughs, t.hordes);
        });
        return answer;
    }
    if (verb == "take") {
        uint32_t eid = 0;
        in >> eid;
        if (!Landed(eid)) return "INVALID the pumpkin's class never loaded";
        // A take the mod did not hand to the host runs here and now: this machine's count and hints are read around the
        // use in the same task, which no message of the host's can come into.
        TU::OnGT([&] {
            coop::element::WorldActor* const el = coop::element::WaMirrors().Get(eid);
            const int count = Count(), hints = g_hints;
            const bool used = el && Use(el->GetActor());
            if (Count() != count || g_hints != hints)
                answer = "FAIL the guest's take ran on its own machine";
            else
                answer = used ? "ok" : "INVALID the guest has no pumpkin to take";
        });
        return answer;
    }
    if (verb == "joined") {
        std::vector<std::string> ids;
        if (!ReadIds(in, ids)) return "INVALID a pumpkin's class never loaded";
        TU::OnGT([&] {
            answer = TU::Text("ok %d %d %d %u", Held(ids), Instances(kPumpkin), Count(), HS::GetCounts().quiet);
        });
        return answer;
    }
    return {};
}

void Lead() {
    if (!PS::Begin(TU::Tag()) || !DS::HostUp() || !DS::GuestAlive()) return;
    bool ready = false;
    TU::OnGT([&] {
        ready = g_watching && HookSound() && g_soundHooked && g_walkHeld && Count() == 0 && DS::GuardSelf(true);
    });
    if (!ready)
        return TU::Invalid("no Halloween master with a count of 0, the walk already ran, or a counter or hold refused");
    if (!TU::Asked("ready", kBound) || !TU::Asked("guard", kBound)) return;

    const bool passed = Legs();

    // Put back: the holds and the horde.
    TU::OnGT([] {
        HS::DevHold(false);
        ES::DevHoldWalk(false);
        EndHordes();
        DS::GuardSelf(false);
    });
    if (passed) TU::PassAll();
}

}  // namespace coop::dev::story_drill::halloween

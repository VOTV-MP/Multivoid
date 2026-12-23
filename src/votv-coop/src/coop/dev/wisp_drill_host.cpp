// coop/dev/wisp_drill_host.cpp -- the wisp drill's host: it runs the steps of the list, asks the guest what it reads,
// and says the only verdict. See coop/dev/wisp_drill.h. Every wait ends on an event; a bound only says INVALID.

#include "wisp_drill_internal.h"  // what the halves share (src-local)

#include "harness/session_runtime.h"

#include "coop/creatures/npc_world_enum.h"  // DrainPendingExSpawns: the element, in the spawn's call
#include "coop/dev/drill_marker.h"
#include "coop/dev/set_clock.h"
#include "coop/dev/spawn_npc.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/player_damage.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/explosion_sync.h"
#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/actors/wisp.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_nav.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/world/daynightcycle.h"

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace coop::dev::wisp_drill::detail {
namespace {

namespace E = ue_wrap::engine;
namespace PS = harness::autotest::peer_signal;
namespace RV = coop::rig_verdict;
namespace WT = coop::wisp_touch;
namespace DM = coop::dev::drill_marker;
namespace W = ue_wrap::wisp;
namespace DC = ue_wrap::daynightcycle;
namespace PL = coop::players;
using ue_wrap::FVector;

struct Kind {
    const char* step;
    const wchar_t* cls;
    const wchar_t* path;
};
const Kind kKinds[] = {
    {"red", L"wisp_red_C", L"/Game/objects/wisp_red.wisp_red_C"},
    {"blu", L"wisp_blu_C", L"/Game/objects/wisp_blu.wisp_blu_C"},
    {"b", L"wisp_b_C", L"/Game/objects/wisp_b.wisp_b_C"},
    {"p", L"wisp_p_C", L"/Game/objects/wisp_p.wisp_p_C"},
    {"g", L"wisp_g_C", L"/Game/objects/wisp_g.wisp_g_C"},
    {"o", L"wisp_o_C", L"/Game/objects/wisp_o.wisp_o_C"},
    {"w", L"wisp_w_C", L"/Game/objects/wisp_w.wisp_w_C"},
    {"bl", L"wisp_bl_C", L"/Game/objects/wisp_bl.wisp_bl_C"},
};
const Kind* KindOf(const std::string& step) {
    for (const Kind& k : kKinds)
        if (step == k.step) return &k;
    return nullptr;
}

struct Wisp {
    ue_wrap::CachedObjRef ref;
    uint32_t eid = 0;
};

int g_seq = 0;           // the last command sent
bool g_over = false;     // the verdict is said
bool g_staged = false;   // the guest stands 60 m off
std::string g_step = "stage";
std::string g_passed;

std::string Format(const char* fmt, va_list args) {
    char text[384];
    std::vsnprintf(text, sizeof text, fmt, args);
    return text;
}
void Verdict(RV::Outcome outcome, const std::string& why) {
    if (g_over) return;
    g_over = true;
    RV::Say(kTag, outcome, "step %hs: %hs (passed: %hs)", g_step.c_str(), why.c_str(),
            g_passed.empty() ? "none" : g_passed.c_str());
}
void Fail(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    Verdict(RV::Outcome::Fail, Format(fmt, args));
    va_end(args);
}
void Invalid(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    Verdict(RV::Outcome::Invalid, Format(fmt, args));
    va_end(args);
}

// ---- the commands ----

enum class Answer { Ok, Gone, Over };

int Send(const std::string& command) {
    PS::Mark(CmdName(++g_seq).c_str(), command);
    return g_seq;
}

// The guest's answer to command `n`. `stop` true once says the wisp is gone (the guest then answers GONE); `hold` runs
// each 100 ms while the answer is awaited. A FAIL or an INVALID answer is the verdict at once.
template <class Stop, class Hold>
Answer Await(int n, int seconds, std::string& text, Stop stop, Hold hold) {
    bool aborted = false;
    for (int i = 0; i < seconds * 10; ++i) {
        std::string raw;
        if (g_over) return Answer::Over;
        if (PS::Peek(AckName(n).c_str(), raw)) {
            if (raw.compare(0, 2, "ok") == 0) {
                text = raw.size() > 3 ? raw.substr(3) : std::string();
                return Answer::Ok;
            }
            if (raw == "GONE") return Answer::Gone;
            if (raw.compare(0, 5, "FAIL ") == 0) Fail("%s", raw.c_str() + 5);
            else Invalid("the guest: %s", raw.compare(0, 8, "INVALID ") == 0 ? raw.c_str() + 8 : raw.c_str());
            return Answer::Over;
        }
        if (!aborted && stop()) {
            aborted = true;
            PS::Mark(AbortName(n).c_str());
        }
        hold();
        if (g_over) return Answer::Over;
        if (i % 200 == 199) UE_LOGI("wisps: waiting for the guest's answer %d", n);
        ::Sleep(100);
    }
    Invalid("the guest never answered command %d", n);
    return Answer::Over;
}
const auto kNever = [] { return false; };
const auto kNothing = [] {};

Answer Ask(const std::string& command, int seconds, std::string& text) {
    return Await(Send(command), seconds, text, kNever, kNothing);
}
bool Asked(const std::string& command, int seconds) {
    std::string text;
    if (Ask(command, seconds, text) == Answer::Ok) return true;
    Invalid("'%s' was answered GONE", command.c_str());
    return false;
}

// ---- reads ----

void* Puppet() {
    coop::RemotePlayer* const rp = PL::Registry::Get().Puppet(1);
    return rp && rp->valid() ? rp->GetActor() : nullptr;
}
bool PlaceOf(void* actor, FVector& out) { return actor && E::TryGetActorLocation(actor, out); }
float Flat(const FVector& a, const FVector& b) { return std::sqrt((a.X - b.X) * (a.X - b.X) + (a.Y - b.Y) * (a.Y - b.Y)); }
bool Gone(const Wisp& w) {
    bool gone = false;
    OnGT([&] { gone = w.ref.Get() == nullptr; });
    return gone;
}
void Destroy(const Wisp& w) {
    OnGT([&] {
        if (void* const actor = w.ref.Get()) E::DestroyActor(actor);
    });
}
// The wisp set onto the puppet, `shift` units off it along X. Game thread.
bool Put(const Wisp& w, float shift) {
    void* const actor = w.ref.Get();
    FVector at{};
    if (!actor || !PlaceOf(Puppet(), at)) return false;
    at.X += shift;
    return E::SetActorLocation(actor, at);
}

struct Counts {
    uint32_t served = 0, taken = 0, captured = 0, ignites = 0;
    uint32_t refused[static_cast<size_t>(WT::Why::Count)] = {};
};
Counts Read() {  // game thread
    Counts c;
    const WT::Counters t = WT::Read();
    c.served = t.served;
    for (size_t i = 0; i < static_cast<size_t>(WT::Why::Count); ++i) c.refused[i] = t.refused[i];
    c.taken = t.refused[static_cast<size_t>(WT::Why::Taken)];
    c.captured = coop::explosion_sync::GetCounters().captured;
    c.ignites = coop::player_damage::RefusedIgnites();
    return c;
}
Counts Now() {
    Counts c;
    OnGT([&] { c = Read(); });
    return c;
}

// ---- the stage ----

// A time of day with the sun low: a coloured wisp that lands under a high sun fades out and destroys itself.
bool Night() {
    const auto low = [] {
        float height = 1.f;
        return DC::ReadSunHeight(height) && height <= 0.35f;
    };
    bool already = false;
    OnGT([&] { already = low(); });
    if (already) return true;
    for (const float part : {0.f, 0.95f, 0.05f, 0.5f, 0.25f, 0.75f}) {
        bool wrote = false;
        OnGT([&] { wrote = coop::dev::set_clock::ApplyTimeFraction(part); });
        if (wrote && Poll("the sun to stand low", 3, low)) {
            UE_LOGI("wisps: the clock set to part %.2f of the day for a low sun", part);
            return true;
        }
    }
    Invalid("no time of day tried gives a sun_height of 0.35 or less");
    return false;
}

// A navmesh point `radius` from `around`, at least `keep` from `other`: the two points that are `radius` from both
// first, then a ring. Game thread.
bool SpawnPoint(void* me, const FVector& around, const FVector& other, float radius, float keep, FVector& out) {
    std::vector<FVector> candidates;
    const float d = Flat(around, other);
    if (d > 1.f && d < 2.f * radius) {
        const float h = std::sqrt(radius * radius - d * d / 4.f);
        const float nx = -(other.Y - around.Y) / d, ny = (other.X - around.X) / d;
        const FVector mid{(around.X + other.X) / 2.f, (around.Y + other.Y) / 2.f, around.Z};
        candidates.push_back({mid.X + nx * h, mid.Y + ny * h, mid.Z});
        candidates.push_back({mid.X - nx * h, mid.Y - ny * h, mid.Z});
    }
    for (int i = 0; i < 8; ++i) {
        const float a = static_cast<float>(i) * 0.7853982f;
        candidates.push_back({around.X + radius * std::cos(a), around.Y + radius * std::sin(a), around.Z});
    }
    for (const FVector& c : candidates) {
        FVector p{};
        if (E::ProjectToNav(me, c, {500.f, 500.f, 20000.f}, &p) && Flat(p, other) >= keep &&
            Flat(p, around) >= radius * 0.66f) {
            out = {p.X, p.Y, p.Z + 100.f};
            return true;
        }
    }
    return false;
}

bool Spawn(const Kind& kind, const FVector& at, Wisp& w) {
    OnGT([&] {
        ue_wrap::asset_load::LoadObjectByPath(kind.path);
        if (void* const actor = coop::dev::spawn_npc::SpawnAt(kind.cls, at)) {
            coop::npc_world_enum::DrainPendingExSpawns();
            const auto eid = coop::element::Registry::Get().EidForActor(actor);
            if (eid != coop::element::kInvalidId) {
                w.ref.Set(actor);
                w.eid = static_cast<uint32_t>(eid);
            }
        }
    });
    if (w.eid != 0) return true;
    Invalid("a %s wisp could not be spawned with an element", kind.step);
    return false;
}

bool GuestAlive(const char* what, int seconds) {
    if (Poll(what, seconds, [] {
            return harness::session_runtime::Session().IsSlotWorldReady(1) &&
                   PL::Registry::Get().LifeOf(1) == PL::PuppetLife::Alive && Puppet();
        }))
        return true;
    Invalid("no live puppet of the guest: %s", what);
    return false;
}

bool Staged() {
    if (g_staged) return true;
    FVector at{};
    bool read = false;
    OnGT([&] { read = PlaceOf(PL::Registry::Get().Local(), at); });
    if (!read) {
        Invalid("the host's place did not read");
        return false;
    }
    char command[128];
    std::snprintf(command, sizeof command, "stage %.1f %.1f %.1f", at.X, at.Y, at.Z);
    if (!Asked(command, 900)) return false;
    g_staged = true;
    return true;
}

// Both players healed and alive, the puppet where the guest says it stands, the sun low.
bool Prepare(FVector& guestAt) {
    if (!Staged() || !GuestAlive("the guest up", 120)) return false;
    std::string text;
    if (Ask("recover", 60, text) != Answer::Ok) return false;
    if (sscanf_s(text.c_str(), "%f %f %f", &guestAt.X, &guestAt.Y, &guestAt.Z) != 3) {
        Invalid("the guest's place '%s' does not parse", text.c_str());
        return false;
    }
    if (!Poll("the puppet to stand where the guest does", 30, [&] {
            FVector at{};
            return PlaceOf(Puppet(), at) && Flat(at, guestAt) < 500.f;
        })) {
        Invalid("the puppet never came within 5 m of where the guest stands");
        return false;
    }
    OnGT([] { Heal(); });
    return Night();
}

// ---- one colour ----

enum class Try { Done, Spoiled, Over };

std::string Named(const char* verb, const Kind& kind, const Wisp& w) {
    char command[128];
    std::snprintf(command, sizeof command, "%s %ls %u", verb, kind.cls, w.eid);
    return command;
}

// Every wisp's fade ends at an opacity of 1; its slow start holds still near 0 and is not the end.
constexpr float kFullOpacity = 0.95f;

// The guest's copy is seen, and glows as the host's wisp does once that stands at full glow.
Try Seen(const Kind& kind, const Wisp& w) {
    W::Glow dark{}, full{};
    OnGT([&] { W::ReadGlow(w.ref.Get(), dark); });
    const auto gone = [&] { return Gone(w); };
    std::string first, after;
    Answer a = Await(Send(Named("find", kind, w)), 90, first, gone, kNothing);
    if (a != Answer::Ok) return a == Answer::Gone ? Try::Spoiled : Try::Over;
    int stable = 0;
    W::Glow last{};
    const bool stood = Poll("the host's wisp at full glow", 60, [&] {
        void* const actor = w.ref.Get();
        if (!actor) return true;
        if (!W::ReadGlow(actor, full)) return false;
        const bool same = full.landed && full.opacity >= kFullOpacity && std::fabs(full.opacity - last.opacity) < 0.001f &&
                          std::fabs(full.light - last.light) < 1.f;
        stable = same ? stable + 1 : 0;
        last = full;
        return stable >= 5;
    });
    if (Gone(w)) return Try::Spoiled;
    if (!stood) {
        Invalid("the host's wisp never stood at a full glow (landed %d opac %.2f light %.0f)", full.landed ? 1 : 0,
                full.opacity, full.light);
        return Try::Over;
    }
    char command[160];
    std::snprintf(command, sizeof command, "%s %.3f %.1f", Named("glow", kind, w).c_str(), full.opacity, full.light);
    a = Await(Send(command), 60, after, gone, kNothing);
    if (a != Answer::Ok) return a == Answer::Gone ? Try::Spoiled : Try::Over;
    UE_LOGI("wisps: step %hs seen: host before landing landed=%d opac=%.2f light=%.0f, full opac=%.2f light=%.0f; "
            "guest's copy first %hs, then %hs", kind.step, dark.landed ? 1 : 0, dark.opacity, dark.light,
            full.opacity, full.light, first.c_str(), after.c_str());
    return Try::Done;
}

// The wisp set onto the puppet, served to the guest once, and the guest's word that its touch ran. `twice` sets it onto
// the puppet a second time before the host's destroy runs.
bool Served(const Kind& kind, const Wisp& w, bool twice, bool scene) {
    Counts before, after;
    bool put = false;
    OnGT([&] {
        before = Read();
        put = Put(w, 0.f);
        if (twice && put) put = Put(w, 3000.f) && Put(w, 0.f);
        after = Read();
    });
    if (after.served == before.served) {
        for (size_t i = 0; i < static_cast<size_t>(WT::Why::Count); ++i)
            if (after.refused[i] != before.refused[i]) {
                Fail("the host refused the guest's touch (refusal #%zu)", i);
                return false;
            }
        Invalid("the %s wisp set onto the puppet reached no touch (set %d)", kind.step, put ? 1 : 0);
        return false;
    }
    if (after.served > before.served + 1) {
        Fail("one wisp served %u touches", after.served - before.served);
        return false;
    }
    if (twice && after.taken == before.taken) {
        Invalid("the second set onto the puppet reached no touch");
        return false;
    }
    const uint32_t token = static_cast<uint32_t>(g_seq) + 1;
    bool sent = false;
    OnGT([&] { sent = DM::Send(harness::session_runtime::Session(), DM::Tag::kWisps, token); });
    if (!sent) {
        Invalid("the marker behind the touch did not send");
        return false;
    }
    return Asked(std::string(scene ? "scene " : "touched ") + std::to_string(token), 90);
}

// The touch lane posted its destroy as it served, so this read's task runs after it.
bool Survived(const Wisp& w) {
    if (Gone(w)) return false;
    Fail("the host's wisp survived its touch");
    return true;
}

bool TurnedBack(bool read, float scale) {
    if (!read) Invalid("the host's clock did not read after the touch");
    else if (scale >= 0.f) Fail("the host's clock did not turn back (timescale %.2f)", scale);
    return read && scale < 0.f;
}

bool Purple(const Kind& kind, const Wisp& w) {
    float before = 0.f, total = 0.f, day = 0.f, scale = 0.f;
    bool read = false;
    OnGT([&] { read = DC::ReadClock(before, day, scale); });
    if (!read) {
        Invalid("the host's clock did not read");
        return false;
    }
    if (!Served(kind, w, /*twice=*/true, /*scene=*/false) || Survived(w)) return false;
    OnGT([&] { read = DC::ReadClock(total, day, scale); });
    if (!TurnedBack(read, scale)) return false;
    if (!Poll("the host's totalTime to fall", 30, [&] { return DC::ReadClock(total, day, scale) && total < before; })) {
        Invalid("the host's totalTime stayed %.1f, from %.1f", total, before);
        return false;
    }
    UE_LOGI("wisps: the host's clock turned back, totalTime %.1f from %.1f", total, before);
    OnGT([] { DC::WriteTimeScale(1.0f); });
    return Asked("hit p", 60);
}

// The red wisp explodes at every overlap that begins, the ground's at its spawn too, so the count is the host's own and
// the guest is held to it.
bool Red(const Wisp& w, const Kind& kind, const Counts& before) {
    OnGT([&] { Put(w, 0.f); });
    if (!Poll("an explosion on the host", 30, [&] { return Read().captured > before.captured; })) {
        Invalid("the red wisp set onto the puppet made no explosion on the host");
        return false;
    }
    if (!Asked("boom", 90)) return false;
    Destroy(w);
    if (!Asked(Named("gone", kind, w), 60)) return false;
    return Asked("boomcount " + std::to_string(Now().captured - before.captured), 60);
}

bool Blue(const Wisp& w, const Kind& kind) {
    float own = 1.f;
    bool read = false;
    OnGT([&] { read = E::ReadCharacterGravityScale(Puppet(), own); });
    if (!read) {
        Invalid("the puppet's gravity scale did not read");
        return false;
    }
    const auto untouched = [&] {
        float now = own;
        if (E::ReadCharacterGravityScale(Puppet(), now) && std::fabs(now - own) > 0.001f)
            Fail("the blue wisp changed the host's puppet's gravity scale to %.2f", now);
    };
    const auto onto = [&] { OnGT([&] { Put(w, 0.f); untouched(); }); };
    // Off the puppet and further from the host, whom the field would lift too.
    const auto away = [&] {
        OnGT([&] {
            FVector host{}, puppet{};
            const bool west = PlaceOf(PL::Registry::Get().Local(), host) && PlaceOf(Puppet(), puppet) && puppet.X < host.X;
            Put(w, west ? -6000.f : 6000.f);
            untouched();
        });
    };
    std::string text;
    if (Await(Send("gravity zero"), 90, text, kNever, onto) != Answer::Ok) return false;
    away();
    if (Await(Send("gravity base"), 90, text, kNever, away) != Answer::Ok) return false;
    if (Await(Send("gravity zero"), 90, text, kNever, onto) != Answer::Ok) return false;
    Destroy(w);
    if (!Asked("gravity base", 90) || !Asked(Named("gone", kind, w), 60)) return false;
    OnGT([&] { untouched(); });
    return !g_over;
}

bool Burning(const Wisp& w, const Kind& kind, const Counts& before) {
    if (!Poll("the burning wisp to light the puppet", 90, [&] {
            if (Read().ignites > before.ignites) return true;
            Put(w, 0.f);
            return false;
        })) {
        Invalid("the burning wisp held on the puppet never lit it");
        return false;
    }
    const uint32_t token = static_cast<uint32_t>(g_seq) + 1;
    OnGT([&] { DM::Send(harness::session_runtime::Session(), DM::Tag::kWisps, token); });
    if (!Asked("burn " + std::to_string(token), 90)) return false;
    Destroy(w);
    return Asked(Named("gone", kind, w), 60) && Asked("recover", 60);
}

// The white and black wisps: the guest's scene, its leave for the menu, the host's wisp gone with him, and, with a step
// after this one, the guest's rejoin untouched.
bool Leaves(const Wisp& w, const Kind& kind, bool more) {
    const uint32_t departed = Watches().departed.load();
    const Counts before = Now();
    OnGT([&] { SetHeldWisp(w.ref.Get()); });
    if (!Served(kind, w, /*twice=*/false, /*scene=*/true)) return false;
    std::string text;
    if (Ask(more ? "menu rejoin" : "menu", 300, text) != Answer::Ok) return false;
    UE_LOGI("wisps: step %hs: the guest %hs", kind.step, text.c_str());
    if (!Poll("the guest's departure", 60, [&] { return Watches().departed.load() > departed; })) {
        Invalid("the guest left for the menu and its slot never departed");
        return false;
    }
    if (!HeldAtDeparture()) {
        Invalid("the wisp was gone before the guest left, so what takes it is not judged");
        return false;
    }
    if (!Gone(w)) {  // the touch lane's own destroy was posted before this read's task
        Fail("the host kept wisp eid %u, which had the guest, after the guest left (did it hear the scene began?)", w.eid);
        return false;
    }
    UE_LOGI("wisps: step %hs: wisp eid %u left with the guest, so the host had heard its scene begin", kind.step, w.eid);
    if (!more) return true;
    g_staged = false;
    if (!GuestAlive("the guest back and alive (the rig's --rejoin)", 900)) return false;
    if (Ask("rejoined", 120, text) != Answer::Ok) return false;
    UE_LOGI("wisps: step %hs: the rejoined guest %hs", kind.step, text.c_str());
    const uint32_t served = Now().served - before.served;
    if (served == 1) return true;
    Fail("the guest was served %u touches, one before it left", served);
    return false;
}

Try ColourTry(const Kind& kind, bool more) {
    FVector guestAt{}, hostAt{}, spot{};
    if (!Prepare(guestAt)) return Try::Over;
    bool placed = false;
    OnGT([&] {
        void* const me = PL::Registry::Get().Local();
        placed = PlaceOf(me, hostAt) && SpawnPoint(me, guestAt, hostAt, 6000.f, 4000.f, spot);
    });
    if (!placed) {
        Invalid("no ground 60 m from the guest and apart from the host");
        return Try::Over;
    }
    Wisp w;
    const Counts atSpawn = Now();
    if (!Spawn(kind, spot, w)) return Try::Over;
    const bool leaves = std::strcmp(kind.step, "w") == 0 || std::strcmp(kind.step, "bl") == 0;
    if (leaves) OnGT([&] { SetQuitWisp(w.ref.Get()); });  // a wisp that chased the host would close the rig's host
    Try result = Seen(kind, w);
    Counts before;
    if (result == Try::Done) {
        if (!Asked("base", 60)) result = Try::Over;
        before = Now();
        if (result == Try::Done && (before.served != atSpawn.served || Gone(w)))
            result = Try::Spoiled;
    }
    if (result == Try::Done) {
        bool ok = false;
        const std::string step = kind.step;
        if (step == "red") ok = Red(w, kind, before);
        else if (step == "blu") ok = Blue(w, kind);
        else if (step == "b") ok = Burning(w, kind, before);
        else if (step == "p") ok = Purple(kind, w) && Asked(Named("gone", kind, w), 60);
        else if (step == "g" || step == "o")
            ok = Served(kind, w, /*twice=*/true, /*scene=*/false) && !Survived(w) && Asked("hit " + step, 60) &&
                 Asked(Named("gone", kind, w), 60);
        else ok = Leaves(w, kind, more);
        result = ok ? Try::Done : Try::Over;
    }
    if (leaves && QuitRefused()) {
        Invalid("the %s wisp reached the host itself", kind.step);
        result = Try::Over;
    }
    if (result != Try::Over) Destroy(w);
    SetQuitWisp(nullptr);
    return result;
}

bool Colour(const Kind& kind, bool more) {
    for (int i = 1; i <= 3; ++i) {
        const Try t = ColourTry(kind, more);
        if (t != Try::Spoiled) return t == Try::Done;
        UE_LOGI("wisps: step %hs: the wisp went before its touch (try %d of 3)", kind.step, i);
    }
    Invalid("three wisps in a row were gone before the touch");
    return false;
}

// ---- the host as the wisp's target ----

bool HostBlack() {
    const Kind& kind = *KindOf("bl");
    FVector guestAt{}, hostAt{}, spot{};
    if (!Prepare(guestAt)) return false;
    bool placed = false;
    OnGT([&] {
        void* const me = PL::Registry::Get().Local();
        placed = PlaceOf(me, hostAt) && SpawnPoint(me, hostAt, guestAt, 1000.f, 4000.f, spot);
    });
    if (!placed) {
        Invalid("no ground beside the host and away from the guest");
        return false;
    }
    if (!Asked("base", 60)) return false;
    Wisp w;
    if (!Spawn(kind, spot, w)) return false;
    OnGT([&] { SetQuitWisp(w.ref.Get()); });
    const int asked = Send("hostquit");
    OnGT([&] {
        FVector me{};
        if (void* const actor = w.ref.Get(); actor && PlaceOf(PL::Registry::Get().Local(), me))
            E::SetActorLocation(actor, me);
    });
    if (!Poll("the host's black wisp to reach the engine's quit", 60, [] { return QuitRefused(); })) {
        Invalid("the black wisp on the host never reached the engine's quit");
        return false;
    }
    if (QuitRefusedWhileRunning()) {
        Fail("the black wisp's quit reached the engine with the host's session still running");
        return false;
    }
    std::string text;
    return Await(asked, 150, text, kNever, kNothing) == Answer::Ok;
}

bool HostUp() {
    if (Poll("the host's player and a settled world", 600, [] {
            return PL::Registry::Get().Local() && coop::host_world_settle::Settled() &&
                   ue_wrap::object_index::IsSeeded() && ue_wrap::object_index::Backlog() == 0;
        })) {
        if (InstrumentsIn()) return true;
        Invalid("a watch or the quit hook did not go in on the host");
        return false;
    }
    Invalid("the host's world never settled");
    return false;
}

// No guest: the purple wisp's touch is the game's own on the host.
bool Alone() {
    const Kind& kind = *KindOf("p");
    if (!HostUp() || !Night()) return false;
    FVector hostAt{}, spot{};
    bool placed = false;
    OnGT([&] {
        void* const me = PL::Registry::Get().Local();
        Heal();
        placed = PlaceOf(me, hostAt) && SpawnPoint(me, hostAt, hostAt, 1000.f, 500.f, spot);
    });
    if (!placed) {
        Invalid("no ground beside the host");
        return false;
    }
    Wisp w;
    if (!Spawn(kind, spot, w)) return false;
    float clock0 = 0.f, total = 0.f, day = 0.f, scale = 0.f;
    Counts before, after;
    uint32_t punches = 0;
    bool read = false, put = false;
    OnGT([&] {
        before = Read();
        punches = Watches().punches.load();
        read = DC::ReadClock(clock0, day, scale);
        FVector me{};
        if (void* const actor = w.ref.Get(); actor && PlaceOf(PL::Registry::Get().Local(), me))
            put = E::SetActorLocation(actor, me);
    });
    if (!read || !put) {
        Invalid("the clock or the wisp did not read before the touch");
        return false;
    }
    if (!Poll("the wisp gone by its own touch", 15, [&] { return w.ref.Get() == nullptr; })) {
        Invalid("the purple wisp set onto the host did nothing");
        return false;
    }
    OnGT([&] {
        after = Read();
        punches = Watches().punches.load() - punches;
        read = DC::ReadClock(total, day, scale);
    });
    if (!TurnedBack(read, scale)) return false;
    if (punches != 1) {
        Fail("the host was hit %u times", punches);
        return false;
    }
    if (after.served != before.served) {
        Fail("the touch lane served the host's own player");
        return false;
    }
    for (size_t i = 0; i < static_cast<size_t>(WT::Why::Count); ++i)
        if (after.refused[i] != before.refused[i]) {
            Fail("the touch lane refused the host's own touch (refusal #%zu)", i);
            return false;
        }
    if (!Poll("the host's totalTime to fall", 30, [&] { return DC::ReadClock(total, day, scale) && total < clock0; })) {
        Invalid("totalTime %.1f from %.1f", total, clock0);
        return false;
    }
    UE_LOGI("wisps: alone: totalTime %.1f from %.1f, hit once", total, clock0);
    return true;
}

std::vector<std::string> Split(const std::string& list) {
    std::vector<std::string> out;
    std::string word;
    for (const char c : list + ",") {
        if (c == ',' || c == '+') {
            if (!word.empty()) out.push_back(word);
            word.clear();
        } else if (c != ' ') {
            word += c;
        }
    }
    return out;
}

bool Known(const std::vector<std::string>& steps) {
    for (size_t i = 0; i < steps.size(); ++i) {
        if (steps[i] == "alone" ? steps.size() != 1 : steps[i] == "hostbl" ? i + 1 != steps.size() : !KindOf(steps[i]))
            return false;
    }
    return !steps.empty();
}

}  // namespace

void RunHost(const std::string& list) {
    const std::vector<std::string> steps = Split(list);
    if (!Known(steps)) {
        RV::Say(kTag, RV::Outcome::Invalid,
                "wisp_drill '%hs' is not a list of red,blu,b,p,g,o,w,bl with hostbl last, or alone", list.c_str());
        return;
    }
    if (steps[0] == "alone") {
        g_step = "alone";
        if (Alone()) RV::Say(kTag, RV::Outcome::Pass, "steps passed: alone");
        return;
    }
    if (!PS::Begin(kTag) || !HostUp() || !PS::Await("wisp_hello", 900)) return;
    for (size_t i = 0; i < steps.size(); ++i) {
        g_step = steps[i];
        const bool ok = steps[i] == "hostbl" ? HostBlack() : Colour(*KindOf(steps[i]), i + 1 < steps.size());
        if (!ok) {
            Invalid("the step stopped with no reason said");
            return;
        }
        UE_LOGI("wisps: step %hs passed", steps[i].c_str());
        g_passed += (g_passed.empty() ? "" : " ") + steps[i];
    }
    RV::Say(kTag, RV::Outcome::Pass, "steps passed: %hs", g_passed.c_str());
}

}  // namespace coop::dev::wisp_drill::detail

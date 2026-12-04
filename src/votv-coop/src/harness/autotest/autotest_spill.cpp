// harness/autotest/autotest_spill.cpp -- TEST-ONLY: spilled liquids are the host's and lie on both peers.
// A. The host stands a coffee cup on its head: the client must have the host's decal at its place, none of its own, and
//    hear the splash. B. The host wipes part of it, then the client does, with a sponge it holds (the host judges a client's
//    wipe, a step a stroke): each fall must reach the other's copy. The host wipes it away: the client's goes. A second host
//    spill the client wipes away: the host's goes. C. An opened beer and an opened wine turned over, and a gas bottle
//    broken, on the host: every decal each leaves must lie on the client at its place, once. D. A cup in the client's hand
//    turned over: its own decal goes, the host makes it and hears the splash, the client has it back once. F. Blood: each peer lets five drops of blood fall through the blood master, the
//    client first; the other peer must hold each mark at its place once, and the client's own stay once each (red arm:
//    blood_lane_off). G, H. A falling body and a poo let fall on the host leave marks the client must hold once, and
//    its own copy's are removed; a client's step on a poo is told to the host (autotest_spill_world.cpp; red arms:
//    world_blood_off, poo_lane_off, poo_step_watch_off). E. The client is killed; the host spills and lets a body and a
//    poo fall while it is away and in its join window; the rejoined client must have every live host spill and mark at
//    its place, once; the rejoined client reports and the host alone judges (VOTVCOOP_SPILL_REJOIN=1 runs the rejoined half; red
//    arms: blood_replay_off, and spill_class_load_off for a decal class that life has not met, autotest_spill_load.cpp). Gated by
//    VOTVCOOP_RUN_SPILL; the folder is VOTVCOOP_CAN_DIR.

#include "autotest_spill_detail.h"   // co-located private header (src tree, not include/)

#include "harness/autotest.h"
#include "harness/autotest/meet.h"
#include "harness/autotest/peer_signal.h"
#include "harness/session_runtime.h"

#include "coop/config/config.h"
#include "coop/dev/drill_hand.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/spill_sync.h"
#include "coop/world/spill_word_match.h"
#include "ue_wrap/actors/grime_spill.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/devices/grime.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <sstream>
#include <string>
#include <vector>

namespace harness::autotest {
namespace spill_drill {

namespace E = ue_wrap::engine;
namespace GS = ue_wrap::grime_spill;
namespace R = ue_wrap::reflection;

constexpr const wchar_t* kCupPath = L"/Game/objects/prop_food_coffeeCup.prop_food_coffeeCup_C";
constexpr const wchar_t* kBeerPath = L"/Game/objects/prop_snack_beer.prop_snack_beer_C";
constexpr const wchar_t* kGasPath = L"/Game/objects/prop_gasBottle.prop_gasBottle_C";
constexpr const wchar_t* kCoffee = L"grime_coffee_C";
const wchar_t* const kClasses[] = {L"grime_coffee_C", L"grime_beer_C", L"grime_wine_C", L"grime_gasoline_C"};

namespace PS = harness::autotest::peer_signal;
using PS::Await;
using PS::AwaitText;
using PS::Mark;

int g_fails = 0;

void Check(bool ok, const char* what) {
    UE_LOGI("spill-drill: %hs %hs", ok ? "PASS" : "FAIL", what);
    if (!ok) ++g_fails;
}

bool WaitFor(const std::function<bool()>& pred, int seconds) {
    for (int i = 0; i < seconds * 10; ++i) {
        bool ok = false;
        OnGameThread([&] { ok = pred(); });
        if (ok) return true;
        ::Sleep(100);
    }
    return false;
}

// A peer's fails count as it left it in its done signal; text that is no count is a fail.
int ParseFails(const std::string& text) {
    char* end = nullptr;
    const long n = std::strtol(text.c_str(), &end, 10);
    return end != text.c_str() && n >= 0 ? static_cast<int>(n) : 1;
}

std::wstring Widen(const std::string& s) { return std::wstring(s.begin(), s.end()); }
std::string Narrow(const std::wstring& w) { return std::string(w.begin(), w.end()); }

std::vector<void*> Decals(const wchar_t* cls) {
    std::vector<void*> out;
    GS::EnsureResolved();
    void* c = ue_wrap::object_index::ClassByName(cls);
    if (!c) return out;
    ue_wrap::object_index::ForEachInstance(c, [](void* ctx, void* obj, int32_t) {
        if (R::IsLive(obj) && !R::NameStartsWith(R::NameOf(obj), L"Default__")) static_cast<std::vector<void*>*>(ctx)->push_back(obj);
    }, &out);
    return out;
}

std::vector<void*> AllDecals() {
    std::vector<void*> out;
    for (const wchar_t* c : kClasses)
        for (void* d : Decals(c)) out.push_back(d);
    return out;
}

std::vector<void*> NewDecals(const std::vector<void*>& before, const wchar_t* cls) {
    std::vector<void*> out;
    for (void* d : Decals(cls)) {
        bool old = false;
        for (void* b : before) old = old || b == d;
        if (!old) out.push_back(d);
    }
    return out;
}

size_t Near(const wchar_t* cls, const ue_wrap::FVector& at, float cm) {
    size_t n = 0;
    for (void* d : Decals(cls)) {
        ue_wrap::FVector l{};
        if (!E::TryGetActorLocation(d, l)) continue;
        const float dx = l.X - at.X, dy = l.Y - at.Y, dz = l.Z - at.Z;
        if (dx * dx + dy * dy + dz * dz <= cm * cm) ++n;
    }
    return n;
}

// The coffee decals within `cm` of `at` that this world did not hold in `before`: the ones the step's own spill made. A decal
// the world already held there (a spill of the save, or of a level) is not counted, and with `say` every one near is told
// with its place, so a count that is not one names whose the others are.
size_t NearNew(const std::vector<void*>& before, const ue_wrap::FVector& at, float cm, bool say) {
    size_t n = 0;
    for (void* d : Decals(kCoffee)) {
        ue_wrap::FVector l{};
        if (!E::TryGetActorLocation(d, l)) continue;
        const float dx = l.X - at.X, dy = l.Y - at.Y, dz = l.Z - at.Z;
        const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (dist > cm) continue;
        const bool old = std::find(before.begin(), before.end(), d) != before.end();
        if (!old) ++n;
        if (say)
            UE_LOGI("spill-drill: a coffee decal %.0f cm from the host's spill at (%.0f %.0f %.0f), %s", dist, l.X,
                    l.Y, l.Z,
                    old ? "held before this step" : "new since this step began");
    }
    if (say) UE_LOGI("spill-drill: %zu new coffee decal(s) within %.0f cm of the host's spill", n, cm);
    return n;
}

// "class x y z" per decal, joined by single spaces: peer_signal carries one line, and ParseRows reads whitespace-separated
// tokens.
std::string Rows(const std::vector<void*>& decals) {
    std::string out;
    for (void* d : decals) {
        ue_wrap::FVector l{};
        if (!E::TryGetActorLocation(d, l)) continue;
        char b[160];
        std::snprintf(b, sizeof(b), "%s %.3f %.3f %.3f", Narrow(R::ClassNameOf(d)).c_str(), l.X, l.Y, l.Z);
        if (!out.empty()) out += ' ';
        out += b;
    }
    return out;
}

std::vector<Row> ParseRows(const std::string& s) {
    std::vector<Row> out;
    std::istringstream in(s);
    std::string c;
    Row r;
    while (in >> c >> r.at.X >> r.at.Y >> r.at.Z) {
        r.cls = Widen(c);
        out.push_back(r);
    }
    return out;
}


constexpr float kExact = 0.05f;   // a copy lies at the host's own floats; the rows carry them to the thousandth

// The rows at `r`'s place, `r` among them: a bottle's pours stack, so one place can hold several.
size_t Expected(const std::vector<Row>& rows, const Row& r) {
    size_t n = 0;
    for (const Row& o : rows) {
        const float dx = o.at.X - r.at.X, dy = o.at.Y - r.at.Y, dz = o.at.Z - r.at.Z;
        if (o.cls == r.cls && dx * dx + dy * dy + dz * dz <= kExact * kExact) ++n;
    }
    return n;
}

// Every row lies here at its place, as many times as the host has it there.
bool AllHere(const std::vector<Row>& rows) {
    for (const Row& r : rows)
        if (Near(r.cls.c_str(), r.at, kExact) != Expected(rows, r)) return false;
    return !rows.empty();
}

// The rows not lying here as the host has them, logged with both counts.
void LogOff(const char* what, const std::vector<Row>& rows) {
    for (const Row& r : rows) {
        const size_t n = Near(r.cls.c_str(), r.at, kExact), want = Expected(rows, r);
        if (n != want)
            UE_LOGI("spill-drill: %hs %ls at (%.3f %.3f %.3f): %zu here, %zu on the host", what, r.cls.c_str(), r.at.X, r.at.Y,
                    r.at.Z, n, want);
    }
}

// The decal's own clean by `sub`; past its dirt it ends the decal. With a sponge it is the call prop_sponge makes, which the
// host's judge of a client's fall grants one step at a time; with none it is the rain's call form.
bool Clean(void* decal, float sub, void* sponge = nullptr) {
    void* fn = decal ? R::FindDispatchFunctionCached(R::ClassOf(decal), L"clean") : nullptr;
    ue_wrap::ParamFrame f(fn);
    return fn && f.valid() && f.Set<void*>(L"sponge", sponge) && f.Set(L"sub", sub) && f.Set(L"noSound", sponge == nullptr) &&
           ue_wrap::Call(decal, f);
}

float Process(void* decal) {
    float p = -1.f;
    ue_wrap::grime::ReadProcess(decal, p);
    return p;
}

void* Me() { return coop::players::Registry::Get().Local(); }

// A sponge this player spawns and holds, as a player's pickup puts it in the hand; the host's judge of a client's fall
// grants a wipe only to a sender whose hand holds one within reach. Null when it did not spawn or was not held.
void* HoldSponge() {
    void* held = nullptr;
    OnGameThread([&] {
        void* cls = ue_wrap::asset_load::LoadObjectByPath(L"/Game/objects/prop_sponge.prop_sponge_C");
        ue_wrap::FVector at{};
        if (!Me() || !cls || !E::TryGetActorLocation(Me(), at)) return;
        void* sponge = E::SpawnActor(cls, {at.X, at.Y, at.Z + 60.f});
        bool collected = false;
        if (sponge && E::CallMainPlayerHoldObject(Me(), sponge, collected) && collected) held = sponge;
    });
    return held;
}

// A sponge stroke on the decal at most every 0.3 s, on the game thread: the call is the host's to grant a step at a time.
void Stroke(void* decal, void* sponge) {
    static ULONGLONG last = 0;
    const ULONGLONG now = ::GetTickCount64();
    if (!decal || now - last < 300) return;
    last = now;
    Clean(decal, 6.f, sponge);
}

// A prop of `path` on its head `side` cm beside the point 150 cm before the host. `open` runs a bottle's openBottle.
void* StandOnHead(const wchar_t* path, float side, bool open) {
    void* made = nullptr;
    OnGameThread([&] {
        void* cls = ue_wrap::asset_load::LoadObjectByPath(path);
        ue_wrap::FVector at{};
        if (!Me() || !cls || !E::TryGetActorLocation(Me(), at)) return;
        made = E::SpawnActor(cls, {at.X + 150.f, at.Y + side, at.Z + 20.f});
        if (!made) return;
        if (open) {
            void* fn = R::FindDispatchFunctionCached(R::ClassOf(made), L"openBottle");
            ue_wrap::ParamFrame f(fn);
            if (fn && f.valid()) ue_wrap::Call(made, f);
        }
        E::SetActorRotation(made, {0.f, 0.f, 180.f});
    });
    return made;
}

// The coffee spill of a cup on its head, or null.
void* CoffeeSpill(float side) {
    std::vector<void*> before;
    OnGameThread([&] { before = Decals(kCoffee); });
    Check(StandOnHead(kCupPath, side, false) != nullptr, "a cup stands on its head");
    void* spill = nullptr;
    Check(WaitFor([&] {
              const auto n = NewDecals(before, kCoffee);
              spill = n.empty() ? nullptr : n.front();
              return spill != nullptr;
          }, 15),
          "the host's cup spilled");
    return spill;
}

// Every decal of `cls` a bottle leaves while it pours: until none has landed for 3 s, at most 20 s.
std::vector<void*> Pour(const wchar_t* path, const wchar_t* cls, float side, bool open, bool breakIt, const char* what) {
    std::vector<void*> before, got;
    OnGameThread([&] { before = Decals(cls); });
    void* bottle = StandOnHead(path, side, open);
    Check(bottle != nullptr, what);
    if (bottle && breakIt) {
        OnGameThread([&] {
            void* fn = R::FindDispatchFunctionCached(R::ClassOf(bottle), L"broken");
            ue_wrap::ParamFrame f(fn);
            if (fn && f.valid()) ue_wrap::Call(bottle, f);
        });
    }
    size_t last = 0;
    int quiet = 0;
    for (int i = 0; i < 200 && quiet < 30; ++i) {
        OnGameThread([&] { got = NewDecals(before, cls); });
        quiet = got.size() == last && !got.empty() ? quiet + 1 : 0;
        last = got.size();
        ::Sleep(100);
    }
    UE_LOGI("spill-drill: %hs left %zu decals", what, got.size());
    return got;
}

void RunHost() {
    if (!Await("client_ready", 480)) return;
    // Life 1's occupancy of slot 1: the E step waits for it to change, never for the slot to read closed -- a fast
    // rejoin closes and refills the slot between two reads (measured: the host waited 300 s on a slot already back).
    const uint32_t life1Gen = harness::session_runtime::Session().peerGenerationForSlot(1);
    // A.
    void* spill = CoffeeSpill(0.f);
    if (!spill) return;
    ue_wrap::FVector at{};
    OnGameThread([&] { E::TryGetActorLocation(spill, at); });
    Mark("a_spill", Rows({spill}));
    if (!Await("a_seen", 40)) return;
    // B. Stands for the grime lane's scan indexing the new decal, so the wipe below is sent; no signal exposes the index.
    ::Sleep(10000);
    Check(WaitFor([&] { return coop::hand_item::HeldClassIs(1, L"prop_sponge_C"); }, 30), "the host's record holds a sponge in slot 1's hand");
    float mine = -1.f;
    OnGameThread([&] {
        const float was = Process(spill);
        Clean(spill, 10.f);
        mine = Process(spill);
        UE_LOGI("spill-drill: the host wiped part of its spill: %.2f -> %.2f", was, mine);
    });
    Check(mine >= 0.f, "the host wiped part of its spill");
    char v[32];
    std::snprintf(v, sizeof(v), "%.4f", mine);
    Mark("b_host_part", v);
    std::string theirs;
    if (!AwaitText("b_client_part", theirs, 40)) return;
    const float c = std::stof(theirs);
    Check(WaitFor([&] { return Process(spill) <= c + 0.05f; }, 15), "the client's partial wipe reached the host's copy");
    OnGameThread([&] { UE_LOGI("spill-drill: the host's copy now %.2f (client %.2f)", Process(spill), c); });
    bool wiped = false;
    OnGameThread([&] { wiped = Clean(spill, 100000.f); });
    Check(wiped && WaitFor([&] { return Near(kCoffee, at, 2.f) == 0; }, 5), "the host wiped its spill away");
    Mark("b_wiped");
    if (!Await("b_wiped_seen", 30)) return;
    void* second = CoffeeSpill(-120.f);
    if (!second) return;
    ue_wrap::FVector at2{};
    OnGameThread([&] { E::TryGetActorLocation(second, at2); });
    Mark("b_spill2", Rows({second}));
    if (!Await("b_client_wiped", 30)) return;
    Check(WaitFor([&] { return Near(kCoffee, at2, 2.f) == 0; }, 10), "the client's wipe took the host's spill here");
    // C.
    const uint32_t sent0 = coop::spill_sync::PoursSent();
    const auto beer = Pour(kBeerPath, L"grime_beer_C", 120.f, true, false, "an opened beer on its head");
    Check(!beer.empty(), "the beer spilled");
    const auto wine = Pour(kWinePath, L"grime_wine_C", 240.f, true, false, "an opened wine on its head");
    Check(!wine.empty(), "the wine spilled");
    const auto gas = Pour(kGasPath, L"grime_gasoline_C", -240.f, false, true, "a gas bottle broken");
    Check(!gas.empty(), "the gas bottle spilled");
    std::string rows;
    OnGameThread([&] { rows = Rows(beer) + Rows(wine) + Rows(gas); });
    Mark("c_pours", std::to_string(coop::spill_sync::PoursSent() - sent0));
    UE_LOGI("spill-drill: the host sent %u pours", coop::spill_sync::PoursSent() - sent0);
    Mark("c_rows", rows);
    OnGameThread([&] { LogOff("host", ParseRows(rows)); });
    if (!Await("c_seen", 60)) return;
    // D.
    const uint32_t heard = coop::spill_sync::SplashesPlayed();
    std::string where;
    if (!AwaitText("d_spill", where, 60)) return;
    if (where.rfind("INVALID", 0) == 0) {
        coop::rig_verdict::Say("spill-drill", coop::rig_verdict::Outcome::Invalid, "the client: %s", where.c_str());
        return;
    }
    const auto drows = ParseRows(where);
    Check(WaitFor([&] { return AllHere(drows); }, 10), "the client's spill is made here, once");
    OnGameThread([&] { LogOff("host", drows); });
    Check(coop::spill_sync::SplashesPlayed() > heard, "the host heard the client's splash");
    const uint32_t poured0 = coop::spill_sync::PoursHeard();
    Mark("d_made");
    std::string cp;
    if (!AwaitText("d2_pours", cp, 60)) return;
    const uint32_t clientPours = static_cast<uint32_t>(std::stoul(cp));
    Check(clientPours > 0 && WaitFor([&] { return coop::spill_sync::PoursHeard() - poured0 == clientPours; }, 10),
          "every pour of the client's held beer was heard here");
    UE_LOGI("spill-drill: the host heard %u of the client's %u pours", coop::spill_sync::PoursHeard() - poured0, clientPours);
    Mark("d2_heard");
    // F. The client bleeds, and its marks must lie here once each; then the host bleeds, for the client to hold.
    if (!BloodHostStep()) return;
    // G and H. A falling body and a poo let fall on the host, then the client's own: the host's marks lie on both, the client's
    // own are removed, and a client's step on a poo is told to the host.
    if (!WorldHostStep()) return;
    // E.
    // The client's life 1 ends on client_done; the rig then kills it, and the host sees its slot closed.
    std::string clientText;
    if (!AwaitText("client_done", clientText, 60)) return;
    const int clientFails = ParseFails(clientText);
    Mark("host_ack");   // now watching slot 1: life 1 may end
    if (!PS::WaitFor("the client's life 1 gone from slot 1", 300, [life1Gen] {
            auto& s = harness::session_runtime::Session();
            return !s.IsSlotConnected(1) || s.peerGenerationForSlot(1) != life1Gen;
        }))
        return;
    const bool absent = !harness::session_runtime::Session().IsSlotConnected(1);
    if (!absent) {   // the marks made while it was away are not that: a run that cannot make them is INVALID, as the window's twin below
        coop::rig_verdict::Say("spill-drill", coop::rig_verdict::Outcome::Invalid,
                               "the client was back before the away marks were made: no mark was made while it was away");
        Mark("e_rows", "ABORT");
        return;
    }
    CoffeeSpill(60.f);
    UE_LOGI("spill-drill: the host spilled with the client absent");
    if (!HostMakesMarks("while the client was away")) return;
    // The marks of the join window: made once the slot is back and before its world is ready, when it is caught there.
    if (!PS::WaitFor("the client back in slot 1", 300, [life1Gen] {
            auto& s = harness::session_runtime::Session();
            return s.IsSlotConnected(1) && s.peerGenerationForSlot(1) != life1Gen;
        }))
        return;
    // The marks of the join window are made while the slot's world is not ready, and stand before it is: a mark made after it is
    // not that mark, and the run is INVALID.
    const auto inWindow = [] { return !harness::session_runtime::Session().IsSlotWorldReady(1); };
    bool late = !inWindow();
    if (!late) {
        if (!HostMakesMarks("inside the client's join window")) return;
        late = !inWindow();
    }
    if (late) {
        coop::rig_verdict::Say("spill-drill", coop::rig_verdict::Outcome::Invalid,
                               "the client's world was ready before the join-window marks stood: no mark was made inside the window");
        Mark("e_rows", "ABORT");
        return;
    }
    // The rejoined life's drill begins when its process boots: it leaves rejoin_ready once its world is up, and only
    // then are the rows written, so it reads them as written since its own start.
    if (!Await("rejoin_ready", 400)) return;
    std::string live;
    OnGameThread([&] { live = Rows(AllDecals()); });
    const std::string marks = HostMarkRows();   // the blood marks and poo splats of G, H and the two above, and the client's step's
    if (!marks.empty()) live += (live.empty() ? "" : " ") + marks;
    uint32_t words = 0;
    OnGameThread([&] { words = coop::spill_sync::Blood().replayable; });
    Mark("e_words", std::to_string(words));   // the words the lane holds for a joiner: the event the rejoined client reads at
    Mark("e_rows", live);
    UE_LOGI("spill-drill: %zu spills live for the rejoin, %u words held for a joiner", ParseRows(live).size(), words);
    if (!ClassLoadHost()) return;
    // The rejoined client reports and the host alone judges: its failure count, or INVALID with the reason. A bound says INVALID itself.
    std::string rejoinText;
    const bool rejoinHeard = AwaitText("rejoin_done", rejoinText, 400);
    OnGameThread([&] {
        for (void* d : AllDecals()) Clean(d, 100000.f);
    });
    if (!rejoinHeard) return;
    if (rejoinText.rfind("INVALID", 0) == 0) {
        coop::rig_verdict::Say("spill-drill", coop::rig_verdict::Outcome::Invalid, "the rejoined client: %s", rejoinText.c_str());
        return;
    }
    const int rejoinFails = ParseFails(rejoinText);
    if (g_fails == 0 && clientFails == 0 && rejoinFails == 0) {
        UE_LOGI("spill-drill: VERDICT PASS");
        coop::rig_verdict::Say("spill-drill", coop::rig_verdict::Outcome::Pass, "every step held, and the rejoined client holds every live mark once");
    } else {
        UE_LOGW("spill-drill: VERDICT FAIL host=%d client=%d rejoin=%d", g_fails, clientFails, rejoinFails);
        coop::rig_verdict::Say("spill-drill", coop::rig_verdict::Outcome::Fail, "host=%d client=%d rejoin=%d", g_fails, clientFails, rejoinFails);
    }
    UE_LOGI("spill-drill: DONE on host fails=%d", g_fails);
}

bool WorldReady() {
    bool ready = false;
    std::string stop;
    for (int i = 0; i < 480 && !ready && !PS::Peek("gt_stop", stop); ++i) {
        OnGameThread([&] { ready = Me() && coop::net_pump::HasAnnouncedWorldReady(); });
        if (!ready) ::Sleep(500);
    }
    return ready;
}

// The world is up and the host's puppet exists here. A grime arm's host that says `gt_stop` ends both waits, so a decided
// verdict leaves no second INVALID after a bound; no other drill leaves that carrier.
bool HostPuppetUp() {
    WorldReady();
    bool stopped = false;
    const bool got = PS::WaitFor("the host's puppet", 60, [&] {
        std::string s;
        if (PS::Peek("gt_stop", s)) return stopped = true;
        bool have = false;
        OnGameThread([&] {
            coop::RemotePlayer* p = coop::players::Registry::Get().Puppet(0);
            have = p && p->valid();
        });
        return have;
    });
    return got && !stopped;
}

void RunClient() {
    if (!HostPuppetUp()) return;
    if (!meet::WalkToHost("spill-drill")) return;
    // The coffee decals this world holds before the host spills: the step counts what its own spill adds, not what a save or a
    // level had standing there (the fresh world's gate holds one 423 cm from where the host spilled).
    std::vector<void*> coffeeBefore;
    OnGameThread([&] { coffeeBefore = Decals(kCoffee); });
    Mark("client_ready");
    // A.
    const uint32_t heard = coop::spill_sync::SplashesPlayed();
    std::string a;
    if (!AwaitText("a_spill", a, 120)) return;
    const auto arows = ParseRows(a);
    if (arows.empty()) return;
    const ue_wrap::FVector h = arows[0].at;
    Check(WaitFor([&] { return AllHere(arows); }, 10), "the host's spill lies here, at its place");
    Check(coop::spill_sync::SplashesPlayed() > heard, "the host's splash was heard here");
    // The check below follows the step's own: this copy's spill is gone once its own flight's decal is removed. A miss
    // is reported by the check, not by the wait.
    // The bound ends before the host's own wait for a_seen (40 s), so this peer's verdict is said first.
    PS::WaitFor("the host's decal here", 20, [&] {
        bool one = false;
        OnGameThread([&] { one = NearNew(coffeeBefore, h, 400.f, false) == 1; });
        return one;
    }, false);
    OnGameThread([&] { Check(NearNew(coffeeBefore, h, 400.f, true) == 1, "no spill of this copy's own beside it"); });
    Mark("a_seen");
    void* const sponge = HoldSponge();
    Check(sponge != nullptr, "this player holds a sponge");
    // B.
    std::string hp;
    if (!AwaitText("b_host_part", hp, 60)) return;
    const float hostPart = std::stof(hp);
    void* copy = nullptr;
    Check(WaitFor([&] {
              copy = GS::FindSpill(kCoffee, h, 2.f);
              return copy && Process(copy) <= hostPart + 0.05f;
          }, 15),
          "the host's partial wipe reached this copy");
    float mine = -1.f;
    OnGameThread([&] {
        UE_LOGI("spill-drill: this copy after the host's wipe: %.2f (host %.2f)", Process(copy), hostPart);
        Clean(copy, 6.f, sponge);
        mine = Process(copy);
    });
    Check(mine >= 0.f && mine < hostPart, "this player wiped part of the spill");
    char v[32];
    std::snprintf(v, sizeof(v), "%.4f", mine);
    Mark("b_client_part", v);
    if (!Await("b_wiped", 40)) return;
    Check(WaitFor([&] { return Near(kCoffee, h, 2.f) == 0; }, 10), "the host's wipe took the spill here");
    Mark("b_wiped_seen");
    std::string b2;
    if (!AwaitText("b_spill2", b2, 60)) return;
    const auto b2rows = ParseRows(b2);
    if (b2rows.empty()) return;
    bool wiped = false;
    Check(WaitFor([&] { return AllHere(b2rows); }, 10), "the host's second spill lies here");
    // The host's judge grants a client one step a stroke, so the wipe is strokes until the host's word takes the spill here.
    wiped = WaitFor([&] {
        void* d = GS::FindSpill(kCoffee, b2rows[0].at, 2.f);
        if (d) Stroke(d, sponge);
        return Near(kCoffee, b2rows[0].at, 2.f) == 0;
    }, 60);
    Check(wiped, "this player wiped the host's spill away");
    Mark("b_client_wiped");
    // C.
    const uint32_t heard0 = coop::spill_sync::PoursHeard();
    std::string c;
    if (!AwaitText("c_rows", c, 120)) return;
    std::string hp2;
    if (AwaitText("c_pours", hp2, 5)) {
        const uint32_t hostPours = static_cast<uint32_t>(std::stoul(hp2));
        Check(hostPours > 0 && WaitFor([&] { return coop::spill_sync::PoursHeard() - heard0 == hostPours; }, 10),
              "every pour of the host's bottles was heard here");
        UE_LOGI("spill-drill: heard %u of the host's %u pours", coop::spill_sync::PoursHeard() - heard0, hostPours);
    }
    const auto crows = ParseRows(c);
    if (crows.empty()) return;
    Check(WaitFor([&] { return AllHere(crows); }, 10), "every beer, wine and gas decal lies here at its place");
    OnGameThread([&] {
        size_t n[4] = {};
        for (const Row& r : crows)
            for (int i = 0; i < 4; ++i)
                if (r.cls == kClasses[i]) ++n[i];
        UE_LOGI("spill-drill: decals checked here: beer %zu, wine %zu, gas %zu", n[1], n[2], n[3]);
        LogOff("client", crows);
        size_t extra = 0, want = 0;   // within 4 m of the pours: the save holds beer decals elsewhere
        for (int i = 1; i < 4; ++i) extra += Near(kClasses[i], crows.front().at, 400.f);
        for (const Row& r : crows) {
            const float dx = r.at.X - crows.front().at.X, dy = r.at.Y - crows.front().at.Y, dz = r.at.Z - crows.front().at.Z;
            want += dx * dx + dy * dy + dz * dz <= 400.f * 400.f;
        }
        Check(extra == want, "no beer, wine or gas decal of this copy's own");
    });
    Mark("c_seen");
    // D.
    std::vector<void*> before;
    void* cup = nullptr;
    uint32_t made0 = 0;
    OnGameThread([&] {
        before = Decals(kCoffee);
        made0 = coop::spill_sync::WordsMade(kCoffee);
        ue_wrap::asset_load::LoadObjectByPath(kCupPath);
        coop::dev::drill_hand::TakeIntoHandNow(L"coffee_b", L"prop_food_coffeeCup_C");   // the cup's row
    });
    Check(WaitFor([&] {
              E::MainPlayerGrabState gs{};
              cup = Me() && E::ReadMainPlayerGrabState(Me(), gs) ? gs.holdingActor : nullptr;
              return cup && R::ClassNameOf(cup) == L"prop_food_coffeeCup_C";
          }, 5),
          "a cup is in this player's hand");
    if (!cup) return;
    bool gone = false;
    for (int i = 0; i < 60 && !gone; ++i) {
        OnGameThread([&] {
            if (R::IsLive(cup)) E::SetActorRotation(cup, {0.f, 0.f, 180.f});
            else gone = true;
        });
        ::Sleep(50);
    }
    Check(gone, "the cup in the hand spilled");
    // The host's copy comes back on the lane's own event, the host's word made here (this player's own decal is removed by the
    // lane before the host can answer it): a decal read earlier is this player's own, or one still being spawned. A copy not made
    // in time, or lying at the origin, is no row: the run is INVALID, said to the host, which alone judges.
    std::vector<void*> back;
    if (!WaitFor([&] { return coop::spill_sync::WordsMade(kCoffee) > made0; }, 10)) {
        Mark("d_spill", "INVALID the host's copy of this player's spill was not made here within 10 s");
        return;
    }
    std::string drow;
    bool placed = false;
    OnGameThread([&] {
        back = NewDecals(before, kCoffee);
        placed = !back.empty();
        for (void* d : back) {
            ue_wrap::FVector l{};
            placed = placed && E::TryGetActorLocation(d, l) && (l.X != 0.f || l.Y != 0.f || l.Z != 0.f);
        }
        drow = Rows(back);
    });
    if (!placed) {
        Mark("d_spill", "INVALID the host's copy was made here, but no decal new since the cup is placed (none, or at the origin)");
        return;
    }
    Check(true, "the host's spill came back here");
    Mark("d_spill", drow);
    if (!Await("d_made", 30)) return;
    OnGameThread([&] { Check(back.size() == 1, "one spill here, the host's"); });
    // D2. A beer in this player's hand, opened and turned over: its pours go to the host to be heard.
    void* beer = nullptr;
    for (const wchar_t* row : {L"beer"}) {   // the beer's row in the props table
        OnGameThread([&] {
            ue_wrap::asset_load::LoadObjectByPath(kBeerPath);
            coop::dev::drill_hand::TakeIntoHandNow(row, L"prop_snack_beer_C");
        });
        const bool in = WaitFor([&] {
            E::MainPlayerGrabState gs{};
            beer = Me() && E::ReadMainPlayerGrabState(Me(), gs) ? gs.holdingActor : nullptr;
            return beer && R::ClassNameOf(beer) == L"prop_snack_beer_C";
        }, 2);
        UE_LOGI("spill-drill: the hand row '%ls' %hs", row, in ? "holds a beer" : "holds none");
        if (in) break;
        beer = nullptr;
    }
    Check(beer != nullptr, "a beer is in this player's hand");
    const uint32_t sent0 = coop::spill_sync::PoursSent();
    if (beer) {
        OnGameThread([&] {
            void* fn = R::FindDispatchFunctionCached(R::ClassOf(beer), L"openBottle");
            ue_wrap::ParamFrame f(fn);
            if (fn && f.valid()) ue_wrap::Call(beer, f);
        });
        for (int i = 0; i < 40; ++i) {   // 2 s turned over in the hand
            OnGameThread([&] {
                if (R::IsLive(beer)) E::SetActorRotation(beer, {0.f, 0.f, 180.f});
            });
            ::Sleep(50);
        }
        ::Sleep(500);
    }
    const uint32_t poured = coop::spill_sync::PoursSent() - sent0;
    Check(poured > 0, "the beer in the hand poured");
    UE_LOGI("spill-drill: this player's beer poured %u times", poured);
    OnGameThread([] { coop::dev::drill_hand::TakeIntoHandNow(L"None", nullptr); });
    Mark("d2_pours", std::to_string(poured));
    Await("d2_heard", 30);
    // F. This player bleeds: its own marks stay where they fell and the host makes its copy of them. The host's marks, sent
    // after that copy on the same ordered lane, must then lie here once each, and so must this player's own: a copy the host
    // echoed back would have come first.
    if (!BloodClientStep()) return;
    if (!WorldClientStep()) return;
    Mark("client_done", std::to_string(g_fails));
    // The DONE line is the rig's cue to kill this life: printed only once the host watches slot 1, so the host's
    // E spill lands while this player is away (without it every run measured the client already back).
    Await("host_ack", 60);
    // A killed process only stops sending, and the host learns of it when the next life connects: life 1 leaves
    // as a player's quit does (network first), so the host sees slot 1 empty at once (measured: "left" and the next
    // life's latch in the same second).
    OnGameThread([] {
        auto& s = harness::session_runtime::Session();
        if (s.running()) coop::net_pump::FleeAfterNativeMenuTravel(s, "spill drill: life 1 leaves for the rejoin");
    });
    PS::WaitFor("this life's session stopped", 15, [] { return !harness::session_runtime::Session().running(); }, false);
    UE_LOGI("spill-drill: DONE on client fails=%d", g_fails);
}

// The rejoined client's word to the host, which alone judges: its failure count, or `INVALID <why>`.
void RejoinSays(const std::string& word) {
    Mark("rejoin_done", word);
    UE_LOGI("spill-drill: REJOIN DONE %s", word.c_str());
}

void RunRejoin() {
    if (!HostPuppetUp()) return;
    if (!meet::WalkToHost("spill-drill")) return;
    Mark("rejoin_ready");
    std::string e, w;
    if (!AwaitText("e_rows", e, 120) || e == "ABORT" || !AwaitText("e_words", w, 10)) return;
    const auto rows = ParseRows(e);
    const uint32_t words = static_cast<uint32_t>(std::strtoul(w.c_str(), nullptr, 10));
    // The join's replay is over when the lane has finished with every word the host holds for a joiner (made, refused, or already
    // here); a bound only says INVALID.
    if (!WaitFor([&] { return coop::spill_sync::Blood().met >= words; }, 60)) {
        coop::spill_sync::BloodTally lane{};
        OnGameThread([&] { lane = coop::spill_sync::Blood(); });
        RejoinSays("INVALID the lane met " + std::to_string(lane.met) + " of the host's " + std::to_string(words) + " words (" +
                   std::to_string(lane.inbox_dropped) + " dropped at the door)");
        return;
    }
    // The replay's classes come with the save, so none of its words refused is the lane's own verdict, said first; the class
    // the lane loads from its table is the last leg's (autotest_spill_load.cpp).
    coop::spill_sync::BloodTally lane{};
    OnGameThread([&] { lane = coop::spill_sync::Blood(); });
    if (lane.refused_all != 0) {
        Check(false, "the rejoined client's lane refused no word of the host (a decal class it had not met)");
        RejoinSays(std::to_string(g_fails));
        return;
    }
    // The replay is in. Its words are sent in one call when the host learns this world is ready, so on the ordered lane they
    // precede any word the host makes later, and the lane takes them in order: `met` at the host's count means every word
    // of the replay is done, and a row not here is missing, judged now. (A live word after them only raises `met` past it.)
    size_t missing = 0, doubled = 0;
    const auto count = [&] {
        missing = doubled = 0;
        for (const Row& r : rows) {
            const size_t n = Near(r.cls.c_str(), r.at, kExact), want = Expected(rows, r);
            missing += n < want;
            doubled += n > want;
        }
        UE_LOGI("spill-drill: rejoin checked %zu spills: %zu missing, %zu doubled", rows.size(), missing, doubled);
        coop::spill_sync::SayEndedMatches();
        LogOff("rejoin", rows);
    };
    OnGameThread(count);
    if (missing != 0 || rows.empty()) {
        Check(false, "every live host spill lies here after the rejoin");
        RejoinSays(std::to_string(g_fails));
        return;
    }
    // A copy of this life's own would come through its own hook and stand until the lane's tick removes it, so the doubled check
    // waits for the lane to have taken every decal its hook saw; a bound only says INVALID.
    if (!WaitFor([&] { return coop::spill_sync::Blood().pending == 0 && coop::spill_sync::Leaves().pending == 0; }, 30)) {
        RejoinSays("INVALID the lane still held decals its hook saw, so the doubled check had no settled world to read");
        return;
    }
    OnGameThread(count);
    Check(doubled == 0, "no live host spill lies here twice after the rejoin");
    if (g_fails == 0 && !ClassLoadClient()) return;   // a decided FAIL ends the rejoin: no later leg
    RejoinSays(std::to_string(g_fails));
}

}  // namespace spill_drill

DWORD WINAPI SpillThread(LPVOID /*arg*/) {
    if (!harness::autotest::peer_signal::Begin("spill-drill")) return 0;
    const bool grime = spill_drill::GrimeTwinArm(), walk = spill_drill::KeyWalkArm();
    if (!IsClientRole()) grime ? spill_drill::GrimeTwinHost() : walk ? spill_drill::KeyWalkHost() : spill_drill::RunHost();
    else if (coop::config::ReadEnv("VOTVCOOP_SPILL_REJOIN") == "1") spill_drill::RunRejoin();
    else grime ? spill_drill::GrimeTwinClient() : walk ? spill_drill::KeyWalkClient() : spill_drill::RunClient();
    return 0;
}

}  // namespace harness::autotest

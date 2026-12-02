// harness/autotest/autotest_ground_hose.cpp -- TEST-ONLY: a garden hose laid by each peer, run, cut and taken up.
//
// Each peer has a faucet under one Key (the save holds none, and a spawned one does not cross); the host drops two
// sprinklers, which cross as props. The host lays a hose from the faucet to the first: the client's copy must be laid,
// tied to its own faucet and sprinkler. The host runs the faucet: the client's sprinkler must spray. The client lays a
// second hose to the second sprinkler, its tick run first as the coil's would: the host must lay it, tied. The client
// cuts it from its sprinkler: the host's must be cut. The client takes up the first: the host's must go. A hose is
// laid by its record, as the game's own load lays one, not walked out. After each step the peer that acted says so
// and the other waits to read the same; the host says `rig: VERDICT ground-hose PASS|FAIL|INVALID`. Gated by
// VOTVCOOP_RUN_GROUND_HOSE; the peers' folder is VOTVCOOP_CAN_DIR. Arms: green is the chain above;
//   red    the ground_hose_red row: no_state on the host (the first step FAILs), no_intent on the client (the
//          client-hose step FAILs).
//   join   VOTVCOOP_GROUND_HOSE_REJOIN=1 on both peers, mp.py smoke --rejoin: the chain ends with the host's hose on
//          the client, whose first life leaves; the rejoined life (VOTVCOOP_GROUND_HOSE_REJOINED=1, --rejoin-env)
//          must find it laid and tied to its faucet and sprinkler. The host's verdict waits for it.

#include "harness/autotest.h"
#include "disc_drills.h"   // co-located private header (src tree, not include/)
#include "harness/autotest/meet.h"
#include "harness/autotest/peer_signal.h"

#include "coop/config/config.h"
#include "coop/interactables/interactable_sync.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_key_index.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/ground_hose_sync.h"
#include "harness/session_runtime.h"
#include "ue_wrap/actors/ground_hose.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/devices/appliance.h"
#include "ue_wrap/engine/engine.h"

#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

namespace harness::autotest {
namespace {

namespace A = ue_wrap::appliance;
namespace E = ue_wrap::engine;
namespace H = ue_wrap::ground_hose;
namespace PS = harness::autotest::peer_signal;
namespace R = ue_wrap::reflection;
using SaveRecord = ue_wrap::save_record::SaveRecord;
using disc_drill::OnGameThread;
using PS::Mark;

constexpr const char* kTag = "ground-hose";
constexpr const wchar_t* kFaucetPath = L"/Game/objects/faucet.faucet_C";
constexpr const wchar_t* kSprinklerPath = L"/Game/objects/prop_sprinkler.prop_sprinkler_C";
constexpr const wchar_t* kCoilPath = L"/Game/objects/prop_hose.prop_hose_C";
constexpr const wchar_t* kHostHose = L"mvdrill_hose_host";
constexpr const wchar_t* kClientHose = L"mvdrill_hose_client";
constexpr int kStepSec = 60;     // the bound on one step of the other peer's
// The bound on an effect crossing and being read: the sender's poll (250 ms), the blob, the receiver's poll, and the
// receiver's 10 s wait for an end of the hose that is not here yet (coop/world/ground_hose_sync kStateLife).
constexpr int kSettleSec = 25;

// The keys the host's fixture has: its faucet and its two sprinklers.
struct Fix {
    std::wstring fk, s1, s2;
};

std::string Narrow(const std::wstring& w) { return std::string(w.begin(), w.end()); }
std::wstring Widen(const std::string& s) { return std::wstring(s.begin(), s.end()); }

std::string EndsLine(const Fix& fx) { return Narrow(fx.fk) + "|" + Narrow(fx.s1) + "|" + Narrow(fx.s2); }

bool ParseEnds(const std::string& line, Fix& fx) {
    const size_t a = line.find('|');
    const size_t b = a == std::string::npos ? a : line.find('|', a + 1);
    if (b == std::string::npos) return false;
    fx.fk = Widen(line.substr(0, a));
    fx.s1 = Widen(line.substr(a + 1, b - a - 1));
    fx.s2 = Widen(line.substr(b + 1));
    return !fx.fk.empty() && !fx.s1.empty() && !fx.s2.empty();
}

// The word the drill ends on, said by whichever peer finds the failure.
bool Need(bool ok, const char* what, const std::string& detail = std::string()) {
    UE_LOGI("ground-hose: leg %hs: %hs%hs%hs", ok ? "OK" : "MISSED", what, detail.empty() ? "" : " -- ", detail.c_str());
    if (!ok) coop::rig_verdict::Say(kTag, coop::rig_verdict::Outcome::Fail, "%s%s%s", what, detail.empty() ? "" : ": ", detail.c_str());
    return ok;
}

void Invalid(const char* why) { coop::rig_verdict::Say(kTag, coop::rig_verdict::Outcome::Invalid, "%s", why); }

bool Game(const std::function<bool()>& f) {
    bool r = false;
    OnGameThread([&] { r = f(); });
    return r;
}

void* HoseByKey(const std::wstring& key) {
    std::vector<void*> hoses;
    H::ListHoses(hoses);
    for (void* h : hoses)
        if (H::KeyOf(h) == key) return h;
    return nullptr;
}

bool ReadFlag(void* obj, const wchar_t* name, bool& out) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!obj || !R::FindBoolProperty(R::ClassOf(obj), name, off, mask) || off < 0 || !mask) return false;
    out = (static_cast<const uint8_t*>(obj)[off] & mask) != 0;
    return true;
}

bool Sprays(void* sprinkler) {
    bool on = false;
    return ReadFlag(sprinkler, L"active", on) && on;
}

void* Faucet(const std::wstring& key) { return H::FindFaucet(key); }
void* Prop(const std::wstring& key) { return coop::prop_key_index::Find(key); }

// The hose under `key` is here, finished, and tied to the faucet and the sprinkler under the two keys.
bool Tied(const std::wstring& key, const std::wstring& fk, const std::wstring& sk) {
    void* h = HoseByKey(key);
    void* f = Faucet(fk);
    void* s = Prop(sk);
    return h && f && s && !H::IsLaying(h) && H::FaucetOf(h) == f && H::SprinklerOf(h) == s;
}

// What this peer reads of the hose under `key`, for a verdict's reason.
std::string Reading(const std::wstring& key, const std::wstring& fk, const std::wstring& sk) {
    void* h = HoseByKey(key);
    void* f = Faucet(fk);
    void* s = Prop(sk);
    char b[160];
    std::snprintf(b, sizeof(b), "hose here=%d laying=%d faucet here=%d tied=%d sprinkler here=%d tied=%d sprays=%d", h ? 1 : 0,
                  h && H::IsLaying(h) ? 1 : 0, f ? 1 : 0, h && f && H::FaucetOf(h) == f ? 1 : 0, s ? 1 : 0,
                  h && s && H::SprinklerOf(h) == s ? 1 : 0, Sprays(s) ? 1 : 0);
    return b;
}

ue_wrap::FVector Near(float dx, float dy) {
    void* pawn = coop::players::Registry::Get().Local();
    ue_wrap::FVector me{};
    if (pawn) E::TryGetActorLocation(pawn, me);
    return {me.X + dx, me.Y + dy, me.Z};
}

// A faucet before this player, under `key` when one is given. Returns its Key.
std::wstring SpawnFaucet(const std::wstring& key) {
    void* cls = ue_wrap::asset_load::LoadObjectByPath(kFaucetPath);
    void* made = cls ? E::SpawnActor(cls, Near(100.f, 0.f)) : nullptr;
    if (!made) return {};
    if (!key.empty()) {
        const int32_t off = R::FindPropertyOffset(R::ClassOf(made), L"Key");
        const R::FName name = ue_wrap::fname_utils::StringToFName(key.c_str());
        if (off >= 0) std::memcpy(static_cast<uint8_t*>(made) + off, &name, sizeof(name));
    }
    A::EnsureResolved();
    return A::GetKeyString(made);
}

std::wstring SpawnSprinkler(float dy) {
    void* cls = ue_wrap::asset_load::LoadObjectByPath(kSprinklerPath);
    void* made = cls ? E::SpawnActor(cls, Near(250.f, dy)) : nullptr;
    return made ? ue_wrap::prop::GetInteractableKeyString(made) : std::wstring();
}

bool HoseLoaded() {
    if (H::HoseClass()) return true;
    ue_wrap::asset_load::LoadObjectByPath(kCoilPath);
    return H::HoseClass() != nullptr;
}

// A hose from the faucet to the sprinkler under `key`, laid by its record. `laying` first runs its tick, as a coil's hose
// laying behind its player does.
void* LayHose(const std::wstring& key, void* faucet, void* sprinkler, bool laying) {
    ue_wrap::FVector f{}, s{};
    if (!HoseLoaded() || !faucet || !sprinkler || !E::TryGetActorLocation(faucet, f) || !E::TryGetActorLocation(sprinkler, s))
        return nullptr;
    void* hose = H::Spawn(f);
    if (!hose) return nullptr;
    if (laying) {
        E::SetActorTickEnabled(hose, true);
        return hose;
    }
    SaveRecord rec;
    if (!H::Capture(hose, rec)) return nullptr;
    rec.key = key;
    rec.vectors = {{{f.X, f.Y, f.Z - 70.f}, {(f.X + s.X) / 2, (f.Y + s.Y) / 2, s.Z}, {s.X, s.Y, s.Z}}};
    rec.names = {{A::GetKeyString(faucet), ue_wrap::prop::GetInteractableKeyString(sprinkler)}};
    return H::Apply(hose, rec, faucet, sprinkler, ue_wrap::save_record::ClassLoad::Immediate) ? hose : nullptr;
}

// The client's hose, still laying, finished as the coil finishes one: its record under the client's key, tied.
bool FinishByHand(const ue_wrap::CachedObjRef& ref, const Fix& fx) {
    void* hose = ref.Get();
    void* f = Faucet(fx.fk);
    void* s = Prop(fx.s2);
    ue_wrap::FVector fa{}, sa{};
    SaveRecord rec;
    if (!hose || !f || !s || !E::TryGetActorLocation(f, fa) || !E::TryGetActorLocation(s, sa) || !H::Capture(hose, rec)) return false;
    rec.key = kClientHose;
    rec.vectors = {{{fa.X, fa.Y, fa.Z - 70.f}, {(fa.X + sa.X) / 2, (fa.Y + sa.Y) / 2, sa.Z}, {sa.X, sa.Y, sa.Z}}};
    rec.names = {{fx.fk, fx.s2}};
    return H::Apply(hose, rec, f, s, ue_wrap::save_record::ClassLoad::Immediate);
}

// One step of the chain. The peer that acted calls it with iAct and waits for the other's word; the other peer waits for
// the actor's mark, then for `seen` to hold on its own copy (the effect's settle bound), and answers. The host judges
// whichever side it is on, and says the FAIL at once: no later step runs. False after the verdict was said, or a peer's
// word never came (peer_signal said INVALID).
bool Leg(const char* step, bool iAct, bool host, const std::function<bool()>& seen, const std::function<std::string()>& detail,
         const char* what) {
    const std::string act = std::string("act_") + step, res = std::string("res_") + step;
    if (iAct) {
        Mark(act.c_str());
        std::string word;
        if (!PS::AwaitText(res.c_str(), word, kStepSec + kSettleSec)) return false;
        const bool ok = word[0] == '1';
        return host ? Need(ok, what, word.size() > 2 ? word.substr(2) : std::string()) : ok;
    }
    if (!PS::Await(act.c_str(), kStepSec)) return false;
    const bool ok = PS::WaitFor("the effect to cross", kSettleSec, [&] { return Game(seen); }, false);
    std::string why;
    if (!ok) OnGameThread([&] { why = detail(); });
    if (host) Need(ok, what, why);
    else UE_LOGI("ground-hose: leg %hs: %hs here", ok ? "OK" : "MISSED", what);
    Mark(res.c_str(), ok ? std::string("1") : "0 " + why);
    return ok;
}

bool JoinArm() { return coop::config::ReadEnv("VOTVCOOP_GROUND_HOSE_REJOIN") == "1"; }

// The steps both peers walk, in the one order. `host` is whether this peer acts first and judges.
bool Chain(const Fix& fx, bool host) {
    auto hostHoseSeen = [&] { return Tied(kHostHose, fx.fk, fx.s1); };
    auto hostHoseText = [&] { return Reading(kHostHose, fx.fk, fx.s1); };

    // The host's hose, laid by its record: the client's copy is laid, tied to its own faucet and sprinkler.
    if (host) {
        bool laid = false;
        OnGameThread([&] { laid = LayHose(kHostHose, Faucet(fx.fk), Prop(fx.s1), false) != nullptr; });
        if (!laid) {
            Invalid("the host's hose could not be laid");
            return false;
        }
        std::string text;
        const bool tied = PS::WaitFor("the host's hose to read tied", 10, [&] { return Game(hostHoseSeen); }, false);
        OnGameThread([&] { text = hostHoseText(); });
        if (!Need(tied, "the host's hose is laid on the host, tied", tied ? std::string() : text)) return false;
    }
    if (!Leg("h1", host, host, hostHoseSeen, hostHoseText, "the host's hose is laid on the client, tied")) return false;
    if (JoinArm()) return true;

    // The host runs its faucet: the sprinkler sprays on both peers.
    if (host) {
        OnGameThread([&] { A::CallAction(Faucet(fx.fk), coop::players::Registry::Get().Local(), A::kTapToggleAction); });
        if (!Need(PS::WaitFor("the host's sprinkler to spray", kSettleSec, [&] { return Game([&] { return Sprays(Prop(fx.s1)); }); }, false),
                  "the host's faucet runs its sprinkler on the host"))
            return false;
    }
    if (!Leg("on", host, host, [&] { return Sprays(Prop(fx.s1)); }, [&] { return Reading(kHostHose, fx.fk, fx.s1); },
             "the host's faucet runs the sprinkler on the client"))
        return false;

    // The client lays a hose to the second sprinkler: laying first, so its lane sees it laying, then finished.
    if (!host) {
        ue_wrap::CachedObjRef hose;
        OnGameThread([&] { hose.Set(LayHose(kClientHose, Faucet(fx.fk), Prop(fx.s2), true)); });
        if (!hose.Raw()) {
            Invalid("this player's hose could not be started");
            return false;
        }
        // The lane finds a hose of this player's by watching it lay: finished before it was seen laying, it is a hose of
        // the save to the lane and no route goes.
        if (!PS::WaitFor("the lane to see this player's hose laying", kSettleSec,
                         [&] { return Game([&] { return coop::ground_hose_sync::WatchesLaying(hose.Get()); }); }))
            return false;
        bool laid = false;
        OnGameThread([&] { laid = FinishByHand(hose, fx); });
        if (!Need(laid, "this player's hose is laid and finished")) return false;
    }
    if (!Leg("h2", !host, host, [&] { return Tied(kClientHose, fx.fk, fx.s2) && Sprays(Prop(fx.s2)); },
             [&] { return Reading(kClientHose, fx.fk, fx.s2); }, "the client's hose is laid on the host, tied, and runs its sprinkler"))
        return false;

    // The client cuts its hose from the sprinkler.
    if (!host) {
        OnGameThread([&] {
            if (void* h = HoseByKey(kClientHose)) H::CallDetachSprinkler(h);
        });
        if (!Need(PS::WaitFor("the cut to read", kSettleSec, [&] {
                      return Game([&] {
                          void* h = HoseByKey(kClientHose);
                          return h && !H::SprinklerOf(h);
                      });
                  }, false),
                  "this player cut its hose from the sprinkler"))
            return false;
    }
    if (!Leg("cut", !host, host, [&] {
            void* h = HoseByKey(kClientHose);
            return h && !H::SprinklerOf(h) && !Sprays(Prop(fx.s2));
        }, [&] { return Reading(kClientHose, fx.fk, fx.s2); }, "the client's cut is made on the host"))
        return false;

    // The client takes up the host's hose.
    if (!host) {
        OnGameThread([&] {
            if (void* h = HoseByKey(kHostHose)) E::DestroyActor(h);
        });
    }
    if (!Leg("took", !host, host, [&] { return HoseByKey(kHostHose) == nullptr; }, [&] { return Reading(kHostHose, fx.fk, fx.s1); },
             "the client took up the host's hose on the host"))
        return false;

    // The host's word that it is gone reaches the client: the hose stays taken up there.
    return Leg("final", host, host, [&] { return HoseByKey(kHostHose) == nullptr; }, [&] { return Reading(kHostHose, fx.fk, fx.s1); },
               "the host's hose stays taken up on the client");
}

// The join arm, host side: once the client's first life has left slot 1, the rejoined life must read the host's hose laid
// and tied here. False after the verdict was said (or a word never came).
bool HostRejoin(const Fix& fx) {
    auto& session = harness::session_runtime::Session();
    const uint32_t life1Gen = session.peerGenerationForSlot(1);
    Mark("host_ack");
    if (!PS::WaitFor("the client's life 1 gone from slot 1", 300, [&session, life1Gen] {
            return !session.IsSlotConnected(1) || session.peerGenerationForSlot(1) != life1Gen;
        }))
        return false;
    if (!PS::Await("rejoin_ready", 400)) return false;
    // The keys again: a mark written before the rejoined life began would not count for it.
    Mark("e_ends", EndsLine(fx));
    std::string word;
    if (!PS::AwaitText("rejoin_done", word, kStepSec + kSettleSec)) return false;
    return Need(word[0] == '1', "the rejoined client reads the host's hose laid and tied", word.size() > 2 ? word.substr(2) : std::string());
}

// The client's first life, after the chain: it leaves as a player's quit does (network first) once the host watches its
// slot, so the host sees slot 1 empty at once.
void LeaveForRejoin() {
    PS::Await("host_ack", kStepSec);
    OnGameThread([] {
        auto& s = harness::session_runtime::Session();
        if (s.running()) coop::net_pump::FleeAfterNativeMenuTravel(s, "ground-hose: life 1 leaves for the rejoin");
    });
    PS::WaitFor("this life's session stopped", 15, [] { return !harness::session_runtime::Session().running(); }, false);
    UE_LOGI("ground-hose: LIFE 1 DONE");
}

// The rejoined life: the host's hose state crosses at its world-ready, and the lane lays it only while the faucet it names
// is here (a spawned faucet is not in the save, and a state waits 10 s for one). So the player, the hose class and then the
// faucet come before anything else.
void RunRejoined() {
    if (!PS::WaitFor("this life's player and announced world", 480, [] {
            return Game([] { return coop::players::Registry::Get().Local() && coop::net_pump::HasAnnouncedWorldReady(); });
        }))
        return;
    OnGameThread([] { HoseLoaded(); });
    Mark("rejoin_ready");
    std::string line;
    Fix fx;
    if (!PS::AwaitText("e_ends", line, kStepSec)) return;
    if (!ParseEnds(line, fx)) return Invalid("the host's keys line is malformed");
    std::wstring mine;
    OnGameThread([&] { mine = SpawnFaucet(fx.fk); });
    if (mine != fx.fk) return Invalid("this life's faucet did not take the host's key");
    const bool ok = PS::WaitFor("the host's hose laid and tied here", kSettleSec, [&] { return Game([&] { return Tied(kHostHose, fx.fk, fx.s1); }); }, false);
    std::string text;
    OnGameThread([&] { text = Reading(kHostHose, fx.fk, fx.s1); });
    UE_LOGI("ground-hose: rejoined: %hs", text.c_str());
    Mark("rejoin_done", ok ? std::string("1") : "0 " + text);
    UE_LOGI("ground-hose: REJOIN DONE");
}

void RunHost() {
    if (!disc_drill::HostWorldUp()) return;
    if (!PS::Await("client_ready", 480)) return;
    Fix fx;
    OnGameThread([&] {
        fx.fk = SpawnFaucet(L"");
        fx.s1 = SpawnSprinkler(-80.f);
        fx.s2 = SpawnSprinkler(80.f);
    });
    if (fx.fk.empty() || fx.fk == L"None" || fx.s1.empty() || fx.s2.empty()) return Invalid("a faucet and two sprinklers could not be made");
    Mark("ends", EndsLine(fx));
    if (!PS::Await("ends_seen", kStepSec * 2)) return;

    if (!Chain(fx, true)) return;
    if (JoinArm() && !HostRejoin(fx)) return;
    coop::rig_verdict::Say(kTag, coop::rig_verdict::Outcome::Pass, "%s",
                           JoinArm() ? "the host's hose crossed, and the rejoined client was laid it tied"
                                     : "a hose of each peer crossed, ran its sprinkler, was cut and was taken up");
}

void RunClient() {
    if (!disc_drill::HostPuppetUp()) return;
    if (!meet::WalkToHost(kTag)) return Invalid("this client could not walk to the host");
    // The lane polls only once a hose class is loaded here, and the host's hose is laid on the first state.
    OnGameThread([] { HoseLoaded(); });
    Mark("client_ready");
    std::string line;
    Fix fx;
    if (!PS::AwaitText("ends", line, kStepSec)) return;
    if (!ParseEnds(line, fx)) return Invalid("the host's keys line is malformed");
    std::wstring mine;
    OnGameThread([&] { mine = SpawnFaucet(fx.fk); });
    if (mine != fx.fk) return Invalid("this faucet did not take the host's key");
    // The sprinklers cross as props; the faucet must be in the appliance lane's index before the host runs its own, or the
    // state has no copy to land on.
    if (!PS::WaitFor("the host's sprinklers crossed and this faucet in the appliance lane's index", kStepSec, [&] {
            return Game([&] {
                void* f = Faucet(fx.fk);
                return Prop(fx.s1) && Prop(fx.s2) && f && coop::interactable_sync::ApplianceKey(f) == fx.fk;
            });
        }))
        return;
    Mark("ends_seen");

    if (!Chain(fx, false)) return;
    if (JoinArm()) LeaveForRejoin();
}

}  // namespace

DWORD WINAPI GroundHoseThread(LPVOID /*arg*/) {
    if (!PS::Begin(kTag)) return 0;
    const bool client = IsClientRole();
    if (client && coop::config::ReadEnv("VOTVCOOP_GROUND_HOSE_REJOINED") == "1") RunRejoined();
    else if (client) RunClient();
    else RunHost();
    return 0;
}

}  // namespace harness::autotest

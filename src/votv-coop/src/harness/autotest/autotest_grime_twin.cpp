// harness/autotest/autotest_grime_twin.cpp -- TEST-ONLY: the grime twin arms staged on the falling body's marks (config
// spill_drill = twin_layer, twin_clean, client_sponge, client_refused), and the dispatch of every grime twin arm. The compare and
// the fences are autotest_grime_fence.cpp; the sponge is autotest_spill_sponge.cpp; mixed_class and crack_twins are
// autotest_grime_class.cpp; the join arms (layer_join_a, layer_join_b, mid_join_end, mid_join_born) autotest_grime_join.cpp.
//
// The host's falling body leaves twin blood marks at one place (step G, autotest_spill_world.cpp). Each arm judges the client's
// copy of them against the host's by element, at fences:
//   twin_layer      the host sponges the marks to about 40, a second body lays marks on them (100), and the sponge clicks until the
//                   older end while the newer stand; a fence after each stroke. Red: grime_birth_bind_off.
//   twin_clean      the host sponges identical twin marks until none stands; at the fence the client holds none. Red: grime_end_off.
//   client_sponge   the layered spot of twin_layer; then the CLIENT sponges it and the host's judge grants. Red: grime_ask_off.
//   client_refused  the host row grime_judge_refuse: the judge refuses the client's one stroke and answers it. Red: grime_answer_off.

#include "autotest_grime_detail.h"   // co-located private header (src tree, not include/)

#include "harness/autotest/peer_signal.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/interactables/decal_end_tally.h"
#include "coop/interactables/grime_judge.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"

#include <cstdio>
#include <string>
#include <vector>

namespace harness::autotest::spill_drill {
namespace {

namespace E = ue_wrap::engine;
namespace GJ = coop::grime_judge;
namespace PS = harness::autotest::peer_signal;
namespace T = coop::decal_end_tally;
using PS::Mark;

constexpr float kPartway = 40.f;   // the first marks are sponged down to this dirt, or the stroke that crosses it
constexpr int kMaxStrokes = 80;    // a stroke takes about 7 off a mark: far more than any arm needs, so a bound only says INVALID
constexpr int kSpongeStrokes = 3;  // client_sponge: the client's strokes on the layered spot
constexpr int kRefusedStrokes = 1; // client_refused: the client strokes once

enum class Arm { None, TwinLayer, TwinClean, ClientSponge, ClientRefused, MixedClass, CrackTwins, LayerJoinA, LayerJoinB, MidJoinEnd,
                 MidJoinBorn };

Arm CurrentArm() {
    const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::spill_drill);
    if (v == "twin_layer") return Arm::TwinLayer;
    if (v == "twin_clean") return Arm::TwinClean;
    if (v == "client_sponge") return Arm::ClientSponge;
    if (v == "client_refused") return Arm::ClientRefused;
    if (v == "mixed_class") return Arm::MixedClass;
    if (v == "crack_twins") return Arm::CrackTwins;
    if (v == "layer_join_a") return Arm::LayerJoinA;
    if (v == "layer_join_b") return Arm::LayerJoinB;
    if (v == "mid_join_end") return Arm::MidJoinEnd;
    if (v == "mid_join_born") return Arm::MidJoinBorn;
    return Arm::None;
}

}  // namespace

DecalsFn SpotDecals(const Row& spot) {
    return [spot] { return AtSpot(spot); };
}

void SendPlace(const Row& spot) {
    char place[160];
    std::snprintf(place, sizeof(place), "%ls %.3f %.3f %.3f", spot.cls.c_str(), spot.at.X, spot.at.Y, spot.at.Z);
    Mark("gt_arm", place);
}

bool HostMarks(const char* arm, size_t minTwins, Stage& st, bool solo) {
    bool read = false;
    OnGameThread([&] { read = Me() && E::TryGetActorLocation(Me(), st.origin); });
    if (!read) {
        Invalid(arm, "the host's own place is unread");
        return false;
    }
    if (!(solo ? TwinStageSolo() : TwinStageHost())) {   // the step said its verdict; its marks reach the step's waits only
        Stop("the host's falling body step said its verdict");
        return false;
    }
    st.rows = ParseRows(HostMarkRows());
    const Row* spot = PickSpot(st.rows, st.twins);
    if (!spot || st.twins < minTwins) {
        Invalid(arm, spot ? "the host's falling body left no place with " + std::to_string(minTwins) + " identical marks"
                          : std::string("the host's falling body left no mark"));
        return false;
    }
    st.spot = *spot;
    UE_LOGI("spill-drill: %s: %zu mark(s) of %ls at (%.3f %.3f %.3f)", arm, st.twins, spot->cls.c_str(), spot->at.X, spot->at.Y,
            spot->at.Z);
    return true;
}

namespace {

// HOST: the falling body's marks on both peers, and the place named to the client, which then marks its count of the host's words.
// False: the arm ended (a step of the stage said its verdict, or this said INVALID).
bool HostStage(const char* arm, size_t minTwins, Stage& st) {
    if (!HostMarks(arm, minTwins, st, /*solo=*/false)) return false;
    SendPlace(st.spot);
    return HostAwaitArmed();
}

// CLIENT: the host's falling body's marks here, the place the host names, and the count of the host's words begun.
bool ClientStage(const char* arm, Row& spot) {
    if (!TwinStageClient()) {   // the step said its verdict; its marks reach the step's waits only
        Stop("the client's falling body step said its verdict");
        return false;
    }
    std::string place;
    if (!AwaitCarrier("gt_arm", place, 240)) return false;
    const auto rows = ParseRows(place);
    if (rows.empty()) {
        Invalid(arm, "the place of the marks could not be read");
        return false;
    }
    spot = rows.front();
    ClientArmed();
    return true;
}

}  // namespace

// HOST: the marks sponged to about `kPartway`, then a second falling body lays marks over them: `second` is how many. With `fences`
// (twin_layer's), a fence is asked after each stroke and the count advances; without, the strokes are not fenced. False: the arm
// ended.
bool HostLayer(const char* arm, const Stage& st, int* fences, size_t& second) {
    std::string why;
    if (!StageSponge(st.spot, why)) {
        Invalid(arm, why);
        return false;
    }
    std::vector<float> older;
    for (int strokes = 0;; ++strokes) {
        OnGameThread([&] { older = ValuesAt(st.spot); });
        if (older.empty()) {
            Invalid(arm, "the sponge ended the first marks before it took them to " + Text({kPartway}));
            return false;
        }
        if (older.front() <= kPartway) break;
        if (strokes >= kMaxStrokes) {
            Invalid(arm, "the first marks were still above " + Text({kPartway}) + " after " + std::to_string(kMaxStrokes) + " strokes");
            return false;
        }
        if (!StrokeOnce(st.spot, why)) {
            Invalid(arm, why);
            return false;
        }
        if (fences && !HostFence(arm, ++*fences, 0, st.spot.at, SpotDecals(st.spot))) return false;
    }
    UE_LOGI("spill-drill: %s: the first %zu mark(s) are at %s", arm, older.size(), Text(older).c_str());
    std::vector<void*> laid;
    if (!TwinLayerBody(st.origin, laid)) {   // the step said its verdict
        Stop("the second falling body did not lay marks");
        return false;
    }
    size_t now = 0;
    OnGameThread([&] { now = AtSpot(st.spot).size(); });
    if (now <= older.size()) {
        Invalid(arm, "the second falling body left no mark at the first marks' place (" + std::to_string(now) + " stand there, " +
                         std::to_string(older.size()) + " were there)");
        return false;
    }
    second = laid.size();
    return true;
}

namespace {

void TwinLayerHost() {
    const char* const arm = "twin_layer";
    if (!HostReady()) return;
    Stage st;
    if (!HostStage(arm, 1, st)) return;
    int k = 0;
    size_t second = 0;
    if (!HostLayer(arm, st, &k, second)) return;
    size_t before = 0;
    OnGameThread([&] { before = AtSpot(st.spot).size(); });
    // The second marks, and the layered values: fence k+1 stands behind their words.
    if (!HostFence(arm, ++k, second, st.spot.at, SpotDecals(st.spot))) return;
    // Clicks until an older mark ends while the newer stand: each stroke judged at its own fence.
    std::string why;
    for (int strokes = 0;; ++strokes) {
        size_t n = 0;
        OnGameThread([&] { n = AtSpot(st.spot).size(); });
        if (n < before) break;
        if (strokes >= kMaxStrokes) {
            Invalid(arm, "no older mark ended within " + std::to_string(kMaxStrokes) + " strokes");
            return;
        }
        if (!StrokeOnce(st.spot, why)) {
            Invalid(arm, why);
            return;
        }
        if (!HostFence(arm, ++k, 0, st.spot.at, SpotDecals(st.spot))) return;
    }
    HostEnd(arm, std::to_string(k) + " fence(s) held: every decal at the place bound on the client, of the host's class and value");
    UE_LOGI("spill-drill: DONE on host fails=%d", g_fails);
}

void TwinLayerClient() {
    const char* const arm = "twin_layer";
    if (!ClientReady(arm)) return;
    Row spot;
    if (!ClientStage(arm, spot)) return;
    if (ClientLoop(arm, false, &spot)) UE_LOGI("spill-drill: DONE on client fails=%d", g_fails);
}

void TwinCleanHost() {
    const char* const arm = "twin_clean";
    if (!HostReady()) return;
    Stage st;
    if (!HostStage(arm, 2, st)) return;
    std::string why;
    size_t held = 0;
    HostLines(SpotDecals(st.spot), held, why);   // every mark must be an element, or its end is no funnel's to send
    if (!why.empty()) {
        Invalid(arm, why);
        return;
    }
    if (held != st.twins) {
        Invalid(arm, "the host holds " + std::to_string(held) + " marks at the place where it made " + std::to_string(st.twins));
        return;
    }
    if (!StageSponge(st.spot, why)) {
        Invalid(arm, why);
        return;
    }
    T::Clear();
    // The game's own clean ends the marks: the sponge's strokes until none stands at the place.
    if (!StrokeUntil(st.spot, [&] { return AtSpot(st.spot).empty(); }, why)) {
        Invalid(arm, why);
        return;
    }
    if (!HostFence(arm, 1, 0, st.spot.at, SpotDecals(st.spot))) return;
    const uint32_t sent = T::CountAt(T::Lane::GrimeSent, st.spot.cls, st.spot.at, kSpotCm);
    HostEnd(arm, "the client holds none of the " + std::to_string(held) + " marks the host cleaned away (the host sent " +
                     std::to_string(sent) + " end(s))");
    UE_LOGI("spill-drill: DONE on host fails=%d", g_fails);
}

void TwinCleanClient() {
    const char* const arm = "twin_clean";
    if (!ClientReady(arm)) return;
    Row spot;
    if (!ClientStage(arm, spot)) return;
    T::Clear();
    if (!ClientLoop(arm, false, &spot)) return;
    UE_LOGI("spill-drill: twin_clean: the client applied %u end(s) of the cleaned marks",
            T::CountAt(T::Lane::GrimeApplied, spot.cls, spot.at, kSpotCm));
    UE_LOGI("spill-drill: DONE on client fails=%d", g_fails);
}

// HOST of the two client arms: the stage, a fence that proves the client holds every mark bound (and, for the sponge arm, the layer),
// then the client's strokes judged by the host, a fence behind the judge's own, and the compare.
void ClientArmHost(const char* arm, bool layered) {
    if (!HostReady()) return;
    if (!layered && !coop::config::ResolveFlag(::coop::config_registry::rows::grime_judge_refuse)) {
        Invalid(arm, "the host row grime_judge_refuse is not set: the judge would grant the stroke and the arm would prove nothing");
        return;
    }
    Stage st;
    if (!HostStage(arm, 1, st)) return;
    int k = 0;
    size_t second = 0;
    if (layered && !HostLayer(arm, st, nullptr, second)) return;
    if (!HostFence(arm, ++k, second, st.spot.at, SpotDecals(st.spot))) return;
    uint64_t base = 0;
    OnGameThread([&] { base = GJ::GetStats().fences; });
    Mark("gt_handover", "go");
    if (!HostAwaitJudgeFence(arm, base)) return;
    if (!HostFence(arm, ++k, 0, st.spot.at, SpotDecals(st.spot))) return;
    HostEnd(arm, "the client's strokes judged by the host, and every decal at the place equal on both after the host's fence");
    UE_LOGI("spill-drill: DONE on host fails=%d", g_fails);
}

// CLIENT of the two client arms: the first fence, then `strokes` strokes of the client's own sponge, the drill marker behind its
// asks, and the fence the host lays once its judge has fenced.
void ClientArmClient(const char* arm, int strokes) {
    if (!ClientReady(arm)) return;
    Row spot;
    if (!ClientStage(arm, spot)) return;
    if (!ClientLoop(arm, false, &spot, 1, 1)) return;
    std::string go;
    if (!AwaitCarrier("gt_handover", go, 240)) return;
    std::string why;
    if (!StageSponge(spot, why)) {
        Invalid(arm, why);
        return;
    }
    for (int i = 0; i < strokes; ++i)
        if (!StrokeOnce(spot, why)) {
            Invalid(arm, why);
            return;
        }
    UE_LOGI("spill-drill: %s: this client's %d stroke(s) are made; the marker follows its asks", arm, strokes);
    if (!ClientSendStrokesMarker(arm)) return;
    if (ClientLoop(arm, false, &spot, 2)) UE_LOGI("spill-drill: DONE on client fails=%d", g_fails);
}

}  // namespace

bool GrimeTwinArm() { return CurrentArm() != Arm::None; }

void GrimeTwinHost() {
    switch (CurrentArm()) {
    case Arm::TwinLayer: return TwinLayerHost();
    case Arm::TwinClean: return TwinCleanHost();
    case Arm::ClientSponge: return ClientArmHost("client_sponge", /*layered=*/true);
    case Arm::ClientRefused: return ClientArmHost("client_refused", /*layered=*/false);
    case Arm::MixedClass: return MixedClassHost();
    case Arm::CrackTwins: return CrackTwinsHost();
    case Arm::LayerJoinA: return LayerJoinAHost();
    case Arm::LayerJoinB: return LayerJoinBHost();
    case Arm::MidJoinEnd: return MidJoinEndHost();
    case Arm::MidJoinBorn: return MidJoinBornHost();
    case Arm::None: return;
    }
}

void GrimeTwinClient() {
    switch (CurrentArm()) {
    case Arm::TwinLayer: return TwinLayerClient();
    case Arm::TwinClean: return TwinCleanClient();
    case Arm::ClientSponge: return ClientArmClient("client_sponge", kSpongeStrokes);
    case Arm::ClientRefused: return ClientArmClient("client_refused", kRefusedStrokes);
    case Arm::MixedClass: return MixedClassClient();
    case Arm::CrackTwins: return CrackTwinsClient();
    case Arm::LayerJoinA: return LayerJoinAClient();
    case Arm::LayerJoinB: return LayerJoinBClient();
    case Arm::MidJoinEnd: return MidJoinEndClient();
    case Arm::MidJoinBorn: return MidJoinBornClient();
    case Arm::None: return;
    }
}

}  // namespace harness::autotest::spill_drill

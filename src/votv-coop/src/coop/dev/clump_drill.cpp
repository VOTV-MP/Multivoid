// coop/dev/clump_drill.cpp -- see coop/dev/clump_drill.h.

#include "coop/dev/clump_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"
#include "coop/props/clump_birth.h"
#include "coop/props/remote_prop.h"
#include "coop/props/trash_roll.h"
#include "coop/session/join_progress.h"
#include "coop/session/rig_verdict.h"
#include "coop/net/protocol.h"

#include "harness/autotest/peer_signal.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/core/types.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <string>
#include <unordered_map>
#include <vector>

namespace coop::dev::clump_drill {
namespace {

namespace PS = harness::autotest::peer_signal;
namespace E  = ue_wrap::engine;
namespace RV = coop::rig_verdict;

enum class Arm : uint8_t { Off, RainRoll, MidJoin };

constexpr uint8_t  kFleshChip = 5;           // the rain's chip type
constexpr float    kJudgedHostCm = 250.f;    // a clump that moved less on the host is no flight to judge
constexpr float    kRestMirrorCm = 100.f;    // a rest mark's mirror must stand this near the host's place
constexpr int      kRainRollJudged = 20;
constexpr int      kMidJoinJudged = 5;
constexpr int      kReadyRows = 10;
constexpr int      kMaxRestMarks = 5;
constexpr size_t   kMaxRecs = 1024;
constexpr uint64_t kClientCadenceMs = 1000;
constexpr uint64_t kRestSettleMs = 1000;     // a rest mark is judged this long after the client first read it
constexpr size_t   kLagSample = 20;          // the host marks the birth-to-express lag once it has matched this many clumps
constexpr float    kLagFailMs = 250.f;       // a median over this is the census route (a 2 s pass), not the birth frame

Arm ArmOf() {
    static const Arm a = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::clump_drill);
        if (v == "rain_roll") return Arm::RainRoll;
        if (v == "mid_join") return Arm::MidJoin;
        return Arm::Off;
    }();
    return a;
}

const char* Tag() { return ArmOf() == Arm::MidJoin ? "clump_mid_join" : "clump_rain_roll"; }

bool g_begun = false, g_isClient = false, g_isHost = false;
bool g_done = false;   // the verdict is said; nothing after it runs

// ---- the client's records, one per materialised trash mirror ---------------------------------------------------------
struct Rec {
    uint64_t matAt = 0;
    float    mx = 0, my = 0, mz = 0;     // the host's place it was made at
    uint8_t  chip = 0;
    bool     clump = false;
    bool     inBracket = false;          // made while the join's snapshot was being taken in
    uint32_t poses = 0;
    uint64_t firstPoseAt = 0;
    bool     judged = false;
    bool     landed = false;             // a ToPile reached it: the clump is a pile here now
};
std::unordered_map<uint32_t, Rec> g_recs;
bool g_recsCapped = false;               // a materialised clump was dropped at kMaxRecs: a missing record is then no verdict
std::vector<uint64_t> g_lagsMs;          // PropSpawn arrival to first roll pose; information only
bool     g_rainStarted = false;
int      g_judged = 0;

struct RestMark { uint32_t eid = 0; float x = 0, y = 0, z = 0; uint64_t readAt = 0; bool judged = false; };
RestMark g_rest[kMaxRestMarks];
bool     g_restRead[kMaxRestMarks] = {};
int      g_restJudged = 0;

bool     g_lagRead = false;              // the host's clump_lag mark was read and parsed
bool     g_lagOk = false;                // ... and its median was within kLagFailMs
float    g_lagMedianMs = 0;

uint64_t g_nextClientAt = 0;

// ---- the host's ----------------------------------------------------------------------------------------------------------
bool     g_readySaid = false;
int      g_restMarked = 0;
double   g_costUs = 0;
uint64_t g_costSince = 0;
LARGE_INTEGER g_qpcFreq{};

// A pileless clump's birth, keyed by its pointer and held with its object-array index (a freed address can be recycled).
struct BirthAt { int32_t idx = -1; double ms = 0; };
std::unordered_map<void*, BirthAt> g_births;
std::vector<double> g_expressLagsMs;     // birth to express, per matched clump, until the mark is written
bool     g_rainSpawned = false;
bool     g_rainDone = false;             // the host marked clump_done
std::string g_armedSeen;                 // the newest clump_armed mark the host has answered
uint64_t g_armedPeekAt = 0;              // the host reads the folder once a second, never per tick
int      g_rowsAtRain = 0;               // BirthRowsOpened() when the rain spawned: the boot's own birth rows are not its
bool     g_lagMarked = false;

// Milliseconds on the high-resolution counter: the lag is one or two ticks in the design, under GetTickCount64's step.
double QpcMs() {
    if (g_qpcFreq.QuadPart == 0) ::QueryPerformanceFrequency(&g_qpcFreq);
    LARGE_INTEGER t;
    ::QueryPerformanceCounter(&t);
    return static_cast<double>(t.QuadPart) * 1000.0 / static_cast<double>(g_qpcFreq.QuadPart);
}

void Verdict(RV::Outcome o, const char* fmt, ...) {
    g_done = true;
    char text[320];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(text, sizeof(text), fmt, ap);
    va_end(ap);
    RV::Say(Tag(), o, "%s", text);
}

float Dist(float ax, float ay, float az, float bx, float by, float bz) {
    const float dx = ax - bx, dy = ay - by, dz = az - bz;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

void OnHostRest(uint32_t eid, float x, float y, float z) {
    if (g_restMarked >= kMaxRestMarks) return;
    char name[24], text[96];
    std::snprintf(name, sizeof(name), "clump_rest_%d", g_restMarked + 1);
    std::snprintf(text, sizeof(text), "%u %.1f %.1f %.1f", eid, x, y, z);
    PS::Mark(name, std::string(text));
    ++g_restMarked;
    UE_LOGI("clump_drill: rest mark %d eid=%u at %.0f %.0f %.0f", g_restMarked, eid, x, y, z);
}

// A rest mark the client has had a second with: the mirror of its eid must stand near the host's place. A mark comes only
// of a birth row, whose PropSpawn the host sent, so an eid the client never made a record of never reached it.
void JudgeRest(RestMark& m) {
    m.judged = true;
    const auto it = g_recs.find(m.eid);
    if (it == g_recs.end()) {
        if (g_recsCapped)
            Verdict(RV::Outcome::Invalid, "rest: the client's records were capped at %zu, eid=%u cannot be judged", kMaxRecs,
                    m.eid);
        else
            Verdict(RV::Outcome::Fail, "rest: the host's born clump eid=%u never reached the client", m.eid);
        return;
    }
    if (it->second.landed) {
        UE_LOGI("clump_drill: rest mark eid=%u landed here as a pile since the mark (information)", m.eid);
        return;
    }
    void* const mirror = coop::remote_prop::ResolveLiveActorByEid(m.eid);
    ue_wrap::FVector at{};
    if (!mirror || !E::TryGetActorLocation(mirror, at)) {
        UE_LOGI("clump_drill: rest mark eid=%u has no live mirror here (information)", m.eid);
        return;
    }
    const float d = Dist(at.X, at.Y, at.Z, m.x, m.y, m.z);
    ++g_restJudged;
    UE_LOGI("clump_drill: rest eid=%u mirror %.0f cm from the host's place", m.eid, d);
    if (d > kRestMirrorCm)
        Verdict(RV::Outcome::Fail, "rest: the mirror of eid=%u stands %.0f cm from the host's place (over %.0f)", m.eid, d,
                kRestMirrorCm);
}

// HOST, clump_birth's finish seam: a pileless clump was born. Its time is kept until the express notes it.
void OnHostBirth(void* actor) {
    if (!g_rainSpawned || g_lagMarked || !actor || g_births.size() >= kMaxRecs) return;
    g_births.insert_or_assign(actor, BirthAt{ue_wrap::reflection::InternalIndexOf(actor), QpcMs()});
}

// HOST, trash_roll::NoteBorn: the clump was expressed, by the family in its birth tick or by the census at its pass. The lag
// is what tells the two apart, and the host holds both ends of it, so no clock crosses a process.
void OnHostExpress(void* clump, const char* /*why*/) {
    const auto it = g_births.find(clump);
    if (it == g_births.end()) return;
    const bool same = it->second.idx == ue_wrap::reflection::InternalIndexOf(clump);
    const double lag = QpcMs() - it->second.ms;
    g_births.erase(it);
    if (!same || g_lagMarked) return;
    g_expressLagsMs.push_back(lag);
    if (g_expressLagsMs.size() < kLagSample) return;
    std::vector<double> v = g_expressLagsMs;
    std::sort(v.begin(), v.end());
    const double median = v[v.size() / 2], p90 = v[v.size() * 9 / 10];
    char text[64];
    std::snprintf(text, sizeof(text), "%.1f %.1f %zu", median, p90, v.size());
    PS::Mark("clump_lag", std::string(text));
    g_lagMarked = true;
    g_births.clear();
    UE_LOGI("clump_drill: birth-to-express median %.1f ms p90 %.1f ms over %zu", median, p90, v.size());
}

void SayLag() {
    if (g_lagsMs.empty()) return;
    std::vector<uint64_t> v = g_lagsMs;
    std::nth_element(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(v.size() / 2), v.end());
    UE_LOGI("clump_drill: PropSpawn to first roll pose, median %llu ms over %zu clumps (information)",
            static_cast<unsigned long long>(v[v.size() / 2]), v.size());
}

void ClientTick() {
    if (g_done) return;
    const uint64_t now = ::GetTickCount64();
    if (now < g_nextClientAt) return;
    g_nextClientAt = now + kClientCadenceMs;
    std::string text;
    if (!g_rainStarted && PS::Peek("clump_rain", text)) g_rainStarted = true;
    // mp.py reads --rejoin-marker from the rejoining CLIENT's log, so the client says the host's ready line itself.
    if (ArmOf() == Arm::MidJoin && !g_readySaid && PS::Peek("clump_ready", text)) {
        g_readySaid = true;
        UE_LOGI("clump_drill: rain judged-ready (the host's ten rain birth rows are open)");
    }
    // The host's birth-to-express lag is rain_roll's verdict: the design expresses a clump in its birth tick, the census's pass
    // is up to 2 s behind it.
    if (ArmOf() == Arm::RainRoll && !g_lagRead && PS::Peek("clump_lag", text)) {
        float median = 0, p90 = 0;
        int n = 0;
        if (sscanf_s(text.c_str(), "%f %f %d", &median, &p90, &n) == 3) {
            g_lagRead = true;
            g_lagMedianMs = median;
            UE_LOGI("clump_drill: host birth-to-express median %.1f ms p90 %.1f ms over %d", median, p90, n);
            if (median > kLagFailMs) {
                Verdict(RV::Outcome::Fail,
                        "the rain's clumps reached the wire %.0f ms after birth (median over %d); the census route, not the "
                        "birth frame", median, n);
                return;
            }
            g_lagOk = true;
        }
    }
    // Rest marks are rain_roll's: a rejoined client reads marks made before its join, for clumps it never saw.
    for (int i = 0; ArmOf() == Arm::RainRoll && i < kMaxRestMarks; ++i) {
        if (!g_restRead[i]) {
            char name[24];
            std::snprintf(name, sizeof(name), "clump_rest_%d", i + 1);
            RestMark m;
            if (PS::Peek(name, text) && sscanf_s(text.c_str(), "%u %f %f %f", &m.eid, &m.x, &m.y, &m.z) == 4) {
                m.readAt = now;
                g_rest[i] = m;
                g_restRead[i] = true;
            }
        } else if (!g_rest[i].judged && now - g_rest[i].readAt >= kRestSettleMs) {
            JudgeRest(g_rest[i]);
            if (g_done) return;
        }
    }
    // The rain's end is the host's mark; nothing changes after it, so the verdict is decided here.
    if (PS::Peek("clump_done", text)) {
        SayLag();
        const int need = ArmOf() == Arm::MidJoin ? kMidJoinJudged : kRainRollJudged;
        if (g_judged < need)
            Verdict(RV::Outcome::Invalid, "the rain ended with %d clump(s) judged (need %d)", g_judged, need);
        else if (ArmOf() == Arm::RainRoll && !g_lagOk)
            Verdict(RV::Outcome::Invalid, "no latency measured");
        else if (ArmOf() == Arm::RainRoll)
            Verdict(RV::Outcome::Pass, "%d clumps judged, none frozen; %d rest mark(s) judged; birth to express median %.1f ms",
                    g_judged, g_restJudged, g_lagMedianMs);
        else
            Verdict(RV::Outcome::Pass, "%d clumps judged, none frozen; %d rest mark(s) judged", g_judged, g_restJudged);
    }
}

void HostTick() {
    // A client that arms after the rain's end began after clump_done was written, and a signal counts only when written
    // after the reader's Begin (peer_signal.h): its clump_armed mark is answered with the end again, so it says INVALID.
    const uint64_t now = ::GetTickCount64();
    if (g_rainDone && now >= g_armedPeekAt) {
        g_armedPeekAt = now + 1000;
        std::string armed;
        if (PS::Peek("clump_armed", armed) && armed != g_armedSeen) {
            g_armedSeen = armed;
            PS::Mark("clump_done");
        }
    }
    // Ten of the RAIN's birth rows: the boot phase's pile-born clumps opened ten by themselves, 70 s before the rain, and the
    // client (armed before the rain) reads only marks written after its Begin.
    if (ArmOf() == Arm::MidJoin && !g_readySaid && g_rainSpawned &&
        coop::trash_roll::dev::BirthRowsOpened() - g_rowsAtRain >= kReadyRows) {
        g_readySaid = true;
        PS::Mark("clump_ready");   // the client reads it and says the ready line the rig waits on
    }
}

}  // namespace

void Install(coop::net::Session& session) {
    if (ArmOf() == Arm::Off || g_begun) return;
    g_isHost = session.role() == coop::net::Role::Host;
    g_isClient = session.role() == coop::net::Role::Client;
    if (!PS::Begin(Tag())) return;
    g_begun = true;
    UE_LOGI("clump_drill: armed (%s, %s)", ArmOf() == Arm::MidJoin ? "mid_join" : "rain_roll", g_isHost ? "host" : "client");
    if (g_isClient) PS::Mark("clump_armed", std::to_string(::GetTickCount64()));   // the host answers a client armed after the rain with its end
}

void Tick(coop::net::Session& /*session*/) {
    if (!g_begun) return;
    if (g_isHost) HostTick();
    if (g_isClient) ClientTick();
}

void OnDisconnect() {
    g_recs.clear();
    g_recsCapped = false;
    g_lagsMs.clear();
    g_judged = g_restJudged = 0;
    g_rainStarted = false;
    g_done = false;
    g_readySaid = false;
    for (bool& r : g_restRead) r = false;
    g_lagRead = g_lagOk = false;
    g_lagMedianMs = 0;
    g_births.clear();
    g_expressLagsMs.clear();
    g_rainSpawned = g_lagMarked = false;
    g_rowsAtRain = 0;
    coop::clump_birth::dev::SetBirthObserver(nullptr);
    coop::trash_roll::dev::SetBornObserver(nullptr);
}

void OnMaterialised(uint32_t eid, uint8_t chipType, bool isClump, bool convert, float x, float y, float z) {
    if (!g_begun || !g_isClient || g_done || convert) return;
    const bool inBracket = coop::join_progress::Active();
    if (!isClump) {
        // A flesh pile that comes by its own PropSpawn after the rain began, outside the join's snapshot, is the census route:
        // a clump that landed before it was rolling was never a clump here.
        if (ArmOf() == Arm::RainRoll && g_rainStarted && !inBracket && chipType == kFleshChip &&
            g_recs.find(eid) == g_recs.end())
            Verdict(RV::Outcome::Fail, "pile route: a flesh pile eid=%u arrived by a PropSpawn (the census route)", eid);
        return;
    }
    if (g_recs.size() >= kMaxRecs) {
        g_recsCapped = true;
        return;
    }
    Rec r;
    r.matAt = ::GetTickCount64();
    r.mx = x; r.my = y; r.mz = z;
    r.chip = chipType;
    r.clump = true;
    r.inBracket = inBracket;
    g_recs.insert_or_assign(eid, r);
}

void OnRollPose(uint32_t eid) {
    if (!g_begun || !g_isClient || g_done) return;
    const auto it = g_recs.find(eid);
    if (it == g_recs.end()) return;
    Rec& r = it->second;
    if (++r.poses == 1) {
        r.firstPoseAt = ::GetTickCount64();
        g_lagsMs.push_back(r.firstPoseAt - r.matAt);
    }
}

void OnConvert(uint32_t eid, uint8_t kind, float x, float y, float z) {
    if (!g_begun || !g_isClient || g_done || kind != coop::net::propconvert_kind::kToPile) return;
    const auto it = g_recs.find(eid);
    if (it == g_recs.end()) return;
    Rec& r = it->second;
    r.landed = true;
    if (r.judged || !r.clump || r.chip != kFleshChip) return;
    // The arm's population: rain_roll the clumps that came with the rain, mid_join the ones a snapshot made.
    if (r.inBracket != (ArmOf() == Arm::MidJoin)) return;
    const float host = Dist(r.mx, r.my, r.mz, x, y, z);
    if (host < kJudgedHostCm) return;
    r.judged = true;
    void* const mirror = coop::remote_prop::ResolveLiveActorByEid(eid);
    ue_wrap::FVector at{};
    float moved = -1.f;
    if (mirror && E::TryGetActorLocation(mirror, at)) moved = Dist(r.mx, r.my, r.mz, at.X, at.Y, at.Z);
    ++g_judged;
    UE_LOGI("clump_drill: judged eid=%u host move %.0f cm, mirror move %.0f cm (information), %u roll pose(s) -> %s", eid, host,
            moved, r.poses, r.poses == 0 ? "FROZEN" : "rolled");
    if (r.poses == 0) {
        Verdict(RV::Outcome::Fail, "frozen: eid=%u moved %.0f cm on the host and its mirror took no roll pose", eid, host);
        return;
    }
    if (ArmOf() == Arm::MidJoin && g_judged >= kMidJoinJudged)
        Verdict(RV::Outcome::Pass, "%d snapshot clumps judged, none frozen", g_judged);
}

void OnRainSpawned() {
    if (!g_begun || !g_isHost) return;
    PS::Mark("clump_rain");
    g_rainSpawned = true;
    g_rowsAtRain = coop::trash_roll::dev::BirthRowsOpened();
    // The rest marks are the rain's rows: the boot phase's own birth rows close before the client's Begin and would be marks
    // for clumps it never saw. The lag is measured from the rain's spawn on and costs nothing in any other arm.
    coop::trash_roll::dev::SetRestCloseObserver(&OnHostRest);
    if (ArmOf() == Arm::RainRoll) {
        coop::clump_birth::dev::SetBirthObserver(&OnHostBirth);
        coop::trash_roll::dev::SetBornObserver(&OnHostExpress);
    }
}

void OnRainDone() {
    if (!g_begun || !g_isHost) return;
    PS::Mark("clump_done");
    g_rainDone = true;
    g_births.clear();
    coop::clump_birth::dev::SetBirthObserver(nullptr);
    coop::trash_roll::dev::SetBornObserver(nullptr);
}

CostScope::CostScope() {
    if (!g_begun || !g_isHost) return;
    if (g_qpcFreq.QuadPart == 0) ::QueryPerformanceFrequency(&g_qpcFreq);
    LARGE_INTEGER t;
    ::QueryPerformanceCounter(&t);
    t0_ = t.QuadPart;
}

CostScope::~CostScope() {
    if (t0_ == 0) return;
    LARGE_INTEGER t;
    ::QueryPerformanceCounter(&t);
    g_costUs += static_cast<double>(t.QuadPart - t0_) * 1.0e6 / static_cast<double>(g_qpcFreq.QuadPart);
    const uint64_t now = ::GetTickCount64();
    if (g_costSince == 0) g_costSince = now;
    if (now - g_costSince < 1000) return;
    const int rows = coop::trash_roll::dev::BirthRowsLive();
    if (rows > 0)
        UE_LOGI("clump_drill: cost tickcarry+roll %.0f us rows %d", g_costUs, rows);
    g_costUs = 0;
    g_costSince = now;
}

}  // namespace coop::dev::clump_drill

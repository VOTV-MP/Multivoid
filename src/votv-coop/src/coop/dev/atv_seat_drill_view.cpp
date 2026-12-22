// coop/dev/atv_seat_drill_view.cpp -- see atv_seat_drill_view.h. The frame is the day cycle's ReceiveTick at its end: the camera
// manager's cached view and the ATV's root both read as the last drawn frame's there. The red `view_lag` lives here and not in the
// feature: it is a rider moved by hand, one frame late.

#include "atv_seat_drill_view.h"

#include "coop/dev/atv_drive.h"
#include "coop/interactables/atv_passenger_places.h"
#include "coop/interactables/atv_seat_table.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/root_frame.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/devices/atv.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/facts/function_row.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

namespace coop::dev::atv_seat_drill::view {
namespace {

namespace A = ue_wrap::atv;
namespace E = ue_wrap::engine;
namespace GT = ue_wrap::game_thread;
namespace R = ue_wrap::reflection;
using coop::dev::atv_drive::OnGt;
using ue_wrap::FRotator;
using ue_wrap::FVector;

UE_FACT_FN(kRowViewTick, "atv_seat_drill", L"daynightCycle_C", L"ReceiveTick", Declared);

constexpr std::size_t kMaxSamples = 1u << 16;   // reserved at Start: two minutes at 500 frames a second

struct Sample {
    float dt = 0.f;
    FVector eye, root, player;
    FRotator rot;
};

// Written by the frame tick while armed, read by the drill's thread after Stop.
std::vector<Sample> g_samples;
ue_wrap::CachedObjRef g_atv;
ue_wrap::CachedObjRef g_me;
ue_wrap::facts::Resolved g_tick;
int g_seat = 0;
bool g_lag = false;
bool g_detached = false;
bool g_full = false;
// Read by the drill's thread while the recorder runs.
std::atomic<float> g_seconds{0.f};
std::atomic<float> g_worstSeatOff{0.f};

float Length(const FVector& v) { return std::sqrt(v.X * v.X + v.Y * v.Y + v.Z * v.Z); }
FVector Minus(const FVector& a, const FVector& b) { return FVector{a.X - b.X, a.Y - b.Y, a.Z - b.Z}; }

// The player's place against its seat's, in the ATV's axes; 0 for a driver.
float SeatOffCm(const Sample& s, int seat) {
    if (seat < 1 || seat > coop::atv_seat_table::kPassengerSeats) return 0.f;
    return Length(Minus(ue_wrap::root_frame::InRootFrame(s.player, s.root, s.rot), coop::atv_passenger_places::kPlaces[seat - 1]));
}

// The red `view_lag`: the rider is let go of its box and put at its seat's place from the root of the frame before.
void MoveByHand(void* me, const Sample& before) {
    if (!g_detached) g_detached = E::DetachActorFromParent(me);
    FVector loc{};
    FRotator rot{};
    if (coop::atv_passenger_places::PlaceOf(g_seat, before.root, before.rot, loc, rot)) E::SetActorLocation(me, loc);
}

void OnFrame(void* /*self*/, void* function, void* params) {
    static R::ParamOffset s_dt{L"DeltaSeconds"};
    void* const atv = g_atv.Get();
    void* const me = g_me.Get();
    const int32_t off = s_dt.Of(function);
    if (!atv || !me || !params || off < 0) return;
    if (g_samples.size() >= kMaxSamples) {
        g_full = true;
        return;
    }
    Sample s;
    std::memcpy(&s.dt, static_cast<const uint8_t*>(params) + off, sizeof(s.dt));
    if (!A::GetRootTransform(atv, s.root, s.rot) || !E::TryGetActorLocation(me, s.player)) return;
    s.eye = E::GetCameraLocation();
    const float seatOff = SeatOffCm(s, g_seat);
    if (seatOff > g_worstSeatOff.load()) g_worstSeatOff.store(seatOff);
    g_seconds.store(g_seconds.load() + s.dt);
    if (g_lag && !g_samples.empty()) MoveByHand(me, g_samples.back());   // after the read: it shows at the next frame's
    g_samples.push_back(s);   // within the reserve: no allocation
}

Spread SpreadOf(std::vector<float>& v) {
    Spread s;
    if (v.empty()) return s;
    std::sort(v.begin(), v.end());
    const auto at = [&v](int percent) { return v[(v.size() - 1) * static_cast<std::size_t>(percent) / 100]; };
    s.p50 = at(50);
    s.p95 = at(95);
    s.p99 = at(99);
    s.max = v.back();
    return s;
}

struct Gather {
    Window window;
    std::vector<float> eyeStep, carJerk;
    float speedSum = 0.f;

    void Add(float speed, float step, float jerk, float seatOff) {
        ++window.frames;
        speedSum += speed;
        eyeStep.push_back(step);
        carJerk.push_back(jerk);
        window.seatOffMax = std::max(window.seatOffMax, seatOff);
    }
    Window Close() {
        if (window.frames > 0) window.speed = speedSum / static_cast<float>(window.frames);
        window.eyeStep = SpreadOf(eyeStep);
        window.carJerk = SpreadOf(carJerk);
        return window;
    }
};

FVector VelocityOf(const Sample& now, const Sample& before) {
    if (!(now.dt > 0.f)) return FVector{};
    const FVector d = Minus(now.root, before.root);
    return FVector{d.X / now.dt, d.Y / now.dt, d.Z / now.dt};
}

}  // namespace

bool Start(const std::wstring& key, int seat, bool lag) {
    bool armed = false;
    OnGt([&] {
        void* atv = coop::dev::atv_drive::Atv(key);
        void* me = coop::dev::atv_drive::Me();
        g_tick = ue_wrap::facts::Resolve(kRowViewTick);
        if (!atv || !me || !g_tick) return;
        g_samples.clear();
        g_samples.reserve(kMaxSamples);
        g_atv.Set(atv);
        g_me.Set(me);
        g_seat = seat;
        g_lag = lag;
        g_detached = false;
        g_full = false;
        g_seconds.store(0.f);
        g_worstSeatOff.store(0.f);
        armed = GT::RegisterPostObserver(g_tick, &OnFrame);
    });
    return armed;
}

void Stop() {
    OnGt([] {
        if (g_tick) GT::UnregisterObservers(g_tick.Fn(), &OnFrame);
    });
}

float Seconds() { return g_seconds.load(); }

float WorstSeatOffCm() { return g_worstSeatOff.load(); }

Report Reduce(float topCmPerS) {
    Report out;
    out.full = g_full;
    Gather rest, run;
    float elapsed = 0.f;
    for (std::size_t n = 0; n < g_samples.size(); ++n) {
        const Sample& s = g_samples[n];
        elapsed += s.dt;
        const float seatOff = SeatOffCm(s, g_seat);
        out.seatOffMax = std::max(out.seatOffMax, seatOff);
        if (n < 2) continue;   // a jerk takes two velocities
        const Sample& last = g_samples[n - 1];
        const FVector v = VelocityOf(s, last);
        const float speed = Length(v);
        const float jerk = Length(Minus(v, VelocityOf(last, g_samples[n - 2])));
        const float step = Length(Minus(ue_wrap::root_frame::InRootFrame(s.eye, s.root, s.rot),
                                        ue_wrap::root_frame::InRootFrame(last.eye, last.root, last.rot)));
        if (elapsed <= kRestWindowS) rest.Add(speed, step, jerk, seatOff);
        else if (topCmPerS > 0.f && speed > kRunShare * topCmPerS) run.Add(speed, step, jerk, seatOff);
    }
    out.rest = rest.Close();
    out.run = run.Close();
    return out;
}

void Say(const char* role, int seat, const Report& report) {
    const struct {
        const char* name;
        const Window& w;
    } windows[] = {{"rest", report.rest}, {"run", report.run}};
    for (const auto& one : windows) {
        char seatOff[16] = "n/a";   // a driver has no passenger seat
        if (seat != 0) std::snprintf(seatOff, sizeof(seatOff), "%.1f", static_cast<double>(one.w.seatOffMax));
        UE_LOGI("atv-seat VIEW role=%s window=%s frames=%d speed=%.0f eyeStep p50/p95/p99/max=%.2f/%.2f/%.2f/%.2f seatOff max=%s "
                "carJerk p50/p95/p99/max=%.1f/%.1f/%.1f/%.1f",
                role, one.name, one.w.frames, static_cast<double>(one.w.speed), static_cast<double>(one.w.eyeStep.p50),
                static_cast<double>(one.w.eyeStep.p95), static_cast<double>(one.w.eyeStep.p99), static_cast<double>(one.w.eyeStep.max),
                seatOff, static_cast<double>(one.w.carJerk.p50), static_cast<double>(one.w.carJerk.p95),
                static_cast<double>(one.w.carJerk.p99), static_cast<double>(one.w.carJerk.max));
    }
}

}  // namespace coop::dev::atv_seat_drill::view

// coop/dev/hurt_tint_drill_checks.cpp -- see coop/dev/hurt_tint_drill_detail.h.

#include "hurt_tint_drill_detail.h"

#include "ue_wrap/actors/whiteboard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>

namespace coop::dev::hurt_tint_drill::detail {
namespace {

namespace E  = ue_wrap::engine;
namespace WB = ue_wrap::whiteboard_draw;

constexpr float   kOtherKept = 0.75f;     // of green and blue's share, so a picture that is red already is judged too
constexpr float   kSpreadKept = 0.25f;  // under the mix's smallest factor, 0.3; a flat fill leaves none
constexpr float   kHolesApart = 0.01f;
constexpr int32_t kGrid = 12;             // the see-through share is taken over this many pixels each way
constexpr uint8_t kSeeThroughBelow = 85;  // alpha under 0.333

Finding Ok() { return {}; }

Finding Say(Check check, const char* fmt, ...) {
    Finding f;
    f.check = check;
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(f.why, sizeof(f.why), fmt, args);
    va_end(args);
    return f;
}

bool SameSlots(const Slots& a, const Slots& b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](const E::HurtSlot& x, const E::HurtSlot& y) {
               return x.playerVisible == y.playerVisible && x.slot == y.slot;
           });
}

bool Tinted(const E::HurtSlot& base, const E::HurtSlot& now) { return now.renderTarget && now.picture != base.picture; }

// One target's pixels: the red share of the mean and the spread of the brightness in linear light, where the mix happens,
// the red share of the stored bytes beside it for the log.
struct Stats {
    float red = 0.f, redBytes = 0.f, spread = 0.f;
};

float Linear(uint8_t byte) {
    static const std::vector<float> table = [] {
        std::vector<float> t(256);
        for (int i = 0; i < 256; ++i) {
            const float c = static_cast<float>(i) / 255.f;
            t[static_cast<size_t>(i)] = c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
        }
        return t;
    }();
    return table[byte];
}

bool ReadStats(void* target, int32_t width, int32_t height, Stats& out, const char*& why) {
    std::vector<uint8_t> bgra;
    int32_t w = 0, h = 0;
    if (!WB::ReadTargetPixels(target, bgra, w, h, &why)) return false;
    const size_t count = static_cast<size_t>(width) * static_cast<size_t>(height);
    if (bgra.size() != count * 4u) {
        why = "the read's pixel count is not the target's size";
        return false;
    }
    double r = 0, g = 0, b = 0, rBytes = 0, sumBytes = 0, lum = 0, lum2 = 0;
    for (size_t i = 0; i < count; ++i) {
        const uint8_t* p = &bgra[i * 4u];
        const float lb = Linear(p[0]), lg = Linear(p[1]), lr = Linear(p[2]);
        r += lr;
        g += lg;
        b += lb;
        rBytes += p[2];
        sumBytes += p[0] + p[1] + p[2];
        const double l = 0.2126 * lr + 0.7152 * lg + 0.0722 * lb;
        lum += l;
        lum2 += l * l;
    }
    const double n = static_cast<double>(count);
    out.red = r + g + b > 0 ? static_cast<float>(r / (r + g + b)) : 0.f;
    out.redBytes = sumBytes > 0 ? static_cast<float>(rBytes / sumBytes) : 0.f;
    out.spread = static_cast<float>(std::sqrt(std::max(0.0, lum2 / n - (lum / n) * (lum / n))));
    return true;
}

// The share of see-through pixels over a grid of the target.
bool ReadStats(void* target, int32_t width, int32_t height, float& seeThrough, const char*& why) {
    void* const world = E::GetWorldContext();
    int low = 0;
    for (int i = 0; i < kGrid * kGrid; ++i) {
        WB::Pixel p;
        const int32_t x = (i % kGrid * 2 + 1) * width / (kGrid * 2), y = (i / kGrid * 2 + 1) * height / (kGrid * 2);
        if (!WB::ReadTargetPixel(world, target, x, y, p)) {
            why = "one pixel of a target does not read";
            return false;
        }
        if (p.a < kSeeThroughBelow) ++low;
    }
    seeThrough = static_cast<float>(low) / (kGrid * kGrid);
    return true;
}

// `target` and `original` drawn plain into a target of the same size, both read. A pixel read stalls the render thread.
template <typename Reading>
Finding ReadPair(void* target, void* original, Reading& ours, Reading& orig, int32_t& width, int32_t& height) {
    if (!WB::TextureSize(target, width, height)) return Say(Check::Invalid, "a target's size does not read");
    void* const world = E::GetWorldContext();
    void* const plain = WB::CreateTarget(world, width, height);
    if (!plain) return Say(Check::Invalid, "no %dx%d target for the plain copy", width, height);
    const char* why = "the plain draw did not run";
    const bool read = WB::DrawTexture(world, plain, original, width, height, WB::Blend::Opaque) == WB::DrawResult::Drawn &&
                      ReadStats(plain, width, height, orig, why) && ReadStats(target, width, height, ours, why);
    WB::ReleaseTarget(plain);
    return read ? Ok() : Say(Check::Invalid, "pixels: %s", why);
}

// `judge` once per distinct tinted target, on a Reading of it and of its original.
template <typename Reading, typename Judge>
Finding EachTarget(const Slots& base, const Slots& now, const Judge& judge) {
    if (!SameSlots(base, now)) return Say(Check::Fail, "the body's slots changed: %zu before, %zu now", base.size(), now.size());
    std::vector<void*> seen;
    for (size_t i = 0; i < base.size(); ++i) {
        if (!base[i].picture || !Tinted(base[i], now[i])) continue;
        if (std::find(seen.begin(), seen.end(), now[i].picture) != seen.end()) continue;
        seen.push_back(now[i].picture);
        Reading ours{}, orig{};
        int32_t width = 0, height = 0;
        Finding f = ReadPair(now[i].picture, base[i].picture, ours, orig, width, height);
        if (f.check == Check::Ok) f = judge(base[i], ours, orig, width, height);
        if (f.check != Check::Ok) return f;
    }
    return seen.empty() ? Say(Check::Invalid, "no tinted target to read") : Ok();
}

}  // namespace

const char* MeshName(const E::HurtSlot& slot) { return slot.playerVisible ? "mesh_playerVisible" : "Mesh"; }

Finding CheckTinted(const Slots& base, const Slots& now) {
    if (!SameSlots(base, now)) return Say(Check::Fail, "the body's slots changed: %zu before, %zu red", base.size(), now.size());
    int tinted = 0;
    for (size_t i = 0; i < base.size(); ++i) {
        const E::HurtSlot& b = base[i];
        const E::HurtSlot& n = now[i];
        if (!b.picture) continue;
        if (!Tinted(b, n))
            return Say(Check::Fail, "%s slot %d had a picture and shows no render target of ours in it", MeshName(b), b.slot);
        // A slot that wore a dynamic instance (it has a parent) keeps it; another gets an instance of what it wore.
        if (b.parent ? n.material != b.material : n.parent != b.material)
            return Say(Check::Fail, "%s slot %d: the tinted slot is not %s", MeshName(b), b.slot,
                       b.parent ? "the instance it wore" : "an instance of the material it wore");
        ++tinted;
    }
    if (!tinted) return Say(Check::Invalid, "no slot of this body had a picture");
    UE_LOGI("[%s] %d of %zu slot(s) show a target of ours", kTag, tinted, base.size());
    return Ok();
}

Finding CheckRestored(const Slots& base, const Slots& now) {
    if (!SameSlots(base, now)) return Say(Check::Fail, "the body's slots changed: %zu before, %zu after", base.size(), now.size());
    for (size_t i = 0; i < base.size(); ++i) {
        const E::HurtSlot& b = base[i];
        const E::HurtSlot& n = now[i];
        const char* what = n.material != b.material         ? "material"
                           : n.ownOverride != b.ownOverride ? "own override"
                           : n.picture != b.picture         ? "picture"
                                                            : nullptr;
        if (what)
            return Say(Check::Fail,
                       "%s slot %d after the red: the %s is not what it was (a mesh's own material written as an override "
                       "outlives the next skin change)",
                       MeshName(b), b.slot, what);
    }
    UE_LOGI("[%s] all %zu slot(s) hold what they held", kTag, base.size());
    return Ok();
}

Finding CheckSameTargets(const Slots& red, const Slots& now) {
    if (!SameSlots(red, now)) return Say(Check::Fail, "the body's slots changed under a second hit");
    for (size_t i = 0; i < red.size(); ++i) {
        if (red[i].renderTarget && now[i].picture != red[i].picture)
            return Say(Check::Fail, "%s slot %d: a second hit while red changed its target", MeshName(red[i]), red[i].slot);
    }
    return Ok();
}

Finding CheckRed(const Slots& base, const Slots& now) {
    return EachTarget<Stats>(base, now, [](const E::HurtSlot& s, const Stats& ours, const Stats& orig, int32_t w, int32_t h) {
        UE_LOGI("[%s] %s slot %d %dx%d: red share %.3f -> %.3f (stored bytes %.3f -> %.3f), spread %.3f -> %.3f", kTag,
                MeshName(s), s.slot, w, h, orig.red, ours.red, orig.redBytes, ours.redBytes, orig.spread, ours.spread);
        if (orig.redBytes <= 0.f && orig.spread <= 0.f)
            return Say(Check::Invalid, "%s slot %d: the original reads blank", MeshName(s), s.slot);
        if (1.f - ours.red > (1.f - orig.red) * kOtherKept || ours.spread < orig.spread * kSpreadKept)
            return Say(Check::Fail, "%s slot %d pixels: red share %.3f -> %.3f, spread %.3f -> %.3f", MeshName(s), s.slot,
                       orig.red, ours.red, orig.spread, ours.spread);
        return Ok();
    });
}

Finding CheckHoles(const Slots& base, const Slots& now) {
    float largest = 0.f;
    const Finding f =
        EachTarget<float>(base, now, [&largest](const E::HurtSlot& s, float ours, float orig, int32_t w, int32_t h) {
            largest = std::max(largest, orig);
            UE_LOGI("[%s] %s slot %d %dx%d: see-through share %.3f -> %.3f", kTag, MeshName(s), s.slot, w, h, orig, ours);
            if (std::fabs(ours - orig) > kHolesApart)
                return Say(Check::Fail, "%s slot %d: see-through share %.3f in the original, %.3f tinted", MeshName(s), s.slot,
                           orig, ours);
            return Ok();
        });
    UE_LOGI("[%s] the largest see-through share of this skin's pictures: %.3f", kTag, largest);
    if (f.check == Check::Ok && largest <= kHolesApart) return Say(Check::Invalid, "this skin's pictures have no see-through part");
    return f;
}

}  // namespace coop::dev::hurt_tint_drill::detail

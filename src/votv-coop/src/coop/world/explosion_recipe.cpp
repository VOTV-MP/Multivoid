// coop/world/explosion_recipe.cpp -- see coop/world/explosion_recipe.h.

#include "coop/world/explosion_recipe.h"

namespace coop::explosion_recipe {
namespace {

using ue_wrap::explosion_source::Kind;

constexpr float kMaxLevel = 200.0f;

float Lerp(float a, float b, float t) { return a + (b - a) * t; }

// explosion_C's own defaults; every field not named here is zero or false.
ue_wrap::explosion::Params Defaults() {
    ue_wrap::explosion::Params p{};
    p.force      = 10000.0f;
    p.radius     = 1000.0f;
    p.damage     = 50.0f;
    p.innerShake = 1000.0f;
    p.outerShake = 2000.0f;
    return p;
}

void Over(ue_wrap::explosion::Params& p, float force, float damage, float radius) {
    p.force  = force;
    p.damage = damage;
    p.radius = radius;
}

}  // namespace

Kind KindOfSrcClass(uint8_t srcClass) {
    switch (srcClass) {
        case 1: return Kind::Rocket;
        case 2: return Kind::Sticky;
        case 3: return Kind::Grenade;
        case 4: return Kind::Pipebomb;
        case 5: return Kind::Player;
        case 6: return Kind::PoopGrenade;
        case 7: return Kind::SoapGrenade;
        case 8: return Kind::Desk;
        case 9: return Kind::Rifle;
        case 10: return Kind::Lemonade;
        case 11: return Kind::AntiqueGrenade;
        default: return Kind::None;
    }
}

uint8_t SrcClassOf(Kind k) {
    switch (k) {
        case Kind::Rocket:      return 1;
        case Kind::Sticky:      return 2;
        case Kind::Grenade:     return 3;
        case Kind::Pipebomb:    return 4;
        case Kind::Player:      return 5;
        case Kind::PoopGrenade: return 6;
        case Kind::SoapGrenade: return 7;
        case Kind::Desk:        return 8;
        case Kind::Rifle:       return 9;
        case Kind::Lemonade:    return 10;
        case Kind::AntiqueGrenade: return 11;
        case Kind::None:        break;
    }
    return 0;
}

bool IsHandSource(Kind k) {
    switch (k) {
        case Kind::Grenade:
        case Kind::Pipebomb:
        case Kind::PoopGrenade:
        case Kind::SoapGrenade:
        case Kind::Rifle:
        case Kind::Lemonade:
        case Kind::AntiqueGrenade: return true;
        case Kind::Rocket:
        case Kind::Sticky:
        case Kind::Player:
        case Kind::Desk:
        case Kind::None: break;
    }
    return false;
}

float ClampLevel(float pillLevel) {
    if (pillLevel < 0.0f) return 0.0f;
    if (pillLevel > kMaxLevel) return kMaxLevel;
    return pillLevel;
}

void RecipeFor(Kind k, float clampedLevel, ue_wrap::explosion::Params& out, float scale[3]) {
    out = Defaults();
    scale[0] = scale[1] = scale[2] = 1.0f;
    switch (k) {
        case Kind::Rocket:      Over(out, 5000.0f, 80.0f, 1000.0f); break;
        case Kind::Sticky:      Over(out, 4000.0f, 20.0f, 500.0f); break;
        case Kind::Grenade:     Over(out, 10000.0f, 50.0f, 1000.0f); break;
        case Kind::Pipebomb:
            Over(out, 2500.0f, 100.0f, 1500.0f);
            out.debris = 10;
            break;
        case Kind::PoopGrenade: Over(out, 2000.0f, 25.0f, 1000.0f); break;
        case Kind::SoapGrenade: Over(out, 2000.0f, 25.0f, 1000.0f); break;
        case Kind::Desk:
            Over(out, 1000.0f, 5.0f, 200.0f);
            scale[0] = scale[1] = scale[2] = 0.5f;
            break;
        case Kind::Lemonade:
            out.fireStrength = 30.0f;
            out.fireFuel     = 1.0f;
            out.debris       = 4;
            break;
        case Kind::Player: {
            const float t = clampedLevel / 100.0f;
            Over(out, Lerp(2500.0f, 5000.0f, t), Lerp(10.0f, 25.0f, t), 1000.0f);
            out.fireStrength = 1.0f;
            out.fireFuel     = 10.0f;
            scale[0] = scale[1] = scale[2] = Lerp(0.2f, 1.0f, t);
            break;
        }
        case Kind::Rifle:           // explosion_C's own defaults
        case Kind::AntiqueGrenade:  // the same
        case Kind::None: break;
    }
}

}  // namespace coop::explosion_recipe

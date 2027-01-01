// coop/dev/own_roll_drill_world.cpp -- the own-roll drill's reads and calls; see own_roll_drill_detail.h.

#include "own_roll_drill_detail.h"

#include "coop/dev/drill_ground.h"
#include "coop/element/registry.h"
#include "coop/player/players_registry.h"
#include "coop/player/shelter_spot.h"
#include "coop/session/teleport_client.h"

#include "ue_wrap/actors/item_spawn.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/world/greenfire.h"
#include "ue_wrap/world/world_instances.h"

#include <cmath>

namespace coop::dev::own_roll_drill::detail {
namespace {

namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace GF = ue_wrap::greenfire;
namespace R  = ue_wrap::reflection;
using ue_wrap::FVector;

constexpr float kRuneBoxScale = 3.f;  // the class's box is 64 cm wide

}  // namespace

void* First(const wchar_t* cls) {
    void* one = nullptr;
    return ue_wrap::world_instances::Find(cls, &one, 1) > 0 ? one : nullptr;
}

std::vector<void*> Live(const wchar_t* cls) {
    std::vector<void*> out;
    for (void* o : R::FindObjectsByClass(cls))
        if (o && R::IsLive(o) && !R::NameStartsWith(R::NameOf(o), L"Default__")) out.push_back(o);
    return out;
}

bool CallVerb(void* obj, const wchar_t* fn) {
    if (!obj) return false;
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(obj), fn));
    return f.valid() && ue_wrap::Call(obj, f);
}

uint32_t EidOf(void* actor) {
    const EL::ElementId eid = actor ? EL::Registry::Get().EidForActor(actor) : EL::kInvalidId;
    return eid == EL::kInvalidId ? 0u : static_cast<uint32_t>(eid);
}

std::wstring KeyOf(void* prop) {
    std::wstring key = prop ? ue_wrap::prop::GetKeyString(prop) : std::wstring();
    return key == L"None" ? std::wstring() : key;
}

void* ByKey(const wchar_t* cls, const std::wstring& key) {
    for (void* o : Live(cls))
        if (KeyOf(o) == key) return o;
    return nullptr;
}

std::string Narrow(const std::wstring& s) { return std::string(s.begin(), s.end()); }
std::wstring Wide(const std::string& s) { return std::wstring(s.begin(), s.end()); }

std::vector<std::string> Words(const std::string& line) {
    std::vector<std::string> out;
    std::string word;
    for (const char c : line + " ") {
        if (c != ' ') {
            word += c;
        } else if (!word.empty()) {
            out.push_back(word);
            word.clear();
        }
    }
    return out;
}

void* FireOf(uint32_t eid) {
    void* const actor = EL::LiveActorOfType(static_cast<EL::ElementId>(eid), EL::ElementType::WorldActor);
    return actor && GF::IsClass(R::ClassOf(actor)) ? actor : nullptr;
}

int32_t Left(void* fire) {
    int32_t left = -1;
    return fire && GF::ReadTouches(fire, left) ? left : -1;
}

bool TouchTo(void* fire, int32_t left) {
    for (int i = 0; i < GF::kTouches && Left(fire) > left; ++i)
        if (!GF::Touch(fire)) break;
    return Left(fire) == left;
}

bool BaseSpot(FVector& out) {
    void* const me = coop::players::Registry::Get().Local();
    if (!me) return false;
    const coop::shelter_spot::Target spot = coop::shelter_spot::Choose(me);
    out = {spot.x, spot.y, spot.z};
    return spot.kind != coop::shelter_spot::Kind::None;
}

bool ToBase() {
    FVector at{};
    return BaseSpot(at) && coop::teleport_client::ApplyLocally({at.X, at.Y, at.Z, 0.f, 0.f, 0.f});
}

bool OpenSpot(FVector& floor) {
    void* const me = coop::players::Registry::Get().Local();
    FVector base{};
    return me && BaseSpot(base) &&
           coop::dev::drill_ground::FindSpot(me, base, 300.f, kRuneBoxClass, 1000.f, "OWNROLL-DRILL", floor);
}

bool StandRuneBox(const FVector& floor) {
    void* const box = ue_wrap::item_spawn::Spawn(kRuneBoxClass, {floor.X, floor.Y, floor.Z + kRuneBoxUpCm});
    return box && E::SetActorScale3D(box, {kRuneBoxScale, kRuneBoxScale, kRuneBoxScale}) &&
           std::fabs(E::GetActorScale3D(box).X - kRuneBoxScale) < 0.01f;
}

float Distance(const FVector& a, const FVector& b) {
    const float x = a.X - b.X, y = a.Y - b.Y, z = a.Z - b.Z;
    return std::sqrt(x * x + y * y + z * z);
}

bool AtRest(void* prop, FVector& at, int& quiet) {
    FVector now{};
    if (!prop || !E::TryGetActorLocation(prop, now)) {
        quiet = 0;
        return false;
    }
    quiet = coop::dev::drill_ground::Quiet(prop) && Distance(now, at) <= kRestCm ? quiet + 1 : 0;
    at = now;
    return quiet >= kRestReads;
}

}  // namespace coop::dev::own_roll_drill::detail

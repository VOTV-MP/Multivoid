// coop/dev/rows_drill_reads.cpp -- what the halves of the creature rows' drill share: what each reads in its own world,
// and what a step does with its creature and its player. See coop/dev/rows_drill.h.

#include "rows_drill_internal.h"  // what the halves share (src-local)

#include "drill_creature_stage.h"  // the stage of the creature drills (src-local)

#include "coop/player/players_registry.h"

#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/core/ftext_utils.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/engine/creature_presenter.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/active_events.h"

#include <cstring>

namespace coop::dev::rows_drill::detail {
namespace {

namespace R  = ue_wrap::reflection;
namespace OI = ue_wrap::object_index;
namespace E  = ue_wrap::engine;
namespace ST = coop::dev::drill_stage;
namespace sg = ue_wrap::script_gate;
namespace CP = ue_wrap::creature_presenter;

UE_FACT_FN(kRowHint, "dev.rows_drill", nullptr, L"addHint", AnyClass);
constexpr int kTagHint = 0x524F5748;  // 'ROWH'
bool g_hintWatched = false;
bool g_hintSeen = false;

sg::Verdict OnHintPre(const sg::Call& c) {
    static R::ParamOffset sText{L"InText"};
    const int32_t off = sText.Of(c.function);
    if (off >= 0 && c.locals && ue_wrap::ftext_utils::FTextToString(c.locals + off) == L"Krampus is here")
        g_hintSeen = true;
    return sg::Verdict::Run;
}

const uint8_t* At(void* obj, const wchar_t* name) {
    const int32_t off = obj ? R::FindPropertyOffset(R::ClassOf(obj), name) : -1;
    return off < 0 ? nullptr : static_cast<const uint8_t*>(obj) + off;
}

// What is wrong with the ground `player` stands on, or empty. Game thread.
std::string GroundFaultNow(void* player) {
    namespace TR = ue_wrap::trace;
    constexpr float kRadiusCm = 20.f, kDropCm = 150.f;
    ue_wrap::FVector at{};
    const float half = player ? E::GetActorCharacterHalfHeight(player) : 0.f;
    if (!(half > kRadiusCm) || !E::TryGetActorLocation(player, at)) return "the player's place did not read";
    TR::Hit hit;
    if (!TR::CapsuleDrop(player, at, kRadiusCm, half, kDropCm, nullptr, 0, &hit)) return "the floor could not be traced";
    if (!hit.blocked) return TU::Text("nothing under the player at z %.0f", at.Z);
    return SkyFault(player, {at.X, at.Y, at.Z + half});
}

}  // namespace

std::string SkyFault(void* asker, const ue_wrap::FVector& head) {
    namespace TR = ue_wrap::trace;
    constexpr float kSkyCm = 20000.f;
    constexpr uint8_t kStatic[1] = {0};  // EObjectTypeQuery: WorldStatic
    TR::Hit hit;
    void* past[16] = {};
    for (int n = 0; n < 16; ++n) {
        if (!TR::LineHitForObjects(asker, {head.X, head.Y, head.Z + kSkyCm}, head, kStatic, 1, past, n, &hit))
            return "the sky could not be traced";
        if (!hit.blocked || !hit.actor) return {};
        if (R::ClassNameOf(hit.actor).find(L"Landscape") != std::wstring::npos)
            return TU::Text("a head at z %.0f is under the landscape at z %.0f", head.Z, hit.point.Z);
        past[n] = hit.actor;
    }
    return "more than 16 things stand overhead";
}

std::string WatchingName(int n) { return "rows_watching" + std::to_string(n); }

void* Property(void* obj, const wchar_t* name) {
    const uint8_t* const at = At(obj, name);
    void* value = nullptr;
    if (at) std::memcpy(&value, at, sizeof(value));
    return value && R::IsLive(value) ? value : nullptr;
}

bool ReadBool(void* obj, const wchar_t* name, bool& out) {
    int32_t byte = -1;
    uint8_t mask = 0;
    if (!obj || !R::FindBoolProperty(R::ClassOf(obj), name, byte, mask) || byte < 0) return false;
    out = (static_cast<const uint8_t*>(obj)[byte] & mask) != 0;
    return true;
}

bool ReadInt(void* obj, const wchar_t* name, int32_t& out) {
    const uint8_t* const at = At(obj, name);
    if (at) std::memcpy(&out, at, sizeof(out));
    return at != nullptr;
}

bool ReadFloatAt(void* obj, const wchar_t* name, float& out) {
    const uint8_t* const at = At(obj, name);
    if (at) std::memcpy(&out, at, sizeof(out));
    return at != nullptr;
}

bool ReadHidden(void* actor, bool& out) { return ReadBool(actor, L"bHidden", out); }

float Health() {
    float value = -1.f;
    return ue_wrap::vitals::Read(ue_wrap::vitals::Field::Health, &value) ? value : -1.f;
}

int Events() {
    int32_t n = 0;
    return ue_wrap::active_events::EnsureResolved() && ue_wrap::active_events::ReadCount(n) ? n : -1;
}

uint32_t Count(const wchar_t* className) {
    uint32_t n = 0;
    OI::DrainAll();
    if (void* const cls = OI::ClassByName(className))
        OI::ForEachInstance(cls, [](void* ctx, void* obj, int32_t) {
            if (obj && R::IsLive(obj) && !R::NameStartsWith(R::NameOf(obj), L"Default__"))
                ++*static_cast<uint32_t*>(ctx);
        }, &n);
    return n;
}

bool MontagePlaying(void* actor) {
    CP::PlayingMontage playing{};
    void* const mesh = Property(actor, L"Mesh");
    return mesh && CP::ActiveMontage(mesh, playing);
}

bool VoicePlaying(void* actor, const wchar_t* component) {
    void* const audio = Property(actor, component);
    return audio && ue_wrap::engine::IsAudioComponentPlaying(audio);
}

void WatchKrampusHint() {
    if (!g_hintWatched) g_hintWatched = sg::WatchName(kRowHint, kTagHint, &OnHintPre, nullptr);
}
bool SawKrampusHint() { return g_hintSeen; }
void ForgetKrampusHint() { g_hintSeen = false; }

void* Me() { return coop::players::Registry::Get().Local(); }

bool Raise(const wchar_t* cls, const wchar_t* path, Body& out, void* (*of)(), float lift, float turn) {
    bool ok = false;
    TU::OnGT([&] {
        ue_wrap::FVector at{};
        if (!ST::PlaceAhead(of(), 1500.f, at, turn)) return;
        at.Z += lift;
        void* actor = nullptr;
        ok = ST::StandAt(cls, path, at, actor);
        if (actor) out.ref.Set(actor);
    });
    if (!ok) TU::Invalid("a %ls could not be stood with its element", cls);
    return ok;
}

// The creature moves, never a player.
bool BringTo(const Body& b, void* of, float dx) {
    ue_wrap::FVector at{};
    void* const actor = Live(b);
    return actor && of && E::TryGetActorLocation(of, at) &&
           E::SetActorLocation(actor, ue_wrap::FVector{at.X + dx, at.Y, at.Z});
}

bool Bring(const Body& b, float dx) { return BringTo(b, ST::Puppet(), dx); }

void Remove(const Body& b) {
    TU::OnGT([&] {
        if (void* const actor = Live(b)) E::DestroyActor(actor);
    });
}

// A player lying down takes no damage from addDamage (the game's own rule), and a punch of the step before may still
// have them down.
bool OnFeet() {
    return TU::Poll("this player on their feet", 60, [] {
        bool down = true, dead = true;
        return E::ReadMainPlayerRagdollState(Me(), down, dead) && !down && !dead;
    });
}

std::string GroundFault() {
    std::string fault = "the ground was never read";
    TU::Poll("this player to stand on the ground", 10, [&fault] {
        fault = GroundFaultNow(Me());
        return fault.empty();
    });
    return fault;
}

}  // namespace coop::dev::rows_drill::detail

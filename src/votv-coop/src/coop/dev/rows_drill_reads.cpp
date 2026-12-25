// coop/dev/rows_drill_reads.cpp -- what both halves of the creature rows' drill read in their own world. See
// coop/dev/rows_drill.h.

#include "rows_drill_internal.h"  // what the halves share (src-local)

#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/core/ftext_utils.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/creature_presenter.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/active_events.h"

#include <cstring>

namespace coop::dev::rows_drill::detail {
namespace {

namespace R  = ue_wrap::reflection;
namespace OI = ue_wrap::object_index;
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

}  // namespace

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

}  // namespace coop::dev::rows_drill::detail

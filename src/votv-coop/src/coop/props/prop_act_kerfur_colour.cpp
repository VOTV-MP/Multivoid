// coop/props/prop_act_kerfur_colour.cpp -- the colour of a coloured kerfur box and of the coloured Kerfus (family 44
// of prop_act's registry, state kind 22). See coop/props/prop_act_kerfur_colour.h.
//
// 0.9.0n prop_kerfurOmega_col_C keeps `hsv`. The apply of its colour picker calls intComs_applyColor, which writes it
// and paints the box (setColor), and a turn-on hands it to the creature. The older robot, p_kerfus_col_C,
// has the same picker, function and field, and paints itself in upd. A client's pick on a shared one is cancelled
// and asked (Apply::HostRun): the host runs the same function on its own, whose POST tells the state, so every
// peer's copy takes the host's `hsv` and paints itself. A press is a wanted state (Family::wanted): the newest pick
// wins, and two players' picks land in the order the host serves them.
//
// The coloured glowstick (prop_glowstick_col_C) has the same picker and field and paints itself in intComs_applyColor alone, so a
// copy takes the host's colour through that function. Its record keeps no colour: only the state carries it.

#include "coop/props/prop_act_kerfur_colour.h"

// The box's save record keeps the field too and is left to it: a box a player pockets and drops again reaches the
// others in that record, so a field given up to the state would leave those copies unpainted. Both carry the host's
// word. The Kerfus' record has no such field: the game forgets its colour in a pocket and in a save, and so do we.
// The shape is MTA's element colour: the server sets it and tells every player
// (CStaticFunctionDefinitions.cpp:6512), and a joiner gets it with the entity (CEntityAddPacket.cpp:472).


#include "prop_act_kit.h"  // co-located private header

#include "coop/dev/omega_red.h"  // [dev] red ask
#include "coop/element/element.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/props/prop_act_families.h"
#include "coop/props/prop_act_judge.h"
#include "coop/props/prop_act_request.h"
#include "coop/props/prop_act_state.h"

#include "ue_wrap/actors/kerfus.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/facts/function_row.h"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <optional>

namespace coop::prop_act_kerfur_colour {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace EL = coop::element;
namespace sg = ue_wrap::script_gate;
namespace RQ = coop::prop_act_request;
namespace PF = coop::prop_act_families;
using coop::prop_act_host::Tally;

// The picker's apply: an interface call, seen on every route.
UE_FACT_FN(kRowApply, "prop_act_kerfur_colour", L"prop_kerfurOmega_col_C", L"intComs_applyColor", Declared);
UE_FACT_FN(kRowApplyKerfus, "prop_act_kerfur_colour", L"p_kerfus_col_C", L"intComs_applyColor", Declared);
UE_FACT_FN(kRowApplyStick, "prop_act_kerfur_colour", L"prop_glowstick_col_C", L"intComs_applyColor", Declared);
constexpr int kTagApply = 0x504B4301;        // "PKC" 1
constexpr int kTagApplyKerfus = 0x504B4302;  // "PKC" 2
constexpr int kTagApplyStick = 0x504B4303;   // "PKC" 3

constexpr const wchar_t* kClasses[] = {L"prop_kerfurOmega_col_C", L"p_kerfus_col_C", L"prop_glowstick_col_C", nullptr};
constexpr uint8_t kColourBytes = 12;  // the verb's linear red, green and blue, and the state's hsv: three floats each
constexpr const char* kDead =
    "a client's pick of a kerfur's colour runs on its own copy only, unasked, and the copies diverge";

R::InstanceOffset s_hsv(L"hsv");

bool Within(float v, float top) { return std::isfinite(v) && v >= 0.0f && v <= top; }

// The three floats at the head of a verb or of a state's bytes.
void Three(const void* bytes, float (&out)[3]) { std::memcpy(out, bytes, sizeof(out)); }

// The pick's own function on `prop`, with a colour.
bool CallApply(void* prop, const float (&rgb)[3]) {
    ue_wrap::ParamFrame apply(R::FindDispatchFunctionCached(R::ClassOf(prop), L"intComs_applyColor"));
    return apply.valid() && apply.Set<ue_wrap::FLinearColor>(L"color", ue_wrap::FLinearColor{rgb[0], rgb[1], rgb[2], 1.0f}) &&
           ue_wrap::Call(prop, apply);
}

// The game's own HSVToRGB: hue in degrees.
void RgbOf(const float (&hsv)[3], float (&rgb)[3]) {
    for (int i = 0; i < 3; ++i) {
        const float k = std::fmod((i == 0 ? 5.0f : i == 1 ? 3.0f : 1.0f) + hsv[0] / 60.0f, 6.0f);
        const float dip = std::fmax(0.0f, std::fmin(std::fmin(k, 4.0f - k), 1.0f));
        rgb[i] = hsv[2] * (1.0f - hsv[1] * dip);
    }
}

void* g_painting = nullptr;   // CLIENT: the copy the host's colour is being put on: its own apply asks nothing

// ---- the state ----

bool Read(void* prop, uint8_t* buf, uint8_t& len) {
    const int32_t off = s_hsv.Of(prop);
    if (off < 0) return false;
    std::memcpy(buf, static_cast<const uint8_t*>(prop) + off, kColourBytes);
    len = kColourBytes;
    return true;
}

// CLIENT: the host's colour onto this copy, painted by its own graph: a box's setColor, a Kerfus' upd as its pick calls
// it. Live and joiner's alike.
bool Write(void* prop, const uint8_t* buf, uint8_t len, bool) {
    const int32_t off = len == kColourBytes ? s_hsv.Of(prop) : -1;
    if (off < 0) return false;
    std::memcpy(static_cast<uint8_t*>(prop) + off, buf, kColourBytes);
    if (coop::prop_act_kit::IsKind(prop, kClasses[2])) {
        float hsv[3], rgb[3];
        Three(buf, hsv);
        RgbOf(hsv, rgb);
        g_painting = prop;
        const bool ran = CallApply(prop, rgb);
        g_painting = nullptr;
        return ran;
    }
    if (ue_wrap::kerfus::IsKerfus(prop)) return ue_wrap::kerfus::RunUpd(prop, /*skipFace=*/false);
    ue_wrap::ParamFrame paint(R::FindDispatchFunctionCached(R::ClassOf(prop), L"setColor"));
    return paint.valid() && ue_wrap::Call(prop, paint);
}

// Hue 0..360, saturation and value 0..1, all finite.
bool Valid(const uint8_t* buf, uint8_t len) {
    if (len != kColourBytes) return false;
    float hsv[3];
    Three(buf, hsv);
    return Within(hsv[0], 360.0f) && Within(hsv[1], 1.0f) && Within(hsv[2], 1.0f);
}

// ---- the client's half ----

sg::Verdict PreApply(const sg::Call& c) {
    N::Session* const s = RQ::internal::LinkedSession();
    if (!s || s->role() != N::Role::Client || !c.object || !c.function || !c.locals ||
        c.object == g_painting)
        return sg::Verdict::Run;
    EL::ElementId eid = EL::kInvalidId;
    if (!PF::SharedTarget(c.object, EL::ElementType::Prop, eid)) return sg::Verdict::Run;  // the client's own
    static R::ParamOffset s_color(L"color");
    const int32_t off = s_color.Of(c.function);
    if (off < 0 || coop::dev::omega_red::AskOff()) return sg::Verdict::Run;  // the red: the pick paints here, unasked
    RQ::Pending p;
    p.eid = eid;
    p.row = RQ::kFamily;
    p.target.Set(c.object);
    std::memcpy(p.verb, c.locals + off, kColourBytes);  // the colour's R, G and B
    RQ::Ask(p, N::PropActFamily::KerfurColour);
    return sg::Verdict::Cancel;
}

// HOST: the colour was applied, by the host's own pick or a client's: its state is told when it moved.
void PostApply(const sg::Call& c) {
    N::Session* const s = RQ::internal::LinkedSession();
    if (s && s->role() == N::Role::Host && c.object) coop::prop_act_state::Changed(c.object);
}

// ---- the host's half ----

std::optional<Tally> Judge(N::Session&, uint8_t slot, const N::PropActRequestPayload& req, void* box) {
    float rgb[3];
    Three(req.verb, rgb);
    for (const float part : rgb)
        if (!Within(part, 1.0f)) return Tally::FitFamilyArg;
    for (size_t i = kColourBytes; i < sizeof(req.verb); ++i)
        if (req.verb[i] != 0) return Tally::FitFamilyArg;
    if (s_hsv.Of(box) < 0) return Tally::FitFamilyUnread;
    if (!coop::prop_act_judge::TakeBudget(static_cast<uint8_t>(N::PropActFamily::KerfurColour), slot))
        return Tally::FitFamilyBudget;
    return std::nullopt;
}

// The pick on the host's own, as the asker's apply would have run it; the POST tells the state.
bool ApplyHostRun(N::Session&, uint8_t slot, const N::PropActRequestPayload& req, void* box) {
    float rgb[3];
    Three(req.verb, rgb);
    if (!CallApply(box, rgb)) return false;
    UE_LOGI("prop_act: slot %u's colour of a kerfur ran on the host (%.3f %.3f %.3f)", static_cast<unsigned>(slot),
            rgb[0], rgb[1], rgb[2]);
    return true;
}

// ---- the registry's entry ----

const PF::WatchDef kWatches[] = {
    {kRowApply, kTagApply, &PreApply, "colour pick", kDead, &PostApply},
    {kRowApplyKerfus, kTagApplyKerfus, &PreApply, "colour pick", kDead, &PostApply},
    {kRowApplyStick, kTagApplyStick, &PreApply, "colour pick", kDead, &PostApply},
};

const PF::Family kFamily = {
    .id = static_cast<uint8_t>(N::PropActFamily::KerfurColour),
    .name = "kerfur colour",
    .target = EL::ElementType::Prop,
    .apply = PF::Apply::HostRun,
    .watches = kWatches,
    .watchCount = sizeof(kWatches) / sizeof(kWatches[0]),
    .judge = &Judge,
    .budget = {4.0f, 1.0f},
    .applyHostRun = &ApplyHostRun,
    .reachUU = 400.0f,
    .wanted = true,
    .stateKind = kStateKind,
    .stateClasses = kClasses,
    .read = &Read,
    .write = &Write,
    .valid = &Valid,
};
const PF::Registrar kRegister(kFamily);

}  // namespace
}  // namespace coop::prop_act_kerfur_colour

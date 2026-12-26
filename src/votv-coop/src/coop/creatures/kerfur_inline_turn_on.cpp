// coop/creatures/kerfur_inline_turn_on.cpp -- see coop/creatures/kerfur_inline_turn_on.h.

#include "coop/creatures/kerfur_inline_turn_on.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/player/players_registry.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/facts/function_row.h"

#include <cstring>

namespace coop::kerfur_inline_turn_on {
namespace {

namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;

// Each class declares its own body, so a child's call fires its own watch alone.
UE_FACT_FN(kRowColAction, "kerfur_convert", L"prop_kerfurOmega_col_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowGamerAction, "kerfur_convert", L"prop_kerfurOmega_col_gamer_C", L"actionOptionIndex", Declared);

// The watches are armed by names before the classes need be loaded, so the offsets are read at the call.
R::ParamOffset g_action{L"action"};
R::ParamOffset g_player{L"player"};

template <class T>
bool ReadParam(R::ParamOffset& offset, const sg::Call& c, T& out) {
    const int32_t o = offset.Of(c.function);
    if (o < 0 || !c.locals) return false;
    std::memcpy(&out, c.locals + o, sizeof(T));
    return true;
}

bool RedArm() {
    static const bool off = coop::config::ResolveFlag(::coop::config_registry::rows::kerfur_inline_off);
    return off;
}

}  // namespace

bool Watch(int tag, sg::PreFn pre, sg::PostFn post) {
    const bool col = sg::WatchName(kRowColAction, tag, pre, post);
    const bool gamer = sg::WatchName(kRowGamerAction, tag, pre, post);
    return col && gamer;
}

Reading Read(const sg::Call& c) {
    if (RedArm()) return {Kind::OtherAction, false};
    uint8_t action = 0;
    if (!ReadParam(g_action, c, action)) return {Kind::Unreadable, false};
    if (action != kAction) return {Kind::OtherAction, false};
    void* player = nullptr;
    const bool own = ReadParam(g_player, c, player) && player && player == coop::players::Registry::Get().Local();
    return {Kind::TurnOn, own};
}

}  // namespace coop::kerfur_inline_turn_on

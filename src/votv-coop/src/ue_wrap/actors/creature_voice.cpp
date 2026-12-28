// ue_wrap/actors/creature_voice.cpp -- see ue_wrap/actors/creature_voice.h.

#include "ue_wrap/actors/creature_voice.h"

#include "ue_wrap/core/kismet_timer.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"

#include <random>

namespace ue_wrap::creature_voice {
namespace {

// A wait of `lo` to `hi` seconds, as the graphs roll it.
float Wait(float lo, float hi) {
    static std::minstd_rand s_rng{std::random_device{}()};
    return std::uniform_real_distribution<float>(lo, hi)(s_rng);
}

bool Arm(void* creature, const wchar_t* event, float seconds, bool looping, bool& said) {
    if (!creature || !reflection::IsLive(creature)) return false;
    if (kismet_timer::Set(creature, event, seconds, looping)) return true;
    if (!said) {
        said = true;
        UE_LOGW("creature_voice: the %ls timer was not armed -- that copy stays silent", event);
    }
    return false;
}

}  // namespace

bool ArmGrayHum(void* gray) {
    static bool s_said = false;
    return Arm(gray, L"sound", Wait(5.f, 10.f), true, s_said);
}

bool ArmBallChatter(void* ball) {
    static bool s_said = false;
    return Arm(ball, L"goTalk", Wait(15.f, 30.f), false, s_said);
}

}  // namespace ue_wrap::creature_voice

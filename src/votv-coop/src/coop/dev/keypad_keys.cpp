// coop/dev/keypad_keys.cpp -- see coop/dev/keypad_keys.h.

#include "coop/dev/keypad_keys.h"

#include "ue_wrap/devices/passwordlock.h"

namespace coop::dev::keypad_keys {

namespace PL = ue_wrap::passwordlock;

bool Typeable(const std::wstring& code) {
    if (code.empty()) return false;
    for (wchar_t c : code)
        if (c < L'0' || c > L'9') return false;
    return true;
}

void TypeDigits(void* lock, void* player, const std::wstring& digits, bool numpad) {
    static const wchar_t* const kNumPad[10] = {L"NumPadZero", L"NumPadOne", L"NumPadTwo", L"NumPadThree",
                                               L"NumPadFour", L"NumPadFive", L"NumPadSix", L"NumPadSeven",
                                               L"NumPadEight", L"NumPadNine"};
    for (wchar_t c : digits) {
        if (c < L'0' || c > L'9') continue;
        if (numpad) PL::CallPlayerAnykey(lock, kNumPad[c - L'0'], true);
        else PL::CallPressKey(lock, player, static_cast<int32_t>(c - L'0'));
    }
}

void TypeAccept(void* lock, const std::wstring& code) {
    TypeDigits(lock, nullptr, code, true);
    if (code.size() < 5) PL::CallPlayerAnykey(lock, L"Add", true);
}

}  // namespace coop::dev::keypad_keys

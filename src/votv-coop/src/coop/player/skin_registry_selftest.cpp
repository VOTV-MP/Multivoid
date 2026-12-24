// coop/player/skin_registry_selftest.cpp -- the boot selftest of the shipped skin table. A shipped number crosses the
// wire to peers that may run another mod version, so every number that exists is pinned here to its name: a row moved,
// renamed or reused fails, and a new row is added to the pins with its number.

#include "coop/player/skin_registry.h"

#include "ue_wrap/core/log.h"

#include <iterator>
#include <mutex>
#include <string>

namespace coop::skins {
namespace {

struct Pin { uint8_t number; const char* name; };
constexpr Pin kPins[] = {
    {1, "dr_kel"},           {2, "kerfur_omega"},         {3, "kerfur_omega_h"},      {4, "kerfur_omega_m"},
    {5, "kerfur_omega_nc"},  {6, "kerfur_maid"},          {7, "kerfur_ariral"},       {8, "kerfur_ariral_suit"},
    {9, "kerfur_keljoy"},    {10, "kerfur_mannequin"},    {11, "skerfuro"},           {12, "scrappy_keith"},
    {13, "kerfur_antibreather"}, {14, "kerfur_argplush"}, {15, "kerfur_alien"},       {16, "kerfur_fleshly"},
    {17, "kerfur_skeleton"}, {18, "kerfur_vargskeleton"}, {19, "kerfur_maxwell"},     {20, "kerfur_erie"},
    {21, "kerfur_erie_v4"},  {22, "kerfur_igetis"},       {23, "kerfur_monique"},     {24, "kerfur_krampus"},
    {25, "kerfur_mynet"},    {26, "kerfur_furfur"},       {27, "walter_v1sc"},        {28, "sci_v1sc"},
    {29, "rvi_scientist_v1sc"}, {30, "luther_v1sc"},
};

}  // namespace

bool RunSelftest() {
    static std::once_flag once;
    static bool verdict = false;
    std::call_once(once, [] {
        int total = 0, pass = 0;
        std::string firstFail;
        const auto expect = [&](bool ok, const std::string& what) {
            ++total;
            if (ok) ++pass;
            else if (firstFail.empty()) firstFail = what;
        };
        for (const Pin& pin : kPins) {
            const char* name = ShippedName(pin.number);
            expect(ShippedNumber(pin.name) == pin.number && name && std::string(name) == pin.name,
                   std::string("the pinned number of ") + pin.name);
        }
        expect(ShippedSkins().size() == std::size(kPins), "a shipped row without a pin");
        expect(ShippedNumber("") == 0 && ShippedNumber("hl_einstein_v1sc") == 0, "a name that is not shipped");
        expect(ShippedName(0) == nullptr, "number 0");
        expect(ShippedName(static_cast<uint8_t>(std::size(kPins) + 1)) == nullptr, "the next number not yet given");
        expect(ShippedName(255) == nullptr, "number 255");
        verdict = firstFail.empty();
        if (verdict) UE_LOGI("skin_registry selftest: %d/%d PASS", pass, total);
        else UE_LOGE("skin_registry selftest FAIL: %s (%d of %d passed)", firstFail.c_str(), pass, total);
    });
    return verdict;
}

}  // namespace coop::skins

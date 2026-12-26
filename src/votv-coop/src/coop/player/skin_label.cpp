// coop/player/skin_label.cpp -- see coop/player/skin_label.h.

#include "coop/player/skin_label.h"

#include "coop/net/skin_record.h"
#include "coop/player/file_skin_source.h"
#include "coop/player/skin_registry.h"
#include "l10n/l10n.h"
#include "l10n/mark.h"
#include "ue_wrap/core/log.h"

#include <algorithm>
#include <cctype>
#include <mutex>
#include <set>

namespace coop::skin_label {
namespace {

struct Label {
    const char* skin;
    const char* msgid;
};

// The bodies of the game itself. A skin with no line here is a pak's.
constexpr Label kGameSkins[] = {
    {"dr_kel",              L10N_MARK_C("skin", "Dr. Kel")},
    {"kerfur_omega",        L10N_MARK_C("skin", "Omega (blue)")},
    {"kerfur_omega_h",      L10N_MARK_C("skin", "Omega (red)")},
    {"kerfur_omega_m",      L10N_MARK_C("skin", "Omega (pink)")},
    {"kerfur_omega_nc",     L10N_MARK_C("skin", "Omega (no color)")},
    {"kerfur_maid",         L10N_MARK_C("skin", "Maid")},
    {"kerfur_ariral",       L10N_MARK_C("skin", "Ariral")},
    {"kerfur_ariral_suit",  L10N_MARK_C("skin", "Ariral (suit)")},
    {"kerfur_keljoy",       L10N_MARK_C("skin", "Keljoy")},
    {"kerfur_mannequin",    L10N_MARK_C("skin", "Mannequin")},
    {"skerfuro",            L10N_MARK_C("skin", "Skerfuro")},
    {"scrappy_keith",       L10N_MARK_C("skin", "Scrappy Keith")},
    {"kerfur_antibreather", L10N_MARK_C("skin", "Antibreather")},
    {"kerfur_argplush",     L10N_MARK_C("skin", "ARG plush")},
    {"kerfur_alien",        L10N_MARK_C("skin", "Alien")},
    {"kerfur_fleshly",      L10N_MARK_C("skin", "Fleshly")},
    {"kerfur_skeleton",     L10N_MARK_C("skin", "Skeleton")},
    {"kerfur_vargskeleton", L10N_MARK_C("skin", "Varg skeleton")},
    {"kerfur_maxwell",      L10N_MARK_C("skin", "Maxwell")},
    {"kerfur_erie",         L10N_MARK_C("skin", "Erie")},
    {"kerfur_erie_v4",      L10N_MARK_C("skin", "Erie v4")},
    {"kerfur_igetis",       L10N_MARK_C("skin", "Igetis")},
    {"kerfur_monique",      L10N_MARK_C("skin", "Monique")},
    {"kerfur_krampus",      L10N_MARK_C("skin", "Krampus")},
    {"kerfur_mynet",        L10N_MARK_C("skin", "Mynet")},
    {"kerfur_furfur",       L10N_MARK_C("skin", "Furfur")},
};

const Label* Find(const std::string& skin) {
    for (const Label& l : kGameSkins)
        if (skin == l.skin) return &l;
    return nullptr;
}

// Whether a label still shows its id's marks: an underscore, or the game's creature prefix.
bool ReadsAsId(const std::string& label) {
    std::string low = label;
    std::transform(low.begin(), low.end(), low.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return low.find('_') != std::string::npos || low.rfind("kerfur", 0) == 0;
}

}  // namespace

std::string Of(const std::string& skin) {
    if (skin == coop::net::kSkinOwnWorn) return l10n::Tc("skin", "their own skin");
    if (coop::skins::IsBuiltSkin(skin)) {
        // A name of the file form is this player's own pick; a server's skin goes by its own form of name.
        const bool file = coop::skins::IsFileSkin(skin);
        const std::string title = file ? coop::file_skins::TitleOf(skin) : coop::file_skins::RowTitle(skin);
        if (!title.empty()) return title;
        return file ? std::string(l10n::Tc("skin", "Own skin")) : std::string(l10n::Tc("skin", "their own skin"));
    }
    const Label* const l = Find(skin);
    return l ? std::string(l10n::Tc("skin", l->msgid)) : skin;
}

const char* HeadingOf(coop::skins::Group group) {
    if (group == coop::skins::Group::Game) return l10n::T("From the game");
    return group == coop::skins::Group::Scientists ? l10n::T("Scientists") : l10n::T("Your skins");
}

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
        std::set<std::string> seen;
        for (const coop::skins::ShippedSkin& s : coop::skins::ShippedSkins()) {
            const std::string name = s.name;
            const std::string label = Of(name);
            if (!s.builtinPath && name != coop::skins::kNativeSkinName) {
                expect(label == name, name + " comes from a pak and keeps its own name");
                continue;
            }
            expect(Find(name) != nullptr, name + " is the game's own and has no name");
            expect(!ReadsAsId(label), name + " reads as its id");
            expect(seen.insert(label).second, name + " reads the same as another skin");
        }
        for (const char* const pak : {"hl_einstein_v2sc", "kerfur_of_mine"})
            expect(Of(pak) == pak, std::string(pak) + " comes back unchanged");
        const std::string file = "file-" + std::string(40, '0');  // no file's: no title to give
        expect(Of(file) != file && !Of(file).empty(), "a skin file of no known title is not read by its name");
        const std::string host = "host-" + std::string(40, '0');  // no row names it
        expect(Of(host) == l10n::Tc("skin", "their own skin"), "a server's skin of no row reads as their own");

        verdict = firstFail.empty();
        if (verdict) UE_LOGI("skin_label selftest: %d/%d PASS", pass, total);
        else UE_LOGE("skin_label selftest FAIL: %s (%d of %d passed)", firstFail.c_str(), pass, total);
    });
    return verdict;
}

}  // namespace coop::skin_label

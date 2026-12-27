// coop/dev/data_place_drill_launch.cpp -- the arms that are launches of one run, over one record and one scratch
// folder. See coop/dev/data_place_drill.h.

#include "data_place_drill_detail.h"

#include "drill_turns.h"  // the verdict (src-local)

#include "coop/mod_data/data_place.h"
#include "coop/net/end_reason.h"
#include "coop/net/peer_identity.h"
#include "coop/player/roster.h"
#include "coop/session/host_start.h"
#include "coop/session/host_state.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ui/data_place_dialogs.h"
#include "ui/data_place_window.h"
#include "ui/native_dialog.h"
#include "ue_wrap/core/log.h"

#include <cstring>
#include <fstream>
#include <iterator>
#include <set>
#include <string>
#include <system_error>

namespace coop::dev::data_place_drill::detail {
namespace {

namespace DP = coop::data_place;
namespace ND = ui::native_dialog;
namespace fs = std::filesystem;
namespace TU = coop::dev::drill_turns;

constexpr DWORD kShotHoldMs = 2500;   // the rig's capture of a `rig: SHOT` line

// Where the run orders the player's files to.
std::wstring Target(const fs::path& root) { return (root / L"moved" / L"multivoid").wstring(); }

// The player's id as the first launch wrote it.
std::string KeptGuid(const fs::path& root) {
    std::ifstream in(root / L"guid.txt", std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

// Why the start does not stand on the moved folder as the same player, empty when it does. Game thread.
std::string AtTargetFault(const fs::path& root) {
    const DP::State& state = DP::Now();
    if (state.personal != Target(root) || state.trouble != coop::data_place::Trouble::None)
        return "the start does not stand on the ordered folder";
    const std::string guid = KeptGuid(root);
    if (guid.empty() || coop::net::peer_identity::LocalGuid() != guid) return "the player's key is not the one that moved";
    return {};
}

bool Contains(const std::wstring& text, const std::wstring& part) { return text.find(part) != std::wstring::npos; }

std::wstring Translated(const char* msgid) { return coop::text::FromUtf8Lossy(l10n::T(msgid)); }

std::wstring Body() {
    std::wstring body;
    for (const std::string& line : ND::BodyTexts()) body += coop::text::FromUtf8Lossy(line.c_str()) + L"\n";
    return body;
}

// Waits for the dialog of the folder that is away to be the one shown. A dialog the boot opened before it (the settings
// check's) is answered by its Back.
bool LostUp() {
    for (int earlier = 0; earlier < 3; ++earlier) {
        if (!SK::WaitFor("the dialog of the folder that is away", 60, [] {
                return ND::IsOpen(ui::data_place_dialogs::kLostTag) && ND::IsShown() && ND::TakesClicks();
            }))
            return false;
        bool lost = false;
        SK::OnGame([&] {
            lost = Contains(Body(), Translated("Until then you cannot host or join: without these files you have another "
                                               "player key, and as a host you would have no ban list. Single player works as usual."));
        });
        if (lost) return true;
        if (!SK::PressWidget("the earlier dialog's Back", [] { return ND::ButtonWidget(ND::Role::Back); }) ||
            !SK::MenuTicked())
            return false;
    }
    TU::Invalid("the dialog of the folder that is away never came to the front");
    return false;
}

// Why a host would not be refused as the player's files being away, empty when it is. Game thread.
std::string RefusalFault() {
    if (coop::host_state::SubstrateRefusal().code != coop::net::EndReason::FilesAway)
        return "a session start is not refused with the player's files away";
    return {};
}

// The mod folder's moved- folders by name.
std::set<std::string> MovedSets() {
    std::set<std::string> sets;
    std::error_code ec;
    for (fs::directory_iterator it(fs::path(DP::ModFolder()), ec), end; !ec && it != end; it.increment(ec))
        if (const std::wstring name = it->path().filename().wstring(); name.rfind(L"moved-", 0) == 0)
            sets.insert(coop::text::ToUtf8Exact(name));
    return sets;
}

}  // namespace

bool Move(const fs::path& root) {
    TU::StepIs("move-order");
    const std::wstring typed = (root / L"moved").wstring();
    if (!OpenSettings() || !OpenWindow(kFiles) || !Order(typed, Target(root)) || !WindowGone() || !SK::MenuTicked())
        return false;
    if (!Check([&] {
            const auto ordered = DP::Pending().personal;
            if (!ordered || *ordered != Target(root)) return std::string("the record does not hold the ordered folder");
            const std::string guid = coop::net::peer_identity::LocalGuid();
            std::ofstream out(root / L"guid.txt", std::ios::binary | std::ios::trunc);
            out << guid;
            out.flush();
            std::ofstream sets(root / L"sets.txt", std::ios::binary | std::ios::trunc);
            for (const std::string& set : MovedSets()) sets << set << "\n";
            return guid.empty() || !out.good() ? std::string("the player's id could not be kept") : std::string();
        }))
        return false;
    TU::StepPassed();
    return true;
}

bool Moved(const fs::path& root) {
    TU::StepIs("moved");
    if (!Check([&] {
            if (std::string fault = AtTargetFault(root); !fault.empty()) return fault;
            if (DP::Now().left != DP::ModFolder()) return std::string("the start does not say which folder was left");
            std::error_code ec;
            const fs::path target = Target(root);
            if (!fs::exists(target / L"multivoid.ini", ec) || !fs::exists(target / L"multivoid_identity.key", ec))
                return std::string("the new folder lacks the settings or the key");
            std::ifstream in(root / L"sets.txt", std::ios::binary);
            std::set<std::string> before;
            for (std::string line; std::getline(in, line);) before.insert(line);
            for (const std::string& set : MovedSets())
                if (!before.count(set)) return std::string();
            return std::string("the old folder holds no moved- folder of this start");
        }))
        return false;
    TU::StepPassed();

    TU::StepIs("moved-row");
    if (!OpenSettings() || !Check([&] {
            const std::wstring value = RowValue(kFiles);
            if (value.size() < 9 || value.compare(value.size() - 9, 9, L"multivoid") != 0 || value == Translated("mod folder"))
                return std::string("the row does not say the new folder");
            if (!Contains(Description(kFiles), Said("Moved at this start from %s", DP::ModFolder())))
                return std::string("the row does not say the folder the files left");
            return std::string();
        }))
        return false;
    TU::StepPassed();
    return true;
}

bool Lost(const fs::path& root) {
    TU::StepIs("lost-dialog");
    if (!LostUp()) return false;
    if (!Check([&] {
            const DP::State& state = DP::Now();
            if (!state.personal.empty() || state.trouble != coop::data_place::Trouble::OutOfReach)
                return std::string("the start does not hold the folder to be out of reach");
            const std::wstring body = Body();
            if (!Contains(body, Target(root))) return std::string("the dialog does not name the folder");
            if (!Contains(body, Translated("Put the folder back and restart the game.")))
                return std::string("the dialog does not say to put the folder back");
            if (!Contains(body, Translated("In the mod folder everything starts empty: key, settings, bans, guests' "
                                           "inventories.")))
                return std::string("the dialog does not warn what the mod folder starts with");
            return std::string();
        }))
        return false;
    const char* const locale = l10n::ActiveLocale();
    SK::Shot(std::string("dp-") + (locale[0] ? locale : "en") + "-lost", kShotHoldMs);
    if (!SK::Answer(ND::Role::Back, "Close") || !SK::MenuTicked()) return false;
    if (!Check([] {
            return ND::IsOpen(ui::data_place_dialogs::kLostTag) ? std::string("the closed dialog came back by itself")
                                                                : std::string();
        }))
        return false;
    TU::StepPassed();

    TU::StepIs("refused");
    if (!Check(&RefusalFault)) return false;
    if (!Check([] {
            return coop::host_start::PreArmRefusal(true, false).code == coop::net::EndReason::FilesAway
                       ? std::string()
                       : std::string("the Host window's own question is not refused");
        }))
        return false;
    if (!LostUp() || !SK::Answer(ND::Role::Back, "Close")) return false;
    TU::StepPassed();
    return true;
}

bool LostWorld(const fs::path&) {
    TU::StepIs("single-player");
    if (!Check([] {
            coop::roster::Refresh();
            coop::roster::Snapshot snap;
            coop::roster::GetSnapshot(snap);
            if (snap.inSession) return std::string("a session stands with the player's files away");
            return RefusalFault();
        }))
        return false;
    TU::StepPassed();
    return true;
}

bool Back(const fs::path& root) {
    TU::StepIs("back");
    if (!SK::MenuTicked() || !Check([&] {
            if (std::string fault = AtTargetFault(root); !fault.empty()) return fault;
            return ND::IsOpen(ui::data_place_dialogs::kLostTag) ? std::string("the folder is back and the dialog shows")
                                                                : std::string();
        }))
        return false;
    TU::StepPassed();
    return true;
}

}  // namespace coop::dev::data_place_drill::detail

// ui/rights_seal_dialog.cpp -- see ui/rights_seal_dialog.h.

#include "ui/rights_seal_dialog.h"

#include "coop/permissions/permission_files.h"
#include "coop/permissions/permission_host.h"
#include "coop/player_data/data_home.h"
#include "coop/server_profile/server_profile.h"
#include "coop/session/session_manager.h"
#include "l10n/l10n.h"
#include "ue_wrap/core/log.h"
#include "ui/native_dialog.h"

#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace ui::rights_seal_dialog {
namespace {

namespace ND = ui::native_dialog;

const std::string kTag = "rights_seal";

}  // namespace

void AskIfSealed(std::function<void()> onTaken) {
    if (ND::IsOpen(kTag)) return;
    const std::string id = coop::server_profile::IdForHosting(coop::session_manager::Nickname()).id;
    const std::wstring dir = coop::server_profile::ServerDir(id);
    if (dir.empty()) return;
    const coop::home_seal::Rule rule =
        coop::data_home::SealRuleOf(coop::data_home::ServerUnit(std::wstring(id.begin(), id.end())));
    if (!coop::permissions::AsksForSeal(dir, rule)) return;
    UE_LOGI("rights_seal: the question opens (seal: %s)",
            coop::home_seal::Word(coop::home_seal::Read(dir, rule.mine)));

    ND::Spec spec;
    spec.tag = kTag;
    spec.title = l10n::T("Server rights");
    const char* const question = l10n::T("The rights of server %s were made on another PC.");
    std::vector<char> line(std::strlen(question) + id.size() + 64);
    l10n::Fmt(line.data(), line.size(), question, id.c_str());
    spec.body.push_back({line.data(), ND::Tone::Body});
    spec.body.push_back({l10n::T("Until you use them, only you may run commands. Bans and mutes stay in force."),
                         ND::Tone::Detail});
    ND::Button later;
    later.label = l10n::T("Not now");
    later.role = ND::Role::Back;
    spec.buttons.push_back(std::move(later));
    ND::Button use;
    use.label = l10n::T("Use them");
    use.role = ND::Role::Confirm;
    use.onClick = [dir, rule] { coop::permissions::host::UseSealedRights(dir, rule); };
    spec.buttons.push_back(std::move(use));
    spec.enterAnswers = false;  // Enter must not take another PC's rights
    spec.onDropped = [onTaken = std::move(onTaken)](ND::Dropped why) {
        if (why == ND::Dropped::Taken && onTaken) onTaken();
    };
    ND::Open(std::move(spec));
}

}  // namespace ui::rights_seal_dialog

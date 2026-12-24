// ui/rights_seal_dialog.cpp -- see ui/rights_seal_dialog.h.

#include "ui/rights_seal_dialog.h"

#include "coop/permissions/permission_files.h"
#include "coop/permissions/permission_host.h"
#include "coop/player_data/data_home.h"
#include "coop/server_profile/server_profile.h"
#include "coop/session/session_manager.h"
#include "coop/text/utf8_codec.h"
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

// `text` with its %s filled.
std::string Fill(const char* text, const std::string& value) {
    std::vector<char> out(std::strlen(text) + value.size() + 64);
    if (l10n::Fmt(out.data(), out.size(), text, value.c_str()) < 0) return text;
    return out.data();
}

// "Use them" could not be written: the rights stay as they were, and that is said.
void Unsaved(const std::wstring& dir) {
    ND::Spec spec;
    spec.tag = "rights_seal_unsaved";
    spec.title = l10n::T("Server rights");
    spec.body.push_back({Fill(l10n::T("Multivoid could not write to %s, so the rights are still not used."),
                              coop::text::ToUtf8(dir)), ND::Tone::Body});
    ND::Button ok;
    ok.label = l10n::Tc("hud", "OK");
    ok.role = ND::Role::Back;
    spec.buttons.push_back(std::move(ok));
    ND::Open(std::move(spec));
}

// The question about the server `id` in `dir`, when it is owed. `shut`: none of that server's rights are in
// force now, which is so before a session and in one that found them sealed out at its start.
void Ask(const std::string& id, const std::wstring& dir, const coop::home_seal::Rule& rule, bool shut,
         std::function<void()> onTaken) {
    if (ND::IsOpen(kTag) || dir.empty() || !coop::permissions::AsksForSeal(dir, rule)) return;
    const coop::home_seal::Seal seal = coop::home_seal::Read(dir, rule.mine);
    UE_LOGI("rights_seal: the question opens (seal: %s)", coop::home_seal::Word(seal));

    ND::Spec spec;
    spec.tag = kTag;
    spec.title = l10n::T("Server rights");
    const char* const question = seal == coop::home_seal::Seal::Foreign
        ? l10n::T("The rights of server %s were made on another PC.")
        : l10n::T("The mod cannot tell whether the rights of server %s were made on this PC.");
    spec.body.push_back({Fill(question, id), ND::Tone::Body});
    spec.body.push_back(
        {shut ? l10n::T("Until you use them, only you may run commands. Bans and mutes stay in force.")
              : l10n::T("Until you use them, the rights stay as they were last read. Bans and mutes stay in force."),
         ND::Tone::Detail});
    ND::Button later;
    later.label = l10n::T("Not now");
    later.role = ND::Role::Back;
    spec.buttons.push_back(std::move(later));
    ND::Button use;
    use.label = l10n::T("Use them");
    use.role = ND::Role::Confirm;
    use.onClick = [dir, rule] {
        if (!coop::permissions::host::UseSealedRights(dir, rule)) Unsaved(dir);
    };
    spec.buttons.push_back(std::move(use));
    spec.enterAnswers = false;  // Enter must not take another PC's rights
    spec.onDropped = [onTaken = std::move(onTaken)](ND::Dropped why) {
        if (why == ND::Dropped::Taken && onTaken) onTaken();
    };
    ND::Open(std::move(spec));
}

}  // namespace

void AskIfSealed(std::function<void()> onTaken) {
    const std::string id = coop::server_profile::IdForHosting(coop::session_manager::Nickname()).id;
    Ask(id, coop::server_profile::ServerDir(id),
        coop::data_home::SealRuleOf(coop::data_home::ServerUnit(std::wstring(id.begin(), id.end()))), true,
        std::move(onTaken));
}

void AskIfHostedSealed() {
    const coop::permissions::host::Hosting hosted = coop::permissions::host::HostedStore();
    Ask(hosted.serverId, hosted.serverDir, hosted.seal,
        coop::permissions::host::StoreSealed() != coop::permissions::host::Sealed::No, {});
}

}  // namespace ui::rights_seal_dialog

// coop/server_profile/chat_choice.cpp -- see coop/server_profile/chat_choice.h.

#include "coop/server_profile/chat_choice.h"

#include "coop/comms/chat_sync.h"
#include "coop/comms/chat_table.h"
#include "coop/config/config.h"
#include "coop/server_profile/server_profile.h"
#include "coop/session/host_state.h"  // host_notice::Say
#include "coop/session/session_manager.h"
#include "l10n/l10n.h"
#include "ue_wrap/core/log.h"

#include <mutex>

namespace coop::chat_choice {

using coop::chat_channels::Preset;
using coop::chat_channels::Refusal;
using coop::chat_channels::Table;
namespace file = coop::chat_channels_file;

namespace {

// Set on the thread that starts a session, read on the game thread.
std::mutex g_mu;
std::wstring g_sessionDir;

std::wstring SessionDir() {
    std::lock_guard<std::mutex> lk(g_mu);
    return g_sessionDir;
}

void ForgetSessionDir() {
    std::lock_guard<std::mutex> lk(g_mu);
    g_sessionDir.clear();
}

bool Hosting() { return coop::config::SessionLayerSide() == coop::config::SessionSide::Host; }

}  // namespace

Table LoadAtHostStart(const std::wstring& serverDir) {
    static const bool followed = [] {
        coop::chat_table::SubscribeReset(&ForgetSessionDir);
        return true;
    }();
    (void)followed;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        g_sessionDir = serverDir;
    }
    return file::LoadAtHostStart(serverDir);
}

std::wstring Folder() {
    if (Hosting()) return SessionDir();
    return coop::server_profile::ServerDir(
        coop::server_profile::IdForHosting(coop::session_manager::Nickname()).id);
}

file::Stored Read() {
    const file::ReadResult read = file::Read(Folder());
    // Said once for each fault: the page asks again at every fill.
    static std::string said;
    if (read.outcome == file::Outcome::Refused && read.why != said) {
        said = read.why;
        UE_LOGW("chat_choice: chat.json refused at row %d: %s -- read as one channel for everyone", read.row,
                read.why.c_str());
    }
    return read.stored;
}

bool Write(const file::Stored& stored) {
    Refusal refusal;
    if (stored.own) refusal = coop::chat_channels::Check(*stored.own);
    if (!refusal.ok() || (stored.preset == Preset::Own && !stored.own)) {
        UE_LOGE("chat_choice: a choice the check refuses (row %d: %s) is not written", refusal.row,
                coop::chat_channels::Describe(refusal.why));
        return false;
    }
    const bool hosting = Hosting();
    // Before a first hosting there is no folder, so it is made the way hosting makes it.
    const std::wstring dir =
        hosting ? SessionDir() : coop::server_profile::EnsureHosted(coop::session_manager::Nickname());
    file::KeepRefused(dir);   // what the host wrote by hand is not lost to the choice that replaces it
    const bool written = file::Write(dir, stored);
    if (hosting) {
        coop::chat_table::SetHost(file::RowsFor(stored));
        coop::chat_sync::BroadcastTable();
    }
    if (!written) coop::host_notice::Say(l10n::T("The chat's channels could not be saved."));
    return written;
}

}  // namespace coop::chat_choice

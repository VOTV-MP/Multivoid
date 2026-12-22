// coop/save/save_receive.cpp -- the client's end of the Save stream: the Save type's sink (the net thread admits, the
// bulk worker stages, the game thread writes the slot), the client state the join loop polls, this instance's slot
// name and the boot sweep of crash leftovers. The host's end is coop/save/save_transfer.cpp. The save_transfer selftest
// drives the sink's refusals on its own thread, inside an ue_wrap::log::Capture.

#include "save_receive.h"  // co-located

#include "coop/save/save_transfer.h"  // the public calls this file defines

#include "coop/atomic_file/atomic_file.h"
#include "ue_wrap/engine/save_browser.h"
#include "ue_wrap/core/log.h"
#include "coop/net/bulk/bulk_receive.h"  // ReceiveProgress, the join bar's bytes
#include "coop/net/fake_link_steps.h"    // the `begin` origin of net.fakelink_steps
#include "coop/net/session.h"
#include "coop/props/save_identity_bind.h"  // the client's eid-range bind
#include "ue_wrap/world/game_mode.h"  // whether the Begin's mode names a game mode

#include <windows.h>

#include <chrono>
#include <cstdio>
#include <cstring>
#include <mutex>

namespace fs = std::filesystem;

namespace coop::save_transfer {

namespace {

namespace B = coop::net::bulk;

coop::net::Session* g_session = nullptr;  // set once at Install (boot), read thereafter

std::mutex g_cliMu;
ClientState g_cliState = ClientState::Idle;
bool     g_cliArmed = false;
bool     g_cliRequested = false;
uint32_t g_cliTotal = 0;  // the stream's size, known once it is written
uint8_t  g_cliGameMode = 0;
std::chrono::steady_clock::time_point g_cliBeginAt{};  // when the Begin was admitted; times the download
// The one Save stream this arm admitted (a refused second Begin must not fail it); cleared with the arm.
struct AdmittedStream { bool set = false; uint32_t connection = 0, id = 0; };
AdmittedStream g_cliAdmitted;
// Why AdmitBegin refused the arm's FIRST refused stream (it logs nothing under the table lock), kept with that stream so
// Aborted names it and no other: that one alone fails the join, and a later refusal is only counted by the receiver.
struct Refusal { bool set = false; uint32_t connection = 0, id = 0; const char* why = ""; };
Refusal g_cliRefusal;

bool IsAdmitted_(const B::StreamRef& ref) {
    return g_cliAdmitted.set && g_cliAdmitted.connection == ref.connection && g_cliAdmitted.id == ref.id;
}

std::wstring CoopSlotFileNameNoExt_() {
    wchar_t buf[32];
    swprintf(buf, 32, L"zcoop_%lu", static_cast<unsigned long>(::GetCurrentProcessId()));
    return buf;
}

// The stream's own staging file beside the slot, named by its connection and id so it never touches another join's.
fs::path StagePath_(const B::StreamRef& ref) {
    return fs::path(ue_wrap::save_browser::SaveGamesDir()) /
           (CoopSlotFileNameNoExt_() + L".bulk-" + std::to_wstring(ref.connection) + L"-" + std::to_wstring(ref.id) +
            L".stage");
}

SaveMeta MetaOf_(const B::StreamRef& ref) {
    SaveMeta m{};
    std::memcpy(&m, ref.meta, sizeof(m));
    return m;
}

// The Save type's four calls (bulk_types.h). The bulk receiver judges the stream (CRC, size, one at a time); this holds
// the Save's own: the mode, the one-per-arm latch, the slot's write, and the client state the join polls.
class SaveSinkImpl final : public B::Sink {
public:
    // Net thread, under the receiver's table lock: no log, no engine object, no call back into the bulk transfer.
    B::Reason AdmitBegin(const B::StreamRef& ref) override {
        const SaveMeta m = MetaOf_(ref);
        std::lock_guard<std::mutex> lk(g_cliMu);
        auto refuse = [&ref](const char* why) {
            if (!g_cliRefusal.set) g_cliRefusal = Refusal{true, ref.connection, ref.id, why};
            return B::Reason::SinkRefused;
        };
        if (!g_cliArmed) return refuse("this client asked for no world");
        // An ordinal past the enum is no mode, and the load would write it raw into the GameInstance: a corrupt or
        // hostile header (compatible peers share one enum), read before the no-save case, which boots a fresh world in
        // the host's mode too.
        if (!ue_wrap::game_mode::IsValid(m.gameMode)) return refuse("its mode names no game mode -- protocol violation");
        // Once per arm: a second Begin is a protocol violation, and the stream in flight keeps its state.
        if (g_cliState != ClientState::WaitingBegin)
            return refuse("a second Begin during an active transfer -- protocol violation");
        g_cliState = ClientState::Receiving;
        g_cliAdmitted = {true, ref.connection, ref.id};
        g_cliGameMode = m.gameMode;
        g_cliBeginAt = std::chrono::steady_clock::now();
        coop::net::fake_link_steps::NoteOrigin(coop::net::fake_link_steps::Origin::Begin);
        return B::kAdmitted;
    }

    // Worker thread, no game state: the sidecar is parsed, and the slot's bytes are staged as their own file.
    B::Result Validate(const B::StreamRef& ref, const B::Bytes& raw) override {
        const SaveMeta m = MetaOf_(ref);
        auto r = std::make_shared<SaveResult>();
        r->totalBytes = static_cast<uint32_t>(raw.size());
        r->sidecarBytes = m.sidecarBytes;
        if (raw.empty()) {
            r->empty = true;
            return B::Result{true, std::move(r)};
        }
        // The host may have prepended the framed identity sidecar: framing, not part of the .sav, so it is stripped so
        // the game's loadObjects sees a clean GVAS blob. The split length comes from the CRC-verified stream, so it
        // holds even if the map's inner framing is malformed.
        const uint8_t* blobStart = raw.data();
        size_t blobLen = raw.size();
        if (m.sidecarBytes > 0) {
            if (m.sidecarBytes > raw.size()) {
                UE_LOGE("save_transfer: sidecarBytes=%u exceeds blob %zu -- failing", m.sidecarBytes, raw.size());
                return {};
            }
            size_t consumed = 0;
            if (coop::save_identity_map::DeserializeSidecar(raw.data(), m.sidecarBytes, r->map, consumed) &&
                consumed == m.sidecarBytes) {
                coop::save_identity_map::LogReceivedMap(r->map);
                r->hasMap = true;
            } else {
                UE_LOGE("save_transfer: identity sidecar parse failed (sidecarBytes=%u consumed=%zu) -- map "
                        "ignored (stripping the bytes anyway; the .sav blob follows)", m.sidecarBytes, consumed);
            }
            blobStart = raw.data() + m.sidecarBytes;
            blobLen = raw.size() - m.sidecarBytes;
        }
        r->stage = StagePath_(ref);
        // Cached: a worker thread, and the host sends the save again when it is lost.
        const atomic_file::Result wr = atomic_file::Write(
            r->stage, std::string_view(reinterpret_cast<const char*>(blobStart), blobLen),
            atomic_file::Mode::Replace, atomic_file::Sync::Cached);
        if (!wr.ok()) {
            UE_LOGE("save_transfer: staging '%ls' failed (%s)", r->stage.c_str(), atomic_file::Describe(wr).c_str());
            return {};
        }
        return B::Result{true, std::move(r)};
    }

    // Game thread. False is a failed step: the stage is gone and the state is Failed, and Aborted does not follow.
    bool Apply(const B::StreamRef& ref, B::Result& result) override {
        SaveResult* r = static_cast<SaveResult*>(result.data.get());
        // The disk rename runs outside g_cliMu: AdmitBegin takes it on the net thread, under the receiver's table lock, and
        // must never wait on a Commit. Nothing moves the arm between the two sections: the state is Receiving, which
        // AdmitBegin refuses, and the other writers (arm, reset) run on this thread.
        fs::path dst;
        std::chrono::steady_clock::time_point beganAt;
        bool ownArm = true;
        {
            std::lock_guard<std::mutex> lk(g_cliMu);
            ownArm = r && IsAdmitted_(ref) && g_cliState == ClientState::Receiving;
            if (ownArm && r->empty) {
                g_cliState = ClientState::NoSaveAvailable;
                UE_LOGW("save_transfer: host reports no save available -- falling back to a fresh world "
                        "in the host's mode %u", static_cast<unsigned>(g_cliGameMode));
                return true;
            }
            beganAt = g_cliBeginAt;
        }
        if (!ownArm) {
            UE_LOGE("save_transfer: stream %u reached Apply with no arm of its own -- failing", ref.id);
            if (r && !r->empty) DeleteFileLogged(r->stage);
            return false;  // the arm's state is not this stream's to change
        }
        dst = fs::path(ue_wrap::save_browser::SaveGamesDir()) / (CoopSlotFileNameNoExt_() + L".sav");
        const atomic_file::Result cr = atomic_file::Commit(r->stage, dst, atomic_file::Mode::Replace);
        if (!cr.ok()) {
            UE_LOGE("save_transfer: slot write of '%ls' failed (%s)", dst.c_str(), atomic_file::Describe(cr).c_str());
            DeleteFileLogged(r->stage);
            std::lock_guard<std::mutex> lk(g_cliMu);
            g_cliState = ClientState::Failed;
            return false;
        }
        // The map goes to the eid-range bind before the harness loads the slot (the natives spawn during that
        // loadObjects); a no-op unless the dev flag is on.
        if (r->hasMap) coop::save_identity_bind::SetReceivedMap(r->map);
        {
            std::lock_guard<std::mutex> lk(g_cliMu);
            g_cliTotal = r->totalBytes;
            g_cliState = ClientState::ReadySlotWritten;
        }
        UE_LOGI("save_transfer: host save written as '%s' (%zu blob bytes [%u stream - %u sidecar], crc ok) "
                "-- ready to load", ue_wrap::log::Text(dst.wstring()).c_str(), static_cast<size_t>(r->totalBytes - r->sidecarBytes), r->totalBytes,
                r->sidecarBytes);
        UE_LOGI("save_transfer: received %zu bytes in %lld ms", static_cast<size_t>(r->totalBytes),
                static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - beganAt).count()));
        return true;
    }

    // Game thread. The stream ended without a write: its own stage file goes, and the join fails -- unless this arm
    // already admitted a DIFFERENT Save (a refused second one must not fail it), or the link or the session ended
    // under the stream (Leaving: the link-close notice or the session's stop owns that end, and a Failed here could
    // beat it to the join loop and read as a damaged world). A refused FIRST Save (the mode refusal included) is Failed.
    // A stream this sink never admitted staged nothing: it deletes no file, and says no line unless it fails the join
    // (a refusal's own line is the receiver's tally), so a flood of refused Begins costs this call a lock and a compare.
    void Aborted(const B::StreamRef& ref, B::Reason why, B::Result*) override {
        bool admitted;
        {
            std::lock_guard<std::mutex> lk(g_cliMu);
            admitted = IsAdmitted_(ref);
        }
        if (admitted) DeleteFileLogged(StagePath_(ref));  // found by the stream's name, so the finished result is not needed
        std::lock_guard<std::mutex> lk(g_cliMu);
        const bool otherAdmitted = g_cliAdmitted.set && !admitted;
        if (!admitted && (!g_cliArmed || otherAdmitted || g_cliState != ClientState::WaitingBegin)) return;
        const bool refusedHere = g_cliRefusal.set && g_cliRefusal.connection == ref.connection &&
                                 g_cliRefusal.id == ref.id;
        const char* detail = why == B::Reason::SinkRefused && refusedHere ? g_cliRefusal.why : B::ReasonName(why);
        if (!g_cliArmed) {
            UE_LOGW("save_transfer: a Save stream (%u) ended without a write (%s) -- this arm's own state is kept",
                    ref.id, detail);
            return;
        }
        if (why == B::Reason::Leaving) {
            UE_LOGW("save_transfer: the link or the session ended under the Save stream (%u) -- the state is kept for "
                    "the close notice", ref.id);
            return;
        }
        g_cliState = ClientState::Failed;
        UE_LOGE("save_transfer: the host's world did not arrive (stream %u: %s) -- failing", ref.id, detail);
    }
};
SaveSinkImpl g_saveSink;

}  // namespace

B::Sink& SaveSink() { return g_saveSink; }

void SetClientSession(coop::net::Session* session) { g_session = session; }

void DeleteFileLogged(const fs::path& p) {
    std::error_code ec;
    if (fs::remove(p, ec)) UE_LOGI("save_transfer: deleted '%s'", ue_wrap::log::Text(p.wstring()).c_str());
}

std::wstring CoopSlotName() { return CoopSlotFileNameNoExt_(); }

void ClientArm() {
    std::lock_guard<std::mutex> lk(g_cliMu);
    g_cliState = ClientState::WaitingBegin;
    g_cliArmed = true;
    g_cliRequested = false;
    g_cliBeginAt = {};
    g_cliTotal = 0;
    g_cliGameMode = 0;
    g_cliAdmitted = AdmittedStream{};
    g_cliRefusal = Refusal{};
    UE_LOGI("save_transfer: client ARMED (menu-mode join -- will request the host save)");
}

void ClientNoteConnected() {
    std::lock_guard<std::mutex> lk(g_cliMu);
    if (!g_cliArmed || g_cliRequested || !g_session) return;
    g_cliRequested = true;
    g_session->SendReliableToSlot(0, coop::net::ReliableKind::SaveTransferRequest, nullptr, 0);
    UE_LOGI("save_transfer: SaveTransferRequest sent to host");
}

ClientState GetClientState() {
    std::lock_guard<std::mutex> lk(g_cliMu);
    return g_cliState;
}

void GetProgress(uint32_t& doneBytes, uint32_t& totalBytes) {
    // The receiver first, outside the client lock: its table lock is taken before the client's (AdmitBegin), never after.
    uint64_t received = 0, total = 0;
    B::ReceiveProgress(B::kTypeSave, received, total);
    std::lock_guard<std::mutex> lk(g_cliMu);
    // A written slot reports its full size (the stream's record is gone): a reader polling between the two once
    // painted 0% for the whole world load.
    const bool whole = g_cliState == ClientState::ReadySlotWritten;
    doneBytes = static_cast<uint32_t>(whole ? g_cliTotal : received);
    totalBytes = static_cast<uint32_t>(whole ? g_cliTotal : total);
}

uint8_t ReceivedGameMode() {
    std::lock_guard<std::mutex> lk(g_cliMu);
    return g_cliGameMode;
}

void ResetClientState() {
    std::lock_guard<std::mutex> lk(g_cliMu);
    g_cliState = ClientState::Idle;
    g_cliArmed = false;
    g_cliRequested = false;
    g_cliBeginAt = {};
    // The total dies with the stream: a stale one left by a disconnect is a wrong number for the first path that
    // reads the progress before arming. ClientArm re-zeroes the same set on the next join.
    g_cliTotal = 0;
    g_cliGameMode = 0;
    // g_cliAdmitted stays until the next arm: the stream it names may still be validating, and its Aborted finds and
    // deletes its stage file by that identity.
    g_cliRefusal = Refusal{};
}

void ResetClient() {
    ResetClientState();
    coop::save_identity_bind::OnDisconnect();  // drop the received map and the bound-native set
    const fs::path dir = fs::path(ue_wrap::save_browser::SaveGamesDir());
    if (!dir.empty()) DeleteFileLogged(dir / (CoopSlotFileNameNoExt_() + L".sav"));
}

namespace {

// The pid a zcoop_ file is named for (zcoop_<pid>.sav, zcoop_<pid>.bulk-...stage and its temporary), 0 when the name
// carries none (zcoop_hostxfer.sav).
unsigned long PidOfSlotFile_(const std::wstring& name) {
    size_t i = 6;  // past "zcoop_"
    unsigned long long pid = 0;
    const size_t first = i;
    while (i < name.size() && name[i] >= L'0' && name[i] <= L'9' && i - first < 10) pid = pid * 10 + (name[i++] - L'0');
    if (i == first || (i < name.size() && name[i] != L'.') || pid > 0xFFFFFFFFull) return 0;
    return static_cast<unsigned long>(pid);
}

}  // namespace

void CleanupStaleSlotsAtBoot() {
    const fs::path dir = fs::path(ue_wrap::save_browser::SaveGamesDir());
    if (dir.empty()) return;
    std::error_code ec;
    const auto now = fs::file_time_type::clock::now();
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        const fs::directory_entry& e = *it;
        const std::wstring name = e.path().filename().wstring();
        // The zcoop_ prefix covers the slots and the bulk stage files (zcoop_<pid>.bulk-<conn>-<id>.stage).
        if (name.rfind(L"zcoop_", 0) != 0) continue;
        // A file named for a running process is a live sibling's (its slot lives for its whole session), however old.
        const unsigned long pid = PidOfSlotFile_(name);
        if (pid != 0 && atomic_file::ProcessRunning(pid)) continue;
        // Age-gated: the host's scratch (zcoop_hostxfer) names no process, and its sibling may be mid-capture; only
        // leftovers over an hour old are swept.
        std::error_code entryEc;
        const auto mt = fs::last_write_time(e.path(), entryEc);
        if (entryEc) continue;
        if (now - mt > std::chrono::hours(1)) DeleteFileLogged(e.path());
    }
}

}  // namespace coop::save_transfer

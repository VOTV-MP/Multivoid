// coop/dev/backup_skin_drill.cpp -- the steps of the backup skin's drill (coop/dev/backup_skin_drill.h).
//
// The host and the guest each wear a pak the other lacks (backup_skin_drill_pak), behind a shipped backup of their own.
//   walk     the builders' selftest holds: the roster row's mute bit is found behind the record.
//   join     each sees the other in their backup and themselves in their pak; both pages say the worn name and, for the
//            other, that the skin is not here, with the picture of the shown skin.
//   backup   the guest changes their backup: the host's body of them follows, and no chat line is said.
//   shipped  the guest picks a shipped skin: both agree, one chat line, and their backup row holds it.
//   rejoin   the guest leaves and joins (the rig's --rejoin): the same from the Join and the roster row. The rig puts
//            the guest's settings back before each launch, so the first life hands what they held to the second.
// Three peers (observer): the third reads the second's record from a roster row. One host with no guest (alone): its
// own body wears the pak, and the backup when the pick is one no pak here carries; nothing is sent.

#include "coop/dev/backup_skin_drill.h"

#include "backup_skin_drill_detail.h"
#include "drill_creature_stage.h"  // the two peers stood ready (src-local)
#include "drill_turns.h"           // the two-peer turns (src-local)

#include "harness/autotest.h"  // IsClientRole
#include "harness/autotest/peer_signal.h"
#include "harness/session_runtime.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/frame_gaps.h"
#include "coop/dev/presented_frame.h"
#include "coop/net/session.h"
#include "coop/notice/hint_feed.h"
#include "coop/player/client_model.h"
#include "coop/player/local_body.h"
#include "coop/player/players_registry.h"
#include "coop/player/skin_registry.h"
#include "coop/session/player_handshake.h"
#include "ue_wrap/core/log.h"

#include <cstdint>
#include <string>

namespace coop::dev::backup_skin_drill {
namespace {

namespace CF = coop::config;
namespace CR = coop::config_registry;
namespace LB = coop::local_body;
namespace PL = coop::players;
namespace PS = harness::autotest::peer_signal;
namespace ST = coop::dev::drill_stage;
namespace TU = coop::dev::drill_turns;

constexpr const char* kTag = "backup_skin";
constexpr const char* kObserverTag = "backup_skin_observer";
constexpr const char* kRejoin = "rejoin";
constexpr const char* kLeft = "backup_skin_left";  // the signal of the first life: "pick|backup" of its settings
// The shipped skins the drill uses: a body tells them apart.
constexpr const char* kHostBackup = "kerfur_maid";
constexpr const char* kGuestBackup = "kerfur_keljoy";
constexpr const char* kGuestBackup2 = "kerfur_erie";
constexpr const char* kGuestShipped = "kerfur_mynet";

std::string Arm() { return CF::ResolveEnum(CR::rows::backup_skin_drill); }
std::string MyPak() { return CF::ResolveString(CR::rows::backup_skin_drill_pak); }

// What the settings held when the drill wrote over them, back in them: the row holds "epoch|pick|backup".
void PutBack() {
    const std::string saved = CF::ResolveString(CR::rows::backup_skin_drill_saved);
    if (saved.empty()) return;
    const size_t first = saved.find('|');
    const size_t second = first == std::string::npos ? first : saved.find('|', first + 1);
    if (second != std::string::npos) {
        const std::string pick = saved.substr(first + 1, second - first - 1);
        const std::string backup = saved.substr(second + 1);
        CF::WriteIniValue(CR::rows::player_skin, pick.c_str());
        CF::SetValue(CR::rows::player_backup_skin, backup.c_str());
        UE_LOGI("backup_skin_drill: the settings hold the skin '%s' and the backup '%s' again", pick.c_str(),
                backup.c_str());
    }
    CF::ResetValue(CR::rows::backup_skin_drill_saved);
}

// Game thread: whether this machine can wear `name`.
bool Wearable(const std::string& name) {
    bool can = false;
    TU::OnGT([&] { can = coop::client_model::CanWearSkin(name); });
    return can;
}

coop::net::SkinRecord MyRecord() {
    coop::net::SkinRecord record;
    TU::OnGT([&] { record = LB::LocalSkinRecord(); });
    return record;
}

// The verdict a check's answer says; true when the check held.
bool Held(const std::string& result) {
    if (result.empty()) return true;
    if (result.compare(0, 5, "FAIL ") == 0) TU::Fail("%s", result.c_str() + 5);
    else TU::Invalid("%s", result.c_str() + 8);
    return false;
}

// The pak this machine wears is here and the other's is not.
std::string Paks(const std::string& mine, const std::string& theirs) {
    if (!Wearable(mine)) return TU::Text("INVALID this machine's pak '%s' cannot be worn here", mine.c_str());
    if (Wearable(theirs)) return TU::Text("INVALID the other's pak '%s' is installed here too", theirs.c_str());
    return {};
}

// The lines said of another player's skin change on this machine.
uint64_t SkinLines() {
    uint64_t n = 0;
    TU::OnGT([&] {
        const auto t = coop::hint_feed::Read().byKind[static_cast<size_t>(coop::hint_feed::Kind::Skin)];
        n = t.popup + t.chat + t.hidden + t.silenced;
    });
    return n;
}

// The walk to the mute bit behind the record is the builders' selftest's row.
bool StepWalk() {
    TU::StepIs("walk");
    bool held = false;
    TU::OnGT([&] { held = coop::player_handshake::RunBuilderRoundTripSelftest(); });
    if (!held) {
        TU::Fail("the builders' selftest failed: a roster row's mute bit is not found behind the record");
        return false;
    }
    TU::StepPassed();
    return true;
}

// The other player in `slot`, who wears the pak `theirs` behind `backup`, as this machine shows them.
std::string SeesPak(int slot, const std::string& theirs, const char* backup, const wchar_t* shot) {
    std::string r;
    if ((r = Arrives(slot, {}, RecordOf(theirs, backup))).empty() && (r = Wears(slot, backup)).empty())
        r = PageSays(slot, {theirs, backup, true}, shot);
    return r;
}

// ---- the host ----

bool StepJoin(std::string& theirs) {
    TU::StepIs("join");
    if (TU::Ask("join " + MyPak(), 300, theirs) != TU::Answer::Ok) {
        TU::Invalid("the guest's join was not answered ok");
        return false;
    }
    const std::string mine = MyPak();
    if (!Held(Paks(mine, theirs)) || !Held(SeesPak(1, theirs, kGuestBackup, L"backup-skin-card.png")) ||
        !Held(Wears(-1, mine)) || !Held(PageSays(-1, {mine, mine, false}, nullptr)))
        return false;
    TU::StepPassed();
    return true;
}

bool StepBackup(const std::string& theirs) {
    TU::StepIs("backup");
    const uint64_t lines = SkinLines();
    if (!TU::Asked(std::string("backup ") + kGuestBackup2, 90) ||
        !Held(Arrives(1, RecordOf(theirs, kGuestBackup), RecordOf(theirs, kGuestBackup2))) ||
        !Held(Wears(1, kGuestBackup2)))
        return false;
    if (const uint64_t said = SkinLines() - lines) {
        TU::Fail("the chat said %llu line(s) for a new backup behind the same worn skin", said);
        return false;
    }
    TU::StepPassed();
    return true;
}

bool StepShipped(const std::string& theirs) {
    TU::StepIs("shipped");
    const uint64_t lines = SkinLines();
    if (!TU::Asked(std::string("pick ") + kGuestShipped, 120) ||
        !Held(Arrives(1, RecordOf(theirs, kGuestBackup2), RecordOf(kGuestShipped, ""))) ||
        !Held(Wears(1, kGuestShipped)))
        return false;
    if (const uint64_t said = SkinLines() - lines; said != 1) {
        TU::Fail("the chat said %llu lines for the guest's new skin, not one", said);
        return false;
    }
    if (!Held(PageSays(1, {kGuestShipped, kGuestShipped, false}, nullptr))) return false;
    TU::StepPassed();
    return true;
}

bool StepRejoin() {
    TU::StepIs("rejoin");
    if (!TU::Asked(kRejoin, 60)) return false;
    if (!TU::Poll("the guest to leave", 600,
                  [] { return !harness::session_runtime::Session().IsSlotWorldReady(1); })) {
        TU::Invalid("the guest never left");
        return false;
    }
    if (!ST::GuestAlive()) return false;
    std::string answer;
    if (TU::Ask("join2 " + MyPak(), 600, answer) != TU::Answer::Ok) {
        TU::Invalid("the rejoined guest's checks were not answered ok");
        return false;
    }
    if (!Held(Arrives(1, {}, RecordOf(kGuestShipped, ""))) || !Held(Wears(1, kGuestShipped)) ||
        !Held(PageSays(1, {kGuestShipped, kGuestShipped, false}, nullptr)))
        return false;
    TU::StepPassed();
    return true;
}

void RunHost() {
    if (!PS::Begin(kTag) || !ST::HostUp()) return;
    std::string theirs;
    const bool passed = StepWalk() && ST::GuestAlive() && StepJoin(theirs) && StepBackup(theirs) &&
                        StepShipped(theirs) && StepRejoin() && TU::Asked("restore", 60);
    PutBack();
    if (passed) TU::PassAll();
}

// ---- the guest ----

void SayReadyToRejoin() { UE_LOGI("backup_skin_drill: guest ready to rejoin"); }

std::string GuestJoin(const std::string& hostPak) {
    const std::string mine = MyPak();
    std::string r;
    if ((r = Paks(mine, hostPak)).empty() && (r = SeesPak(0, hostPak, kHostBackup, nullptr)).empty() &&
        (r = Wears(-1, mine)).empty() && (r = PageSays(-1, {mine, mine, false}, nullptr)).empty())
        return "ok " + mine;
    return r;
}

// The second life: the settings hold the shipped pick of the first one, and the host's record comes with their Join.
std::string GuestRejoined(const std::string& hostPak) {
    std::string r;
    if (!(MyRecord() == RecordOf(kGuestShipped, "")))
        return TU::Text("FAIL the guest's settings after the rejoin do not hold '%s'", kGuestShipped);
    if ((r = SeesPak(0, hostPak, kHostBackup, nullptr)).empty() && (r = Wears(-1, kGuestShipped)).empty() &&
        (r = PageSays(-1, {kGuestShipped, kGuestShipped, false}, nullptr)).empty())
        return "ok";
    return r;
}

// A new backup, as the Profile row asks it; "ok" once the record holds it.
std::string ChangeBackup(const std::string& name) {
    bool asked = false;
    TU::OnGT([&] { asked = LB::RequestBackupSkin(name); });
    const uint8_t number = coop::skins::ShippedNumber(name);
    if (!asked || !TU::Poll("the new backup in the record", 30, [&] { return LB::LocalSkinRecord().backup == number; }))
        return TU::Text("INVALID the backup '%s' was not taken", name.c_str());
    return "ok";
}

std::string GuestPick(const std::string& name) {
    TU::OnGT([&] { LB::RequestSkin(name); });
    if (!TU::Poll("the new pick in the record", 30, [&] { return LB::LocalSkinRecord() == RecordOf(name, ""); }))
        return TU::Text("INVALID the pick '%s' was not taken", name.c_str());
    const std::string held = CF::ResolveString(CR::rows::player_backup_skin);
    if (LB::LocalBackupSkinCopy() != name || held != name)
        return TU::Text("FAIL the backup row holds '%s' after the shipped pick '%s'", held.c_str(), name.c_str());
    std::string r;
    if ((r = Wears(-1, name)).empty() && (r = PageSays(-1, {name, name, false}, nullptr)).empty()) return "ok";
    return r;
}

std::string RunCommand(int, const std::string& command) {
    const size_t space = command.find(' ');
    const std::string verb = command.substr(0, space);
    const std::string arg = space == std::string::npos ? std::string() : command.substr(space + 1);
    std::string answer = "INVALID unknown command";
    if (verb == "join") answer = GuestJoin(arg);
    else if (verb == "backup") answer = ChangeBackup(arg);
    else if (verb == "pick") answer = GuestPick(arg);
    else if (verb == kRejoin) {
        PS::Mark(kLeft, CF::ReadPlayerSkin() + "|" + CF::ResolveString(CR::rows::player_backup_skin));
        answer = "ok";
    }
    else if (verb == "join2") answer = GuestRejoined(arg);
    else if (verb == "restore") answer = "ok";
    if (verb == "restore" || answer.compare(0, 2, "ok") != 0) PutBack();
    return answer;
}

// ---- the third peer ----

// Slot 1 is the guest, which only wears its pak; slot 2 reads the guest's record from the roster row it is told.
void RunThird() {
    if (!TU::Poll("this peer's join", 600, [] { return ST::GuestReady(); })) {
        TU::Invalid("this peer's join never completed");
        return;
    }
    int slot = 0;
    TU::OnGT([&] { slot = PL::Registry::Get().LocalPeerId(); });
    if (slot != 2) {
        PutBack();   // what it wears is composed already
        return;
    }
    coop::dev::frame_gaps::Start();
    TU::StepIs("roster");
    const std::string theirs = MyPak();   // the third peer runs the guest's rows, and has no pak installed
    bool passed = false;
    if (Wearable(theirs))
        TU::Invalid("the guest's pak '%s' is installed on the third peer", theirs.c_str());
    else
        passed = Held(SeesPak(1, theirs, kGuestBackup, nullptr));
    PutBack();
    if (!passed) return;
    TU::StepPassed();
    TU::PassAll();
}

// ---- one host with no guest ----

bool Alone() {
    const std::string mine = MyPak();
    const std::string gone = mine + "_gone";   // a pick that no pak here carries: their pak taken away
    TU::StepIs("pak");
    if (harness::session_runtime::Session().IsSlotReady(1)) {
        TU::Invalid("a guest is connected");
        return false;
    }
    if (!Held(Paks(mine, gone))) return false;
    if (!(MyRecord() == RecordOf(mine, kHostBackup))) {
        TU::Fail("the host's record is not its pak behind its backup");
        return false;
    }
    if (!Held(Wears(-1, mine))) return false;
    TU::StepPassed();

    TU::StepIs("gone");
    TU::OnGT([&] { LB::SetInitialSkin(gone, kHostBackup); });
    if (!Held(Wears(-1, kHostBackup))) return false;
    TU::StepPassed();

    TU::StepIs("backup");
    uint64_t before = 0, after = 0;
    TU::OnGT([&] { before = harness::session_runtime::Session().packetsSent(); });
    const std::string taken = ChangeBackup(kGuestBackup2);
    if (!Held(taken == "ok" ? std::string() : taken) || !Held(Wears(-1, kGuestBackup2))) return false;
    TU::OnGT([&] { after = harness::session_runtime::Session().packetsSent(); });
    if (after != before) {
        TU::Fail("%llu packet(s) were sent with no guest", after - before);
        return false;
    }
    TU::StepPassed();
    return true;
}

void RunAlone() {
    if (!ST::HostUp()) return;
    const bool passed = StepWalk() && Alone();
    PutBack();
    if (passed) TU::PassAll();
}

}  // namespace

void StageAtBoot() {
    const std::string epoch = CF::ReadEnv("VOTVCOOP_CAN_EPOCH");
    const std::string saved = CF::ResolveString(CR::rows::backup_skin_drill_saved);
    // What an earlier run left: a run that ended with no restore.
    if (!saved.empty() && saved.substr(0, saved.find('|')) != epoch) PutBack();
    const std::string arm = Arm();
    if (arm == "off") return;
    if (epoch.empty()) {
        UE_LOGW("backup_skin_drill: backup_skin_drill=%hs is ignored outside a process the test rig started",
                arm.c_str());
        return;
    }
    if (arm != "stage") coop::dev::presented_frame::Need("frame_gaps/backup_skin_drill");
    // Written in this run already, and not put back between the lives: the settings are the first life's own.
    if (!CF::ResolveString(CR::rows::backup_skin_drill_saved).empty()) return;
    const bool client = harness::autotest::IsClientRole();
    std::string wear = MyPak(), behind = client ? kGuestBackup : kHostBackup, left;
    if (wear.empty()) {
        UE_LOGW("backup_skin_drill: backup_skin_drill_pak names no pak -- the settings are left");
        return;
    }
    if (arm == "on" && client && PS::Begin(kTag) && PS::Peek(kLeft, left)) {
        const size_t bar = left.find('|');
        wear = left.substr(0, bar);
        behind = bar == std::string::npos ? std::string() : left.substr(bar + 1);
    }
    const std::string pick = CF::ReadPlayerSkin();
    const std::string backup = CF::ReadBackupSkin(pick);
    CF::SetValue(CR::rows::backup_skin_drill_saved, (epoch + "|" + pick + "|" + backup).c_str());
    CF::WriteIniValue(CR::rows::player_skin, wear.c_str());
    CF::SetValue(CR::rows::player_backup_skin, behind.c_str());
    UE_LOGI("backup_skin_drill: the settings hold the skin '%s' and the backup '%s' for this run", wear.c_str(),
            behind.c_str());
}

DWORD WINAPI Thread(LPVOID) {
    const std::string arm = Arm();
    if (arm == "off" || arm == "stage") return 0;
    if (CF::ReadEnv("VOTVCOOP_CAN_EPOCH").empty()) return 0;
    const bool client = harness::autotest::IsClientRole();
    const bool observer = arm == "observer";   // every peer of that arm says its verdict under the arm's own tag
    TU::Open(observer ? kObserverTag : kTag, observer ? kObserverTag : kTag);
    if (observer && client) {
        RunThird();
        return 0;
    }
    if (MyPak().empty()) {
        TU::Invalid("backup_skin_drill_pak names no pak");
        return 0;
    }
    if (observer) {   // the host of three peers only wears its pak
        if (ST::HostUp()) PutBack();
        return 0;
    }
    coop::dev::frame_gaps::Start();
    if (arm == "alone") RunAlone();
    else if (client) TU::RunGuest(&ST::GuestReady, kRejoin, &SayReadyToRejoin, &RunCommand);
    else RunHost();
    return 0;
}

}  // namespace coop::dev::backup_skin_drill

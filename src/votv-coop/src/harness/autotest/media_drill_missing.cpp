// harness/autotest/media_drill_missing.cpp -- TEST-ONLY: the missing arm of the media device drill
// (harness/autotest/autotest_media.cpp), a radio whose two peers hold different catalogs: the host's folder holds a, b and d,
// the client's a, b and c (written by rig_media.py --missing). The host places the radio beside the client. The client picks c
// while the radio has no track, and again while it is stopped on a: each pick is answered as refused (FAIL where
// media_device_answer_off kept the answer back), the copy goes back and the refusal line is said. Then the host plays d, the
// client within 12 m: its copy must hold nothing open and the silent line be said (FAIL with media_device_silent_off).
// Last the client changes the mode on that silent copy: the host's radio must still play d, in the new mode (FAIL with
// media_device_old_track): `rig: VERDICT media-missing PASS|FAIL|INVALID`.

#include "media_drill.h"

#include "disc_drills.h"  // co-located private headers (src tree, not include/)
#include "gt_wait.h"
#include "harness/autotest/peer_signal.h"
#include "harness/session_runtime.h"

#include "coop/notice/hint_feed.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/media_device_sync.h"
#include "ue_wrap/core/log.h"

#include <cstdint>
#include <cstdlib>
#include <string>

namespace harness::autotest::media_drill {
namespace {

namespace PS = harness::autotest::peer_signal;
namespace RV = coop::rig_verdict;
namespace MS = coop::media_device_sync;
namespace HF = coop::hint_feed;
using disc_drill::OnGameThread;

constexpr const char* kTag = "media-missing";
constexpr float kHearCm = 1200.f;  // the lane says why a copy is silent to a player within 12 m

// The rig's radio track of that file name.
uint64_t RigTrack(const wchar_t* file) { return MD::TrackId(file); }

// This peer's catalog holds a and `has` and not `lacks`: it reads its own folder, not one both peers share. INVALID otherwise.
bool OwnCatalog(const std::string& key, uint64_t has, uint64_t lacks) {
    bool ok = false;
    OnGameThread([&] {
        void* const device = Find(key);
        ok = device && MD::HasTrack(device, RigTrack(L"a.mp3")) && MD::HasTrack(device, has) && !MD::HasTrack(device, lacks);
    });
    if (!ok)
        RV::Say(kTag, RV::Outcome::Invalid, "this peer's radio catalog is not its own rig folder (tools/rig_media.py --missing)");
    return ok;
}

Expect StoppedOn(uint64_t track) { return {kKeepChannel, track, false, -1, false}; }

// CLIENT: the copy reads `track`, stopped; else a verdict is said and the host told.
bool CopyStoppedOn(const std::string& key, uint64_t track, const char* when) {
    MD::State s;
    if (!ReadDevice(key, s)) {
        RV::Say(kTag, RV::Outcome::Invalid, "this peer's radio could not be read %s", when);
        return false;
    }
    if (Matches(s, StoppedOn(track))) return true;
    RV::Say(kTag, RV::Outcome::Fail, "%s this peer's copy reads %s", when, Describe(s).c_str());
    PS::Mark("client_done", "F");
    return false;
}

// The lines of `kind` told to this peer so far, as rows or in the chat. Game thread.
uint64_t Told(HF::Kind kind) {
    const HF::KindTally t = HF::Read().byKind[static_cast<size_t>(kind)];
    return t.popup + t.chat;
}

// CLIENT, game thread: the lane holds the host's `track`, playing or not, and this copy has settled on it.
bool SettledOn(const std::wstring& key, uint64_t track, bool playing, MS::Held& held) {
    return MS::HeldFor(key, held) && held.settled && held.state.track == track && held.state.playing == playing;
}

// CLIENT: what this player had been told before a pick of its own.
struct Before {
    uint64_t told = 0, seq = 0;
    uint32_t refusals = 0;
};

// CLIENT: the radio's interface open and read by the lane, so that what the player changes next is an edit.
bool OpenWatched(const std::string& key) {
    const MS::Counters w0 = Counters();
    OpenInterface(key);
    if (!PS::WaitFor("the radio's interface open on the client", 30, [] { return InterfaceUp(); })) return false;
    return WaitGT("the client's lane reading the open interface", kStepSec, [&] { return MS::Read().watching > w0.watching; });
}

// CLIENT: the lane's decision on the change the player made after count `c0`: asked of the host. False once a verdict is said.
bool Asked(const MS::Counters& c0, const char* change) {
    if (!WaitGT("the client's lane's decision on the change", kStepSec, [&] {
            const MS::Counters now = MS::Read();
            return now.editsSent + now.editsRefused > c0.editsSent + c0.editsRefused;
        }))
        return false;
    if (Counters().editsSent > c0.editsSent) return true;
    RV::Say(kTag, RV::Outcome::Fail, "the client's %s was never asked of the host", change);
    PS::Mark("client_done", "F");
    return false;
}

// CLIENT: this player picks `track` through the radio's interface and the lane asks it of the host, which is signalled `name`.
// False once a verdict is said.
bool AskPick(const std::string& key, uint64_t track, const char* name, Before& before) {
    const std::wstring wkey(key.begin(), key.end());
    if (!OpenWatched(key)) return false;
    OnGameThread([&] {
        MS::Held held;
        before.told = Told(HF::Kind::Refusal);
        before.seq = HF::NewestSeq();
        before.refusals = MS::HeldFor(wkey, held) ? held.refusals : 0;
    });
    const MS::Counters c0 = Counters();
    Pick(key, track, true);
    if (!Asked(c0, "pick")) return false;
    PS::Mark(name);
    return true;
}

// CLIENT: the host's marked answer to that pick taken: the copy reads `holds`, stopped, holds nothing open where the host has
// no track, and the refusal line was said. False once a verdict is said.
bool TookRefusal(const std::string& key, uint64_t holds, const Before& before) {
    const std::wstring wkey(key.begin(), key.end());
    MS::Held held;
    uint64_t told = 0;
    if (!WaitGT("the host's marked answer taken and this copy settled", kStepSec, [&] {
            if (!SettledOn(wkey, holds, false, held) || held.refusals == before.refusals) return false;
            told = Told(HF::Kind::Refusal);  // said in the step that took the answer
            return true;
        }))
        return false;
    if (!CopyStoppedOn(key, holds, "after the host refused the pick")) return false;
    bool open = false;
    OnGameThread([&] { open = IsOpen(key); });
    if (!holds && open) {
        RV::Say(kTag, RV::Outcome::Fail, "the host has no track and the copy still holds its refused pick open");
        PS::Mark("client_done", "F");
        return false;
    }
    if (told == before.told) {
        RV::Say(kTag, RV::Outcome::Fail, "the host's marked answer was taken and no refusal line was said");
        PS::Mark("client_done", "F");
        return false;
    }
    return true;
}

// HOST: the client's refused pick, signalled `name`, is answered (counted from `base`, taken before the client might pick) and
// this radio still reads `holds`, stopped; then `answered` is signalled. False once a verdict is said.
bool AnswerRefused(const std::string& key, const MS::Counters& base, const char* name, uint64_t holds, const char* answered) {
    std::string said;
    if (!AwaitSignal(name, "client_done", said)) return false;
    if (!WaitGT("the host's lane to answer the refused pick, or keep the answer back", kStepSec, [&] {
            const MS::Counters now = MS::Read();
            return now.answersSent + now.answersKept > base.answersSent + base.answersKept;
        }))
        return false;
    if (Counters().answersKept > base.answersKept) {
        RV::Say(kTag, RV::Outcome::Fail, "the host refused the client's pick and its answer was never sent (kept back)");
        PS::Mark("host_done", "F");
        return false;
    }
    MD::State s;
    if (!ReadDevice(key, s) || !Matches(s, StoppedOn(holds))) {
        RV::Say(kTag, RV::Outcome::Fail, "the host refused the client's pick and its radio reads %s", Describe(s).c_str());
        PS::Mark("host_done", "F");
        return false;
    }
    PS::Mark(answered);
    return true;
}

}  // namespace

void RunMissingHost() {
    const uint64_t a = RigTrack(L"a.mp3"), c = RigTrack(L"c.mp3"), d = RigTrack(L"d.mp3");
    if (!disc_drill::HostWorldUp()) return;
    if (!PS::Await("client_ready", 480)) return;
    if (!WaitGT("the client's slot world-ready and its puppet up", 120, [] {
            coop::RemotePlayer* const puppet = coop::players::Registry::Get().Puppet(1);
            return harness::session_runtime::Session().IsSlotWorldReady(1) && puppet && puppet->valid();
        }))
        return;
    if (!PrepareCatalog(kTag)) return;
    const std::string key = Spawn(false, 0.f, 1);  // beside the client, who is not moved
    if (key.empty()) {
        RV::Say(kTag, RV::Outcome::Invalid, "no radio could be placed beside the client, or it has no key");
        return;
    }
    if (!WaitGT("the placed radio known to the lane and past its BeginPlay", 30, [&] { return IsReady(key); })) return;
    if (!OwnCatalog(key, d, c)) return;
    MS::SentRecord sent;
    if (!WaitGT("the host's lane's send of the radio with no track", kStepSec,
                [&] { return AnswerOf(key, 0, StoppedOn(0), sent); }))
        return;
    MS::Counters base = Counters();  // before the client may pick
    PS::Mark("placed", key);
    if (!AnswerRefused(key, base, "c0", 0, "h0")) return;
    std::string said;
    if (!AwaitSignal("c1", "client_done", said)) return;
    Pick(key, a, false);
    if (!WaitGT("the host's radio open on a, stopped, and its lane's send of it", kStepSec, [&] {
            MD::State s;
            void* const device = Find(key);
            return device && MD::IsOpen(device) && MD::Read(device, s) && Matches(s, StoppedOn(a)) &&
                   AnswerOf(key, 0, StoppedOn(a), sent);
        }))
        return;
    base = Counters();
    PS::Mark("onA");
    if (!AnswerRefused(key, base, "c2", a, "h2")) return;
    if (!AwaitSignal("c3", "client_done", said)) return;

    const MS::Counters before = Counters();
    const uint32_t after = before.statesSent + before.sendsRefused;
    Pick(key, d, true);
    const Expect playing{kKeepChannel, d, true, -1, false};
    if (!WaitGT("the host's lane's send of its playing pick", kStepSec, [&] { return AnswerOf(key, after, playing, sent); })) return;
    if (sent.keptBack) {
        RV::Say(kTag, RV::Outcome::Fail, "the host's pick was never sent to the client (kept back)");
        PS::Mark("host_done", "F");
        return;
    }
    base = Counters();  // before the client may change the mode
    PS::Mark("hostpick");
    std::string mode;
    if (!AwaitSignal("c4", "client_done", mode)) return;
    if (!WaitGT("the host's lane to take the client's mode change", kStepSec, [&] {
            const MS::Counters now = MS::Read();
            return now.taken > base.taken && now.pending == 0;
        }))
        return;
    MD::State s;
    const Expect keeps{kKeepChannel, d, true, std::atoi(mode.c_str()), false};
    if (!ReadDevice(key, s) || !Matches(s, keeps)) {
        RV::Say(kTag, RV::Outcome::Fail, "the host took the silent copy's mode change and its radio reads %s", Describe(s).c_str());
        return;
    }
    RV::Say(kTag, RV::Outcome::Pass, "refused picks went back, the silent copy said why and its mode change kept the host's track");
    UE_LOGI("media-drill: DONE on host");
}

void RunMissingClient() {
    const uint64_t a = RigTrack(L"a.mp3"), c = RigTrack(L"c.mp3"), d = RigTrack(L"d.mp3");
    if (!disc_drill::HostPuppetUp() || !disc_drill::ClientJoined()) return;
    if (!PrepareCatalog(kTag)) return;
    PS::Mark("client_ready");
    std::string key;
    if (!PS::AwaitText("placed", key, kStepSec)) return;
    if (!WaitGT("the copy of the radio, past its BeginPlay", 60, [&] { return IsReady(key); })) return;
    if (!OwnCatalog(key, c, d)) return;
    const std::wstring wkey(key.begin(), key.end());
    MS::Held held;
    if (!WaitGT("the host's radio with no track, taken and settled here", kStepSec,
                [&] { return SettledOn(wkey, 0, false, held); }))
        return;
    if (!CopyStoppedOn(key, 0, "before its first pick")) return;

    // A pick the host does not have, on a radio that never had a track: the copy ends with none.
    Before before;
    std::string said;
    if (!AskPick(key, c, "c0", before)) return;
    if (!AwaitSignal("h0", "host_done", said)) return;
    if (!TookRefusal(key, 0, before)) return;
    if (!WaitGT("the refusal's hint row", 30, [&] { return HF::CountEmitted(MS::RefusalLine(), before.seq) > 0; })) return;
    CloseInterface();
    PS::Mark("c1");

    // The same pick while the host's radio is stopped on a: the copy goes back to a.
    if (!AwaitSignal("onA", "host_done", said)) return;
    if (!WaitGT("the host's radio, stopped on a, taken and settled here", kStepSec,
                [&] { return SettledOn(wkey, a, false, held); }))
        return;
    if (!CopyStoppedOn(key, a, "before its second pick")) return;
    if (!AskPick(key, c, "c2", before)) return;
    if (!AwaitSignal("h2", "host_done", said)) return;
    if (!TookRefusal(key, a, before)) return;
    CloseInterface();

    // The host plays a track this peer does not have, with the window closed: only the distance makes the line due.
    uint64_t seq1 = 0;
    OnGameThread([&] { seq1 = HF::NewestSeq(); });
    PS::Mark("c3");
    if (!AwaitSignal("hostpick", "host_done", said)) return;
    if (!WaitGT("the host's playing track taken and settled here", kStepSec, [&] { return SettledOn(wkey, d, true, held); }))
        return;
    const float cm = DistanceCm(key);
    if (cm < 0.f || cm > kHearCm) {
        RV::Say(kTag, RV::Outcome::Invalid, "the client stands %.0f cm from the radio, past the 12 m the line is said within", cm);
        return;
    }
    MD::State s;
    if (!ReadDevice(key, s)) {
        RV::Say(kTag, RV::Outcome::Invalid, "this peer's radio could not be read after the host's pick");
        return;
    }
    bool open = false;
    OnGameThread([&] { open = IsOpen(key); });
    if (s.playing || open || !held.silentSaid) {
        RV::Say(kTag, RV::Outcome::Fail, "the host plays a track this peer lacks: the copy reads %s, open=%d, silent line said=%d",
                Describe(s).c_str(), open ? 1 : 0, held.silentSaid ? 1 : 0);
        PS::Mark("client_done", "F");
        return;
    }
    if (!WaitGT("the silent copy's hint row", 30, [&] { return HF::CountEmitted(MS::SilentLine(false), seq1) > 0; })) return;

    // The player picks nothing on the silent copy and changes the mode, which the host judges.
    if (!OpenWatched(key)) return;
    const MS::Counters c0 = Counters();
    Button(kModeButton);
    if (!Asked(c0, "mode change")) return;
    if (!ReadDevice(key, s)) {
        RV::Say(kTag, RV::Outcome::Invalid, "this peer's radio could not be read after its mode change");
        return;
    }
    PS::Mark("c4", std::to_string(s.mode));
    UE_LOGI("media-drill: DONE on client");
}

}  // namespace harness::autotest::media_drill

// coop/dev/mute_drill_players.cpp -- the mute drill's two clients. A speaks, is muted, and judges what reaches it: the
// notices it is told, its voice line, the plate line and the plate head line. B joins late and judges what it sees of
// A: the roster row, the plate, A's line and voice, and the Players page under multivoid.mute. See
// coop/dev/mute_drill.h.

#include "mute_drill_detail.h"

#include "coop/comms/chat_sync.h"
#include "coop/comms/mute_notice.h"
#include "coop/commands/command_sync.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/net/protocol.h"
#include "coop/player/nameplate.h"
#include "coop/player/plate_right.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster_ledger.h"
#include "coop/session/local_grants.h"
#include "coop/text/utf8_codec.h"
#include "coop/voice/voice_chat.h"
#include "l10n/l10n.h"
#include "ue_wrap/core/log.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ui/pause_players/pause_players_dev.h"
#include "ui/pause_players/pause_players_model.h"
#include "ui/voice_lines.h"

#include <windows.h>

#include <cstdint>
#include <string>
#include <string_view>

namespace coop::dev::mute_drill::detail {
namespace {

namespace DC  = coop::dev::drill_chat;
namespace MN  = coop::mute_notice;
namespace NP  = coop::nameplate;
namespace PR  = coop::plate_right;
namespace VC  = coop::voice_chat;
namespace M   = ui::pause_players::model;
namespace Dev = ui::pause_players::dev;
using What = coop::net::MuteNoticeWhat;

constexpr uint32_t kIdleMs = 1800000;    // the peer's last step: the host's end stops it
constexpr uint64_t kLineGapMs = 1000;    // between two lines: the host drops one that comes within 0.66 s of the last
constexpr const char* kVoiceLineMsg = "You are muted: nobody hears you";

struct Player {
    uint32_t                toastBase = 0;       // A: sayings of the plate line before this life's denial
    bool                    lineStood = false;   // A: the muted voice line was seen during the burst
    coop::voice::ChannelCounts heard;            // B: A's voice heard when the leg began
    uint64_t                lineAt = 0;          // A: when it last sent a line
    std::string             reply;               // B: the first reply line to its own mute command
};
Player p;

void OnReply(std::string_view line) {
    if (p.reply.empty()) p.reply = line;
}

uint32_t Taken(What what, MN::Notice* last = nullptr) { return MN::DevReceived(what, last); }

bool OwnRowMuted() {
    return coop::roster_ledger::Get(coop::players::Registry::Get().LocalPeerId()).mutedOnServer;
}

// Whether a line sent now passes the chat's rate. A muted line spends it too.
bool MaySpeak() { return ::GetTickCount64() - p.lineAt >= kLineGapMs; }

// One line and, with `burst`, a burst of synthetic frames and their stop marker.
void Speak(Line line, bool burst) {
    p.lineAt = ::GetTickCount64();
    coop::chat_sync::QueueSend(kLine[line]);
    if (burst) VC::DrillBurst(kBurstFrames, coop::voice::Burst::Talk);
}

bool MutedVoiceLineStands() {
    const ui::voice_lines::View v = ui::voice_lines::Look();
    if (!v.shown) return false;
    const std::wstring want = coop::text::FromUtf8Lossy(l10n::T(kVoiceLineMsg));
    for (int i = 0; i < v.rows; ++i) {
        std::wstring text;
        if (ui::mod_settings::calls::GetText(v.text[i], L"TextBlock", L"GetText", text) && text == want) return true;
    }
    return false;
}

// The plate line, said once since `toastBase`, counted where plate_right says it. It is said in the call that applies
// the denying bits, or at `joined`: judged once the denial is read here and the leg's notices have come, it has been
// said by then or never will be. The second life counts from its start, where the denial is found before the world.
bool OneToast() {
    const uint32_t n = PR::DevSaidCount() - p.toastBase;
    if (n == 0) return PeerFail(Why::ToastMissing, "never said");
    if (n > 1) return PeerFail(Why::ToastTwice, std::to_string(n) + " times");
    return true;
}

// The last Muted notice names a time left in [low, high] seconds, and `reason` when one is given.
bool JudgeNotice(uint32_t low, uint32_t high, const char* reason) {
    MN::Notice n;
    Taken(What::Muted, &n);
    UE_LOGI("mute_drill: A told it is muted: %u s left (from %u to %u), reason '%s'", n.secondsLeft, low, high,
            ue_wrap::log::Text(n.reason).c_str());
    if (n.secondsLeft < low || n.secondsLeft > high)
        return PeerFail(Why::Seconds, std::to_string(n.secondsLeft) + " s");
    if (reason && n.reason != reason) return PeerFail(Why::Reason, "another reason");
    return true;
}

// The plate head line, read in Settings opened in the world, then the screen left. Sub `from` to `from`+2.
bool JudgeHead(int from, bool stands) {
    if (g.sub == from) {
        if (OpenSettings()) g.sub = from + 1;
        return false;
    }
    if (g.sub == from + 1) {
        bool shown = false;
        if (!ReadPlateHead(shown)) return PeerInvalid(Why::Screen, "the plate head line cannot be read");
        UE_LOGI("mute_drill: A in Settings: the plate head line %s", shown ? "stands" : "is gone");
        if (shown != stands) return PeerFail(stands ? Why::HeadMissing : Why::HeadStands, shown ? "stands" : "gone");
        g.sub = from + 2;
        return false;
    }
    return CloseSettings();
}

bool Idle() { return false; }

// ---- A -------------------------------------------------------------------------------------------------------------

bool ArmA() {
    if (!VC::Enabled()) return false;
    // The first life writes the stored choice here, as Settings does, once in the world; the second has written it
    // before its Join (Install), since the rig seeds the ini afresh between the lives. PeerRestore returns it.
    if (g.life == 1) coop::config::SetValue(coop::config_registry::rows::nameplate, "0");
    Send(Code::Ready, static_cast<uint16_t>(g.life));
    return true;
}

bool SpeakFirst() {
    if (g.sub == 0) {
        if (!Went(L0)) return false;
        Speak(kLine0, true);
        g.sub = 1;
        return false;
    }
    if (!VC::DrillBurstIdle()) return false;
    p.toastBase = PR::DevSaidCount();   // the host has returned what an earlier run left
    UE_LOGI("mute_drill: A leg 0: said a line and %d voice frames", kBurstFrames);
    Done(L0);
    return true;
}

bool Denied() {
    if (g.sub == 0) {
        if (!Went(L1) || !PR::DeniedHere()) return false;
        Send(Code::Denied, 0);
        g.sub = 1;
        return false;
    }
    return JudgeHead(1, true);
}

bool MutedInPlay() {
    if (g.sub == 0) {
        if (Taken(What::Muted) < 1 || !MaySpeak()) return false;
        if (!JudgeNotice(3500, 3600, kReason)) return false;
        p.lineStood = false;
        Speak(kLine1, true);
        g.sub = 1;
        return false;
    }
    p.lineStood = p.lineStood || MutedVoiceLineStands();
    if (Taken(What::LineRefused) < 1 || !VC::DrillBurstIdle()) return false;
    if (!p.lineStood) return PeerFail(Why::VoiceLine, "never seen during the burst");
    if (!OneToast()) return false;
    UE_LOGI("mute_drill: A leg 1: told its line was refused, its voice line read muted, the plate line said once");
    Done(L1);
    return true;
}

bool Rejoined() {
    if (g.sub == 0) {
        if (Taken(What::Muted) < 1) return false;
        if (!JudgeNotice(1, 3599, kReason)) return false;
        Speak(kLine3, false);
        g.sub = 1;
        return false;
    }
    if (Taken(What::LineRefused) < 1) return false;
    if (!PR::DeniedHere()) return PeerFail(Why::NotDenied, "after the rejoin");
    if (!OneToast()) return false;
    UE_LOGI("mute_drill: A leg 3: told again after the rejoin, its line refused, the plate line said once in this life");
    Done(L3);
    return true;
}

bool Unmuted() {
    if (g.sub == 0) {
        if (Taken(What::Lifted) < 1 || OwnRowMuted() || !MaySpeak()) return false;
        Speak(kLine4, true);
        g.sub = 1;
        return false;
    }
    if (!VC::DrillBurstIdle()) return false;
    UE_LOGI("mute_drill: A leg 4: told it can talk, said a line and %d voice frames", kBurstFrames);
    Done(L4);
    return true;
}

bool HeadGone() {
    if (g.sub == 0) {
        if (!Went(L4Back) || PR::DeniedHere()) return false;
        g.sub = 1;
    }
    if (!JudgeHead(1, false)) return false;
    Done(L4Back);
    return true;
}

bool MutedByB() {
    if (g.sub == 0) {
        if (Taken(What::Muted) < 2) return false;
        if (!JudgeNotice(1, 6, nullptr)) return false;
        g.sub = 1;
        return false;
    }
    if (Taken(What::Lifted) < 2 || OwnRowMuted() || !MaySpeak()) return false;
    Speak(kLine5, false);
    UE_LOGI("mute_drill: A leg 5: the client's mute ended alone, A said a line");
    Done(L5);
    return true;
}

bool MutedByPage() {
    if (g.sub == 0) {
        if (Taken(What::Muted) < 3) return false;
        if (!JudgeNotice(590, 600, nullptr)) return false;
        Done(L6);
        g.sub = 1;
        return false;
    }
    if (Taken(What::Lifted) < 3) return false;
    UE_LOGI("mute_drill: A leg 6: told of the page's mute and of its end");
    Done(L6Lifted);
    return true;
}

// ---- B -------------------------------------------------------------------------------------------------------------

bool ArmB() {
    if (!VC::Enabled()) return false;
    DC::SeenHas(kLine[kLine0]);   // the first read starts the record B searches
    Send(Code::Ready, 1);
    return true;
}

bool SeesLate() {
    if (!Went(L2)) return false;
    const coop::roster_ledger::Row& a = coop::roster_ledger::Get(kSlotA);
    const bool muted = a.occupied() && a.mutedOnServer, shown = NP::VisibleForSlot(kSlotA);
    UE_LOGI("mute_drill: B leg 2: joined late, A's row says muted=%d, A's plate drawn=%d", muted ? 1 : 0, shown ? 1 : 0);
    if (!muted) return PeerFail(Why::LateRow, "slot 1");
    if (!shown) return PeerFail(Why::LatePlate, "slot 1");
    Done(L2);
    return true;
}

bool Hears() {
    if (g.sub == 0) {
        if (!Went(L4)) return false;
        p.heard = VC::DrillCountsOf(kSlotA);
        g.sub = 1;
        return false;
    }
    const coop::voice::ChannelCounts c = VC::DrillCountsOf(kSlotA);
    if (c.stops == p.heard.stops || !DC::SeenHas(kLine[kLine4])) return false;
    const uint64_t frames = c.otherFrames - p.heard.otherFrames;
    UE_LOGI("mute_drill: B leg 4: A's line arrived and %llu of %d voice frames", static_cast<unsigned long long>(frames),
            kBurstFrames);
    if (frames == 0) return PeerFail(Why::NoFrames, "at B");
    if (frames < kMinFrames) return PeerInvalid(Why::FramesLost, "at B");
    Done(L4);
    return true;
}

// The host's word comes behind the plate change on the ordered stream, so what is drawn here is final.
bool PlateGone() {
    if (!Went(L4Plate)) return false;
    if (NP::VisibleForSlot(kSlotA)) return PeerFail(Why::PlateStays, "slot 1");
    UE_LOGI("mute_drill: B leg 4: A's plate is gone");
    Done(L4Back);
    return true;
}

// The check of the picked card: `offered` as the right gives it. The click that picks a card redraws the details in
// the same call, so a picked card shows its check already.
bool JudgeCheck(int slot, bool offered, int next) {
    if (!PickCard(slot)) return false;
    Dev::VolumeView v;
    Dev::VolumeViewNow(v);
    if ((v.everyone != nullptr) != offered)
        return PeerFail(offered ? Why::CheckMissing : Why::CheckShown, "card of slot " + std::to_string(slot));
    UE_LOGI("mute_drill: B leg 5: the card of slot %d offers Mute for everyone: %d", slot, offered ? 1 : 0);
    g.sub = next;
    return false;
}

bool MutesA() {
    switch (g.sub) {
    case 0:
        if (Went(L5) && coop::session::local_grants::Has(coop::permissions::grants::Projected::Mute)) g.sub = 1;
        return false;
    case 1:
        if (OpenPlayers()) g.sub = 2;
        return false;
    case 2: return JudgeCheck(kSlotA, true, 3);
    case 3: return JudgeCheck(kSlotB, false, 4);
    case 4: return JudgeCheck(0, false, 5);
    case 5:
        if (!PickCard(kSlotA)) return false;
        coop::command_sync::AddReplyObserver(&OnReply);
        coop::command_sync::Submit("mute #" + std::to_string(coop::roster_ledger::Get(kSlotA).playerNo) + " 6s b");
        g.sub = 6;
        return false;
    default:
        if (p.reply.empty()) return false;   // the host's answer to the command
        coop::command_sync::RemoveReplyObserver(&OnReply);
        if (p.reply.rfind("Muted ", 0) != 0) return PeerFail(Why::MuteRefused, p.reply);
        Done(L5);
        return true;
    }
}

// The row's change reaches the page's model and binds its card again in one call, so once the row says muted the
// card's word is final.
bool ReadsCard() {
    if (!Went(L6)) return false;
    const int rank = RankOfSlot(kSlotA);
    const M::Entry* const e = M::At(rank);
    if (!e || !e->muted) return false;
    if (Dev::CardMic(rank) != coop::text::FromUtf8Lossy(l10n::T(kCardWord))) return PeerFail(Why::CardWord, "slot 1");
    UE_LOGI("mute_drill: B leg 6: A's card reads muted on this server");
    Done(L6);
    return true;
}

constexpr Step kFirstLife[] = {
    {"voice chat on", kStepMs, &ArmA},
    {"the host's leg 0", kBootMs, &SpeakFirst},
    {"to be denied hiding, and the plate head line", kStepMs, &Denied},
    {"the mute notice and the line's refusal", kStepMs, &MutedInPlay},
    {"the host's end", kIdleMs, &Idle},
};

constexpr Step kSecondLife[] = {
    {"voice chat on", kStepMs, &ArmA},
    {"to be told of the mute again", kStepMs, &Rejoined},
    {"to be unmuted", kStepMs, &Unmuted},
    {"the plate permission back", kStepMs, &HeadGone},
    {"the client's mute and its end", kStepMs, &MutedByB},
    {"the page's mute and its end", kStepMs, &MutedByPage},
    {"the host's end", kIdleMs, &Idle},
};

constexpr Step kLateJoiner[] = {
    {"voice chat on", kStepMs, &ArmB},
    {"the host's leg 2", kIdleMs, &SeesLate},
    {"A's line and voice after the unmute", kIdleMs, &Hears},
    {"A's plate to go", kStepMs, &PlateGone},
    {"the right to mute and the Players page", kStepMs, &MutesA},
    {"the page's mute on A's card", kIdleMs, &ReadsCard},
    {"the host's end", kIdleMs, &Idle},
};

constexpr Step kBystander[] = {
    {"the pictures' world", kStepMs, &ArmB},
    {"the host's end", kIdleMs, &Idle},
};

template <size_t N>
Script Of(const Step (&steps)[N]) { return {steps, N}; }

}  // namespace

void PeerRestore() {
    if (g.role == Role::A && !g.pictures) coop::config::ResetValue(coop::config_registry::rows::nameplate);
}

Script PlayerScript(Role role, int life, bool picture) {
    g.pictures = picture;
    if (picture) return Of(kBystander);
    if (role == Role::B) return Of(kLateJoiner);
    return life == 2 ? Of(kSecondLife) : Of(kFirstLife);
}

}  // namespace coop::dev::mute_drill::detail

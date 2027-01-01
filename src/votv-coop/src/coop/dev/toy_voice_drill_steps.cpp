// coop/dev/toy_voice_drill_steps.cpp -- the toy voice drill's stage and steps, in the order the host runs them, and its
// pass. See coop/dev/toy_voice_drill.h.

#include "toy_voice_drill_host.h"

#include "coop/dev/drill_props.h"
#include "coop/element/registry.h"
#include "coop/moderation/mute.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster_ledger.h"
#include "coop/session/host_world_settle.h"
#include "coop/voice/toy_voice_host.h"
#include "coop/voice/toy_voice_table.h"
#include "coop/voice/voice_channel.h"

#include "ue_wrap/actors/mic_repeater.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_audio_stream.h"
#include "ue_wrap/engine/engine_pawn.h"  // DestroyActor
#include "ue_wrap/world/profile.h"
#include "ue_wrap/world/save_refusal.h"
#include "ue_wrap/world/world_singleton.h"

#include <windows.h>

namespace coop::dev::toy_voice_drill::host {
namespace {

namespace E  = ue_wrap::engine;
namespace MR = ue_wrap::mic_repeater;
namespace TH = coop::voice::toy::host;
namespace TY = coop::voice::toy;

const int kToyOfA = coop::voice::ToyOf(kSlotA), kMouthOfA = coop::voice::MouthOf(kSlotA), kToyOfH = coop::voice::ToyOf(0);

void* g_spawned[kToys] = {};   // the stage's toys, read until each has its element, then by element
int g_firstLength = 0;         // the first take's length on the main toy
int g_handed = 0;              // A's toy channel at the host before the first play
bool g_sawPlays = false;
uint64_t g_answeredAt = 0;     // when the muted speaker's play was answered

bool SaveHeld() {
    void* const gm = ue_wrap::world_singleton::Gamemode();
    bool off = false;
    if (!gm || !ue_wrap::save_refusal::ReadDisableSave(gm, off)) return false;
    return off || ue_wrap::save_refusal::SetDisableSave(gm, true);
}

void SetToysDown() {
    void* const me = coop::players::Registry::Get().Local();
    void* const cls = peer::ToyClass();  // no toy of this world may have loaded it
    ue_wrap::FVector at{};
    if (!me || !cls || !SaveHeld() || !E::TryGetActorLocation(me, at))
        return Invalid("the stage is not ready (no player, no class, or the save switch)");
    const float dx[kToys] = {100.f, -100.f, 0.f, 0.f}, dy[kToys] = {0.f, 0.f, 100.f, -100.f};
    for (int toy = 0; toy < kToys; ++toy) {
        namespace DP = coop::dev::drill_props;
        if (DP::DropOnFloor(me, cls, nullptr, at.X + dx[toy], at.Y + dy[toy], at.Z + 50.f, 600.f, 50.f, 20.f,
                            &g_spawned[toy]) != DP::Drop::Spawned)
            return Invalid("a toy could not be set down beside the host");
    }
}

bool ToysKnown() {
    for (int toy = 0; toy < kToys; ++toy) {
        const auto eid = coop::element::Registry::Get().EidForActor(g_spawned[toy]);
        if (eid == coop::element::kInvalidId || !coop::dev::drill_props::HasKey(g_spawned[toy]))
            return Lack("a toy set down has no element or no key yet");
        peer::SetToy(toy, eid);
    }
    return true;
}

void Stage() {
    Add("every peer silent and shut", [] {}, [] {
        const uint32_t mine = peer::Safe();
        if (!coop::host_world_settle::Settled()) return Lack("the host's world has not settled");
        if (mine != kSafeAll) return Lack(SafeLack(mine));
        if (!Net().IsSlotWorldReady(kSlotA)) return Lack("slot 1 (A) is not world-ready");
        if (!Net().IsSlotWorldReady(kSlotB)) return Lack("slot 2 (B) is not world-ready");
        if (!g_peer[kSlotA].hello) return Lack("no hello from A");
        return g_peer[kSlotB].hello || Lack("no hello from B");
    }, kPeerBoundMs);
    Add("A's id known, no mute left of a run before", [] {
        g_guidA = Net().ProvedGuidForSlot(kSlotA);
        if (coop::roster_ledger::Get(kSlotA).mutedOnServer) coop::moderation::mute::Unmute(g_guidA.c_str(), "");
    }, [] { return !g_guidA.empty() && !coop::roster_ledger::Get(kSlotA).mutedOnServer; });
    Add("four toys set down", [] { SetToysDown(); }, [] { return ToysKnown(); });
    Add("the toys named to the guests", [] {
        SendToys(kSlotA);
        SendToys(kSlotB);
    });
    Summon(kSlotA);
    Summon(kSlotB);
}

void StepPresses() {
    Press(kSlotA, kSecond, kClear);
    Press(kSlotA, kSecond, kPlay, Answer::Judged);
    Add("1 a play of an empty toy refused, its words said", [] {}, [] {
        const Peer& a = g_peer[kSlotA];
        if (a.reason[kSecond] != static_cast<int>(TY::Reason::NothingRecorded)) {
            Judge("1", false, Format("Play on an empty toy answered %d", a.reason[kSecond]));
            return true;
        }
        if (a.words[kSecond] == 0) return Lack("A has not found the refusal's words in its log");
        Judge("1", true, "Play on an empty toy: NothingRecorded, the words said");
        return true;
    });
    Press(kSlotA, kSecond, kClear);
    Add("1 the next press works", [] {}, [] {
        Judge("1", g_peer[kSlotA].reason[kSecond] == 0,
              Format("Clear after the refusal answered %d", g_peer[kSlotA].reason[kSecond]));
        return true;
    });
    HostPress(kHosts, kRecord);
    Await("H records", kHosts, Is(Held::Recording, 0));
    Talk(0, kNeed);
    HostPress(kHosts, kRecord);
    Await("H's recording held", kHosts, Is(Held::Held, 0));
    Record(kSlotA, kMain, kFirst);
    Add("the first take's length", [] { g_firstLength = Observer().view[kMain].length; });
    Record(kSlotA, kMain, kNeed);
    Add("1 the second take", [] {}, [] {
        const int length = Observer().view[kMain].length;
        Judge("1", length <= g_firstLength - 5, Format("lengths %d and %d tenths", g_firstLength, length));
        return true;
    });
}

void StepPlay() {
    Add("1 meters armed", [] {
        for (const int slot : {0, kSlotB}) {
            ArmMeter(slot, kToyMeter, Kind::Heard, kToyOfA, kMain, kNeed);
            ArmMeter(slot, kMouthMeter, Kind::Heard, kMouthOfA, kNoToy, kNeed);
        }
        ArmMeter(kSlotA, kToyMeter, Kind::Heard, kToyOfA, kMain, kNeed);
        g_handed = peer::ChannelFrames(kToyOfA);
    });
    Press(kSlotB, kMain, kPlay);
    Await("A's recording plays", kMain, Is(Held::Playing, kSlotA));
    TalkBegin(kSlotA, kNeed);
    Said(kSlotA);
    Await("the play ends", kMain, Is(Held::Held, kSlotA));
    Heard("1 A's recording at the toy, A's mouth beside it",
          {{0, kToyMeter}, {0, kMouthMeter}, {kSlotB, kToyMeter}, {kSlotB, kMouthMeter}, {kSlotA, kToyMeter}});
    Add("1 the second take is what played", [] {}, [] {
        const int frames = peer::ChannelFrames(kToyOfA) - g_handed;
        Judge("1", frames >= kNeed * 95 / 100 && frames <= kNeed + 25, Format("%d frames of the toy at the host", frames));
        return true;
    });
}

void StepStreamAndFar() {
    ArmToy("2 the stream's meter", {0}, Kind::Heard, kSecond, 100, kToyOfA);
    Press(kSlotA, kSecond, kStream);
    Await("A streams", kSecond, StreamingBy(kSlotA));
    TalkBegin(kSlotA, kNeed);
    Progress();
    Press(kSlotA, kSecond, kStream);  // stops while speaking
    Await("the stream ends", kSecond, Is(Held::Empty));
    Said(kSlotA);
    Add("2 the stream's meter goes", [] { peer::Drop(3u); });
    PlayHeard("2 a play after a stream", {0, kSlotA, kSlotB}, kNeed);
    Add("2 A goes 30 m away", [] {
        g_base = g_peer[kSlotA].theres;
        Send(kSlotA, Word::Away, 0);
    }, [] {
        if (g_peer[kSlotA].theres <= g_base) return Lack("A has not said it is at the bed");
        if (g_peer[kSlotA].there < 30) Invalid(Format("A is only %d m from the toy", g_peer[kSlotA].there));
        return true;
    });
    PlayHeard("2 a play with A far ends by itself", {0, kSlotB}, kNeed);
    PlayHeard("2 and a second play sounds", {0, kSlotB}, kNeed);
    Summon(kSlotA);
}

void StepMute(bool red) {
    PlayCut("3 the host's mute cuts the play", [] { Mute(true); }, red ? Part::Info : Part::Must);
    Press(kSlotB, kMain, kPlay, Answer::Judged);
    Add("3 the next play refused with its words", [] {}, [] {
        const Peer& b = g_peer[kSlotB];
        const bool refused = b.reason[kMain] == static_cast<int>(TY::Reason::SpeakerMuted);
        if (refused && b.words[kMain] == 0) return Lack("B has not found the refusal's words in its log");
        Judge("3 refusal", refused, Format("Play answered %d, mode %d", b.reason[kMain], b.view[kMain].mode), Part::RedRefusal);
        return true;
    });
    Await("no play stands", kMain, Is(Held::Held, kSlotA));
    Mute(false);
    PlayHeard("3 heard after the unmute", {0, kSlotA, kSlotB}, kNeed);
    if (red) return;

    PlayCut("3 A mutes themselves in a play", [] {
        Add("A mutes themselves", [] { Send(kSlotA, Word::MuteSelf, 1); });
    }, Part::Must);
    ArmToy("3 a muted speaker's play", {0, kSlotB}, Kind::Heard, kMain, kNeed, kToyOfA);
    Press(kSlotB, kMain, kPlay);
    Add("it ends at once", [] { g_answeredAt = ::GetTickCount64(); }, [] {
        if (Observer().view[kMain].mode != static_cast<int>(Held::Held)) return false;
        // Measured against the take: with no end of its own the play would stand for all of it.
        const int ms = static_cast<int>(::GetTickCount64() - g_answeredAt), take = Observer().view[kMain].length * 100;
        Judge("3 self-muted ends", ms < take / 2, Format("a play of a %d ms take stood %d ms", take, ms));
        return true;
    });
    Results("3 a muted speaker's play says nothing", {{0, kToyMeter}, {kSlotB, kToyMeter}}, [] {
        for (const int slot : {0, kSlotB})
            Judge("3 self-muted", g_peer[slot].meter[kToyMeter].frames <= 2, Numbers(slot, kToyMeter));
    });
    Add("A unmutes themselves", [] { Send(kSlotA, Word::MuteSelf, 0); });
    PlayHeard("3 heard after A's own unmute", {0, kSlotB}, kNeed);
}

void StepMuteForMe() {
    Add("4 B turns A down to nothing", [] { Send(kSlotB, Word::Volume, kSlotA << 8); });
    Add("4 meters armed", [] {
        float master = 0.f;  // the game's own volume lies on every gain read here
        if (ue_wrap::profile::ReadSettingsMasterVolume(master) && master < 0.05f)
            return Invalid(Format("the game's Master volume is %.2f: no gain can be told from silence", master));
        ArmMeter(0, kToyMeter, Kind::Heard, kToyOfA, kMain, kNeed);
        ArmMeter(0, kMouthMeter, Kind::Heard, kMouthOfA, kNoToy, kNeed);
        ArmMeter(kSlotB, kToyMeter, Kind::Hush, kToyOfA, kMain, kNeed);
        ArmMeter(kSlotB, kMouthMeter, Kind::Hush, kMouthOfA, kNoToy, kNeed);
    });
    Press(kSlotB, kMain, kPlay);
    Await("A's recording plays", kMain, Is(Held::Playing, kSlotA));
    TalkBegin(kSlotA, kNeed);
    Said(kSlotA);
    Await("the play ends", kMain, Is(Held::Held, kSlotA));
    Results("4 heard at H, silent at B", {{0, kToyMeter}, {0, kMouthMeter}, {kSlotB, kToyMeter}, {kSlotB, kMouthMeter}}, [] {
        for (const int id : {kToyMeter, kMouthMeter})
            Judge("4 H", g_peer[0].meter[id].ok && g_peer[0].meter[id].gainMilli > 10, Numbers(0, id));
        Judge("4 B toy", g_peer[kSlotB].meter[kToyMeter].ok, Numbers(kSlotB, kToyMeter), Part::RedHush);
        Judge("4 B mouth", g_peer[kSlotB].meter[kMouthMeter].ok, Numbers(kSlotB, kMouthMeter));
    });
    Add("4 B turns A up again", [] { Send(kSlotB, Word::Volume, (kSlotA << 8) | 1u); });
}

void StepRejoin() {
    Press(kSlotA, kSecond, kStream);
    Await("A streams", kSecond, StreamingBy(kSlotA));
    Press(kSlotB, kMain, kPlay, Answer::Judged);
    Add("5 a play refused while A streams", [] {}, [] {
        const Peer& b = g_peer[kSlotB];
        const bool refused = b.reason[kMain] == static_cast<int>(TY::Reason::VoiceElsewhere);
        if (refused && b.words[kMain] == 0) return Lack("B has not found the refusal's words in its log");
        Judge("5 refused", refused, Format("Play answered %d", b.reason[kMain]));
        return true;
    });
    Add("B leaves", [] { Send(kSlotB, Word::Leave, 0); }, [] {
        if (Net().IsSlotConnected(kSlotB)) return Lack("B's slot is still connected");
        g_peer[kSlotB] = Peer{};
        UE_LOGI("[TOY-VOICE-DRILL] host: B left");
        return true;
    });
    Add("B comes back", [] {}, [] {
        if (!Net().IsSlotWorldReady(kSlotB)) return Lack("B is not back and world-ready");
        return g_peer[kSlotB].hello || Lack("no hello from the B that came back");
    }, kPeerBoundMs);
    Add("the toys named to B", [] { SendToys(kSlotB); });
    Add("5 B has the table", [] {
        g_base = g_peer[kSlotB].fenced[kHosts];
        for (const int toy : {kMain, kSecond, kHosts}) Send(kSlotB, Word::Fence, static_cast<uint32_t>(toy));
    }, [] {
        const Peer& b = g_peer[kSlotB];
        if (b.fenced[kHosts] <= g_base) return Lack("B has not told what it holds of the toys");
        const Seen &m = b.fence[kMain], &s = b.fence[kSecond], &h = b.fence[kHosts];
        Judge("5 table", m.mode == static_cast<int>(Held::Held) && m.speaker == kSlotA &&
                             s.mode == static_cast<int>(Held::Streaming) && s.streamer == kSlotA &&
                             h.mode == static_cast<int>(Held::Held) && h.speaker == 0,
              Format("main %d/%d, second %d/%d, host's %d/%d (mode/speaker or streamer)", m.mode, m.speaker, s.mode,
                     s.streamer, h.mode, h.speaker));
        return true;
    });
    ArmToy("5 the joiner's meter", {0, kSlotB}, Kind::Heard, kSecond, kNeed, kToyOfA);
    Talk(kSlotA, kNeed);
    Heard("5 the joiner hears the stream", {{0, kToyMeter}, {kSlotB, kToyMeter}});
}

void StepEnds() {
    Press(kSlotA, kSecond, kStream);
    Await("the stream ends", kSecond, Is(Held::Empty));
    Record(kSlotA, kSecond, kNeed);
    Record(kSlotA, kPocket, kNeed);
    Summon(kSlotB);
    PlayCut("6 the toy destroyed in a play", [] {
        Add("the main toy destroyed", [] {
            void* const toy = peer::ToyActor(kMain);
            if (!toy) return Invalid("the main toy is gone before it was destroyed");
            E::DestroyActor(toy);
        });
    }, Part::Must);
    NoEntry("6 the destroyed toy has no entry", kSlotB, kMain);
    Add("A pockets a toy that holds A's recording", [] {
        g_base = g_peer[kSlotA].pocketed;
        Send(kSlotA, Word::Pocket, kPocket);
    }, [] {
        if (g_peer[kSlotA].pocketed <= g_base) return Lack("A has not said it pocketed the toy");
        return !peer::ToyActor(kPocket) || Lack("the pocketed toy still stands at the host");
    });
    NoEntry("6 the pocketed toy has no entry", kSlotB, kPocket);
    Add("A leaves for good", [] { Send(kSlotA, Word::Leave, 1); }, [] { return !Net().IsSlotConnected(kSlotA); });
    NoEntry("6 A's second toy is empty when A is gone", kSlotB, kSecond);
    Add("B leaves for good", [] { Send(kSlotB, Word::Leave, 1); }, [] { return !Net().IsSlotConnected(kSlotB); });
}

// Asked of the rule only, nothing pressed: the toys the host alone, or a guest, would press.
void Rules() {
    void* const own = peer::ToyActor(kHosts);
    void* const bare = peer::ToyActor(kSecond);
    TY::Facts held{true, false}, empty{true, false};
    if (!own || !bare || !MR::ReadGameUse(own, held.gameRuns, held.gameRecorded) ||
        !MR::ReadGameUse(bare, empty.gameRuns, empty.gameRecorded))
        return Invalid("a toy of the rules' check does not read");
    const auto who = [](TY::Op op, TY::Mode mode, const TY::Facts& f) { return TY::TakerOf(op, mode, f).taker; };
    Judge("7 over a held recording the game records and streams",
          who(TY::Op::Record, TY::Mode::Held, held) == TY::Taker::Game &&
              who(TY::Op::Stream, TY::Mode::Held, held) == TY::Taker::Game,
          "asked, nothing pressed");
    Judge("7 an empty toy is the game's",
          who(TY::Op::Record, TY::Mode::Empty, empty) == TY::Taker::Game &&
              who(TY::Op::Play, TY::Mode::Empty, empty) == TY::Taker::Game &&
              who(TY::Op::Stream, TY::Mode::Empty, empty) == TY::Taker::Game,
          "asked, nothing pressed");
    void* const wave = E::CreateStreamingSoundWave();  // empty and never fed; it can capture nothing
    TY::Facts recorded{true, false}, guest{false, true};
    if (!wave || !MR::WriteRecorded(bare, wave)) return Invalid("a toy could not be given a recording of the game");
    const bool read = MR::ReadGameUse(bare, recorded.gameRuns, recorded.gameRecorded) &&
                      MR::ReadGameUse(bare, guest.gameRuns, guest.gameRecorded);
    MR::ClearRecorded(bare);  // in the same tick
    if (!read || !recorded.gameRecorded) return Invalid("the recording laid on a toy does not read");
    const TY::Whose clear = TY::TakerOf(TY::Op::Clear, TY::Mode::Empty, guest);
    Judge("7 over the game's recording",
          who(TY::Op::Play, TY::Mode::Empty, recorded) == TY::Taker::Game &&
              who(TY::Op::Play, TY::Mode::Empty, guest) == TY::Taker::Refused &&
              clear.taker == TY::Taker::Ours && clear.emptiesGame,
          "host plays by the game, a guest's play refused, a guest's clear empties");
}

void StepAlone() {
    ArmToy("7 the host's own meter", {0}, Kind::Heard, kHosts, kNeed, kToyOfH);
    Add("7 the host alone plays its recording", [] { g_sawPlays = false; });
    HostPress(kHosts, kPlay);
    Add("7 the play ends", [] {}, [] {
        const bool plays = TH::Plays(0);
        g_sawPlays |= plays;
        return g_sawPlays && !plays;
    });
    Heard("7 the host alone hears its own recording", {{0, kToyMeter}});
    Add("7 the rules", [] { Rules(); });
}

}  // namespace

void Build(bool red) {
    Stage();
    StepPresses();
    if (red) {
        StepMute(true);
        StepMuteForMe();
        Add("the red's verdict", [] { RedVerdict(); });
        return;
    }
    StepPlay();
    StepStreamAndFar();
    StepMute(false);
    StepMuteForMe();
    StepRejoin();
    StepEnds();
    StepAlone();
    Add("the verdict", [] {
        Pass("a toy's voice is heard at the toy, cut by mutes and ends, refused where it should be, and the host alone keeps "
             "its own");
    });
}

}  // namespace coop::dev::toy_voice_drill::host

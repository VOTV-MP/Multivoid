// coop/dev/toy_voice_drill_acts.cpp -- what an act of the toy voice drill's host does: a press, speech, a meter and its
// judgment, a mute, a guest moved or asked. See coop/dev/toy_voice_drill_host.h.

#include "toy_voice_drill_host.h"

#include "coop/commands/command_sync.h"
#include "coop/moderation/mute.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster_ledger.h"
#include "coop/props/prop_act_judge.h"
#include "coop/session/teleport_client.h"
#include "coop/voice/toy_voice_host.h"
#include "coop/voice/toy_voice_table.h"
#include "coop/voice/voice_channel.h"

#include "ue_wrap/actors/mic_repeater.h"
#include "ue_wrap/actors/prop_use.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"

namespace coop::dev::toy_voice_drill::host {
namespace {

namespace E  = ue_wrap::engine;
namespace MR = ue_wrap::mic_repeater;
namespace TH = coop::voice::toy::host;
namespace TY = coop::voice::toy;

constexpr int kAsks = 20;      // answers a guest gives about an entry that is to be gone
constexpr int kProgress = 55;  // frames heard at the host before an act cuts a play: a guest, some frames behind, has kHeardFirst
const int kToyOfA = coop::voice::ToyOf(kSlotA);
uint32_t g_saidBase = 0;  // a speech begun: presses made while it runs keep their own count

// SayDone asks the speaker's machine for its word: the press was taken.
bool Taken(int reason) {
    return reason == static_cast<int>(TY::Reason::None) || reason == static_cast<int>(TY::Reason::SayDone);
}

bool MutedOnServer(int slot) { return coop::roster_ledger::Get(slot).mutedOnServer; }

}  // namespace

bool PlayingAtHost(int toy) { return TH::Plays(toy == kHosts ? 0 : kSlotA); }

const Peer& Observer() { return g_peer[Net().IsSlotConnected(kSlotB) && g_peer[kSlotB].hello ? kSlotB : kSlotA]; }

std::function<bool(const Seen&)> Is(Held mode, int speaker) {
    return [mode, speaker](const Seen& s) {
        return s.mode == static_cast<int>(mode) && (speaker < 0 || s.speaker == speaker);
    };
}

std::function<bool(const Seen&)> StreamingBy(int slot) {
    return [slot](const Seen& s) { return s.mode == static_cast<int>(Held::Streaming) && s.streamer == slot; };
}

void Await(const char* what, int toy, std::function<bool(const Seen&)> pred) {
    Add(what, [] {}, [toy, pred] { return pred(Observer().view[toy]); });
}

// The host's rule is asked first, and the drill presses only what it says is ours.
void Press(int slot, int toy, uint8_t action, Answer wanted) {
    Add("a guest's press answered", [slot, toy, action] {
        void* const actor = peer::ToyActor(toy);
        TY::Facts facts{false, true};
        if (!actor || !MR::ReadGameUse(actor, facts.gameRuns, facts.gameRecorded)) return Invalid("the pressed toy is gone");
        const auto mode = static_cast<TY::Mode>(Observer().view[toy].mode);
        if (TY::TakerOf(static_cast<TY::Op>(action), mode, facts).taker != TY::Taker::Ours)
            return Invalid("the rule does not give the press to us");
        g_base = g_peer[slot].answers[toy];
        Send(slot, Word::Press, (static_cast<uint32_t>(toy) << 8) | action);
    }, [slot, toy, action, wanted] {
        const Peer& p = g_peer[slot];
        if (p.answers[toy] <= g_base) return Lack("no state has answered the guest's press");
        if (wanted == Answer::Taken && !Taken(p.reason[toy]))
            Judge("a guest's press taken", false,
                  Format("slot %d, toy %d, button %d answered %d", slot, toy, action, p.reason[toy]));
        return true;
    });
}

// The game's body of the press is cancelled by the drill's watch and by the lane.
void HostPress(int toy, uint8_t action) {
    Add("the host's press", [toy, action] {
        void* const me = coop::players::Registry::Get().Local();
        void* const actor = peer::ToyActor(toy);
        void* const root = actor ? E::RootComponentOf(actor) : nullptr;
        ue_wrap::FVector at{};
        TY::Facts facts{true, Net().IsSlotConnected(kSlotA) || Net().IsSlotConnected(kSlotB)};
        if (!me || !actor || !root || !E::TryGetActorLocation(actor, at) ||
            !MR::ReadGameUse(actor, facts.gameRuns, facts.gameRecorded))
            return Invalid("the host's toy does not read");
        const auto mode = static_cast<TY::Mode>(Observer().view[toy].mode);
        if (TY::TakerOf(static_cast<TY::Op>(action), mode, facts).taker != TY::Taker::Ours)
            return Invalid("the rule does not give the host's press to us");
        const uint32_t eid = peer::ToyEid(toy);
        const uint32_t before = HostAnswered(eid).count;
        if (!ue_wrap::prop_use::CallActionOptionIndex(actor, me, root, at, action, root))
            return Invalid("the host's press did not run");
        const Answered now = HostAnswered(eid);  // the host's lane answers inside the call
        if (now.count == before || !Taken(now.reason))
            Judge("the host's press taken", false,
                  Format("toy %d, button %d: %s, reason %d", toy, action, now.count == before ? "no answer" : "refused", now.reason));
    });
}

void ArmMeter(int slot, int id, Kind kind, int channel, int toy, int need) {
    g_peer[slot].got[id] = false;
    g_peer[slot].meter[id] = MeterResult{};
    const MeterSpec spec{kind, channel, toy, need};
    if (slot == 0) peer::Arm(id, spec);
    else Send(slot, Word::Arm, PackArm(id, spec));
}

void ArmToy(const char* what, std::initializer_list<int> slots, Kind kind, int toy, int need, int channel) {
    const std::vector<int> who(slots);
    Add(what, [who, kind, toy, need, channel] {
        for (const int slot : who) ArmMeter(slot, kToyMeter, kind, channel, toy, need);
    });
}

void Talk(int slot, int frames) {
    Add("speech said", [slot, frames] {
        g_base = g_peer[slot].talked;
        if (slot == 0) peer::Talk(frames);
        else Send(slot, Word::Talk, static_cast<uint32_t>(frames));
    }, [slot] { return slot == 0 ? peer::TalkDone() : g_peer[slot].talked > g_base; });
}

void TalkBegin(int slot, int frames) {
    Add("speech begins", [slot, frames] {
        g_saidBase = g_peer[slot].talked;
        Send(slot, Word::Talk, static_cast<uint32_t>(frames));
    });
}

void Said(int slot) {
    Add("speech said", [] {}, [slot] { return g_peer[slot].talked > g_saidBase; });
}

std::string Numbers(int slot, int id) {
    const MeterResult& r = g_peer[slot].meter[id];
    const char* who = slot == 0 ? "H" : slot == kSlotA ? "A" : "B";
    return Format("%s %s: %d frames, %.0f dBFS, %d cm, gain %d/1000, %d after the end", who, id == kToyMeter ? "toy" : "mouth",
                  r.frames, r.levelDb, r.placeCm, r.gainMilli, r.extra);
}

void Results(const char* what, std::vector<std::pair<int, int>> wanted, std::function<void()> judge) {
    Add(what, [wanted] {
        for (const auto& [slot, id] : wanted) {
            if (slot == 0) peer::End(1u << id);
            else Send(slot, Word::End, 1u << id);
        }
    }, [wanted, judge] {
        for (const auto& [slot, id] : wanted)
            if (!g_peer[slot].got[id]) return Lack("a meter's result has not come");
        judge();
        return true;
    });
}

void Heard(const char* part, std::vector<std::pair<int, int>> wanted, Part kind) {
    Results(part, wanted, [part, wanted, kind] {
        for (const auto& [slot, id] : wanted) Judge(part, g_peer[slot].meter[id].ok, Numbers(slot, id), kind);
    });
}

void Progress() {
    Add("a play heard before it is cut", [] {}, [] { return peer::Frames(kToyMeter) >= kProgress; });
}

void PlayHeard(const char* part, std::initializer_list<int> slots, int need) {
    const std::vector<int> who(slots);
    ArmToy(part, slots, Kind::Heard, kMain, need, kToyOfA);
    Press(kSlotB, kMain, kPlay);
    Await("the play starts", kMain, Is(Held::Playing, kSlotA));
    Await("the play ends", kMain, Is(Held::Held, kSlotA));
    std::vector<std::pair<int, int>> wanted;
    for (const int slot : who) wanted.push_back({slot, kToyMeter});
    Heard(part, wanted);
}

// The Cut meters end by themselves, when their peer sees the play end.
void PlayCut(const char* part, std::function<void()> cut, Part kind) {
    Add(part, [] {
        for (const int slot : {0, kSlotA, kSlotB}) ArmMeter(slot, kToyMeter, Kind::Cut, kToyOfA, kMain, kNeed);
    });
    Press(kSlotB, kMain, kPlay);
    Await("the play starts", kMain, Is(Held::Playing, kSlotA));
    Progress();
    cut();
    Add(part, [] {}, [part, kind] {
        for (const int slot : {0, kSlotA, kSlotB})
            if (!g_peer[slot].got[kToyMeter]) return Lack("a peer has not seen the cut play end");
        for (const int slot : {0, kSlotA, kSlotB})
            Judge(part, g_peer[slot].meter[kToyMeter].ok, Numbers(slot, kToyMeter), kind);
        return true;
    });
}

void Mute(bool on) {
    Add(on ? "the host mutes A" : "the host unmutes A", [on] {
        if (on)
            coop::command_sync::Submit("mute #" + std::to_string(coop::roster_ledger::Get(kSlotA).playerNo) +
                                       " 1h toy voice drill");
        else
            coop::moderation::mute::Unmute(g_guidA.c_str(), "");
    }, [on] { return MutedOnServer(kSlotA) == on; });
}

void Record(int slot, int toy, int frames) {
    Press(slot, toy, kRecord);
    Await("a recording begins", toy, Is(Held::Recording, slot));
    Talk(slot, frames);
    Press(slot, toy, kRecord);
    Await("the recording held", toy, Is(Held::Held, slot));
}

void Summon(int slot) {
    Add("a guest brought to the host", [slot] {
        coop::net::TeleportClientPayload at{}, theirs{};
        if (!coop::teleport_client::PoseOfSlot(slot, theirs))
            return Invalid(Format("slot %d has no body with a place at the host", slot));
        if (!coop::teleport_client::PoseOfSlot(0, at) ||
            coop::teleport_client::MoveSlotTo(slot, Net().peerGenerationForSlot(slot), at) !=
                coop::teleport_client::MoveResult::Moved)
            Invalid("a guest could not be brought to the host");
    }, [slot] {
        void* const main = peer::ToyActor(kMain);
        void* const second = peer::ToyActor(kSecond);
        if (!main || !second) return Lack("a toy does not stand at the host");
        const auto s = static_cast<uint8_t>(slot);
        return (coop::prop_act_judge::InReach(Net(), s, main) && coop::prop_act_judge::InReach(Net(), s, second)) ||
               Lack("the guest's body is out of reach of the toys");
    });
}

// The guest answers with the state of a toy that it holds now: a toy with no entry holds an empty one.
// The host may tell an end a few ticks after the event the drill saw, so an entry is asked about again, kAsks times.
void NoEntry(const char* part, int slot, int toy) {
    static int s_asked = 0;
    const auto ask = [slot, toy] {
        g_base = g_peer[slot].fenced[toy];
        Send(slot, Word::Fence, static_cast<uint32_t>(toy));
        ++s_asked;
    };
    Add(part, [ask] {
        s_asked = 0;
        ask();
    }, [part, slot, toy, ask] {
        if (g_peer[slot].fenced[toy] <= g_base) return Lack("the guest has not told what it holds of the toy");
        const Seen& s = g_peer[slot].fence[toy];
        if (s.mode != static_cast<int>(Held::Empty) && s_asked < kAsks) {
            ask();
            return Lack("the guest still holds an entry of the toy");
        }
        Judge(part, s.mode == static_cast<int>(Held::Empty), Format("slot %d holds mode %d of toy %d", slot, s.mode, toy));
        return true;
    });
}

void SendToys(int slot) {
    for (int toy = 0; toy < kToys; ++toy)
        Send(slot, Word::Toy, (static_cast<uint32_t>(toy) << 16) | (peer::ToyEid(toy) & 0xFFFFu));
}

}  // namespace coop::dev::toy_voice_drill::host

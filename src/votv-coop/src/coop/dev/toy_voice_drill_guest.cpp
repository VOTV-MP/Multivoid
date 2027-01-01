// coop/dev/toy_voice_drill_guest.cpp -- what every peer of the toy voice drill does (the speech, the silence, the toys as it
// sees them, the meters), and what A and B do and say on the host's words. See coop/dev/toy_voice_drill.h.

#include "coop/dev/toy_voice_drill.h"

#include "drive_drill_verbs.h"
#include "toy_voice_drill_words.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/dev/drill_peer.h"
#include "coop/dev/drill_speech.h"
#include "coop/dev/drill_waits.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/shelter_spot.h"
#include "coop/props/mic_repeater_gate.h"
#include "coop/props/prop_act_request.h"
#include "coop/session/player_handshake.h"
#include "coop/session/teleport_client.h"
#include "coop/text/utf8_codec.h"
#include "coop/voice/toy_voice_table.h"
#include "coop/voice/voice_channel.h"
#include "coop/voice/voice_chat.h"
#include "coop/voice/voice_engine_play.h"

#include "ue_wrap/actors/inventory.h"
#include "ue_wrap/actors/mic_repeater.h"
#include "ue_wrap/actors/prop_use.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/game_mix_tap.h"
#include "ue_wrap/facts/function_row.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <vector>

namespace coop::dev::toy_voice_drill {
namespace {

namespace DM   = coop::dev::drill_marker;
namespace E    = ue_wrap::engine;
namespace Gate = coop::mic_repeater_gate::dev;
namespace MR   = ue_wrap::mic_repeater;
namespace R    = ue_wrap::reflection;
namespace SG   = ue_wrap::script_gate;
namespace Tap  = ue_wrap::game_mix_tap;
namespace VC   = coop::voice_chat;
using coop::voice::toy::Reason;

constexpr DM::Tag kTag = DM::Tag::kToyVoice;
constexpr int kMeters = 16;
constexpr int kFrame = coop::dev::drill_speech::kFrame;
constexpr int kMostFrames = 200;        // the longest thing said
constexpr uint64_t kQuietMs = 500;      // no new frame for this long, counted from an end
constexpr int kAfterEnd = 25;           // frames that may still arrive after an end (500 ms)
constexpr int kHeardFirst = 40;         // a cut play was running: this many frames had arrived
constexpr double kSpeechRms = 3276.8;   // -20 dBFS

// The watch on the buttons: the drill's own, and toy_voice's, whose liveness is asked by its tag.
UE_FACT_FN(kRowAction, "toy_voice_drill", L"prop_micRepeater_C", L"actionOptionIndex", Declared);
constexpr int kTagProductAction = 0x54560001;  // coop/voice/toy_voice_client's watch
constexpr int kTagDrillAction = 0x54440001;    // 'TD'

SG::Verdict OnActionPre(const SG::Call& c) {
    static R::ParamOffset sAction{L"action"};
    const int32_t off = sAction.Of(c.function);
    if (off < 0 || !c.locals) return SG::Verdict::Run;
    const uint8_t* const ref = SG::OutParamPtr(c, off);
    const uint8_t action = *(ref ? ref : c.locals + off);
    return action == kRecord || action == kStream ? SG::Verdict::Cancel : SG::Verdict::Run;
}

// ---- the speech --------------------------------------------------------------------------------------------------

struct Speech {
    std::vector<int16_t> samples;
    size_t at = 0, end = 0;
    uint32_t calls = 0;  // the frames the capture has taken from the source
};
std::shared_ptr<Speech> g_speech;
std::vector<bool> g_loud;  // for each frame of the speech, whether it is loud (the clip's own mask)
bool g_talking = false;
bool g_blanked = false;
uint64_t g_blankedAt = 0;

// The five frames a level covers, ending at the n-th said, are all loud.
bool LoudRun(int n) {
    if (n < 5 || n > static_cast<int>(g_loud.size())) return false;
    for (int i = n - 5; i < n; ++i)
        if (!g_loud[i]) return false;
    return true;
}

// ---- the toys and the meters -------------------------------------------------------------------------------------

uint32_t g_eids[kToys] = {coop::element::kInvalidId, coop::element::kInvalidId, coop::element::kInvalidId,
                          coop::element::kInvalidId};

struct Meter {
    bool on = false, ready = false;
    MeterSpec spec;
    int base = 0, atEnd = 0;
    uint64_t lastNew = 0;
    bool endSeen = false, playSeen = false, gainSeen = false;
    MeterResult out;
};
Meter g_meters[kMeters];

void Sample(Meter& m) {
    const auto status = coop::voice::engine_play::StatusOf(m.spec.channel);
    if (status.open && m.out.frames >= 5) {  // not the gain an earlier play's voice was left with
        m.gainSeen = true;
        m.out.gainMilli = (std::max)(m.out.gainMilli, static_cast<int>(status.gain * 1000.0f + 0.5f));
    }
    if (!LoudRun(m.out.frames)) return;
    const float level = VC::DrillChannelLevel(m.spec.channel);
    if (level <= 0.0f) return;
    m.out.levelDb = (std::max)(m.out.levelDb, 20.0f * std::log10(level));
    if (m.spec.toy == kNoToy) return;
    float at[3] = {};
    ue_wrap::FVector toy{};
    void* const actor = peer::ToyActor(m.spec.toy);
    int cm = 100000;  // no place is a wrong place
    if (actor && E::TryGetActorLocation(actor, toy) && VC::DrillChannelPlace(m.spec.channel, at)) {
        const float dx = at[0] - toy.X, dy = at[1] - toy.Y, dz = at[2] - toy.Z;
        cm = static_cast<int>(std::sqrt(dx * dx + dy * dy + dz * dz));
    }
    m.out.placeCm = (std::max)(m.out.placeCm, cm);
}

void Done(Meter& m, bool ok) {
    m.on = false;
    m.ready = true;
    m.out.ok = ok;
}

void TickOne(Meter& m, uint64_t now, bool (*playing)(int toy)) {
    const int n = peer::ChannelFrames(m.spec.channel) - m.base;
    if (n != m.out.frames) {
        m.out.frames = n;
        m.lastNew = now;
    }
    Sample(m);
    const bool quiet = m.endSeen && now - m.lastNew >= kQuietMs;
    const bool enough = n * 100 >= m.spec.need * 95;
    switch (m.spec.kind) {
    case Kind::Heard: {
        const bool placed = m.spec.toy == kNoToy || (m.out.placeCm >= 0 && m.out.placeCm <= 50);
        if (enough && m.out.levelDb > -40.0f && placed) Done(m, true);
        else if (quiet) Done(m, false);
        return;
    }
    case Kind::Hush:
        if (m.gainSeen && m.out.gainMilli > 2 && n > 0) Done(m, false);
        else if (enough) Done(m, m.gainSeen);
        else if (quiet) Done(m, false);
        return;
    case Kind::Cut: {
        const bool plays = playing(m.spec.toy);
        if (plays) m.playSeen = true;
        if (m.playSeen && !plays && !m.endSeen) {  // the end, as this peer sees it
            m.endSeen = true;
            m.atEnd = n;
            m.lastNew = now;
        }
        if (!m.endSeen) return;
        m.out.extra = n - m.atEnd;
        const bool cut = m.atEnd >= kHeardFirst && m.atEnd <= m.spec.need - kAfterEnd;
        const int heard = m.atEnd;
        if (m.out.extra > kAfterEnd) {
            m.out.frames = heard;
            Done(m, false);
        } else if (now - m.lastNew >= kQuietMs) {
            m.out.frames = heard;
            Done(m, cut);
        }
        return;
    }
    }
}

// ---- the guest ---------------------------------------------------------------------------------------------------

struct Shown {
    uint32_t eid;
    Seen seen;
    Answered host;  // the host's own presses of it, on the host
};
std::vector<Shown> g_shown;  // every toy's last state on this peer

struct Guest {
    coop::net::Session* session = nullptr;  // set by the first tick
    bool hello = false, done = false;
    uint32_t read = 0;  // the host's words done
    uint64_t since = 0;
    uint32_t startsTold = 0;
    int pocket = kNoToy;
    int32_t pocketHad = 0;
    bool away = false;
    ue_wrap::FVector bed{};
    int words = kNoToy;  // the toy whose refusal's words are being waited for
    std::string needle;
    uint64_t pressedAt = 0;  // the log's length at this peer's last press
};
Guest g;
coop::dev::DrillWaits g_waits{"TOY-VOICE-DRILL"};

bool MeterRunning() {
    return std::any_of(std::begin(g_meters), std::end(g_meters), [](const Meter& m) { return m.on; });
}

// What this guest waits for now, said by its waits.
const char* Lacks() {
    if (g_talking) return "the speech is not said yet";
    if (g.away) return "not at the bed yet";
    if (g.pocket != kNoToy) return "the pocket is not granted yet";
    if (g.words != kNoToy) return "the refusal's words are not in the log yet";
    if (MeterRunning()) return "a meter has not ended";
    return "the host's next word";
}

void Waiting(const char* why) {
    if (g_waits.For(why))
        UE_LOGI("[TOY-VOICE-DRILL] guest reads: %u of the host's words done, talking %d, pocket %d, words %d, first meter "
                "%d frames", g.read, g_talking ? 1 : 0, g.pocket, g.words, g_meters[0].out.frames);
}

// To the host. A marker does not say who sent it: the word's top bit says B.
void Send(coop::net::Session& s, Word word, uint32_t value) {
    const uint32_t fromB = coop::players::Registry::Get().LocalPeerId() == kSlotB ? 0x80000000u : 0u;
    DM::Send(s, kTag, Token(word, value) | fromB);
}

void Stuck(coop::net::Session& s, const char* why) {
    UE_LOGW("[TOY-VOICE-DRILL] guest: cannot go on -- %s", why);
    Send(s, Word::Stuck, 0);
    g.done = true;
}

const Shown* ShownOf(uint32_t eid) {
    for (const Shown& shown : g_shown)
        if (shown.eid == eid) return &shown;
    return nullptr;
}

bool PlayingHere(int toy) {
    const Shown* const shown = ShownOf(g_eids[toy]);
    return shown && shown->seen.mode == static_cast<int>(coop::voice::toy::Mode::Playing);
}

void SendState(coop::net::Session& s, int toy, const Seen& seen, Word word) {
    if (word == Word::State) Send(s, Word::Length, (static_cast<uint32_t>(toy) << 16) | static_cast<uint32_t>(seen.length));
    Send(s, word, PackState(toy, seen));
}

void Tell(coop::net::Session& s, int toy, const Seen& seen);

// What words::Refused says for a refusal the drill meets, with the name it puts in.
std::string WordsOf(const Seen& seen) {
    const std::string name = coop::text::ToUtf8(
        seen.speaker == coop::players::Registry::Get().LocalPeerId()
            ? coop::player_handshake::LocalNickname()
            : coop::player_handshake::NicknameForSlot(seen.speaker));
    switch (static_cast<Reason>(seen.reason)) {
    case Reason::SpeakerMuted: return name + " is muted";
    case Reason::VoiceElsewhere: return name + "'s voice is on another toy";
    case Reason::NothingRecorded: return "There is no recording";
    default: return {};
    }
}

// A toy's state to the host; an answer to this peer's own press with words is checked in the log.
void Tell(coop::net::Session& s, int toy, const Seen& seen) {
    SendState(s, toy, seen, Word::State);
    if (seen.presser != coop::players::Registry::Get().LocalPeerId() || WordsOf(seen).empty()) return;
    g.words = toy;
    g.needle = WordsOf(seen);
}

void Press(coop::net::Session& s, void* me, int toy, uint8_t action) {
    void* const actor = peer::ToyActor(toy);
    void* const root = actor ? E::RootComponentOf(actor) : nullptr;
    ue_wrap::FVector at{};
    if (!actor || !root || !E::TryGetActorLocation(actor, at)) return Stuck(s, "the toy it is to press does not stand here");
    g.pressedAt = coop::dev::drill_peer::LogSize();
    UE_LOGI("[TOY-VOICE-DRILL] guest: pressing action %u on toy %d", action, toy);
    if (!ue_wrap::prop_use::CallActionOptionIndex(actor, me, root, at, action, root)) Stuck(s, "a press did not run");
}

void Away(coop::net::Session& s, void* me) {
    const coop::shelter_spot::Target bed = coop::shelter_spot::Choose(me);
    ue_wrap::FRotator rot{};
    if (bed.kind == coop::shelter_spot::Kind::None || !E::TryGetActorRotation(me, rot) ||
        !coop::teleport_client::ApplyLocally({bed.x, bed.y, bed.z, 0.f, rot.Yaw, 0.f}))
        return Stuck(s, "the teleport to the bed did not run");
    g.bed = {bed.x, bed.y, bed.z};
    g.away = true;
}

void Pocket(coop::net::Session& s, void* me, int toy) {
    void* const actor = peer::ToyActor(toy);
    if (!actor) return Stuck(s, "the toy it is to pocket does not stand here");
    g.pocketHad = ue_wrap::inventory::LivePersonalStoreCount();
    const bool taken = coop::dev::drive_drill_verbs::Pocket(me, actor);
    if (!taken && coop::prop_act_request::dev::PendingId() == 0) return Stuck(s, "the pocket was refused");
    g.pocket = toy;
}

void Do(coop::net::Session& s, void* me, Word word, uint32_t v) {
    switch (word) {
    case Word::Toy: {
        const int toy = static_cast<int>(v >> 16);
        if (toy >= kToys) return;
        peer::SetToy(toy, v & 0xFFFFu);
        if (const Shown* const shown = ShownOf(g_eids[toy])) Tell(s, toy, shown->seen);  // a joiner was told before it knew the toy
        return;
    }
    case Word::Press: return Press(s, me, static_cast<int>(v >> 8), static_cast<uint8_t>(v & 0xFFu));
    case Word::Talk: return peer::Talk(static_cast<int>(v));
    case Word::Arm: {
        MeterSpec spec;
        const int id = UnpackArm(v, spec);
        return peer::Arm(id, spec);
    }
    case Word::End: return peer::End(v);
    case Word::Drop: return peer::Drop(v);
    case Word::MuteSelf:
        UE_LOGI("[TOY-VOICE-DRILL] guest: mutes itself %s", v ? "on" : "off");
        return VC::SetMuted(v != 0);
    case Word::Volume:
        UE_LOGI("[TOY-VOICE-DRILL] guest: the volume of slot %u is %u", v >> 8, v & 1u);
        return VC::SetSlotVolume(static_cast<int>(v >> 8), (v & 1u) != 0 ? 1.0f : 0.0f);
    case Word::Away: return Away(s, me);
    case Word::Pocket: return Pocket(s, me, static_cast<int>(v));
    case Word::Fence: {
        const int toy = static_cast<int>(v);
        const Shown* const shown = ShownOf(g_eids[toy]);
        return SendState(s, toy, shown ? shown->seen : Seen{}, Word::Fenced);
    }
    case Word::Leave:
        if (v == 0) UE_LOGI("[TOY-VOICE-DRILL] B leaves for the rejoin");
        else UE_LOGI("[TOY-VOICE-DRILL] guest: leaves for good");
        coop::dev::drill_peer::LeaveForRejoin("toy voice drill: a guest leaves");
        g.done = true;
        return;
    default: return;
    }
}

// The acts that take time.
void Tasks(coop::net::Session& s, void* me) {
    if (g_talking && peer::TalkDone()) Send(s, Word::Talked, 0);
    if (g.away) {
        ue_wrap::FVector at{}, toy{};
        if (E::TryGetActorLocation(me, at) && std::hypot(at.X - g.bed.X, at.Y - g.bed.Y) < 150.f) {
            void* const main = peer::ToyActor(kMain);
            if (!main || !E::TryGetActorLocation(main, toy)) return Stuck(s, "the main toy does not stand here");
            const float m = std::hypot(at.X - toy.X, at.Y - toy.Y) / 100.f;
            UE_LOGI("[TOY-VOICE-DRILL] guest: at the bed, %.0f m from the main toy", m);
            Send(s, Word::There, static_cast<uint32_t>(m));
            g.away = false;
        }
    }
    if (g.pocket != kNoToy && coop::prop_act_request::dev::PendingId() == 0 &&
        ue_wrap::inventory::LivePersonalStoreCount() == g.pocketHad + 1) {
        Send(s, Word::Pocketed, static_cast<uint32_t>(g.pocket));
        g.pocket = kNoToy;
    }
    if (g.words != kNoToy && coop::dev::drill_peer::LoggedSince(g.pressedAt, g.needle.c_str())) {
        UE_LOGI("[TOY-VOICE-DRILL] guest: the refusal's words are said (%s)", g.needle.c_str());
        Send(s, Word::Refusal, static_cast<uint32_t>(g.words));
        g.words = kNoToy;
    }
}

void SendMeters(coop::net::Session& s) {
    for (int id = 0; id < kMeters; ++id) {
        MeterResult r;
        if (!peer::Take(id, r)) continue;
        const uint32_t head = static_cast<uint32_t>(id) << 16;
        const int level = std::clamp(static_cast<int>(-r.levelDb * 10.0f), 0, 1000);
        Send(s, Word::MFrames, head | static_cast<uint32_t>(std::clamp(r.frames, 0, 65535)));
        Send(s, Word::MLevel, head | static_cast<uint32_t>(level));
        Send(s, Word::MPlace, head | static_cast<uint32_t>(std::clamp(r.placeCm < 0 ? 65535 : r.placeCm, 0, 65535)));
        Send(s, Word::MGain, head | static_cast<uint32_t>(std::clamp(r.gainMilli, 0, 65535)));
        Send(s, Word::MExtra, head | static_cast<uint32_t>(std::clamp(r.extra, 0, 65535)));
        Send(s, Word::MDone, head | (r.ok ? 1u : 0u));
    }
}

}  // namespace

namespace peer {

bool Load(std::string& why) {
    const std::string path = coop::config::ResolveString(coop::config_registry::rows::noise_drill_wav);
    const char* reason = "noise_drill_wav is empty";
    std::vector<int16_t> samples;
    if (!path.empty()) samples = coop::dev::drill_speech::ReadSpeech(path, reason);
    if (samples.size() < static_cast<size_t>(kMostFrames) * kFrame) {
        why = std::string("the speech file: ") + (samples.empty() ? reason : "under four seconds");
        return false;
    }
    coop::dev::drill_speech::Clip clip;
    coop::dev::drill_speech::BuildClip(samples, clip);
    g_loud = clip.loud;
    double energy = 0.0;
    for (const int16_t v : samples) energy += static_cast<double>(v) * v;
    if (energy <= 0.0) {
        why = "the speech file is silent";
        return false;
    }
    const double gain = kSpeechRms / std::sqrt(energy / samples.size());
    for (int16_t& v : samples) v = static_cast<int16_t>(std::clamp(v * gain, -32768.0, 32767.0));
    bool run = false;
    for (int n = 5; n <= 150 && !run; ++n) run = LoudRun(n);
    if (!run) {
        why = "the speech file has no 100 ms of loud speech in its first three seconds";
        return false;
    }
    g_speech = std::make_shared<Speech>();
    g_speech->samples = std::move(samples);
    VC::DrillCaptureSource([speech = g_speech](int16_t* frame) {
        ++speech->calls;
        if (speech->at + kFrame <= speech->end) {
            std::memcpy(frame, speech->samples.data() + speech->at, kFrame * sizeof(int16_t));
            speech->at += kFrame;
        } else {
            std::memset(frame, 0, kFrame * sizeof(int16_t));
        }
    });
    return true;
}

bool Watch() { return SG::WatchName(kRowAction, kTagDrillAction, &OnActionPre, nullptr); }

uint32_t Safe() {
    uint32_t bits = 0;
    if (Gate::GuardLive() && SG::IsEnabled() && SG::NameWatchLive(kRowAction, kTagProductAction) &&
        SG::NameWatchLive(kRowAction, kTagDrillAction))
        bits |= kSafeGuard;
    if (g_speech && g_speech->calls >= 50) bits |= kSafeSource;
    if (!g_blanked) {  // the listener blanks what the engine plays; it is held for the rest of the process
        Tap::DrillBlankOutput();
        if (Tap::Acquire()) {
            g_blanked = true;
            g_blankedAt = Tap::Mix().written.load(std::memory_order_acquire);
        }
    }
    if (g_blanked && Tap::Mix().written.load(std::memory_order_acquire) > g_blankedAt + 4800) bits |= kSafeBlank;
    // The other output, a device of the mod's own, is not on the engine's mix and would sound.
    if (VC::ThroughGame() && VC::Enabled() && VC::MicrophoneOpen()) bits |= kSafeThrough;
    return bits;
}

void* ToyClass() {
    namespace CRs = ue_wrap::class_resolve;
    return CRs::ResolveClass(MR::kClassName, CRs::AnyFamily(), CRs::Load::Immediate).cls;
}

void Talk(int frames) {
    if (!g_speech) return;
    g_speech->at = 0;
    g_speech->end = static_cast<size_t>(frames) * kFrame;
    g_talking = true;
    VC::DrillBurst(frames, coop::voice::Burst::Talk);
}

bool TalkDone() {
    if (!g_talking || !VC::DrillBurstIdle()) return false;
    g_talking = false;
    return true;
}

void SetToy(int toy, uint32_t eid) { g_eids[toy] = eid; }
uint32_t ToyEid(int toy) { return g_eids[toy]; }
void* ToyActor(int toy) { return toy < kToys ? coop::element::LivePropActor(g_eids[toy]) : nullptr; }

int ChannelFrames(int channel) {
    const auto c = VC::DrillChannelCounts(channel);
    return static_cast<int>(c.radioFrames + c.otherFrames);
}

void Arm(int id, const MeterSpec& spec) {
    Meter& m = g_meters[id] = Meter{};
    m.on = true;
    m.spec = spec;
    m.base = ChannelFrames(spec.channel);
    m.lastNew = ::GetTickCount64();
}

void End(uint32_t mask) {
    for (int id = 0; id < kMeters; ++id) {
        if (!(mask & (1u << id)) || !g_meters[id].on) continue;
        g_meters[id].endSeen = true;
        g_meters[id].lastNew = ::GetTickCount64();
    }
}

void Drop(uint32_t mask) {
    for (int id = 0; id < kMeters; ++id)
        if (mask & (1u << id)) g_meters[id].on = g_meters[id].ready = false;
}

void TickMeters(bool (*playing)(int toy)) {
    const uint64_t now = ::GetTickCount64();
    for (Meter& m : g_meters)
        if (m.on) TickOne(m, now, playing);
}

bool Take(int id, MeterResult& out) {
    if (!g_meters[id].ready) return false;
    g_meters[id].ready = false;
    out = g_meters[id].out;
    return true;
}

int Frames(int id) { return g_meters[id].out.frames; }

}  // namespace peer

Answered HostAnswered(uint32_t eid) {
    const Shown* const shown = ShownOf(eid);
    return shown ? shown->host : Answered{};
}

void GuestState(const coop::net::ToyVoiceStatePayload& p) {
    Seen seen;
    seen.mode = p.mode;
    seen.speaker = p.speaker < kNobodySlot ? p.speaker : kNobodySlot;
    seen.streamer = p.streamer < kNobodySlot ? p.streamer : kNobodySlot;
    seen.presser = p.presser < kNobodySlot ? p.presser : kNobodySlot;
    seen.reason = p.reason;
    seen.length = p.length;
    auto at = std::find_if(g_shown.begin(), g_shown.end(), [&p](const Shown& s) { return s.eid == p.eid; });
    if (at == g_shown.end()) at = g_shown.insert(g_shown.end(), {p.eid, seen, {}});
    at->seen = seen;
    if (seen.presser == 0) at->host = {at->host.count + 1, seen.reason};
    if (!g.session || !g.hello || g.done) return;
    for (int toy = 0; toy < kToys; ++toy)
        if (g_eids[toy] == p.eid) Tell(*g.session, toy, seen);
}

void GuestTick(coop::net::Session& s) {
    g.session = &s;
    if (g.done) return;
    void* const me = coop::players::Registry::Get().Local();
    if (!me) return Waiting("this guest has no player yet");
    if (!coop::dev::drill_peer::ClientSettled()) return Waiting("this guest's world has not settled");
    if (!g.since) g.since = ::GetTickCount64();
    if (!g.hello) {
        const uint32_t safe = peer::Safe();
        const bool loaded = peer::ToyClass() != nullptr;
        if ((safe != kSafeAll || !loaded) && ::GetTickCount64() - g.since < 120'000)  // then the host's INVALID names it
            return Waiting(!loaded ? "the toy's class does not load" : SafeLack(safe));
        g.hello = true;
        UE_LOGI("[TOY-VOICE-DRILL] guest: hello, silent and shut: %u of %u", safe, kSafeAll);
        Send(s, Word::Hello, safe);
    }
    for (; g.startsTold < host::StartsStopped(); ++g.startsTold) Send(s, Word::Started, 0);
    while (!g.done && g.read < DM::Count(kTag)) {
        const uint32_t token = DM::TokenAt(kTag, g.read++);
        Do(s, me, static_cast<Word>(token >> 24), token & 0xFFFFFFu);
    }
    if (g.done) return;
    Tasks(s, me);
    peer::TickMeters(&PlayingHere);
    SendMeters(s);
    Waiting(Lacks());
}

}  // namespace coop::dev::toy_voice_drill

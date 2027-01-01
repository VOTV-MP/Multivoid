// coop/dev/echo_drill.cpp -- see coop/dev/echo_drill.h. The entry, the two peers' roles and the verdict's one voice.
//
// The host walks the parts as steps and judges each on what it sees; the client only does as the host's markers say. A marker's
// token is a word in the top byte and its value below it.

#include "coop/dev/echo_drill.h"

#include "echo_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/dev/drill_speech.h"
#include "coop/dev/drill_waits.h"
#include "coop/net/session.h"
#include "coop/player/roster.h"
#include "coop/session/rig_verdict.h"
#include "coop/voice/voice_chat.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"  // ExecuteConsoleCommand
#include "ue_wrap/engine/game_mix_tap.h"
#include "ui/mod_settings/mod_settings.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>

namespace coop::dev::echo_drill {
namespace detail {

void Info(const char* fmt, ...) {
    char buf[600];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    UE_LOGI("[ECHO-DRILL] %s", buf);
}

}  // namespace detail

namespace {

namespace CF = coop::config;
namespace CR = coop::config_registry;
namespace DM = coop::dev::drill_marker;
namespace RV = coop::rig_verdict;
namespace Tap = ue_wrap::game_mix_tap;
namespace VC = coop::voice_chat;
using detail::Clips;
using detail::Info;

constexpr DM::Tag kTag = DM::Tag::kEcho;
constexpr uint32_t kPlayTone = 1;  // host: send the test sine for `value` frames
constexpr uint32_t kTalkClip = 2;  // host: take clip F in the microphone's place and talk until told to end
constexpr uint32_t kEnd = 3;       // host: stop, and take the sine back
constexpr uint32_t kHello = 4;     // client: in, with its tone in Hz; 0 when its speech file did not read
constexpr uint32_t kTalking = 5;   // client: clip F is being sent

constexpr int kSpeaker = 1;                     // the client's slot
constexpr int kToneFrames = 250;                // 5 s of sine
constexpr size_t kSettle = 250, kMeasure = 250; // 5 s each, in frames of the capture's record
constexpr uint64_t kBinFrames = 9600;           // the ring's last 200 ms
constexpr uint64_t kLate = 2880, kLateLeast = 960, kLateMost = 7680;  // the host's source behind the ring: 60 ms
constexpr float kRoomGain = 0.251f;             // -12 dB
constexpr float kOwnGain = 0.355f;              // the host's own voice, -9 dB: some 10 dB over the echo
constexpr double kSpeechRms = 3276.8;           // -20 dBFS
constexpr int64_t kPeerBoundMs = 300000, kStepBoundMs = 60000, kFilterBoundMs = 180000;  // each may only say INVALID
constexpr const char* kThroughGameWhy = "To use this, turn on 3D voice through the game's audio.";

enum class Step { Peer, Filter, Count, Tone, Off, On, Over, Gone, Back };
constexpr const char* kStepWaits[] = {
    "the voice played through the game", "A: the filter's own run", "B: five seconds of the mix",
    "B: the client's tone in the mix, and its end", "C: the echo measured with the row off",
    "C: the echo measured with the row on", "C: the host speaking over the echo",
    "C: the devices' new start with the through-game row off",
    "C: the devices' new start with the through-game row on"};
static_assert(sizeof(kStepWaits) / sizeof(*kStepWaits) == static_cast<size_t>(Step::Back) + 1);
coop::dev::DrillWaits g_waits{"ECHO-DRILL"};

// What the host's source handed out over the frames of the measure in hand: those after the next `skip`, kMeasure of them.
// `own` is the host's voice alone, before the echo is added. Game thread, as the source is.
struct Fed {
    size_t skip = 0, frames = 0;
    double energy = 0.0, own = 0.0;
    double Dbfs(double of) const {
        const double samples = static_cast<double>(frames) * coop::voice::EchoCanceller::kSamples;
        return 10.0 * std::log10(of / (samples + 1e-9) / (32768.0 * 32768.0) + 1e-20);
    }
    double Dbfs() const { return Dbfs(energy); }
};

struct Host {
    Step step = Step::Peer;
    bool over = false;
    int64_t since = 0;        // when the step began
    uint32_t seen = 0;        // markers read
    bool hello = false, talking = false;
    uint32_t toneHz = 0;
    std::shared_ptr<const Clips> clips;
    std::shared_ptr<detail::FilterRun> filter;
    uint64_t written0 = 0;    // part B's count
    bool heard = false;       // the client's voice has arrived in this step
    double before = 0.0, mix = 0.0;  // part B: the bin before the tone, and the loudest the whole mix was while it was sent
    bool stands = false;      // part B held; the next step waits for the tone's end
    uint32_t reopens = 0;     // the devices' count when this step asked for a new start
    size_t from = 0;          // the capture record's first frame to measure
    double off = 0.0, on = 0.0, spoken = 0.0;
    std::shared_ptr<Fed> fed;  // part C's source
    double sourceOff = 0.0;    // its level in the arm with the row off
    bool rowsSaved = false, echo0 = false, game0 = true;
} g_h;

// The drill's hold of the mix, begun once and kept to the end of the process. With the window not in front the engine takes the
// sound down again only some time after it is told to, and until then nothing but the blanking listener keeps it from the speakers.
bool g_mixHeld = false;

struct Client {
    bool hello = false, awaiting = false, source = false;
    uint32_t seen = 0, reopens = 0;
    std::shared_ptr<const Clips> clips;
} g_c;

int64_t NowMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

bool NextWord(uint32_t& seen, uint32_t& word, uint32_t& value) {
    if (seen >= DM::Count(kTag)) return false;
    const uint32_t token = DM::TokenAt(kTag, seen++);
    word = token >> 24;
    value = token & 0xFFFFFF;
    return true;
}

void SendWord(coop::net::Session& session, uint32_t word, uint32_t value) {
    if (!DM::Send(session, kTag, (word << 24) | (value & 0xFFFFFF))) Info("the marker of word %u was not sent", word);
}

// Clips F and N: the two halves of the speech file, each brought to -20 dBFS. Null with `why` set.
std::shared_ptr<const Clips> LoadClips(std::string& why) {
    const std::string path = CF::ResolveString(CR::rows::noise_drill_wav);
    if (path.empty()) {
        why = "noise_drill_wav is empty";
        return nullptr;
    }
    const char* reason = "";
    const std::vector<int16_t> speech = coop::dev::drill_speech::ReadSpeech(path, reason);
    const size_t half = speech.size() / 2;
    if (half < static_cast<size_t>(coop::dev::drill_speech::kRate)) {
        why = speech.empty() ? std::string("the speech file ") + reason : "the speech file is under two seconds";
        return nullptr;
    }
    auto clips = std::make_shared<Clips>();
    clips->played.assign(speech.begin(), speech.begin() + half);
    clips->voice.assign(speech.begin() + half, speech.end());
    for (std::vector<int16_t>* clip : {&clips->played, &clips->voice}) {
        double energy = 0.0;
        for (const int16_t s : *clip) energy += static_cast<double>(s) * s;
        if (energy <= 0.0) {
            why = "a half of the speech file is silent";
            return nullptr;
        }
        const double gain = kSpeechRms / std::sqrt(energy / clip->size());
        for (int16_t& s : *clip) s = static_cast<int16_t>(std::clamp(s * gain, -32768.0, 32767.0));
    }
    return clips;
}

// The host's microphone: the game's own mix, 60 ms late and 12 dB down. The lambda's state is its own, so each start of the
// capture, which takes a fresh copy, finds its place in the ring anew. With `own`, the host's voice (clip N) is added to it after
// the first kSettle frames, in which the filter learns the echo alone.
std::function<void(int16_t*)> TapSource(std::shared_ptr<Fed> fed, std::shared_ptr<const Clips> own = nullptr) {
    return [fed, own, learn = kSettle, at = size_t{0}, read = uint64_t{0}, placed = false, moved = false](int16_t* frame) mutable {
        const Tap::Ring& ring = Tap::Mix();
        const uint64_t written = ring.written.load(std::memory_order_acquire);
        const int64_t lag = static_cast<int64_t>(written - read);
        if (!placed || lag < static_cast<int64_t>(kLateLeast) || lag > static_cast<int64_t>(kLateMost)) {
            if (placed && !moved) {
                moved = true;
                Info("the host's source was %lld frames behind the mix and took its place anew", static_cast<long long>(lag));
            }
            placed = true;
            read = written > kLate ? written - kLate : 0;
        }
        for (int i = 0; i < coop::voice::EchoCanceller::kSamples; ++i) {
            const float* const f = ring.frame[(read + i) % Tap::Ring::kFrames];
            frame[i] = static_cast<int16_t>(std::clamp(0.5f * (f[0] + f[1]) * kRoomGain * 32767.f, -32768.f, 32767.f));
        }
        read += coop::voice::EchoCanceller::kSamples;
        double voice = 0.0;
        if (own && learn) {
            --learn;
        } else if (own) {
            for (int i = 0; i < coop::voice::EchoCanceller::kSamples; ++i) {
                const float x = own->voice[at++ % own->voice.size()] * kOwnGain;
                voice += static_cast<double>(x) * x;
                frame[i] = static_cast<int16_t>(std::clamp(frame[i] + x, -32768.f, 32767.f));
            }
        }
        if (fed->skip) {
            --fed->skip;
        } else if (fed->frames < kMeasure) {
            fed->own += voice;
            for (int i = 0; i < coop::voice::EchoCanceller::kSamples; ++i) fed->energy += static_cast<double>(frame[i]) * frame[i];
            ++fed->frames;
        }
    };
}

std::function<void(int16_t*)> ClipSource(std::shared_ptr<const Clips> clips) {
    return [clips, at = size_t{0}](int16_t* frame) mutable {
        for (int i = 0; i < coop::voice::EchoCanceller::kSamples; ++i) frame[i] = clips->played[at++ % clips->played.size()];
    };
}

// The power of the ring's last 200 ms in the one bin at `hz` (Goertzel), and of all of it.
void RingPower(double hz, double& bin, double& all) {
    const Tap::Ring& ring = Tap::Mix();
    const uint64_t end = ring.written.load(std::memory_order_acquire);
    const double turn = 2.0 * std::cos(2.0 * 3.14159265358979 * hz / Tap::kRate);
    double s1 = 0.0, s2 = 0.0, sum = 0.0;
    for (uint64_t at = end - kBinFrames; at < end; ++at) {
        const float* const f = ring.frame[at % Tap::Ring::kFrames];
        const double x = 0.5 * (f[0] + f[1]);
        const double s0 = x + turn * s1 - s2;
        s2 = s1;
        s1 = s0;
        sum += x * x;
    }
    const double frames = static_cast<double>(kBinFrames);
    bin = 2.0 * (s1 * s1 + s2 * s2 - turn * s1 * s2) / (frames * frames);
    all = sum / frames;
}

// The level of what the capture would encode over kMeasure frames from `from`, in dBFS. False while they are not all there.
bool Measured(size_t from, double& dbfs) {
    const std::vector<coop::voice::TestFrame>& record = VC::DrillCaptureRecord();
    if (record.size() < from + kMeasure) return false;
    double sum = 0.0;
    for (size_t i = from; i < from + kMeasure; ++i) sum += static_cast<double>(record[i].outRms) * record[i].outRms;
    dbfs = 10.0 * std::log10(sum / kMeasure / (32768.0 * 32768.0) + 1e-20);
    return true;
}

bool SetRow(const CR::FlagRow& row, bool on) {
    CF::SetValue(row, on ? "1" : "0");
    return CF::ResolveFlag(row) == on;
}

void Restore() {
    VC::DrillCaptureSource({});
    if (g_h.rowsSaved) {
        if (g_h.echo0) CF::SetValue(CR::rows::voice_echo_cancellation, "1");
        else CF::ResetValue(CR::rows::voice_echo_cancellation);
        if (g_h.game0) CF::ResetValue(CR::rows::voice_through_game);
        else CF::SetValue(CR::rows::voice_through_game, "0");
        g_h.rowsSaved = false;
    }
}

void Say(coop::net::Session& session, RV::Outcome outcome, const char* fmt, ...) {
    if (g_h.over) return;
    g_h.over = true;
    char why[RV::detail::kReasonChars];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(why, sizeof(why), fmt, args);
    va_end(args);
    RV::Say("echo", outcome, "%s", why);
    SendWord(session, kEnd, 0);
    Restore();
}

void Go(Step step) {
    g_h.step = step;
    g_h.since = NowMs();
    g_h.heard = false;
    g_h.from = 0;
}

// A step of part C that asked for a new start of the devices goes on once it is made.
bool Reopened() { return VC::Reopens() > g_h.reopens; }

// Takes the drill's hold of the mix, for parts B and C. The listener blanks what goes to the device before it is on the mix, and
// only then is the engine's muting taken off: a rig's window is not the one in front, and the engine takes such a window's sound
// down to nothing before the mix. False with the verdict said.
bool HoldMix(coop::net::Session& session, const char* part) {
    if (g_mixHeld) return true;
    Tap::DrillBlankOutput();
    if (!Tap::Acquire()) {
        Say(session, RV::Outcome::Fail, "%s: the tap was refused", part);
        return false;
    }
    g_mixHeld = true;
    if (ue_wrap::engine::ExecuteConsoleCommand(L"au.DisableAppVolume 1")) return true;
    Say(session, RV::Outcome::Invalid, "%s: the engine's console took no command: the mix may be muted", part);
    return false;
}

// Part C's beginning, and the red run's whole: the drill's own hold of the tap, the row off, the mix as the host's microphone, and
// the client talking.
void BeginWiring(coop::net::Session& session) {
    if (!HoldMix(session, "C")) return;
    g_h.reopens = VC::Reopens();
    if (!SetRow(CR::rows::voice_echo_cancellation, false))
        return Say(session, RV::Outcome::Invalid, "C: the echo row did not take off");
    g_h.fed = std::make_shared<Fed>();
    VC::DrillCaptureSource(TapSource(g_h.fed));
    SendWord(session, kTalkClip, 0);
    Go(Step::Off);
}

// The 5 s of settling and the 5 s measured, both counted from the client's voice being heard. False while they run.
bool ArmMeasured(coop::net::Session& session, double& dbfs) {
    const bool talking = VC::PeerVoiceStateFor(kSpeaker).talking;
    if (!g_h.heard) {
        if (!talking) return false;
        g_h.heard = true;
        g_h.from = VC::DrillCaptureRecord().size() + kSettle;
        *g_h.fed = Fed{kSettle};
        return false;
    }
    if (!talking) {
        Say(session, RV::Outcome::Invalid, "C: the client's voice stopped while its echo was being measured");
        return false;
    }
    return Measured(g_h.from, dbfs);
}

void StepPeer(coop::net::Session& session) {
    if (!session.IsSlotWorldReady(kSpeaker) || !VC::MicrophoneOpen() || !g_h.hello) {
        g_waits.For(!session.IsSlotWorldReady(kSpeaker) ? "the client's world to be ready"
                    : !VC::MicrophoneOpen()             ? "the host's capture to open"
                                                        : "the client's hello");
        if (NowMs() - g_h.since > kPeerBoundMs)
            Say(session, RV::Outcome::Invalid, "no client in the world with its hello (voice on, echo_drill=1 on both)");
        return;
    }
    if (!g_h.toneHz) return Say(session, RV::Outcome::Invalid, "the client's speech file did not read (noise_drill_wav)");
    // Parts B and C hear the client through the game's own sound: the row is on from here, and the output is followed to it.
    if (!g_h.rowsSaved) {
        g_h.echo0 = CF::ResolveFlag(CR::rows::voice_echo_cancellation);
        g_h.game0 = CF::ResolveFlag(CR::rows::voice_through_game);
        g_h.rowsSaved = true;
        g_h.since = NowMs();
        if (!SetRow(CR::rows::voice_through_game, true))
            return Say(session, RV::Outcome::Invalid, "the through-game row did not take on");
    }
    if (!VC::ThroughGame()) {
        g_waits.For(kStepWaits[0]);
        if (NowMs() - g_h.since > kStepBoundMs)
            Say(session, RV::Outcome::Invalid, "the client's voice is not played through the game's sound");
        return;
    }
    if (CF::ResolveFlag(CR::rows::echo_wire_off)) {
        Info("echo_wire_off: the capture passes the filter by, and the drill starts at C");
        return BeginWiring(session);
    }
    std::string why;
    g_h.clips = LoadClips(why);
    if (!g_h.clips) return Say(session, RV::Outcome::Invalid, "%s", why.c_str());
    g_h.filter = detail::StartFilterRun(g_h.clips);
    Info("A: the filter alone runs on a thread of its own");
    Go(Step::Filter);
}

void StepFilter(coop::net::Session& session) {
    if (!g_h.filter->done.load(std::memory_order_acquire)) {
        if (NowMs() - g_h.since > kFilterBoundMs) Say(session, RV::Outcome::Invalid, "A: the filter's run did not end");
        return;
    }
    if (g_h.filter->invalid) return Say(session, RV::Outcome::Invalid, "%s", g_h.filter->what);
    if (!g_h.filter->pass) return Say(session, RV::Outcome::Fail, "%s", g_h.filter->what);
    if (!HoldMix(session, "B")) return;
    g_h.written0 = Tap::Mix().written.load(std::memory_order_acquire);
    Go(Step::Count);
}

void StepCount(coop::net::Session& session) {
    const int64_t ms = NowMs() - g_h.since;
    if (ms < 5000) return;
    const double counted = static_cast<double>(Tap::Mix().written.load(std::memory_order_acquire) - g_h.written0);
    const double expected = static_cast<double>(Tap::kRate) * ms / 1000.0;
    Info("B: the tap counted %.0f frames in %lld ms, %.0f expected", counted, static_cast<long long>(ms), expected);
    if (std::fabs(counted - expected) > 0.02 * expected)
        return Say(session, RV::Outcome::Fail, "B: the tap counted %.0f frames in %lld ms, %.0f expected", counted,
                   static_cast<long long>(ms), expected);
    SendWord(session, kPlayTone, kToneFrames);
    Go(Step::Tone);
}

// The bin is taken the moment the client's voice arrives, before it is played, and then every tick while it goes on. Part C begins
// once the tone has ended, so that its own measure hears the clip alone.
void StepTone(coop::net::Session& session) {
    const bool talking = VC::PeerVoiceStateFor(kSpeaker).talking;
    if (g_h.stands) {
        if (!talking) BeginWiring(session);
        else if (NowMs() - g_h.since > kStepBoundMs) Say(session, RV::Outcome::Invalid, "B: the client's tone did not end");
        return;
    }
    double bin = 0.0, all = 0.0;
    RingPower(g_h.toneHz, bin, all);
    if (!g_h.heard) {
        if (talking) {
            g_h.heard = true;
            g_h.before = bin;
            g_h.mix = all;
        } else if (NowMs() - g_h.since > kStepBoundMs) {
            Say(session, RV::Outcome::Invalid, "B: the client's tone never arrived");
        }
        return;
    }
    g_h.mix = std::max(g_h.mix, all);
    const double over = 10.0 * std::log10((bin + 1e-20) / (g_h.before + 1e-20));
    if (bin > 1e-10 && over >= 20.0) {   // the floor keeps the noise of a silent bin from counting
        g_h.stands = true;
        Info("B: the client's %u Hz stands %.1f dB over what was there", g_h.toneHz, over);
        return;
    }
    if (talking) {
        if (NowMs() - g_h.since > kStepBoundMs) Say(session, RV::Outcome::Invalid, "B: the client's tone did not end");
        return;
    }
    if (g_h.mix < 1e-8)
        return Say(session, RV::Outcome::Invalid,
                   "B: the game's mix held nothing while the tone was sent");
    Say(session, RV::Outcome::Fail, "B: the client's %u Hz never stood 20 dB over what was there in the game's mix", g_h.toneHz);
}

void StepOff(coop::net::Session& session) {
    if (NowMs() - g_h.since > kStepBoundMs) return Say(session, RV::Outcome::Invalid, "C: the row off was not measured in time");
    if (!Reopened() || !g_h.talking || !ArmMeasured(session, g_h.off)) return;
    g_h.sourceOff = g_h.fed->Dbfs();
    Info("C: with echo cancellation off the echo is sent at %.1f dBFS; the source was at %.1f dBFS", g_h.off, g_h.sourceOff);
    if (g_h.off <= -45.0)
        return Say(session, RV::Outcome::Invalid, "C: with the row off the echo was at %.1f dBFS, not over -45", g_h.off);
    g_h.reopens = VC::Reopens();
    if (!SetRow(CR::rows::voice_echo_cancellation, true))
        return Say(session, RV::Outcome::Invalid, "C: the echo row did not take on");
    Go(Step::On);
}

void StepOn(coop::net::Session& session) {
    if (NowMs() - g_h.since > kStepBoundMs) return Say(session, RV::Outcome::Invalid, "C: the row on was not measured in time");
    if (!Reopened()) return;
    if (!VC::DrillEchoRunning()) return Say(session, RV::Outcome::Fail, "C: the row is on and no filter runs");
    if (!ArmMeasured(session, g_h.on)) return;
    const double source = g_h.fed->Dbfs();
    Info("C: with echo cancellation on the echo is sent at %.1f dBFS, %.1f dB under; the source was at %.1f dBFS", g_h.on,
         g_h.off - g_h.on, source);
    if (source < g_h.sourceOff - 3.0)
        return Say(session, RV::Outcome::Invalid, "C: the client's voice was not in the mix: the source was at %.1f dBFS, %.1f before",
                   source, g_h.sourceOff);
    if (g_h.on > g_h.off - 12.0)
        return Say(session, RV::Outcome::Fail, "C: the row on took %.1f dB off the echo (%.1f to %.1f dBFS), under 12",
                   g_h.off - g_h.on, g_h.off, g_h.on);
    if (!g_h.clips) return Say(session, RV::Outcome::Invalid, "C: the host has no speech of its own to say over the echo");
    g_h.reopens = VC::Reopens();
    g_h.fed = std::make_shared<Fed>();
    VC::DrillCaptureSource(TapSource(g_h.fed, g_h.clips));
    Go(Step::Over);
}

// The host speaks while the client is heard: what is sent is the host's voice, not closed off with the echo.
void StepOver(coop::net::Session& session) {
    constexpr double kKept = 6.0;
    if (NowMs() - g_h.since > kStepBoundMs) return Say(session, RV::Outcome::Invalid, "C: the host's voice was not measured in time");
    if (!Reopened() || !ArmMeasured(session, g_h.spoken)) return;
    const double own = g_h.fed->Dbfs(g_h.fed->own);
    Info("C: the host speaking over the echo is sent at %.1f dBFS; its voice was at %.1f dBFS, with the echo %.1f dBFS", g_h.spoken,
         own, g_h.fed->Dbfs());
    if (own < -45.0) return Say(session, RV::Outcome::Invalid, "C: the host's own voice was at %.1f dBFS, not over -45", own);
    if (std::fabs(g_h.spoken - own) > kKept)
        return Say(session, RV::Outcome::Fail, "C: the host's voice over the echo was %.1f dBFS and was sent at %.1f: over %.0f dB apart",
                   own, g_h.spoken, kKept);
    g_h.reopens = VC::Reopens();
    if (!SetRow(CR::rows::voice_through_game, false))
        return Say(session, RV::Outcome::Invalid, "C: the through-game row did not take off");
    Go(Step::Gone);
}

// Whether the settings page's own rule closes the echo row now, and for the through-game reason.
bool RowClosed(coop::net::Session& session, bool& closed) {
    bool enabled = true;
    const char* why = nullptr;
    if (!ui::mod_settings::DevRowState(CR::rows::voice_echo_cancellation.row, enabled, why)) {
        Say(session, RV::Outcome::Fail, "C: the settings table places no echo row");
        return false;
    }
    closed = !enabled && why && std::strcmp(why, kThroughGameWhy) == 0;
    if (!closed && (!enabled || why)) {
        Say(session, RV::Outcome::Fail, "C: the echo row is closed for another reason: %s", why ? why : "none said");
        return false;
    }
    return true;
}

void StepGone(coop::net::Session& session) {
    if (NowMs() - g_h.since > kStepBoundMs) return Say(session, RV::Outcome::Invalid, "C: the devices did not reopen");
    bool closed = false;
    if (!Reopened() || !RowClosed(session, closed)) return;
    if (VC::DrillEchoRunning()) return Say(session, RV::Outcome::Fail, "C: 3D voice through the game is off and the filter runs on");
    if (!closed) return Say(session, RV::Outcome::Fail, "C: 3D voice through the game is off and the echo row stands open");
    g_h.reopens = VC::Reopens();
    if (!SetRow(CR::rows::voice_through_game, true))
        return Say(session, RV::Outcome::Invalid, "C: the through-game row did not take on");
    Go(Step::Back);
}

void StepBack(coop::net::Session& session) {
    if (NowMs() - g_h.since > kStepBoundMs) return Say(session, RV::Outcome::Invalid, "C: the devices did not reopen");
    bool closed = false;
    if (!Reopened() || !RowClosed(session, closed)) return;
    if (!VC::DrillEchoRunning() || closed)
        return Say(session, RV::Outcome::Fail, "C: 3D voice through the game is on again and the filter or its row did not come back");
    Say(session, RV::Outcome::Pass,
        "the echo sent at %.1f dBFS with the row off and %.1f with it on, the host's voice over it at %.1f; %s",
        g_h.off, g_h.on, g_h.spoken, g_h.filter ? "parts A, B and C held" : "part C held");
}

void HostTick(coop::net::Session& session) {
    if (g_h.over) return;
    if (!g_h.since) g_h.since = NowMs();
    uint32_t word = 0, value = 0;
    while (NextWord(g_h.seen, word, value)) {
        if (word == kHello) {
            g_h.hello = true;
            g_h.toneHz = value;
        } else if (word == kTalking) {
            g_h.talking = true;
        }
    }
    if (g_h.step != Step::Peer && g_waits.For(kStepWaits[static_cast<size_t>(g_h.step)]))
        Info("the client talks %d, was heard %d, says it sends %d; %u new starts of the devices, %u when the step began",
             VC::PeerVoiceStateFor(kSpeaker).talking ? 1 : 0, g_h.heard ? 1 : 0, g_h.talking ? 1 : 0, VC::Reopens(), g_h.reopens);
    switch (g_h.step) {
    case Step::Peer:   StepPeer(session); break;
    case Step::Filter: StepFilter(session); break;
    case Step::Count:  StepCount(session); break;
    case Step::Tone:   StepTone(session); break;
    case Step::Off:    StepOff(session); break;
    case Step::On:     StepOn(session); break;
    case Step::Over:   StepOver(session); break;
    case Step::Gone:   StepGone(session); break;
    case Step::Back:   StepBack(session); break;
    }
}

void ClientTick(coop::net::Session& session) {
    if (!VC::MicrophoneOpen()) {
        if (!g_c.hello) g_waits.For("this client's capture to open");
        return;
    }
    if (!g_c.hello) {
        g_c.hello = true;
        std::string why;
        g_c.clips = LoadClips(why);
        if (!g_c.clips) Info("client: %s", why.c_str());
        const uint32_t hz = static_cast<uint32_t>(CF::ResolveInt(CR::rows::voice_engine_tone_hz));
        SendWord(session, kHello, g_c.clips ? hz : 0);
    }
    uint32_t word = 0, value = 0;
    while (NextWord(g_c.seen, word, value)) {
        if (word == kPlayTone) {
            VC::DrillBurst(static_cast<int>(value), coop::voice::Burst::Talk);
        } else if (word == kTalkClip && g_c.clips) {
            g_c.reopens = VC::Reopens();
            VC::DrillCaptureSource(ClipSource(g_c.clips));
            g_c.source = g_c.awaiting = true;
        } else if (word == kEnd && g_c.source) {
            VC::DrillBurst(0, coop::voice::Burst::Talk);
            VC::DrillCaptureSource({});
            g_c.source = g_c.awaiting = false;
        }
    }
    // The burst is asked once the clip's capture is open, so that it carries the clip from its first frame. A new start of the
    // devices does not end it.
    if (g_c.awaiting && VC::Reopens() > g_c.reopens) {
        g_c.awaiting = false;
        VC::DrillBurst(1 << 30, coop::voice::Burst::Talk);
        SendWord(session, kTalking, 0);
        Info("client: clip F is being sent");
    }
}

bool On() {
    static const bool on = CF::ResolveFlag(CR::rows::echo_drill);
    return on;
}

}  // namespace

void Tick(coop::net::Session* session) {
    if (!On()) return;
    DM::Enable();  // before the session is up: a marker that arrives first is not lost
    if (!session || !session->connected()) return;
    if (coop::roster::LocalIsHost()) HostTick(*session);
    else ClientTick(*session);
}

void OnDisconnect() {
    if (!On()) return;
    // On the host this is the last guest gone, or the session with it: a drill begun and not ended would else say nothing.
    if (g_h.since && !g_h.over) RV::Say("echo", RV::Outcome::Invalid, "%s", "the client left before the drill ended");
    // A burst outlives the capture's new start: the client's ends here, before the source goes back.
    if (g_c.hello) VC::DrillBurst(0, coop::voice::Burst::Talk);
    Restore();
    g_h = Host{};
    g_c = Client{};
    g_h.seen = g_c.seen = DM::Count(kTag);  // what came before belongs to the session that ended
}

}  // namespace coop::dev::echo_drill

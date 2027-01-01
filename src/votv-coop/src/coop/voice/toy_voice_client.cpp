// coop/voice/toy_voice_client.cpp -- see coop/voice/toy_voice_client.h.

#include "coop/voice/toy_voice_client.h"

#include "coop/element/death_seam.h"
#include "coop/element/registry.h"
#include "coop/net/net_clock.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/net_pump.h"
#include "coop/voice/toy_stands.h"
#include "coop/voice/toy_voice_host.h"
#include "coop/voice/toy_voice_table.h"
#include "coop/voice/toy_voice_words.h"
#include "coop/voice/voice_playback.h"
#include "coop/world/spawn_authority.h"

#include "ue_wrap/actors/mic_repeater.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <algorithm>
#include <cstring>
#include <unordered_map>
#include <vector>

namespace coop::voice::toy::client {
namespace {

namespace SG = ue_wrap::script_gate;
namespace R  = ue_wrap::reflection;
using coop::net::VoiceFramePayload;

// prop_micRepeater.cpp: actions 5 (record), 8 (play), 11 (clear) and 13 (stream) of actionOptionIndex.
UE_FACT_FN(kRowAction, "toy_voice", L"prop_micRepeater_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowLook, "toy_voice", L"prop_micRepeater_C", L"lookAt", Declared);
constexpr int kTagAction = 0x54560001, kTagLook = 0x54560002;  // 'TV'

constexpr size_t   kTakes = 8, kTakeFrames = 3000;  // recordings kept, and one recording's frames
constexpr uint64_t kTakeMs = 60000, kTailMs = 300;  // its longest by the clock; the tail heard before Ended
constexpr int      kPerTick = 5;
// A play's first frame goes this long after its state, the game's own wait between "playing" and its sound
// (prop_micRepeater.cpp, Delay(0.5f)): by then the state has reached every listener, a resent one too.
constexpr uint64_t kLeadMs = 500;
constexpr float    kFaceGain = 6.0f;  // setFace takes 0..1, and speech is about 0.05 to 0.15 RMS

struct Frame { uint32_t at; uint8_t flags; uint16_t len; uint8_t opus[coop::net::kVoiceMaxOpusBytes]; };
struct Take { uint32_t eid; uint64_t grantedMs; bool open; std::vector<Frame> frames; };  // one recording
struct Said { uint32_t eid, serial; Op op; uint16_t length; };
struct Playout { uint32_t serial = 0; size_t next = 0; uint64_t fromMs = 0, sentMs = 0; bool done = false; };

coop::net::Session* g_session = nullptr;
Table g_copy;
std::vector<Take> g_takes;  // oldest first
std::vector<Said> g_words;  // said at the next tick: a state's handler sends nothing itself
std::unordered_map<uint32_t, Op> g_pressed;  // this player's press of a toy, until its answer
Playout g_play;
uint32_t g_toySeq = 0;  // one count of this player's toy frames for the session
ue_wrap::CachedObjRef g_face[coop::net::kMaxPeers];  // by slot, the toy whose face that voice moved
OwnVoice g_own;  // as the last tick was told
uint32_t g_labelEid = 0, g_labelSerial = 0;  // the toy and the entry the label's line was made for
std::wstring g_label;

uint8_t Me() { return coop::players::Registry::Get().LocalPeerId(); }

Take* Find(uint32_t eid) {
    for (Take& take : g_takes)
        if (take.eid == eid) return &take;
    return nullptr;
}

void Drop(uint32_t eid) {
    g_takes.erase(std::remove_if(g_takes.begin(), g_takes.end(), [eid](const Take& t) { return t.eid == eid; }),
                  g_takes.end());
}

// The recording's length in tenths of a second, from its first sound to its last.
uint16_t Tenths(const Take& take) {
    const Frame* first = nullptr;
    uint32_t last = 0;
    for (const Frame& f : take.frames) {
        if (!f.len) continue;
        if (!first) first = &f;
        last = f.at;
    }
    return first ? static_cast<uint16_t>(std::min<uint32_t>((last - first->at + 119) / 100, kMaxTenths)) : 0;
}

void Say(uint32_t eid, Op op, uint16_t length = 0) { g_words.push_back({eid, g_copy.Of(eid).serial, op, length}); }

void Close(Take& take) {
    take.open = false;
    Say(take.eid, Op::Done, Tenths(take));
}

// One frame under the toy's count: this machine's own toy channel says it, and with `send` every other peer's.
void ToyFrame(uint8_t flags, const uint8_t* opus, uint16_t len, Playback& playback, bool send) {
    VoiceFramePayload f{};
    f.flags = static_cast<uint8_t>((flags & ~coop::net::kVoiceFlagRadio) | coop::net::kVoiceFlagToy);
    f.opusLen = len;
    f.seq = g_toySeq++;
    if (len) std::memcpy(f.opus, opus, len);
    if (send && g_session->connected()) g_session->SendVoiceFrame(f);
    if ((flags & coop::net::kVoiceFlagStop) != 0 || stands::ActorOf(Me())) playback.OnFrame(ToyOf(Me()), f);
}

void StopMarker(Playback& playback) { ToyFrame(coop::net::kVoiceFlagStop, nullptr, 0, playback, true); }

// The recording of this player's that the table says plays goes out at its own times.
void PlayOut(uint64_t now, Playback& playback) {
    uint32_t eid = coop::element::kInvalidId;
    uint32_t serial = 0;
    for (const auto& [id, e] : g_copy.Rows())
        if (e.mode == Mode::Playing && e.speaker == Me()) { eid = id; serial = e.serial; }
    if (g_play.serial != serial) {  // another play, or none: what was going out ends
        if (g_play.serial && !g_play.done) StopMarker(playback);
        g_play = {serial, 0, now + kLeadMs, now, false};
    }
    const Take* const take = Find(eid);
    if (!serial || g_play.done || !take) return;
    const bool speaks = g_own.on && !g_own.muted;
    const std::vector<Frame>& frames = take->frames;
    for (int sent = 0; speaks && now >= g_play.fromMs && sent < kPerTick && g_play.next < frames.size() &&
                       frames[g_play.next].at - frames[0].at <= now - g_play.fromMs; ++sent) {
        const Frame& f = frames[g_play.next++];
        ToyFrame(f.flags, f.opus, f.len, playback, true);
        g_play.sentMs = now;
        if (g_play.next == frames.size() && f.len) StopMarker(playback);
    }
    if (speaks && (g_play.next < frames.size() || now - g_play.sentMs < kTailMs)) return;
    if (!speaks) StopMarker(playback);
    g_play.done = true;
    Say(eid, Op::Ended);
}

// Why this player cannot start something of their own voice now; None when they can, and for every press that starts
// nothing.
Reason SelfRefusal(Op op, const Entry& e) {
    const bool starts = (op == Op::Record && !(e.mode == Mode::Recording && e.speaker == Me())) ||
                        (op == Op::Stream && !(e.mode == Mode::Streaming && e.streamer == Me()));
    if (!starts) return Reason::None;
    if (!g_own.on) return Reason::VoiceOff;
    if (!g_own.microphoneOpen) return Reason::NoMicrophone;
    return g_own.muted ? Reason::MutedSelf : Reason::None;
}

// A parameter of the running body: a reference parameter's storage is the caller's.
const uint8_t* Param(const SG::Call& c, R::ParamOffset& off) {
    const int32_t o = off.Of(c.function);
    if (o < 0 || !c.locals) return nullptr;
    const uint8_t* const ref = SG::OutParamPtr(c, o);
    return ref ? ref : c.locals + o;
}

// The four voice buttons under this machine's own player. A guest's body never runs; the host's runs when the press
// is the game's.
SG::Verdict OnActionPre(const SG::Call& c) {
    if (!g_session || !g_session->running()) return SG::Verdict::Run;
    static R::ParamOffset sPlayer{L"player"}, sAction{L"action"};
    const uint8_t* const action = Param(c, sAction);
    const uint8_t* const player = Param(c, sPlayer);
    if (!action || !player || !IsPress(static_cast<Op>(*action))) return SG::Verdict::Run;
    const Op op = static_cast<Op>(*action);
    void* who = nullptr;
    std::memcpy(&who, player, sizeof(who));
    if (!coop::players::Registry::Get().IsLocal(who)) return SG::Verdict::Run;
    const bool hosting = g_session->role() == coop::net::Role::Host;
    if (!hosting && !coop::spawn_authority::IsActiveClientSession()) return SG::Verdict::Run;
    const uint32_t eid = coop::element::Registry::Get().EidForActor(c.object);
    const Entry e = g_copy.Of(eid);
    const Reason self = SelfRefusal(op, e);
    if (hosting) {
        g_pressed[eid] = op;  // before the judge, whose state comes back inside the call
        if (host::OwnPress(c.object, op, self) != Taker::Game) return SG::Verdict::Cancel;
        g_pressed.erase(eid);
        return SG::Verdict::Run;
    }
    if (eid == coop::element::kInvalidId || !coop::net_pump::IsWorldSettled()) return SG::Verdict::Cancel;
    if (g_pressed.count(eid)) return SG::Verdict::Cancel;  // a toy takes one press of this player at a time
    if (self != Reason::None) {
        words::Refused(self, e);
        return SG::Verdict::Cancel;
    }
    coop::net::ToyVoiceAskPayload ask{eid, e.serial, static_cast<uint8_t>(op), 0, 0};
    if (g_session->SendReliable(coop::net::ReliableKind::ToyVoiceAsk, &ask, sizeof(ask))) g_pressed[eid] = op;
    return SG::Verdict::Cancel;
}

// The toy's label under this player: our line in place of the game's device and state lines.
void OnLookPost(const SG::Call& c) {
    if (!g_session || !g_session->running()) return;
    static R::ParamOffset sPlayer{L"player"}, sText{L"text"};
    const uint8_t* const player = Param(c, sPlayer);
    uint8_t* const text = const_cast<uint8_t*>(Param(c, sText));  // the return text: the caller's own string
    if (!player || !text) return;
    void* who = nullptr;
    std::memcpy(&who, player, sizeof(who));
    if (!coop::players::Registry::Get().IsLocal(who)) return;
    const uint32_t eid = coop::element::Registry::Get().EidForActor(c.object);
    const Entry e = g_copy.Of(eid);
    if (e.mode == Mode::Empty &&  // the game's own recording, on a host with guests
        (g_session->role() != coop::net::Role::Host || !g_session->connected() ||
         !ue_wrap::mic_repeater::ReadRecorded(c.object)))
        return;
    if (g_label.empty() || g_labelEid != eid || g_labelSerial != e.serial) {  // made when the state changes
        g_label = words::Label(e);
        g_labelEid = eid;
        g_labelSerial = e.serial;
    }
    std::wstring shown = ue_wrap::field_io::ReadFStringAt(text, 0);
    shown.resize(std::min(shown.size(), shown.find(L"Audio device:")));
    if (!shown.empty() && shown.back() != L'\n') shown += L'\n';
    ue_wrap::field_io::WriteFStringField(text, 0, shown + g_label);
}

void OnToyEnd(const coop::element::death_seam::Death& death) { OnElementEnded(death.eid); }

}  // namespace

void Install(coop::net::Session* session) {
    g_session = session;
    coop::element::death_seam::Subscribe(coop::element::ElementType::Prop, &OnToyEnd);
    coop::element::death_seam::Install();  // the engine's end of play; the session holds the seam
    static bool s_installed = false;  // game thread
    if (s_installed) return;
    s_installed = true;
    if (!SG::WatchName(kRowAction, kTagAction, &OnActionPre, nullptr))
        UE_LOGE("toy_voice: the watch on %ls::%ls did not register -- its buttons run unjudged", kRowAction.Class(),
                kRowAction.Name());
    if (!SG::WatchName(kRowLook, kTagLook, nullptr, &OnLookPost))
        UE_LOGE("toy_voice: the watch on %ls::%ls did not register -- the toy's label says nothing of ours",
                kRowLook.Class(), kRowLook.Name());
}

void OnState(const coop::net::ToyVoiceStatePayload& p) {
    const uint8_t me = Me();
    const Entry e{static_cast<Mode>(p.mode), p.speaker, p.streamer, p.length, p.serial};
    const Entry was = g_copy.Of(p.eid);
    g_copy.Copy(p.eid, e);
    Op pressed{};  // this player's press of the toy, when this state answers it
    if (p.presser == me) {
        const auto at = g_pressed.find(p.eid);
        if (at != g_pressed.end()) {
            pressed = at->second;
            g_pressed.erase(at);
        }
    }
    const Reason why = static_cast<Reason>(p.reason);
    words::Answered(pressed, p.presser, was, e, why);
    Take* take = Find(p.eid);
    if (why == Reason::SayDone && take && take->open) Close(*take);
    if (take && (e.mode == Mode::Empty || e.speaker != me)) {
        Drop(p.eid);
        take = nullptr;
    }
    if (e.mode == Mode::Recording && e.speaker == me) {
        if (take && take->open) return;
        // A recording is made only as the answer to this player's own record press; with none of it, nobody would end
        // the toy's recording.
        if (pressed == Op::Record && why == Reason::None) {
            Drop(p.eid);
            g_takes.push_back({p.eid, coop::net::NowMs(), true, {}});
            if (g_takes.size() <= kTakes) return;
            Say(g_takes.front().eid, Op::Nothing);  // the ninth: the oldest goes
            g_takes.erase(g_takes.begin());
        } else {
            Say(p.eid, Op::Nothing);
        }
        return;
    }
    if (take) {
        take->open = false;
        if ((e.mode == Mode::Held || e.mode == Mode::Playing) && !Tenths(*take)) {
            Drop(p.eid);
            take = nullptr;
        }
    }
    // A toy that holds this player's recording which this machine does not have: no mode is left that nobody ends.
    if (!take && e.speaker == me && (e.mode == Mode::Held || e.mode == Mode::Playing)) Say(p.eid, Op::Nothing);
}

void OwnFrame(const VoiceFramePayload& frame, Playback& playback) {
    if (!g_session) return;
    const uint64_t now = coop::net::NowMs();
    for (Take& take : g_takes) {
        if (!take.open || take.frames.size() >= kTakeFrames || now - take.grantedMs >= kTakeMs) continue;
        uint32_t at = static_cast<uint32_t>(now - take.grantedMs);
        if (!take.frames.empty()) at = std::max(at, take.frames.back().at + (take.frames.back().len ? 20u : 0u));
        Frame kept{at, static_cast<uint8_t>(frame.flags & ~coop::net::kVoiceFlagRadio), frame.opusLen, {}};
        std::memcpy(kept.opus, frame.opus, frame.opusLen);
        take.frames.push_back(kept);
    }
    // While this player streams, their own toy channel says their voice too; the others take it from the mouth's.
    for (const auto& [eid, e] : g_copy.Rows())
        if (e.mode == Mode::Streaming && e.streamer == Me())
            ToyFrame(frame.flags, frame.opus, frame.opusLen, playback, false);
}

void Tick(Playback& playback, const OwnVoice& own) {
    g_own = own;
    stands::Find(g_copy);
    if (!g_session || !g_session->running()) return;
    const uint64_t now = coop::net::NowMs();
    for (Take& take : g_takes)
        if (take.open && (now - take.grantedMs >= kTakeMs || take.frames.size() >= kTakeFrames)) Close(take);
    PlayOut(now, playback);
    std::vector<Said> words;
    words.swap(g_words);  // the host's state comes back inside the call and may queue another
    for (const Said& w : words) {
        const coop::net::ToyVoiceAskPayload ask{w.eid, w.serial, static_cast<uint8_t>(w.op), 0, w.length};
        if (g_session->role() == coop::net::Role::Host) host::OnAsk(ask, 0);
        else g_session->SendReliable(coop::net::ReliableKind::ToyVoiceAsk, &ask, sizeof(ask));
    }
    for (int slot = 0; slot < coop::net::kMaxPeers; ++slot) {
        bool streams = false;
        for (const auto& [eid, e] : g_copy.Rows()) streams |= e.mode == Mode::Streaming && e.streamer == slot;
        void* const toy = stands::ActorOf(slot);
        playback.SetStreamed(slot, streams && slot != Me() && toy);
        // The toy's face moves with what its channel gives out, and rests when that ends.
        const float level = toy ? playback.LevelOf(ToyOf(slot)) : 0.0f;
        void* const face = level > 0.0f ? toy : nullptr;
        void* const moved = g_face[slot].Get();
        if (moved && moved != face) ue_wrap::mic_repeater::CallSetFace(moved, 0.0f);
        if (face) ue_wrap::mic_repeater::CallSetFace(face, std::min(1.0f, level * kFaceGain));
        g_face[slot].Set(face);
    }
}

void OnElementEnded(uint32_t eid) {
    g_pressed.erase(eid);
    host::OnElementEnded(eid);
}

void OnSessionEnd() {
    for (ue_wrap::CachedObjRef& face : g_face) {
        if (void* const toy = face.Get()) ue_wrap::mic_repeater::CallSetFace(toy, 0.0f);
        face.Reset();
    }
    stands::Clear();
    g_copy.Clear();
    g_takes.clear();
    g_words.clear();
    g_pressed.clear();
    g_play = {};
    g_label.clear();
}

}  // namespace coop::voice::toy::client

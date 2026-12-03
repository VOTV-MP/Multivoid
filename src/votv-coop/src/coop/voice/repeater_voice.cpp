// coop/voice/repeater_voice.cpp -- see coop/voice/repeater_voice.h.

#include "coop/voice/repeater_voice.h"

#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/voice/voice_playback.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <windows.h>

#include <cstring>
#include <unordered_map>
#include <vector>

namespace coop::voice::repeater_voice {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowAction, "repeater_voice", L"prop_micRepeater_C", L"actionOptionIndex", Declared);
constexpr int kTagAction = 0x52505431;   // 'RPT1'
constexpr const wchar_t* kClass = L"prop_micRepeater_C";
constexpr uint8_t kRecord = 5, kPlay = 8, kClear = 11, kStream = 13;
constexpr size_t kMaxClipFrames = 3000;   // a minute of voice at 20 ms a frame
constexpr uint64_t kFrameMs = 20;

N::Session* g_session = nullptr;
bool g_watched = false, g_settled = false;
uint32_t g_recorded = 0, g_playedClip = 0, g_playedStream = 0;

bool Running() { return g_session && g_session->running() && g_session->connected(); }
bool IsHost() { return Running() && g_session->role() == N::Role::Host; }

struct Clip {
    std::vector<N::VoiceFramePayload> frames;
    int recSlot = -1;   // the player recording it, as the host knows
};
std::unordered_map<uint32_t, Clip> g_clips;           // every peer: each repeater's clip, by its eid
std::unordered_map<uint32_t, int> g_streams;          // every peer: the slot streaming through each repeater
uint32_t g_recEid = 0;                                // this peer's own player's recording, if any

// A repeater channel of the mixer (coop/voice/voice_playback), held by one repeater while it plays or streams.
struct Voice {
    uint32_t eid = 0;
    bool clip = false;        // playing its clip (else carrying a stream)
    size_t next = 0;          // the clip's next frame
    uint64_t startMs = 0;
    uint32_t seq = 0;
};
Voice g_voices[kRepeaterChannels];

bool IsRepeater(void* o) { return o && R::IsLive(o) && R::NameEquals(R::NameOf(R::ClassOf(o)), kClass); }
void* RepeaterOf(uint32_t eid) {
    void* const a = EL::LivePropActor(static_cast<EL::ElementId>(eid));
    return IsRepeater(a) ? a : nullptr;
}
template <class T>
T* Field(void* o, const wchar_t* name) {
    const int32_t off = o ? R::FindPropertyOffset(R::ClassOf(o), name) : -1;
    return off >= 0 ? reinterpret_cast<T*>(static_cast<char*>(o) + off) : nullptr;
}
bool CallBool(void* o, const wchar_t* fn) {
    ue_wrap::ParamFrame f(o ? R::FindDispatchFunctionCached(R::ClassOf(o), fn) : nullptr);
    return f.valid() && ue_wrap::Call(o, f) && f.Get<bool>(L"ReturnValue");
}
// This machine's own recording on the repeater: its capturable wave, and whether it is capturing now.
void* Recorded(void* rep) {
    void** const r = Field<void*>(rep, L"recorded");
    return r && *r && R::IsLive(*r) ? *r : nullptr;
}
bool Capturing(void* rep) {
    void* const w = Recorded(rep);
    return w && CallBool(w, L"IsCapturing");
}
bool Streaming(void* rep) {
    void** const a = Field<void*>(rep, L"audiostream");
    return a && *a && CallBool(*a, L"IsPlaying");
}

int ChannelFor(uint32_t eid, bool clip) {
    for (int i = 0; i < kRepeaterChannels; ++i)
        if (g_voices[i].eid == eid) return i;
    for (int i = 0; i < kRepeaterChannels; ++i)
        if (g_voices[i].eid == 0) return i;
    return clip ? 0 : -1;   // all taken: a clip takes the first
}
void EndVoice(Playback* pb, int i) {
    if (pb) pb->ResetSlot(kRepeaterChannelBase + i);
    g_voices[i] = Voice{};
}
Playback* g_pb = nullptr;

void StartClip(uint32_t eid) {
    const auto it = g_clips.find(eid);
    if (it == g_clips.end() || it->second.frames.empty()) return;
    const int i = ChannelFor(eid, true);
    EndVoice(g_pb, i);
    g_voices[i].eid = eid;
    g_voices[i].clip = true;
    g_voices[i].startMs = ::GetTickCount64() + 500;   // the game's own half-second before the play
    UE_LOGI("repeater_voice: a repeater's clip of %zu frames plays here", it->second.frames.size());
}
void StopFor(uint32_t eid, bool clipOnly) {
    for (int i = 0; i < kRepeaterChannels; ++i)
        if (g_voices[i].eid == eid && (!clipOnly || g_voices[i].clip)) EndVoice(g_pb, i);
}

void SendCue(uint32_t eid, uint8_t op, uint8_t slot) {
    N::RepeaterCuePayload p{};
    p.eid = eid;
    p.op = op;
    p.slot = slot;
    g_session->SendReliable(N::ReliableKind::RepeaterCue, &p, sizeof(p));
}

// A cue's effect on this peer.
void Apply(const N::RepeaterCuePayload& p) {
    switch (p.op) {
    case N::kRepeaterRecord: {
        Clip& c = g_clips[p.eid];
        c.frames.clear();
        c.recSlot = p.slot;
        StopFor(p.eid, true);
        break;
    }
    case N::kRepeaterPlay:
        // A peer with a recording of its own on this repeater plays it natively when its own player presses play; a
        // play pressed elsewhere plays the shared clip here.
        StartClip(p.eid);
        break;
    case N::kRepeaterClear:
        g_clips.erase(p.eid);
        StopFor(p.eid, true);
        break;
    case N::kRepeaterStreamOn:
        g_streams[p.eid] = p.slot;
        break;
    case N::kRepeaterStreamOff:
        g_streams.erase(p.eid);
        StopFor(p.eid, false);
        break;
    default:
        break;
    }
}

// ---- the watches: this machine's own player's use of a repeater ----

struct Pre {
    void* rep = nullptr;
    uint8_t action = 0;
    bool capturing = false;
};
Pre g_pre;

sg::Verdict OnActionPre(const sg::Call& c) {
    static R::ParamOffset sAction{L"action"}, sPlayer{L"player"};
    g_pre = Pre{};
    if (c.tag != kTagAction || !Running() || !IsRepeater(c.object) || !c.locals) return sg::Verdict::Run;
    const int32_t ao = sAction.Of(c.function), po = sPlayer.Of(c.function);
    if (ao < 0 || po < 0) return sg::Verdict::Run;
    void* const player = *reinterpret_cast<void* const*>(c.locals + po);
    if (!player || !coop::players::Registry::Get().IsLocal(player)) return sg::Verdict::Run;
    const uint32_t eid = static_cast<uint32_t>(EL::Registry::Get().EidForActor(c.object));
    if (eid == static_cast<uint32_t>(EL::kInvalidId)) return sg::Verdict::Run;
    g_pre.rep = c.object;
    g_pre.action = c.locals[ao];
    g_pre.capturing = Capturing(c.object);
    if (g_pre.action == kPlay && !Streaming(c.object)) {
        const uint8_t self = static_cast<uint8_t>(coop::players::Registry::Get().LocalPeerId());
        SendCue(eid, N::kRepeaterPlay, self);
        // No recording of this machine's own: the shared clip plays here instead of the game's "invalid capture".
        const auto it = g_clips.find(eid);
        if (!Recorded(c.object) && it != g_clips.end() && !it->second.frames.empty()) {
            StartClip(eid);
            return sg::Verdict::Cancel;
        }
    }
    return sg::Verdict::Run;
}

void OnActionPost(const sg::Call& c) {
    if (c.tag != kTagAction || !g_pre.rep || c.object != g_pre.rep || !Running()) return;
    const uint32_t eid = static_cast<uint32_t>(EL::Registry::Get().EidForActor(c.object));
    const uint8_t self = static_cast<uint8_t>(coop::players::Registry::Get().LocalPeerId());
    N::RepeaterCuePayload p{};
    p.eid = eid;
    p.slot = self;
    if (g_pre.action == kRecord) {
        const bool now = Capturing(c.object);
        if (now && !g_pre.capturing) {
            g_recEid = eid;
            p.op = N::kRepeaterRecord;
        } else if (!now && g_recEid == eid) {
            g_recEid = 0;   // the clip is complete everywhere: nothing more to say
        }
    } else if (g_pre.action == kClear) {
        p.op = N::kRepeaterClear;
    } else if (g_pre.action == kStream) {
        p.op = Streaming(c.object) ? N::kRepeaterStreamOn : N::kRepeaterStreamOff;
    }
    g_pre = Pre{};
    if (!p.op) return;
    Apply(p);
    if (p.op == N::kRepeaterStreamOn) g_streams.erase(eid);   // this peer streams natively; its own voice is not fed back
    g_session->SendReliable(N::ReliableKind::RepeaterCue, &p, sizeof(p));
    UE_LOGI("repeater_voice: %s at repeater eid %u -- told %s", p.op == N::kRepeaterRecord ? "a recording begins"
            : p.op == N::kRepeaterClear ? "its clip cleared" : p.op == N::kRepeaterStreamOn ? "a stream begins" : "a stream ends",
            eid, IsHost() ? "every peer" : "the host");
}

}  // namespace

void Install(N::Session* session) {
    g_session = session;
    if (g_watched) return;
    g_watched = true;
    if (!sg::WatchName(kRowAction, kTagAction, &OnActionPre, &OnActionPost))
        UE_LOGE("repeater_voice: the watch on the mic repeater's use was refused");
}

void Tick(Playback& playback) {
    g_pb = &playback;
    if (g_watched && !g_settled) {
        sg::ResolvePendingNames();
        if (sg::NameWatchSettled(kRowAction, kTagAction)) {
            g_settled = true;
            if (sg::NameWatchLive(kRowAction, kTagAction)) UE_LOGI("repeater_voice: the watch on the mic repeater's use is live");
            else UE_LOGE("repeater_voice: the mic repeater's watch is not live -- its sound stays its user's");
        }
    }
    if (!Running()) return;
    // A stream holds a channel while it runs.
    for (const auto& [eid, slot] : g_streams) {
        int have = -1;
        for (int i = 0; i < kRepeaterChannels; ++i)
            if (g_voices[i].eid == eid && !g_voices[i].clip) have = i;
        if (have < 0) {
            const int i = ChannelFor(eid, false);
            if (i >= 0 && g_voices[i].eid == 0) {
                g_voices[i].eid = eid;
                g_voices[i].clip = false;
            }
        }
    }
    const uint64_t now = ::GetTickCount64();
    for (int i = 0; i < kRepeaterChannels; ++i) {
        Voice& v = g_voices[i];
        if (!v.eid) continue;
        void* const rep = RepeaterOf(v.eid);
        ue_wrap::FVector at{};
        if (!rep || !E::TryGetActorLocation(rep, at)) {
            EndVoice(&playback, i);
            continue;
        }
        playback.SetSpeaker(kRepeaterChannelBase + i, at.X, at.Y, at.Z, true);
        if (!v.clip) {
            if (!g_streams.count(v.eid)) EndVoice(&playback, i);
            continue;
        }
        const auto it = g_clips.find(v.eid);
        if (it == g_clips.end()) {
            EndVoice(&playback, i);
            continue;
        }
        const std::vector<N::VoiceFramePayload>& fr = it->second.frames;
        // The clip's frames at their own pace, in order; a stop marker after the last.
        while (now >= v.startMs && v.next < fr.size() && now >= v.startMs + v.next * kFrameMs) {
            N::VoiceFramePayload f = fr[v.next++];
            f.flags &= static_cast<uint8_t>(~(N::kVoiceFlagRadio | N::kVoiceFlagWhisper | N::kVoiceFlagStop));
            f.seq = v.seq++;
            playback.OnFrame(kRepeaterChannelBase + i, f);
            ++g_playedClip;
        }
        if (v.next >= fr.size() && now >= v.startMs + v.next * kFrameMs + 300) {
            N::VoiceFramePayload stop{};
            stop.flags = N::kVoiceFlagStop;
            stop.seq = v.seq++;
            playback.OnFrame(kRepeaterChannelBase + i, stop);
            g_voices[i] = Voice{};
        }
    }
}

void OnOwnFrame(const N::VoiceFramePayload& f) {
    if (!g_recEid || !Running() || f.opusLen == 0) return;
    Clip& c = g_clips[g_recEid];
    if (c.frames.size() >= kMaxClipFrames) return;
    c.frames.push_back(f);
    ++g_recorded;
    N::RepeaterFramePayload p{};
    p.eid = g_recEid;
    p.frame = f;
    g_session->SendReliable(N::ReliableKind::RepeaterFrame, &p, sizeof(p));
}

void OnPeerFrame(Playback& playback, int slot, const N::VoiceFramePayload& f) {
    if (g_streams.empty()) return;
    for (int i = 0; i < kRepeaterChannels; ++i) {
        const Voice& v = g_voices[i];
        if (!v.eid || v.clip) continue;
        const auto it = g_streams.find(v.eid);
        if (it == g_streams.end() || it->second != slot) continue;
        N::VoiceFramePayload copy = f;
        copy.flags &= static_cast<uint8_t>(~(N::kVoiceFlagRadio | N::kVoiceFlagWhisper));
        playback.OnFrame(kRepeaterChannelBase + i, copy);
        ++g_playedStream;
    }
}

void OnCue(int senderSlot, const N::RepeaterCuePayload& in) {
    if (!Running()) return;
    N::RepeaterCuePayload p = in;
    if (IsHost()) {
        if (senderSlot <= 0 || senderSlot >= static_cast<int>(N::kMaxPeers) || p.op < N::kRepeaterRecord ||
            p.op > N::kRepeaterStreamOff || !RepeaterOf(p.eid))
            return;
        p.slot = static_cast<uint8_t>(senderSlot);
        Apply(p);
        g_session->SendReliable(N::ReliableKind::RepeaterCue, &p, sizeof(p), senderSlot);
        return;
    }
    if (senderSlot != 0) return;
    if (p.slot == static_cast<uint8_t>(coop::players::Registry::Get().LocalPeerId())) return;
    Apply(p);
}

void OnFrame(int senderSlot, const N::RepeaterFramePayload& in) {
    if (!Running() || in.frame.opusLen == 0 || in.frame.opusLen > N::kVoiceMaxOpusBytes) return;
    if (IsHost()) {
        const auto it = g_clips.find(in.eid);
        // Only the player whose recording the host was told of adds to that clip.
        if (senderSlot <= 0 || it == g_clips.end() || it->second.recSlot != senderSlot ||
            it->second.frames.size() >= kMaxClipFrames)
            return;
        it->second.frames.push_back(in.frame);
        g_session->SendReliable(N::ReliableKind::RepeaterFrame, &in, sizeof(in), senderSlot);
        return;
    }
    if (senderSlot != 0) return;
    Clip& c = g_clips[in.eid];
    if (c.frames.size() < kMaxClipFrames) c.frames.push_back(in.frame);
}

void OnDisconnect() {
    if (g_recorded || g_playedClip || g_playedStream)
        UE_LOGI("repeater_voice: session end -- frames recorded %u, played from clips %u, from streams %u", g_recorded,
                g_playedClip, g_playedStream);
    g_clips.clear();
    g_streams.clear();
    g_recEid = 0;
    for (int i = 0; i < kRepeaterChannels; ++i) EndVoice(g_pb, i);
    g_recorded = g_playedClip = g_playedStream = 0;
}

}  // namespace coop::voice::repeater_voice

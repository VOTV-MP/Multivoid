// coop/voice/toy_voice_table.cpp -- see coop/voice/toy_voice_table.h.

#include "coop/voice/toy_voice_table.h"

#include "ue_wrap/core/log.h"

#include <algorithm>

namespace coop::voice::toy {
namespace {

bool Has(uint32_t mask, uint8_t slot) { return slot < 32 && (mask >> slot & 1u) != 0; }

// The play or the stream (or the recording being made) ends: what stays is the recording, if there is one.
Entry Silenced(Entry e) {
    e.streamer = kNobody;
    e.mode = e.speaker == kNobody ? Mode::Empty : Mode::Held;
    return e;
}

bool Sounds(const Entry& e, uint8_t slot) {
    return (e.mode == Mode::Playing && e.speaker == slot) || (e.mode == Mode::Streaming && e.streamer == slot);
}

}  // namespace

Entry Table::Of(uint32_t eid) const {
    for (const auto& [id, e] : rows_)
        if (id == eid) return e;
    return {};
}

void Table::Copy(uint32_t eid, const Entry& e) {
    const auto at = std::find_if(rows_.begin(), rows_.end(), [eid](const auto& r) { return r.first == eid; });
    if (e.mode == Mode::Empty) {
        if (at != rows_.end()) rows_.erase(at);
    } else if (at != rows_.end()) {
        at->second = e;
    } else {
        rows_.emplace_back(eid, e);
    }
}

void Table::Put(uint32_t eid, Entry e, Changed& out) {
    if (e.mode == Mode::Empty) e = {};
    else e.serial = ++lastSerial_;
    Copy(eid, e);
    out.push_back(eid);
}

bool Table::VoiceOn(uint8_t slot, uint32_t except) const {
    for (const auto& [id, e] : rows_)
        if (id != except && Sounds(e, slot)) return true;
    return false;
}

Whose TakerOf(Op op, Mode mode, const Facts& f) {
    if (f.gameRuns) return f.byHost ? Whose{Taker::Game} : Whose{Taker::Refused, Reason::HostUsing};
    const bool alone = f.byHost && !f.guests;  // the host alone has the game's toy whole
    if (mode != Mode::Empty) {
        // Over a recording that is only held, a host alone records and streams by the game; it still plays and clears.
        if (alone && mode == Mode::Held && (op == Op::Record || op == Op::Stream)) return {Taker::Game};
        return {};
    }
    if (alone) return {Taker::Game};
    if (f.gameRecorded && (op == Op::Play || op == Op::Clear)) {
        if (f.byHost) return {Taker::Game};
        if (op == Op::Play) return {Taker::Refused, Reason::OnlyHostHears};
        return {Taker::Ours, Reason::None, true};
    }
    return {Taker::Ours, Reason::None, f.gameRecorded && op == Op::Record};
}

Reason Press(Table& t, uint32_t eid, Op op, uint8_t presser, uint32_t serialSeen, uint32_t mutedSlots, Changed& out) {
    Entry e = t.Of(eid);
    if (e.serial != serialSeen) return Reason::Quicker;
    if (Has(mutedSlots, presser) && (op == Op::Record || op == Op::Stream)) return Reason::YouAreMuted;
    const Reason busy = e.mode == Mode::Streaming ? Reason::WhileStreaming : Reason::WhileBusy;
    const bool idle = e.mode == Mode::Empty || e.mode == Mode::Held;
    switch (op) {
    case Op::Record:
        if (e.mode == Mode::Recording && e.speaker == presser) return Reason::SayDone;
        if (!idle) return busy;
        t.Put(eid, {Mode::Recording, presser}, out);
        break;
    case Op::Play:
        if (e.mode == Mode::Playing) { t.Put(eid, Silenced(e), out); break; }
        if (!idle) return busy;
        if (e.mode == Mode::Empty) return Reason::NothingRecorded;
        if (Has(mutedSlots, e.speaker)) return Reason::SpeakerMuted;
        if (t.VoiceOn(e.speaker, eid)) return Reason::VoiceElsewhere;
        e.mode = Mode::Playing;
        t.Put(eid, e, out);
        break;
    case Op::Clear:
        if (!idle) return busy;
        if (e.mode == Mode::Held) t.Put(eid, {}, out);
        break;
    case Op::Stream: {
        if (e.mode == Mode::Streaming && e.streamer == presser) { t.Put(eid, Silenced(e), out); break; }
        if (!idle) return busy;
        // One toy voice per player: their own new stream ends their play or older stream.
        const auto rows = t.Rows();  // a copy: Put changes them
        for (const auto& [id, other] : rows)
            if (id != eid && Sounds(other, presser)) t.Put(id, Silenced(other), out);
        e.mode = Mode::Streaming;
        e.streamer = presser;
        t.Put(eid, e, out);
        break;
    }
    default:
        break;
    }
    return Reason::None;
}

void Word(Table& t, uint32_t eid, Op op, uint8_t from, uint32_t serial, uint16_t length, Changed& out) {
    Entry e = t.Of(eid);
    if (e.mode == Mode::Empty || e.serial != serial || e.speaker != from) return;
    if (op == Op::Done && e.mode == Mode::Recording) {
        e.length = std::min(length, kMaxTenths);
        e.mode = e.length ? Mode::Held : Mode::Empty;
    } else if (op == Op::Ended && e.mode == Mode::Playing) {
        e.mode = Mode::Held;
    } else if (op == Op::Nothing && e.mode != Mode::Streaming) {
        e.mode = Mode::Empty;
    } else {
        return;
    }
    t.Put(eid, e, out);
}

void Gone(Table& t, uint8_t slot, Changed& out) {
    const auto rows = t.Rows();
    for (auto [id, e] : rows) {
        if (e.mode == Mode::Streaming && e.streamer == slot) {
            if (e.speaker == slot) e.speaker = kNobody;
            t.Put(id, Silenced(e), out);
        } else if (e.speaker == slot) {
            if (e.mode == Mode::Streaming) e.speaker = kNobody;  // the stream stays, the recording under it goes
            else e = {};
            t.Put(id, e, out);
        }
    }
}

void Muted(Table& t, uint8_t slot, Changed& out) {
    const auto rows = t.Rows();
    for (const auto& [id, e] : rows)
        if (Sounds(e, slot) || (e.mode == Mode::Recording && e.speaker == slot)) t.Put(id, Silenced(e), out);
}

void Ended(Table& t, uint32_t eid, Changed& out) {
    if (t.Of(eid).mode != Mode::Empty) t.Put(eid, {}, out);
}

namespace {

constexpr uint8_t A = 1, B = 2, N = kNobody;
const Entry kBare{}, kHeld{Mode::Held, A}, kRec{Mode::Recording, A}, kPlay{Mode::Playing, A},
    kStream{Mode::Streaming, N, A}, kOver{Mode::Streaming, B, A};  // A streams; over B's recording

struct PressRow { const char* what; Entry was; Op op; uint8_t by; uint32_t muted; Reason reason; Mode mode; uint8_t speaker, streamer; };
const PressRow kPresses[] = {
    {"record on a bare toy", kBare, Op::Record, A, 0, Reason::None, Mode::Recording, A, N},
    {"record over a recording", kHeld, Op::Record, B, 0, Reason::None, Mode::Recording, B, N},
    {"the speaker's second record press", kRec, Op::Record, A, 0, Reason::SayDone, Mode::Recording, A, N},
    {"another records on a recording", kRec, Op::Record, B, 0, Reason::WhileBusy, Mode::Recording, A, N},
    {"play", kHeld, Op::Play, B, 0, Reason::None, Mode::Playing, A, N},
    {"play stops a play", kPlay, Op::Play, B, 0, Reason::None, Mode::Held, A, N},
    {"clear", kHeld, Op::Clear, B, 0, Reason::None, Mode::Empty, N, N},
    {"stream", kBare, Op::Stream, A, 0, Reason::None, Mode::Streaming, N, A},
    {"stream keeps the recording", kHeld, Op::Stream, B, 0, Reason::None, Mode::Streaming, A, B},
    {"stream off, the recording stays", kOver, Op::Stream, A, 0, Reason::None, Mode::Held, B, N},
    {"stream off, nothing under it", kStream, Op::Stream, A, 0, Reason::None, Mode::Empty, N, N},
    {"another presses stream", kStream, Op::Stream, B, 0, Reason::WhileStreaming, Mode::Streaming, N, A},
    {"record while streaming", kStream, Op::Record, A, 0, Reason::WhileStreaming, Mode::Streaming, N, A},
    {"play while streaming", kOver, Op::Play, B, 0, Reason::WhileStreaming, Mode::Streaming, B, A},
    {"clear while playing", kPlay, Op::Clear, A, 0, Reason::WhileBusy, Mode::Playing, A, N},
    {"record while playing", kPlay, Op::Record, B, 0, Reason::WhileBusy, Mode::Playing, A, N},
    {"stream while recording", kRec, Op::Stream, B, 0, Reason::WhileBusy, Mode::Recording, A, N},
    {"a muted speaker's play", kHeld, Op::Play, B, 1u << A, Reason::SpeakerMuted, Mode::Held, A, N},
    {"a muted player records", kBare, Op::Record, A, 1u << A, Reason::YouAreMuted, Mode::Empty, N, N},
    {"a muted player streams", kBare, Op::Stream, A, 1u << A, Reason::YouAreMuted, Mode::Empty, N, N},
    {"play on an empty toy", kBare, Op::Play, B, 0, Reason::NothingRecorded, Mode::Empty, N, N},
    {"clear on an empty toy", kBare, Op::Clear, B, 0, Reason::None, Mode::Empty, N, N},
};

struct WordRow { const char* what; Entry was; Op op; uint8_t from; uint16_t length; Mode mode; };
const WordRow kWords[] = {
    {"done", kRec, Op::Done, A, 50, Mode::Held},
    {"done with nothing", kRec, Op::Done, A, 0, Mode::Empty},
    {"done from another", kRec, Op::Done, B, 50, Mode::Recording},
    {"ended", kPlay, Op::Ended, A, 0, Mode::Held},
    {"none while recording", kRec, Op::Nothing, A, 0, Mode::Empty},
    {"none while held", kHeld, Op::Nothing, A, 0, Mode::Empty},
    {"none while playing", kPlay, Op::Nothing, A, 0, Mode::Empty},
    {"none under a stream", kOver, Op::Nothing, B, 0, Mode::Streaming},
};

// Facts: byHost, guests, gameRuns, gameRecorded.
struct TakeRow { const char* what; Op op; Mode entry; Facts facts; Taker taker; Reason reason; bool empties; };
const TakeRow kTakes[] = {
    {"the host stops the game's", Op::Stream, Mode::Empty, {true, true, true, false}, Taker::Game, Reason::None, false},
    {"a guest beside the game's", Op::Play, Mode::Empty, {false, true, true, false}, Taker::Refused, Reason::HostUsing, false},
    {"an entry, no guest left", Op::Clear, Mode::Held, {true, false, false, false}, Taker::Ours, Reason::None, false},
    {"alone, plays a held one", Op::Play, Mode::Held, {true, false, false, false}, Taker::Ours, Reason::None, false},
    {"alone, records over a held one", Op::Record, Mode::Held, {true, false, false, false}, Taker::Game, Reason::None, false},
    {"alone, streams over a held one", Op::Stream, Mode::Held, {true, false, false, false}, Taker::Game, Reason::None, false},
    {"alone, stops its own stream", Op::Stream, Mode::Streaming, {true, false, false, false}, Taker::Ours, Reason::None, false},
    {"the host alone records", Op::Record, Mode::Empty, {true, false, false, false}, Taker::Game, Reason::None, false},
    {"the host plays the game's", Op::Play, Mode::Empty, {true, true, false, true}, Taker::Game, Reason::None, false},
    {"a guest plays the game's", Op::Play, Mode::Empty, {false, true, false, true}, Taker::Refused, Reason::OnlyHostHears, false},
    {"a guest clears the game's", Op::Clear, Mode::Empty, {false, true, false, true}, Taker::Ours, Reason::None, true},
    {"ours over the game's", Op::Record, Mode::Empty, {true, true, false, true}, Taker::Ours, Reason::None, true},
    {"a stream leaves the game's", Op::Stream, Mode::Empty, {false, true, false, true}, Taker::Ours, Reason::None, false},
    {"a guest records", Op::Record, Mode::Empty, {false, true, false, false}, Taker::Ours, Reason::None, false},
};

}  // namespace

bool RunSelftest() {
    int total = 0, failed = 0;
    const auto check = [&](bool ok, const char* what) {
        ++total;
        if (ok) return;
        ++failed;
        UE_LOGE("toy_voice selftest: FAIL -- %s", what);
    };
    Changed c;
    for (const PressRow& r : kPresses) {
        Table t;
        t.Put(1, r.was, c);
        const Reason got = Press(t, 1, r.op, r.by, t.Of(1).serial, r.muted, c);
        const Entry e = t.Of(1);
        check(got == r.reason && e.mode == r.mode && e.speaker == r.speaker && e.streamer == r.streamer, r.what);
    }
    for (const WordRow& r : kWords) {
        Table t;
        t.Put(1, r.was, c);
        Word(t, 1, r.op, r.from, t.Of(1).serial + 1, r.length, c);
        check(t.Of(1).mode == r.was.mode, "a word with another serial");
        Word(t, 1, r.op, r.from, t.Of(1).serial, r.length, c);
        check(t.Of(1).mode == r.mode, r.what);
    }
    for (const TakeRow& r : kTakes) {
        const Whose w = TakerOf(r.op, r.entry, r.facts);
        check(w.taker == r.taker && w.reason == r.reason && w.emptiesGame == r.empties, r.what);
    }
    {   // crossing presses, and one toy voice per player
        Table t;
        t.Put(1, kHeld, c);
        check(Press(t, 1, Op::Play, B, 0, 0, c) == Reason::Quicker, "a stale serial");
        t.Put(2, kStream, c);
        check(Press(t, 1, Op::Play, B, t.Of(1).serial, 0, c) == Reason::VoiceElsewhere, "a play while the voice streams");
        t.Put(2, {}, c);
        t.Put(1, kPlay, c);
        Press(t, 2, Op::Stream, A, 0, 0, c);
        check(t.Of(1).mode == Mode::Held && t.Of(2).mode == Mode::Streaming, "a new stream ends the player's play");
    }
    {   // a player leaves, is muted, a toy ends
        Table t;
        t.Put(1, kOver, c);
        t.Put(2, kHeld, c);
        Gone(t, B, c);
        check(t.Of(1).mode == Mode::Streaming && t.Of(1).speaker == N, "the speaker leaves under a stream");
        t.Put(1, kOver, c);
        Gone(t, A, c);
        check(t.Of(1).mode == Mode::Held && t.Of(2).mode == Mode::Empty, "the streamer and a speaker leave");
        t.Put(1, kRec, c);
        t.Put(2, kStream, c);
        Muted(t, A, c);
        check(t.Of(1).mode == Mode::Held && t.Of(2).mode == Mode::Empty, "a mute ends the recording and the stream");
        t.Put(1, kPlay, c);
        Muted(t, A, c);
        check(t.Of(1).mode == Mode::Held, "a mute ends the play");
        Ended(t, 1, c);
        check(t.Rows().empty(), "a toy ends");
    }
    {   // the pace
        coop::net::IntentBucket bucket;
        int taken = 0;
        for (int i = 0; i < 8; ++i) taken += bucket.Take(kPressBudget, 1000) ? 1 : 0;
        check(taken == static_cast<int>(kPressBudget.burst), "presses past the burst wait");
    }
    if (failed == 0) UE_LOGI("toy_voice selftest: ALL PASS (%d checks)", total);
    return failed == 0;
}

}  // namespace coop::voice::toy

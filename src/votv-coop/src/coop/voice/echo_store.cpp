// coop/voice/echo_store.cpp -- see coop/voice/echo_store.h.

#include "coop/voice/echo_store.h"

#include "ue_wrap/core/log.h"

#include <cstring>

namespace coop::voice {
namespace {

constexpr size_t   kMinFrames = 40;                        // 0.8 s
constexpr uint32_t kMaxFrames = 220;                       // 4.4 s; what is said without a pause is cut there
constexpr uint32_t kGapFrames = 10;
constexpr uint64_t kGapMs = 500, kKeepMs = 90ull * 60 * 1000;
constexpr uint32_t kStretch = 1500;                        // of every 30 s of speech one phrase is kept, the same on every peer
constexpr size_t   kMaxKept = 200;
constexpr uint32_t kFindWithin = 12;

}  // namespace

void EchoStore::Close(Voice& v) {
    if (!v.open) return;
    v.open = false;
    const int64_t stretch = v.now.firstSeq / kStretch;
    if (v.now.lengths.size() >= kMinFrames && stretch != v.keptStretch) {
        v.keptStretch = stretch;
        if (v.kept.size() >= kMaxKept) v.kept.erase(v.kept.begin());
        v.kept.push_back(std::move(v.now));
    }
    v.now = Phrase{};
}

void EchoStore::Hear(int slot, const coop::net::VoiceFramePayload& f, uint64_t nowMs) {
    if (slot < 0 || slot >= coop::net::kMaxPeers) return;
    Voice& v = voices_[slot];
    while (!v.kept.empty() && nowMs - v.kept.front().atMs > kKeepMs) v.kept.erase(v.kept.begin());
    const bool speech = (f.flags & coop::net::kVoiceFlagStop) == 0 && (f.flags & coop::net::kVoiceFlagRadio) != 0 && f.opusLen > 0 &&
                        f.opusLen <= coop::net::kVoiceMaxOpusBytes;
    if (!speech) return Close(v);
    if (v.open && (f.seq - v.lastSeq > kGapFrames || nowMs - v.lastMs > kGapMs || f.seq - v.now.firstSeq >= kMaxFrames)) Close(v);   // a lower number wraps to a large gap
    if (!v.open) {
        v.open = true;
        v.now.firstSeq = f.seq;
        v.now.atMs = nowMs;
    }
    v.lastSeq = f.seq;
    v.lastMs = nowMs;
    v.now.bytes.insert(v.now.bytes.end(), f.opus, f.opus + f.opusLen);
    v.now.lengths.push_back(f.opusLen);
}

void EchoStore::Forget(int slot) {
    if (slot >= 0 && slot < coop::net::kMaxPeers) voices_[slot] = Voice{};
}

void EchoStore::ForgetAll() {
    for (Voice& v : voices_) v = Voice{};
}

int EchoStore::Kept(int slot) const {
    return slot < 0 || slot >= coop::net::kMaxPeers ? 0 : static_cast<int>(voices_[slot].kept.size());
}

const Phrase* EchoStore::Find(int slot, uint32_t firstSeq) const {
    if (slot < 0 || slot >= coop::net::kMaxPeers) return nullptr;
    for (const Phrase& p : voices_[slot].kept)
        if (p.firstSeq - firstSeq <= kFindWithin || firstSeq - p.firstSeq <= kFindWithin) return &p;
    return nullptr;
}

bool EchoStore::Pick(uint64_t nowMs, uint64_t minAgeMs, uint64_t maxAgeMs, uint32_t roll, int& slot, uint32_t& firstSeq) const {
    int fits = 0;
    for (int pass = 0; pass < 2; ++pass) {
        int i = 0;
        for (int s = 0; s < coop::net::kMaxPeers; ++s)
            for (const Phrase& p : voices_[s].kept) {
                const uint64_t age = nowMs - p.atMs;
                if (age < minAgeMs || age > maxAgeMs) continue;
                if (pass == 0) {
                    ++fits;
                } else if (i++ == static_cast<int>(roll % static_cast<uint32_t>(fits))) {
                    slot = s;
                    firstSeq = p.firstSeq;
                    return true;
                }
            }
        if (fits == 0) return false;
    }
    return false;
}

bool RunEchoStoreSelftest() {
    int pass = 0, total = 0;
    auto check = [&](bool ok, const char* what) {
        ++total;
        if (ok) ++pass;
        else UE_LOGE("echo_store selftest FAIL: %s", what);
    };
    EchoStore st;
    uint32_t seq = 100;
    uint64_t now = 1000;
    auto say = [&](int slot, int frames, uint8_t flags) {
        coop::net::VoiceFramePayload f{};
        for (int i = 0; i < frames; ++i, now += 20) {
            f.flags = flags;
            f.seq = seq++;
            f.opusLen = 3;
            std::memset(f.opus, i & 0xFF, 3);
            st.Hear(slot, f, now);
        }
        f.flags = coop::net::kVoiceFlagStop;
        f.opusLen = 0;
        f.seq = seq++;
        st.Hear(slot, f, now);
    };
    say(1, 100, coop::net::kVoiceFlagRadio);
    check(st.Kept(1) == 1 && st.Find(1, 100) && st.Find(1, 103) && !st.Find(1, 140) && !st.Find(2, 100), "a phrase is kept under its first number");
    check(st.Find(1, 100)->lengths.size() == 100 && st.Find(1, 100)->bytes.size() == 300, "whole");
    say(2, 100, 0);
    check(st.Kept(2) == 0, "what was not said on the radio is not kept");
    say(3, 10, coop::net::kVoiceFlagRadio);
    check(st.Kept(3) == 0, "nor a word too short");
    say(1, 100, coop::net::kVoiceFlagRadio);
    check(st.Kept(1) == 1, "one phrase of each half minute of speech");
    seq += 3000;
    say(1, 500, coop::net::kVoiceFlagRadio);
    check(st.Kept(1) == 2 && st.Find(1, seq - 501)->lengths.size() == 220, "a long one is cut");
    int slot = -1;
    uint32_t first = 0;
    check(!st.Pick(now, 60000, 90000, 5, slot, first), "none is old enough yet");
    check(st.Pick(now + 60000, 60000, 90000, 5, slot, first) && slot == 1, "later one is");
    st.Forget(1);
    check(st.Kept(1) == 0 && !st.Pick(now + 60000, 0, 900000, 5, slot, first), "a player's are dropped at their word");
    say(4, 100, coop::net::kVoiceFlagRadio);
    now += 91ull * 60 * 1000;
    say(4, 1, 0);
    check(st.Kept(4) == 0, "and an old one by itself");
    UE_LOGI("echo_store selftest: %s (%d/%d)", pass == total ? "ALL PASS" : "FAIL", pass, total);
    return pass == total;
}

}  // namespace coop::voice

// coop/world/light_string_client.cpp -- the guest's half of the string-of-lights lane: the host's strings hung here, what
// this player asked of the host and has not been answered, and the item that comes back. See
// coop/world/light_string_sync.h.

#include "coop/world/light_string_rules.h"  // Counters, the red arms

#include "light_string_internal.h"

#include "coop/items/save_record_wire.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/props/item_give.h"
#include "coop/session/net_pump.h"

#include "ue_wrap/actors/light_string.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"

#include <algorithm>
#include <deque>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace coop::light_string_sync::detail::client {
namespace {

namespace E  = ue_wrap::engine;
namespace LS = ue_wrap::light_string;
namespace N  = coop::net;
namespace W  = coop::save_record_wire;
namespace sg = ue_wrap::script_gate;

constexpr uint64_t kAskAgainMs = 5000;   // a take not answered may be asked again after this
constexpr size_t kMaxHeld = 512;         // the host's strings this guest holds, and its words of strings waiting
constexpr size_t kBuildPerTick = 512;    // points built a tick, one string at least
constexpr int kWordsPerTick = 32;        // words that name a string, applied a tick

// This player's asks the host has not answered: the only ground an item is given on. A lay ends at the host's string of
// its key or at its refusal; a take at the string's end, or when every ask sent for it has been refused.
// An MTA client waits for its server (CGame.cpp:3018); this guest's string hangs meanwhile, built click by click.
struct Lay {
    std::wstring key;
    bool noLight = false;
};
struct Take {
    std::wstring key;
    uint64_t askedMs = 0;
    uint32_t asks = 0;   // sent for it, no refusal of theirs come yet
};
std::vector<Lay> g_lays;
std::vector<Take> g_takes;

// Every word of the host's, applied in the order it was said, so a gone never overtakes its string.
struct Word {
    uint8_t op = 0;
    uint8_t taker = kNoTaker;
    bool dropped = false;   // a string past what this guest holds: named, not hung
    String s;
};
std::deque<Word> g_inbox;
size_t g_waiting = 0;                       // the strings in g_inbox not dropped
std::unordered_set<std::wstring> g_held;    // the keys of the host's strings hung here
std::unordered_set<std::wstring> g_set;     // the keys a joiner's set has named so far
bool g_inSet = false;
std::deque<std::vector<uint8_t>> g_asks;    // to the host
bool g_saidKeyless = false, g_saidFull = false;
bool g_holdWords = false;                    // [dev] HoldWords
bool g_holdAsks = false;                     // [dev] HoldAsks

void SayFull() {
    if (g_saidFull) return;
    g_saidFull = true;
    UE_LOGW("light_string: past %zu strings of the host's the next are not hung here", kMaxHeld);
}

void Give(bool noLight, const std::wstring& key) {
    const wchar_t* const cls = noLight ? kNoLightClass : kLitClass;
    const coop::item_give::Given given = coop::item_give::ToLocalPlayer(cls);
    if (given == coop::item_give::Given::NotMade) {
        UE_LOGW("light_string: '%ls' could not be given back as %ls -- it is lost", key.c_str(), cls);
        return;
    }
    ++g_counters.given;
    UE_LOGI("light_string: '%ls' is this player's item again, %ls %s", key.c_str(), cls,
            given == coop::item_give::Given::Pocketed ? "in the inventory" : "at the feet");
}

// A gone that names this player: its item, against the ask it answers and no other. A lay is judged by the host ahead
// of a take of the same string, so it is answered first.
void GiveFor(const std::wstring& key) {
    const auto lay = std::find_if(g_lays.begin(), g_lays.end(), [&](const Lay& l) { return l.key == key; });
    if (lay != g_lays.end()) {
        const bool noLight = lay->noLight;
        g_lays.erase(lay);
        return Give(noLight, key);
    }
    const bool asked = std::erase_if(g_takes, [&](const Take& t) { return t.key == key; }) > 0;
    if (asked || dev::RedIs(dev::Red::Pending)) Give(false, key);
}

// This world's finished strings by key, for one tick's words: read from the class at the first word that needs one, so a
// tick's words cost one walk, and kept right by what they build. One destroyed since reads as not there.
class Strings {
  public:
    using Map = std::unordered_multimap<std::wstring, ue_wrap::CachedObjRef>;

    const Map& All() {
        if (!all_) {
            all_.emplace();
            std::vector<void*> found;
            ListNow(found);
            for (void* o : found)
                if (LS::IsFinished(o)) Put(LS::KeyOf(o), o);
        }
        return *all_;
    }
    void* Find(const std::wstring& key) {
        for (auto [it, end] = All().equal_range(key); it != end; ++it)
            if (void* const string = it->second.Get()) return string;
        return nullptr;
    }
    // A string this lane has just built, after a Find of its key.
    void Put(const std::wstring& key, void* string) {
        ue_wrap::CachedObjRef ref;
        ref.Set(string);
        all_->emplace(key, ref);
    }

  private:
    std::optional<Map> all_;
};

// The number of points built.
size_t OnHave(const Word& w, Strings& strings) {
    const std::wstring& key = w.s.key;
    std::erase_if(g_lays, [&](const Lay& l) { return l.key == key; });
    if (g_inSet) g_set.insert(key);
    if (w.dropped) return 0;
    if (!g_held.contains(key) && g_held.size() >= kMaxHeld) {
        SayFull();
        return 0;
    }
    void* const have = strings.Find(key);
    if (have && Same(have, w.s)) {
        g_held.insert(key);
        return 0;
    }
    if (have) E::DestroyActor(have);
    if (void* const made = Build(w.s)) {
        if (!dev::RedIs(dev::Red::Drain)) strings.Put(key, made);
        g_held.insert(key);
        UE_LOGI("light_string: the host's '%ls' hangs here (%zu points)", key.c_str(), w.s.points.size());
    } else {
        UE_LOGW("light_string: the host's '%ls' could not be made here", key.c_str());
    }
    return w.s.points.size();
}

void OnGone(const std::wstring& key, uint8_t taker, Strings& strings) {
    g_held.erase(key);
    if (taker == coop::players::Registry::Get().LocalPeerId())
        GiveFor(key);
    else
        std::erase_if(g_takes, [&](const Take& t) { return t.key == key; });
    if (void* const copy = strings.Find(key)) {
        E::DestroyActor(copy);
        UE_LOGI("light_string: the host's '%ls' went", key.c_str());
    }
}

// A refusal answers one ask: the take's entry goes when every ask sent for it is answered so.
void OnRefused(const std::wstring& key) {
    const auto it = std::find_if(g_takes.begin(), g_takes.end(), [&](const Take& t) { return t.key == key; });
    if (it != g_takes.end() && --it->asks == 0) g_takes.erase(it);
}

void OnSetEnd(Strings& strings) {
    if (!g_inSet) return;
    g_inSet = false;
    int dropped = 0;
    for (const auto& [key, ref] : strings.All()) {
        void* const o = ref.Get();
        if (!o || IsQueuedFinish(o) || g_set.contains(key)) continue;
        if (std::any_of(g_lays.begin(), g_lays.end(), [&](const Lay& l) { return l.key == key; })) continue;
        E::DestroyActor(o);
        g_held.erase(key);
        ++dropped;
    }
    UE_LOGI("light_string: the host names %zu string(s), %d of the save's gone", g_set.size(), dropped);
    g_set.clear();
}

size_t Apply(const Word& w, Strings& strings) {
    switch (w.op) {
        case kSetBegin:
            g_set.clear();
            g_inSet = true;
            break;
        case kSetEnd: OnSetEnd(strings); break;
        case kHave: return OnHave(w, strings);
        case kKeep:
            if (g_inSet) g_set.insert(w.s.key);
            break;
        case kGone: OnGone(w.s.key, w.taker, strings); break;
        case kRefused: OnRefused(w.s.key); break;
        default: break;
    }
    return 0;
}

}  // namespace

void OnWord(const std::vector<uint8_t>& b) {
    size_t o = 0;
    Word w;
    bool ok = W::RdU8(b, o, w.op) && W::RdWStr(b, o, w.s.key);
    if (ok && w.op != kSetBegin && w.op != kSetEnd) {
        ok = KeyOk(w.s.key);
        if (ok && w.op == kHave) ok = ReadString(b, o, kMaxWirePoints, w.s) == Body::Ok;
        if (ok && w.op == kGone) ok = W::RdU8(b, o, w.taker);
        if (ok && w.op != kHave && w.op != kGone && w.op != kKeep && w.op != kRefused) ok = false;
    }
    if (!ok) {
        UE_LOGW("light_string: a malformed word of the host's -- dropped");
        return;
    }
    if (w.op == kHave) {
        if (g_waiting >= kMaxHeld) {
            w.dropped = true;
            w.s.points = {};
            SayFull();
        } else {
            ++g_waiting;
        }
    }
    g_inbox.push_back(std::move(w));
}

void Hung(const String& mine) {
    g_lays.push_back({mine.key, mine.noLight});
    g_asks.push_back(Blob(kLay, mine));
}

// A guest's take is asked of the host and the game's own body does not run: the item comes with the host's word.
sg::Verdict OnActionPre(const sg::Call& c) {
    if (!c.object || dev::RedIs(dev::Red::Silent) || !Live(N::Role::Client)) return sg::Verdict::Run;
    const std::wstring key = LS::KeyOf(c.object);
    if (!KeyOk(key)) {
        if (!g_saidKeyless) {
            g_saidKeyless = true;
            UE_LOGW("light_string: a take of a string without a key is cancelled -- the host knows no such string");
        }
        return sg::Verdict::Cancel;
    }
    // The host drops an ask that comes ahead of this guest's announce, so none is made: the press does nothing.
    if (!coop::net_pump::HasAnnouncedWorldReady()) return sg::Verdict::Cancel;
    const uint64_t now = N::NowMs();
    const auto it = std::find_if(g_takes.begin(), g_takes.end(), [&](const Take& t) { return t.key == key; });
    if (it == g_takes.end()) {
        g_takes.push_back({key, now, 1});
    } else {
        if (now - it->askedMs < kAskAgainMs) return sg::Verdict::Cancel;
        it->askedMs = now;
        ++it->asks;
    }
    g_asks.push_back(Blob(kTake, key));
    return sg::Verdict::Cancel;
}

void Tick(N::Session& s) {
    Strings strings;
    size_t built = 0;
    int named = 0;
    while (!g_inbox.empty() && !g_holdWords) {
        const Word& w = g_inbox.front();
        const bool string = w.op == kHave && !w.dropped;
        if (string && built > 0 && built + w.s.points.size() > kBuildPerTick) break;
        if (w.op != kSetBegin && w.op != kSetEnd && ++named > kWordsPerTick) break;
        built += Apply(w, strings);
        if (string) --g_waiting;
        g_inbox.pop_front();
    }
    for (int n = 0; n < kSendsPerTick && !g_asks.empty() && !g_holdAsks; ++n) {
        if (!coop::blob_chunks::SendBlob(&s, N::ReliableKind::LightStringAsk, NextSeq(), g_asks.front())) break;
        g_asks.pop_front();
    }
}

bool Idle() { return g_inbox.empty() && g_asks.empty(); }
void HoldWords(bool on) { g_holdWords = on; }
void HoldAsks(bool on) { g_holdAsks = on; }
size_t AsksWaiting() { return g_asks.size(); }

void Reset() {
    g_holdWords = g_holdAsks = false;
    g_lays.clear();
    g_takes.clear();
    g_inbox.clear();
    g_waiting = 0;
    g_held.clear();
    g_set.clear();
    g_inSet = false;
    g_asks.clear();
    g_saidKeyless = g_saidFull = false;
}

}  // namespace coop::light_string_sync::detail::client

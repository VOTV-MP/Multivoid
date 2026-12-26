// coop/photo/photo_progress_wire.cpp -- see coop/photo/photo_progress_wire.h.

#include "coop/photo/photo_progress_wire.h"

#include "coop/net/blob_chunks.h"
#include "coop/text/utf8_codec.h"
#include "ue_wrap/core/log.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <cwctype>

namespace coop::photo_progress_wire {
namespace {

struct Row {
    const wchar_t* id;
    Share          share;
};
constexpr Row kRows[] = {
    {L"THMessagesShown_base", Share::Personal},
    {L"THMessagesShown_blank", Share::Personal},
    {L"THMessagesShown_goner", Share::Personal},
    {L"THMessagesShown_invisible", Share::Personal},
    {L"THMessagesShown_warning", Share::Personal},
    {L"latestHiddenChangelog", Share::Personal},
    {L"autoLoadPreset", Share::Personal},
    {L"equipableDigcamFlash", Share::Personal},
    // The mod keeps these for the player across their saves, in a file of its own, and the picture among them is a whole image.
    {L"photoSeriesEnded", Share::Personal},
    {L"photoTextureFromHell", Share::Personal},
    {L"saveFileFromHell", Share::Personal},
    {L"saveFileOfPhotoOrigin", Share::Personal},
    {L"saveFileToHell", Share::Personal},
    {L"spawnSpookyPhoto", Share::Personal},
    {L"spookyPhotoData", Share::Personal},

    {L"EmailDateDay", Share::HostKept},
    {L"EmailDateHour", Share::HostKept},
    {L"EmailDateMinute", Share::HostKept},
    {L"droneMundanePhotoClasses", Share::HostKept},
    {L"entityPhotoDeliveryOngoing", Share::HostKept},
    {L"maxEntityDroneSpookiness", Share::HostKept},
    {L"nonEventEntityPhotoDrone", Share::HostKept},
    {L"photoDeliveryOngoing", Share::HostKept},

    {L"photoIndexesTasks", Share::Tasks},
    {L"photoIndexesEntityMundane", Share::Pictures},
    {L"photoIndexesEntitySpooky", Share::Pictures},
    {L"bestiaryPhotoIndexesEntityMundane", Share::Pages},
    {L"bestiaryPhotoIndexesEntitySpooky", Share::Pages},

    {L"cgntnFirstTimePhotographed", Share::Flag},
    {L"clearedPhotoSeries", Share::Flag},
    {L"cursedCamPhotoTaken", Share::Flag},
    {L"firstEntityPhotoTaken", Share::Flag},
    {L"firstMundanePhotoTaken", Share::Flag},
    {L"hellCameraLinked", Share::Flag},
    {L"oddCameraUsed", Share::Flag},
    {L"unfrozeHellCam", Share::Flag},
    {L"unfrozeInitialCollectionBox", Share::Flag},
    {L"unfrozeSpecialCam", Share::Flag},
    {L"wasPartyAttended", Share::Flag},

    {L"boxRemovalSpamWarningStage", Share::Number},
    {L"boxReturnedCommentIndex", Share::Number},
    {L"boxReturnedLastRandomCommentIndex_Removal", Share::Number},
    {L"boxReturnedLastRandomCommentIndex_Return", Share::Number},
    {L"hellQuestStage", Share::Number},
    {L"oddCameraFixes", Share::Number},
    {L"secBoothNotepadCheckedStage", Share::Number},
    // Each player's copy shows its own hints, and all of them count toward the week's.
    {L"THSpawnedThisWeek", Share::Number},
    {L"daysSinceLastTHSpawn", Share::Number},
    {L"totalTHSpawned", Share::Number},

    {L"purchasedAriralChatCopyButton", Share::Purchase},
    {L"purchasedBestiary", Share::Purchase},
    {L"purchasedBestiaryPrinter", Share::Purchase},
    {L"purchasedBestiaryTabSwitch", Share::Purchase},
    {L"purchasedDeletePhotoButton", Share::Purchase},
    {L"purchasedHints", Share::Purchase},
};

constexpr size_t kMaxId = 64;
constexpr size_t kMaxEntry = 96;
constexpr size_t kBlobRoom = 44000;  // beneath MaxBlobBytes, with a row's head to spare
constexpr int32_t kMaxClientNumber = 1000;

constexpr uint8_t kFirst = 1, kLast = 2;
constexpr uint8_t kHasFlag = 1, kHasVec = 2, kHasXform = 4;

wchar_t Ender(Share s) { return s == Share::Tasks ? L'T' : L'|'; }

void PutBytes(std::vector<uint8_t>& b, const void* p, size_t n) {
    const auto* const c = static_cast<const uint8_t*>(p);
    b.insert(b.end(), c, c + n);
}
template <class T>
void Put(std::vector<uint8_t>& b, const T& v) {
    PutBytes(b, &v, sizeof(v));
}

struct Reader {
    const std::vector<uint8_t>& b;
    size_t                      at = 0;
    bool                        ok = true;
    bool Take(void* out, size_t n) {
        if (!ok || b.size() - at < n) return ok = false;
        std::memcpy(out, b.data() + at, n);
        at += n;
        return true;
    }
    template <class T>
    T Get() {
        T v{};
        Take(&v, sizeof(v));
        return v;
    }
    std::wstring Text(size_t n) {
        std::wstring w;
        if (!ok || b.size() - at < n || !coop::text::FromUtf8Strict(reinterpret_cast<const char*>(b.data() + at), n, &w)) {
            ok = false;
            return {};
        }
        at += n;
        return w;
    }
};

bool AnySet(const float* v, size_t n) {
    for (size_t i = 0; i < n; ++i)
        if (v[i] != 0.f) return true;
    return false;
}
bool Finite(const float* v, size_t n) {
    for (size_t i = 0; i < n; ++i)
        if (!std::isfinite(v[i])) return false;
    return true;
}

bool PutId(std::vector<uint8_t>& b, const std::wstring& id) {
    const std::string s = coop::text::ToUtf8Exact(id);
    if (s.empty() || s.size() > kMaxId) return false;
    b.push_back(static_cast<uint8_t>(s.size()));
    PutBytes(b, s.data(), s.size());
    return true;
}
std::wstring GetId(Reader& r) {
    const uint8_t n = r.Get<uint8_t>();
    if (n == 0 || n > kMaxId) r.ok = false;
    return r.Text(n);
}

bool PutValue(std::vector<uint8_t>& b, const Value& v) {
    if (!PutId(b, v.id)) return false;
    const bool vec = AnySet(v.vec, 3), xform = AnySet(v.xform, 12);
    b.push_back(static_cast<uint8_t>((v.flag ? kHasFlag : 0) | (vec ? kHasVec : 0) | (xform ? kHasXform : 0)));
    Put(b, v.number);
    Put(b, v.real);
    const std::string t = coop::text::ToUtf8Exact(v.text);
    Put(b, static_cast<uint32_t>(t.size()));
    PutBytes(b, t.data(), t.size());
    if (vec) PutBytes(b, v.vec, sizeof(v.vec));
    if (xform) PutBytes(b, v.xform, sizeof(v.xform));
    return true;
}

std::wstring Lower(std::wstring s) {
    for (wchar_t& c : s) c = static_cast<wchar_t>(std::towlower(c));
    return s;
}

}  // namespace

// The mod compares its names without regard to case, and so does this.
Share ShareOf(const std::wstring& id) {
    const std::wstring low = Lower(id);
    for (const Row& r : kRows)
        if (low == Lower(r.id)) return r.share;
    return Share::Host;
}

std::vector<std::wstring> Entries(Share s, const std::wstring& text) {
    std::vector<std::wstring> out;
    const wchar_t ender = Ender(s);
    size_t at = 0;
    while (at < text.size()) {
        size_t end = text.find(ender, at);
        if (end == std::wstring::npos) end = text.size();
        if (end > at) out.push_back(text.substr(at, end - at));
        at = end + 1;
    }
    return out;
}

std::wstring Join(Share s, const std::vector<std::wstring>& entries) {
    std::wstring out;
    for (const std::wstring& e : entries) (out += e) += Ender(s);
    return out;
}

int32_t PictureOf(Share s, const std::wstring& entry) {
    if (!IsList(s) || entry.empty() || entry.size() > kMaxEntry) return -1;
    size_t i = 0;
    int32_t n = 0;
    for (; i < entry.size() && entry[i] >= L'0' && entry[i] <= L'9'; ++i) {
        if (i == 7) return -1;
        n = n * 10 + (entry[i] - L'0');
    }
    if (i == 0) return -1;
    if (s == Share::Tasks) return i == entry.size() ? n : -1;
    if (i + 1 >= entry.size() || entry[i] != L'_') return -1;
    for (++i; i < entry.size(); ++i) {
        const wchar_t c = entry[i];
        const bool plain = (c >= L'0' && c <= L'9') || (c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z') || c == L'_' ||
                           c == L' ' || c == L'-' || c == L'.' || c == L'(' || c == L')' || c == L'\'';
        if (!plain) return -1;
    }
    return n;
}

std::vector<std::vector<uint8_t>> EncodeStates(const std::vector<Value>& values, bool whole) {
    static bool s_said = false;
    std::vector<std::vector<uint8_t>> out;
    std::vector<uint8_t> cur{0};
    for (const Value& v : values) {
        std::vector<uint8_t> row;
        if (!PutValue(row, v) || row.size() > kBlobRoom) {
            if (!s_said) UE_LOGW("photo_progress: the value '%ls' is %zu bytes and cannot be sent", v.id.c_str(), row.size());
            s_said = true;
            continue;
        }
        if (cur.size() + row.size() > kBlobRoom) {
            out.push_back(std::move(cur));
            cur = {0};
        }
        cur.insert(cur.end(), row.begin(), row.end());
    }
    if (cur.size() > 1 || whole) out.push_back(std::move(cur));
    if (whole) {
        out.front()[0] |= kFirst;
        out.back()[0] |= kLast;
    }
    return out;
}

bool DecodeState(const std::vector<uint8_t>& blob, State& out) {
    Reader r{blob};
    const uint8_t marks = r.Get<uint8_t>();
    if (!r.ok || (marks & ~(kFirst | kLast)) != 0) return false;
    out.first = (marks & kFirst) != 0;
    out.last = (marks & kLast) != 0;
    while (r.ok && r.at < blob.size()) {
        Value v;
        v.id = GetId(r);
        const uint8_t has = r.Get<uint8_t>();
        v.flag = (has & kHasFlag) != 0;
        v.number = r.Get<int32_t>();
        v.real = r.Get<float>();
        v.text = r.Text(r.Get<uint32_t>());
        if ((has & kHasVec) != 0) r.Take(v.vec, sizeof(v.vec));
        if ((has & kHasXform) != 0) r.Take(v.xform, sizeof(v.xform));
        if (!r.ok || (has & ~(kHasFlag | kHasVec | kHasXform)) != 0 || !std::isfinite(v.real) || !Finite(v.vec, 3) || !Finite(v.xform, 12))
            return false;
        out.values.push_back(std::move(v));
    }
    return r.ok;
}

void Diff(const Value& was, const Value& now, std::vector<Change>& out) {
    const Share s = ShareOf(now.id);
    if (!ClientMay(s)) return;
    if (IsList(s)) {
        std::vector<std::wstring> before = Entries(s, was.text);
        for (const std::wstring& e : Entries(s, now.text)) {
            const auto it = std::find(before.begin(), before.end(), e);
            if (it != before.end()) before.erase(it);
            else out.push_back(Change{Change::Op::Add, now.id, 0, e});
        }
        if (s == Share::Pages)
            for (const std::wstring& e : before) out.push_back(Change{Change::Op::Remove, now.id, 0, e});
        return;
    }
    if (s == Share::Number) {
        if (was.number != now.number) out.push_back(Change{Change::Op::Number, now.id, now.number, {}});
    } else if (was.flag != now.flag) {
        out.push_back(Change{Change::Op::Flag, now.id, now.flag ? 1 : 0, {}});
    }
}

std::vector<uint8_t> EncodeAsk(const std::vector<Change>& changes, size_t from, size_t count) {
    std::vector<uint8_t> b;
    for (size_t i = from; i < from + count && i < changes.size(); ++i) {
        const Change& c = changes[i];
        const std::string e = coop::text::ToUtf8Exact(c.entry);
        if (e.size() > kMaxEntry) continue;
        const size_t mark = b.size();
        b.push_back(static_cast<uint8_t>(c.op));
        if (!PutId(b, c.id)) {
            b.resize(mark);
            continue;
        }
        Put(b, c.number);
        b.push_back(static_cast<uint8_t>(e.size()));
        PutBytes(b, e.data(), e.size());
    }
    return b;
}

bool DecodeAsk(const std::vector<uint8_t>& blob, std::vector<Change>& out) {
    Reader r{blob};
    while (r.ok && r.at < blob.size()) {
        if (out.size() >= kMaxChanges) return false;
        Change c;
        const uint8_t op = r.Get<uint8_t>();
        if (op < static_cast<uint8_t>(Change::Op::Flag) || op > static_cast<uint8_t>(Change::Op::Step)) return false;
        c.op = static_cast<Change::Op>(op);
        c.id = GetId(r);
        c.number = r.Get<int32_t>();
        const uint8_t n = r.Get<uint8_t>();
        if (n > kMaxEntry) return false;
        c.entry = r.Text(n);
        if (!r.ok) return false;
        out.push_back(std::move(c));
    }
    return r.ok && !out.empty();
}

bool ApplyTo(Value& v, const Change& c) {
    const Share s = ShareOf(v.id);
    switch (c.op) {
    case Change::Op::Flag:
        if ((s != Share::Flag && s != Share::Purchase) || (c.number != 0 && c.number != 1)) return false;
        if (s == Share::Purchase && c.number != 1) return false;   // nobody hands a purchase back
        v.flag = c.number == 1;
        return true;
    case Change::Op::Number:
        if (s != Share::Number || c.number < 0 || c.number > kMaxClientNumber) return false;
        v.number = c.number;
        return true;
    case Change::Op::Add: {
        if (PictureOf(s, c.entry) < 0) return false;
        const std::vector<std::wstring> have = Entries(s, v.text);
        if (std::find(have.begin(), have.end(), c.entry) == have.end()) (v.text += c.entry) += Ender(s);
        return true;
    }
    case Change::Op::Remove: {
        if (s != Share::Pages) return false;
        std::vector<std::wstring> have = Entries(s, v.text);
        const auto it = std::find(have.begin(), have.end(), c.entry);
        if (it == have.end()) return true;   // gone already: two players deleted the same one
        have.erase(it);
        v.text = Join(s, have);
        return true;
    }
    case Change::Op::Step:
        return false;   // no value's change
    }
    return false;
}

bool IsView(const std::wstring& id) { return id == kViewObject || id == kViewLand; }

std::vector<Value> FromView(const TaskView& v) {
    Value o, l;
    o.id = kViewObject;
    o.number = v.kind;
    o.flag = v.turbine;
    o.real = v.maxDistance;
    std::memcpy(o.vec, v.object, sizeof(v.object));
    std::memcpy(o.xform, v.aim, sizeof(v.aim));
    std::memcpy(o.xform + 3, v.axis, sizeof(v.axis));
    o.xform[6] = v.minDistance;
    o.xform[7] = v.minAccuracy;
    l.id = kViewLand;
    std::memcpy(l.xform, v.corner1, sizeof(v.corner1));
    std::memcpy(l.xform + 3, v.corner2, sizeof(v.corner2));
    std::memcpy(l.xform + 6, v.land, sizeof(v.land));
    std::memcpy(l.xform + 9, v.landAim, sizeof(v.landAim));
    return {o, l};
}

bool ToView(const Value& o, const Value& l, TaskView& out) {
    if (o.id != kViewObject || l.id != kViewLand || o.number < 0 || o.number > 2) return false;
    out.kind = static_cast<uint8_t>(o.number);
    out.turbine = o.flag;
    out.maxDistance = o.real;
    std::memcpy(out.object, o.vec, sizeof(out.object));
    std::memcpy(out.aim, o.xform, sizeof(out.aim));
    std::memcpy(out.axis, o.xform + 3, sizeof(out.axis));
    out.minDistance = o.xform[6];
    out.minAccuracy = o.xform[7];
    std::memcpy(out.corner1, l.xform, sizeof(out.corner1));
    std::memcpy(out.corner2, l.xform + 3, sizeof(out.corner2));
    std::memcpy(out.land, l.xform + 6, sizeof(out.land));
    std::memcpy(out.landAim, l.xform + 9, sizeof(out.landAim));
    return true;
}

bool RunSelftest() {
    int bad = 0;
    const auto check = [&bad](bool ok, const char* what) {
        if (ok) return;
        ++bad;
        UE_LOGE("photo_progress selftest: FAIL %s", what);
    };
    check(ShareOf(L"PHOTOINDEXESTASKS") == Share::Tasks && ShareOf(L"something new") == Share::Host, "a name's share");
    check(PictureOf(Share::Tasks, L"12") == 12 && PictureOf(Share::Tasks, L"12_a") < 0 && PictureOf(Share::Pictures, L"7_Kerfur Omega") == 7 &&
              PictureOf(Share::Pictures, L"7_a|b") < 0 && PictureOf(Share::Pictures, L"_a") < 0 && PictureOf(Share::Tasks, L"123456789") < 0,
          "an entry's number");
    // Two players photograph at once from one list, and both entries stay.
    Value base, one, two;
    base.id = one.id = two.id = L"photoIndexesEntitySpooky";
    base.text = L"3_wisp|";
    one.text = L"3_wisp|5_ghost|";
    two.text = L"3_wisp|6_owl|";
    std::vector<Change> asks, back;
    Diff(base, one, asks);
    Diff(base, two, asks);
    check(asks.size() == 2 && DecodeAsk(EncodeAsk(asks, 0, asks.size()), back) && back.size() == 2, "an ask's round trip");
    Value host = base;
    for (const Change& c : back) check(ApplyTo(host, c), "an addition");
    check(host.text == L"3_wisp|5_ghost|6_owl|", "two additions");
    Value page;
    page.id = L"bestiaryPhotoIndexesEntitySpooky";
    page.text = L"3_wisp|5_ghost|";
    check(ApplyTo(page, Change{Change::Op::Remove, page.id, 0, L"3_wisp"}) && page.text == L"5_ghost|" &&
              !ApplyTo(host, Change{Change::Op::Remove, host.id, 0, L"3_wisp"}),
          "a removal");
    Value buy;
    buy.id = L"purchasedHints";
    check(ApplyTo(buy, Change{Change::Op::Flag, buy.id, 1, {}}) && buy.flag && !ApplyTo(buy, Change{Change::Op::Flag, buy.id, 0, {}}), "a purchase");
    Value kept;
    kept.id = L"specialItemCredits";
    check(!ApplyTo(kept, Change{Change::Op::Number, kept.id, 999, {}}), "a value a client may not set");
    kept.number = 4;
    kept.vec[1] = 2.5f;
    const auto blobs = EncodeStates({kept, page}, true);
    State st;
    check(blobs.size() == 1 && DecodeState(blobs[0], st) && st.first && st.last && st.values.size() == 2 && st.values[0] == kept &&
              st.values[1] == page,
          "a state's round trip");
    if (!blobs.empty() && !blobs[0].empty()) {
        std::vector<uint8_t> cut(blobs[0].begin(), blobs[0].end() - 1);
        State none;
        check(!DecodeState(cut, none), "a cut state");
    }
    TaskView view, seen;
    view.kind = 1;
    view.turbine = true;
    view.minAccuracy = 0.9f;
    view.axis[2] = 7.f;
    view.landAim[1] = -3.f;
    const std::vector<Value> rows = FromView(view);
    check(ToView(rows[0], rows[1], seen) && seen.kind == 1 && seen.turbine && seen.minAccuracy == 0.9f && seen.axis[2] == 7.f &&
              seen.landAim[1] == -3.f && !ToView(rows[1], rows[0], seen),
          "a task's view");
    std::vector<Change> steps;
    check(DecodeAsk(EncodeAsk({Change{Change::Op::Step, L"a step", 0, L"key"}}, 0, 1), steps) && steps.size() == 1 &&
              steps[0].entry == L"key" && !ApplyTo(kept, steps[0]),
          "a step's ask");
    if (bad == 0) UE_LOGI("photo_progress selftest: PASS");
    return bad == 0;
}

}  // namespace coop::photo_progress_wire

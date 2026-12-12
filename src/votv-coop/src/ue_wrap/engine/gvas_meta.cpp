// ue_wrap/engine/gvas_meta.cpp -- see ue_wrap/engine/gvas_meta.h.

#include "ue_wrap/engine/gvas_meta.h"

#include "ue_wrap/core/log.h"

#include <atomic>
#include <cstring>
#include <cwchar>
#include <filesystem>
#include <fstream>
#include <istream>
#include <streambuf>
#include <vector>

namespace ue_wrap::gvas_meta {
namespace {

// A read-only stream over a byte span the caller owns: the same walk over a copy in memory.
class SpanBuf : public std::streambuf {
public:
    SpanBuf(const uint8_t* data, size_t size) {
        char* p = const_cast<char*>(reinterpret_cast<const char*>(data));
        setg(p, p, p + size);
    }

protected:
    pos_type seekoff(off_type off, std::ios_base::seekdir dir, std::ios_base::openmode) override {
        const off_type end = egptr() - eback();
        off_type at = 0;
        if (dir == std::ios_base::cur) at = gptr() - eback();
        else if (dir == std::ios_base::end) at = end;
        at += off;
        if (at < 0 || at > end) return pos_type(off_type(-1));
        setg(eback(), eback() + at, egptr());
        return pos_type(at);
    }
    pos_type seekpos(pos_type pos, std::ios_base::openmode which) override {
        return seekoff(off_type(pos), std::ios_base::beg, which);
    }
};

// A bounds-checked little-endian reader over the open file. Every primitive
// read fails closed (ok=false) instead of throwing/misreading -- one malformed
// tag must never turn into an out-of-alignment walk over 20 MB.
struct Reader {
    std::ifstream own;       // the file, when the reader was built from a path
    std::istream* in = nullptr;
    bool ok = true;

    explicit Reader(const std::wstring& path)
        : own(std::filesystem::path(path), std::ios::binary) {
        in = &own;
        if (!own.is_open()) ok = false;
    }
    explicit Reader(std::istream& s) : in(&s) {}

    bool Bytes(void* out, size_t n) {
        if (!ok) return false;
        in->read(reinterpret_cast<char*>(out), static_cast<std::streamsize>(n));
        if (in->gcount() != static_cast<std::streamsize>(n)) ok = false;
        return ok;
    }
    bool Skip(int64_t n) {
        if (!ok || n < 0) { ok = false; return false; }
        in->seekg(n, std::ios::cur);
        if (!in->good()) ok = false;
        return ok;
    }
    // How many bytes are left to read; 0 when the stream has failed or cannot tell.
    int64_t Remaining() {
        if (!ok) return 0;
        const std::streampos at = in->tellg();
        if (at < 0) return 0;
        in->seekg(0, std::ios::end);
        const std::streampos end = in->tellg();
        in->seekg(at);
        if (!in->good() || end < at) { ok = false; return 0; }
        return static_cast<int64_t>(end - at);
    }
    template <class T>
    T Read() {
        T v{};
        Bytes(&v, sizeof(v));
        return v;
    }
    // UE FString on disk: int32 len. len>0 = len ANSI bytes (null included);
    // len<0 = -len UTF-16 code units (null included). Top-level tag strings are
    // short; the 4096 cap is a misalignment tripwire, not a real limit.
    std::wstring FStr() {
        const int32_t len = Read<int32_t>();
        if (!ok) return {};
        if (len == 0) return {};
        if (len > 4096 || len < -4096) { ok = false; return {}; }
        std::wstring s;
        if (len > 0) {
            std::vector<char> buf(static_cast<size_t>(len));
            if (!Bytes(buf.data(), buf.size())) return {};
            s.assign(buf.begin(), buf.end() - 1);  // drop the null
        } else {
            std::vector<uint16_t> buf(static_cast<size_t>(-len));
            if (!Bytes(buf.data(), buf.size() * 2)) return {};
            s.reserve(buf.size() - 1);
            for (size_t i = 0; i + 1 < buf.size(); ++i)
                s.push_back(static_cast<wchar_t>(buf[i]));
        }
        return s;
    }
};

// GVAS header up to and including SaveGameClassName. false = IO failure or magic that is not GVAS.
bool ParseGvasHeader(Reader& r, bool& isSaveSlotClass) {
    isSaveSlotClass = false;
    char magic[4] = {};
    if (!r.Bytes(magic, 4) || std::memcmp(magic, "GVAS", 4) != 0) return false;
    r.Read<int32_t>();  // SaveGameFileVersion
    r.Read<int32_t>();  // PackageFileUE4Version
    r.Read<uint16_t>(); r.Read<uint16_t>(); r.Read<uint16_t>();  // engine ver maj/min/patch
    r.Read<uint32_t>();                                          // changelist
    r.FStr();                                                    // branch
    r.Read<int32_t>();  // CustomVersionFormat
    const int32_t customCount = r.Read<int32_t>();
    if (!r.ok || customCount < 0 || customCount > 4096) return false;
    if (!r.Skip(static_cast<int64_t>(customCount) * 20)) return false;  // {guid16, ver4} each

    const std::wstring className = r.FStr();
    if (!r.ok) return false;
    isSaveSlotClass = className.find(L"saveSlot_C") != std::wstring::npos;
    return true;
}

// One top-level property tag: name, type, payload size, and the type-specific extras (consumed
// to stay tag-aligned). false = "None" terminator, a malformed tag, or a read failure.
// A BoolProperty's value is in its tag, not its payload (size 0); `boolValue`, when given, receives it.
// `inner`, when given, receives the tag's one extra name: a struct's name, an array's or set's inner type, a byte's enum.
bool ConsumeTagHeader(Reader& r, std::wstring& name, std::wstring& type, int32_t& size,
                      std::wstring& structName, uint8_t* boolValue = nullptr, std::wstring* inner = nullptr) {
    name = r.FStr();
    if (!r.ok || name == L"None" || name.empty()) return false;
    type = r.FStr();
    size = r.Read<int32_t>();
    r.Read<int32_t>();  // ArrayIndex
    if (!r.ok || size < 0) return false;

    structName.clear();
    if (type == L"StructProperty") {
        structName = r.FStr();
        if (inner) *inner = structName;
        r.Skip(16);  // StructGuid
    } else if (type == L"BoolProperty") {
        const uint8_t v = r.Read<uint8_t>();
        if (boolValue) *boolValue = v;
    } else if (type == L"ByteProperty" || type == L"EnumProperty" ||
               type == L"ArrayProperty" || type == L"SetProperty") {
        const std::wstring extra = r.FStr();  // enum / inner type name
        if (inner) *inner = extra;
    } else if (type == L"MapProperty") {
        r.FStr();  // key type
        r.FStr();  // value type
    }
    const uint8_t hasGuid = r.Read<uint8_t>();
    if (hasGuid) r.Skip(16);
    return r.ok;
}

}  // namespace

bool ReadSlotMeta(const std::wstring& savPath, GvasSlotMeta& out) {
    out = GvasSlotMeta{};
    Reader r(savPath);
    if (!r.ok) return false;

    // ---- GVAS header ----------------------------------------------------
    if (!ParseGvasHeader(r, out.isSaveSlotClass)) return false;
    out.parsed = true;
    if (!out.isSaveSlotClass) return true;  // data.sav etc: parsed, excluded by class

    // ---- top-level tagged-property walk ----------------------------------
    int found = 0;
    while (r.ok && found < 6) {
        std::wstring name, type, structName;
        int32_t size = 0;
        if (!ConsumeTagHeader(r, name, type, size, structName)) break;

        // Harvest the wanted scalars; seek past everything else.
        bool consumed = false;
        if (name == L"Points" && type == L"IntProperty" && size == 4) {
            out.points = r.Read<int32_t>(); out.hasPoints = true; ++found; consumed = true;
        } else if (name == L"health" && type == L"FloatProperty" && size == 4) {
            out.health = r.Read<float>(); out.hasHealth = true; ++found; consumed = true;
        } else if (name == L"maxHealth" && type == L"FloatProperty" && size == 4) {
            out.maxHealth = r.Read<float>(); out.hasMaxHealth = true; ++found; consumed = true;
        } else if (name == L"Version" && type == L"StrProperty") {
            out.version = r.FStr(); out.hasVersion = true; ++found; consumed = true;
        } else if (name == L"savedtime" && structName == L"IntVector" && size == 12) {
            r.Read<int32_t>(); r.Read<int32_t>();
            out.savedTimeZ = r.Read<int32_t>(); out.hasSavedTimeZ = true; ++found; consumed = true;
        } else if (name == L"lastSavedDate" && structName == L"DateTime" && size == 8) {
            out.lastSavedDateTicks = r.Read<int64_t>();
            out.hasLastSavedDate = true; ++found; consumed = true;
        }
        if (!consumed && !r.Skip(size)) break;
    }
    return out.parsed;
}

namespace {

std::atomic<uint32_t> g_previewRefused[static_cast<int>(PreviewRefusal::kCount)];

// Counts the refusal and says the first of each kind, once per process.
bool RefusePreview(PreviewRefusal why, int64_t claimed, int64_t tagSize) {
    static const char* const kName[] = {"truncated", "oversized", "malformed"};
    static std::atomic<bool> said[static_cast<int>(PreviewRefusal::kCount)];
    const int k = static_cast<int>(why);
    g_previewRefused[k].fetch_add(1, std::memory_order_relaxed);
    if (!said[k].exchange(true))
        UE_LOGW("gvas_meta: a save's preview block is refused as %s (it claims %lld bytes in a %lld byte tag; the "
                "cap is %d); said once, counted in PreviewRefusals", kName[k], static_cast<long long>(claimed),
                static_cast<long long>(tagSize), kMaxPreviewBytes);
    return false;
}

// The walk, over whatever the reader reads.
bool ReadPreviewFrom(Reader& r, std::vector<uint8_t>& outBytes) {
    if (!r.ok) return false;

    bool isSaveSlot = false;
    if (!ParseGvasHeader(r, isSaveSlot) || !isSaveSlot) return false;

    while (r.ok) {
        std::wstring name, type, structName;
        int32_t size = 0;
        if (!ConsumeTagHeader(r, name, type, size, structName)) break;

        if (::_wcsicmp(name.c_str(), L"preview") == 0 && type == L"ArrayProperty") {
            const int32_t count = size >= 4 ? r.Read<int32_t>() : 0;
            if (!r.ok) return RefusePreview(PreviewRefusal::Truncated, 0, size);
            if (count > kMaxPreviewBytes) return RefusePreview(PreviewRefusal::Oversized, count, size);
            if (count <= 0 || count > size - 4) return RefusePreview(PreviewRefusal::Malformed, count, size);
            // The file must hold the block before it is allocated: a cut file claims bytes it does not have.
            if (r.Remaining() < count) return RefusePreview(PreviewRefusal::Truncated, count, size);
            outBytes.resize(static_cast<size_t>(count));
            if (r.Bytes(outBytes.data(), outBytes.size())) return true;
            outBytes.clear();
            return RefusePreview(PreviewRefusal::Truncated, count, size);
        }
        if (!r.Skip(size)) break;
    }
    return false;
}

}  // namespace

bool ReadSlotPreview(const std::wstring& savPath, std::vector<uint8_t>& outBytes) {
    outBytes.clear();
    Reader r(savPath);
    return ReadPreviewFrom(r, outBytes);
}

bool ReadSlotPreview(const uint8_t* data, size_t size, std::vector<uint8_t>& outBytes) {
    outBytes.clear();
    if (!data || size == 0) return false;
    SpanBuf buf(data, size);
    std::istream in(&buf);
    Reader r(in);
    return ReadPreviewFrom(r, outBytes);
}

namespace {

constexpr size_t kNoEnd = ~size_t{0};
constexpr int    kMaxWalkDepth = 12;

// A bounds-checked cursor over a payload held in memory, for the tag walk of NameValueRanges. Every read fails closed.
struct Cursor {
    const uint8_t* b;
    size_t         end;
    size_t         o;
    bool           ok = true;

    template <class T>
    T Get() {
        T v{};
        if (!ok || o + sizeof(T) > end) { ok = false; return v; }
        std::memcpy(&v, b + o, sizeof(T));
        o += sizeof(T);
        return v;
    }
    void Skip(size_t n) {
        if (!ok || o + n > end) { ok = false; return; }
        o += n;
    }
    // An FString; `charsBegin`/`charsEnd` get where its ANSI characters lie (unset for UTF-16, which an FName here never is).
    std::wstring FStr(size_t* charsBegin = nullptr, size_t* charsEnd = nullptr) {
        const int64_t n = Get<int32_t>();
        std::wstring s;
        if (!ok || n == 0) return s;
        if (n > 0) {
            if (o + static_cast<size_t>(n) > end) { ok = false; return s; }
            for (int64_t i = 0; i + 1 < n; ++i) s.push_back(static_cast<wchar_t>(b[o + static_cast<size_t>(i)]));
            if (charsBegin) *charsBegin = o;
            if (charsEnd) *charsEnd = o + static_cast<size_t>(n - 1);
            o += static_cast<size_t>(n);
            return s;
        }
        const size_t bytes = static_cast<size_t>(-n) * 2;
        if (o + bytes > end) { ok = false; return s; }
        for (size_t i = 0; i + 2 < bytes; i += 2)
            s.push_back(static_cast<wchar_t>(b[o + i] | (b[o + i + 1] << 8)));
        o += bytes;
        return s;
    }
};

// Structs the engine serializes as raw bytes, with no tags inside: nothing to walk.
bool IsNativeStruct(const std::wstring& n) {
    static const wchar_t* const kNative[] = {L"Vector", L"Vector2D", L"Vector4", L"Rotator", L"Quat", L"Transform",
                                             L"IntVector", L"IntPoint", L"Color", L"LinearColor", L"DateTime",
                                             L"Timespan", L"Guid", L"Box", L"Plane", L"Matrix"};
    for (const wchar_t* k : kNative)
        if (n == k) return true;
    return false;
}

void DescendProperty(const uint8_t* b, const std::wstring& type, const std::wstring& inner, size_t pb, size_t pe, int depth,
                     std::vector<ByteRange>& out);

// The tagged properties from `o` to their "None", their values descended into; the offset after the "None", or kNoEnd when
// the stream does not parse inside `end`.
size_t WalkTagged(const uint8_t* b, size_t o, size_t end, int depth, std::vector<ByteRange>& out) {
    Cursor c{b, end, o};
    for (;;) {
        const std::wstring name = c.FStr();
        if (!c.ok || name.empty()) return kNoEnd;
        if (name == L"None") return c.o;
        const std::wstring type = c.FStr();
        const int32_t size = c.Get<int32_t>();
        c.Get<int32_t>();   // ArrayIndex
        std::wstring inner;
        if (type == L"StructProperty") { inner = c.FStr(); c.Skip(16); }
        else if (type == L"BoolProperty") c.Skip(1);
        else if (type == L"ByteProperty" || type == L"EnumProperty" || type == L"ArrayProperty" || type == L"SetProperty")
            inner = c.FStr();
        else if (type == L"MapProperty") { c.FStr(); c.FStr(); }
        if (c.Get<uint8_t>()) c.Skip(16);
        if (!c.ok || size < 0 || c.o + static_cast<size_t>(size) > end) return kNoEnd;
        DescendProperty(b, type, inner, c.o, c.o + static_cast<size_t>(size), depth, out);
        c.o += static_cast<size_t>(size);
    }
}

// The FName characters inside the payload [pb, pe) of one property, added to `out`; a payload the walk cannot parse to its
// exact end adds nothing.
void DescendProperty(const uint8_t* b, const std::wstring& type, const std::wstring& inner, size_t pb, size_t pe, int depth,
                     std::vector<ByteRange>& out) {
    if (depth >= kMaxWalkDepth) return;
    const size_t mark = out.size();
    if (type == L"NameProperty") {
        Cursor c{b, pe, pb};
        size_t cb = 0, ce = 0;
        c.FStr(&cb, &ce);
        if (c.ok && c.o == pe && ce > cb) out.push_back({cb, ce});
        return;
    }
    if (type == L"StructProperty") {
        if (IsNativeStruct(inner)) return;
        if (WalkTagged(b, pb, pe, depth + 1, out) != pe) out.resize(mark);
        return;
    }
    if (type != L"ArrayProperty") return;
    Cursor c{b, pe, pb};
    const int32_t count = c.Get<int32_t>();
    if (!c.ok || count < 0) return;
    if (inner == L"NameProperty") {
        for (int32_t i = 0; i < count && c.ok; ++i) {
            size_t cb = 0, ce = 0;
            c.FStr(&cb, &ce);
            if (c.ok && ce > cb) out.push_back({cb, ce});
        }
        if (!c.ok || c.o != pe) out.resize(mark);
        return;
    }
    if (inner == L"StructProperty") {
        // The array's one tag for its elements (name, type, size, index, struct name, guid), then the elements one after another.
        c.FStr();
        c.FStr();
        const int32_t size = c.Get<int32_t>();
        c.Get<int32_t>();
        const std::wstring structName = c.FStr();
        c.Skip(16);
        if (c.Get<uint8_t>()) c.Skip(16);
        if (!c.ok || IsNativeStruct(structName) || size < 0 || c.o + static_cast<size_t>(size) != pe) return;
        size_t o = c.o;
        for (int32_t i = 0; i < count && o != kNoEnd; ++i) o = WalkTagged(b, o, pe, depth + 1, out);
        if (o != pe) out.resize(mark);
    }
}

void CollectProperty(const uint8_t* b, const std::wstring& path, const std::wstring& type, const std::wstring& inner, size_t pb,
                     size_t pe, int depth, std::vector<Leaf>& out);

// The tagged properties from `o` to their "None" as leaves under `prefix`; the offset after the "None", or kNoEnd.
size_t CollectTagged(const uint8_t* b, size_t o, size_t end, int depth, const std::wstring& prefix, std::vector<Leaf>& out) {
    Cursor c{b, end, o};
    for (;;) {
        const std::wstring name = c.FStr();
        if (!c.ok || name.empty()) return kNoEnd;
        if (name == L"None") return c.o;
        const std::wstring type = c.FStr();
        const int32_t size = c.Get<int32_t>();
        c.Get<int32_t>();   // ArrayIndex
        std::wstring inner;
        if (type == L"StructProperty") { inner = c.FStr(); c.Skip(16); }
        else if (type == L"BoolProperty") c.Skip(1);
        else if (type == L"ByteProperty" || type == L"EnumProperty" || type == L"ArrayProperty" || type == L"SetProperty")
            inner = c.FStr();
        else if (type == L"MapProperty") { c.FStr(); c.FStr(); }
        if (c.Get<uint8_t>()) c.Skip(16);
        if (!c.ok || size < 0 || c.o + static_cast<size_t>(size) > end) return kNoEnd;
        CollectProperty(b, prefix.empty() ? name : prefix + L"." + name, type, inner, c.o, c.o + static_cast<size_t>(size), depth,
                        out);
        c.o += static_cast<size_t>(size);
    }
}

void CollectProperty(const uint8_t* b, const std::wstring& path, const std::wstring& type, const std::wstring& inner, size_t pb,
                     size_t pe, int depth, std::vector<Leaf>& out) {
    const size_t mark = out.size();
    const auto whole = [&] { out.push_back({path, type, inner, std::vector<uint8_t>(b + pb, b + pe)}); };
    if (depth < kMaxWalkDepth && type == L"StructProperty" && !IsNativeStruct(inner)) {
        if (CollectTagged(b, pb, pe, depth + 1, path, out) != pe) { out.resize(mark); whole(); }
        return;
    }
    if (depth < kMaxWalkDepth && type == L"ArrayProperty" && (inner == L"ObjectProperty" || inner == L"StructProperty")) {
        Cursor c{b, pe, pb};
        const int32_t count = c.Get<int32_t>();
        bool parsed = c.ok && count >= 0;
        if (parsed && inner == L"ObjectProperty") {
            for (int32_t i = 0; i < count && c.ok; ++i) {
                const size_t start = c.o;
                c.FStr();
                if (c.ok)
                    out.push_back({path + L"[" + std::to_wstring(i) + L"]", L"ObjectProperty", L"",
                                   std::vector<uint8_t>(b + start, b + c.o)});
            }
            parsed = c.ok && c.o == pe;
        } else if (parsed) {
            // The array's one tag for its elements, then the elements one after another (as DescendProperty reads them).
            c.FStr();
            c.FStr();
            const int32_t size = c.Get<int32_t>();
            c.Get<int32_t>();
            const std::wstring structName = c.FStr();
            c.Skip(16);
            if (c.Get<uint8_t>()) c.Skip(16);
            parsed = c.ok && !IsNativeStruct(structName) && size >= 0 && c.o + static_cast<size_t>(size) == pe;
            size_t o = c.o;
            for (int32_t i = 0; parsed && i < count && o != kNoEnd; ++i)
                o = CollectTagged(b, o, pe, depth + 1, path + L"[" + std::to_wstring(i) + L"]", out);
            parsed = parsed && o == pe;
        }
        if (parsed) return;
        out.resize(mark);
    }
    whole();
}

}  // namespace

std::vector<Leaf> Leaves(const TopProperty& p) {
    std::vector<Leaf> out;
    CollectProperty(p.bytes.data(), p.name, p.type, p.inner, 0, p.bytes.size(), 0, out);
    // A property the walk found nothing to descend into is one leaf of its own name: not a decomposition.
    if (out.size() == 1 && out[0].path == p.name) out.clear();
    return out;
}

std::vector<ByteRange> NameValueRanges(const TopProperty& p) {
    std::vector<ByteRange> out;
    DescendProperty(p.bytes.data(), p.type, p.inner, 0, p.bytes.size(), 0, out);
    return out;
}

bool DecodeFString(const std::vector<uint8_t>& b, std::wstring& out) {
    out.clear();
    if (b.size() < 4) return false;
    int32_t n = 0;
    std::memcpy(&n, b.data(), 4);
    if (n == 0) return b.size() == 4;
    if (n > 0) {
        if (static_cast<size_t>(n) + 4 != b.size()) return false;
        out.assign(b.begin() + 4, b.begin() + 4 + (n - 1));
        return true;
    }
    n = -n;
    if (static_cast<size_t>(n) * 2 + 4 != b.size()) return false;
    for (int32_t i = 0; i + 1 < n; ++i) {
        uint16_t u = 0;
        std::memcpy(&u, b.data() + 4 + 2 * i, 2);
        out.push_back(static_cast<wchar_t>(u));
    }
    return true;
}

bool ReadTopProperties(const std::wstring& savPath, std::vector<TopProperty>& out) {
    out.clear();
    Reader r(savPath);
    bool isSaveSlot = false;
    if (!r.ok || !ParseGvasHeader(r, isSaveSlot) || !isSaveSlot) return false;
    for (;;) {
        std::wstring name, type, structName;
        int32_t size = 0;
        uint8_t boolValue = 0;
        std::wstring inner;
        if (!ConsumeTagHeader(r, name, type, size, structName, &boolValue, &inner)) break;   // "None", or a tag that does not parse
        // The file must hold the payload before it is allocated: a cut file claims bytes it does not have.
        if (r.Remaining() < size) return false;
        TopProperty p;
        p.name = std::move(name);
        p.type = std::move(type);
        p.inner = std::move(inner);
        p.bytes.resize(static_cast<size_t>(size));
        if (size > 0 && !r.Bytes(p.bytes.data(), p.bytes.size())) return false;
        // A bool's value is its tag's one byte, so a changed bool must show in `bytes`.
        if (p.type == L"BoolProperty") p.bytes.assign(1, boolValue);
        out.push_back(std::move(p));
    }
    return r.ok && !out.empty();
}

uint32_t PreviewRefusals(PreviewRefusal why) {
    return g_previewRefused[static_cast<int>(why)].load(std::memory_order_relaxed);
}

}  // namespace ue_wrap::gvas_meta

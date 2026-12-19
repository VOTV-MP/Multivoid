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
bool ConsumeTagHeader(Reader& r, std::wstring& name, std::wstring& type, int32_t& size,
                      std::wstring& structName) {
    name = r.FStr();
    if (!r.ok || name == L"None" || name.empty()) return false;
    type = r.FStr();
    size = r.Read<int32_t>();
    r.Read<int32_t>();  // ArrayIndex
    if (!r.ok || size < 0) return false;

    structName.clear();
    if (type == L"StructProperty") {
        structName = r.FStr();
        r.Skip(16);  // StructGuid
    } else if (type == L"BoolProperty") {
        r.Read<uint8_t>();  // the bool value byte
    } else if (type == L"ByteProperty" || type == L"EnumProperty" ||
               type == L"ArrayProperty" || type == L"SetProperty") {
        r.FStr();  // enum / inner type name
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

uint32_t PreviewRefusals(PreviewRefusal why) {
    return g_previewRefused[static_cast<int>(why)].load(std::memory_order_relaxed);
}

}  // namespace ue_wrap::gvas_meta

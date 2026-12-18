// coop/dev/fname_mint_probe.cpp -- see coop/dev/fname_mint_probe.h.
//
// Two phases, because a function called blind can end the process in a way SEH does not catch. LIST (mode 1) calls nothing: it
// reads bytes and logs them. CALL (mode 2) calls the one function the row fname_mint_probe_rva names. Every line of both is
// flushed to disk as it is written, so the last line says where a death came.
//
// The CALL phase calls the function as the MSVC x64 member constructor `FName::FName(const wchar_t*, EFindName)`: rcx the 8-byte
// result, rdx the string, r8d 1 (FNAME_Add). The result buffer is 64 bytes filled with 0xCD, so a function that writes less than
// eight bytes or nothing shows as a mismatch, and one that writes past eight stays inside the buffer. It runs under SEH; a fault
// is logged. The reference is the ProcessEvent mint, and the function is called BEFORE the reference for a string, so a new name
// is added by the function under test.
//
// The patterns are the FName constructor signatures of RE-UE4SS's custom game configs (each game's FName_Constructor.lua, MIT),
// copied as data.

#include "coop/dev/fname_mint_probe.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"
#include "coop/session/rig_verdict.h"
#include "ue_wrap/core/call_decode.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/safe_read.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/core/sig_scan.h"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

namespace coop::dev::fname_mint_probe {
namespace {

namespace R = ue_wrap::reflection;
namespace CD = ue_wrap::call_decode;
namespace P = ue_wrap::profile;
namespace FU = ue_wrap::fname_utils;
using std::uintptr_t;
using ull = unsigned long long;

// A line, on disk before the next step runs.
#define FLOG(...) do { UE_LOGI(__VA_ARGS__); ::ue_wrap::log::Flush(); } while (0)

constexpr const char* kTag = "fname-mint-probe";
constexpr size_t kMaxCand = 64;
constexpr size_t kBudget = 0x200;
constexpr int kStrings = 5, kNewSlot = 3;
constexpr int kTimedNew = 10000, kTimedPe = 100, kRounds = 1000, kRaceNames = 1000;
constexpr uint64_t kBoundMs = 120000;   // a string library that never resolves says INVALID after this
// The fixed strings; the slot kNewSlot is a per-candidate new name.
constexpr const wchar_t* kFixed[kStrings] = {L"bCanBeDamaged", L"ReceiveBeginPlay", L"None", nullptr, L"checkIfReached"};

using Ctor = void(__fastcall*)(void* out, const wchar_t* s, int findType);

// An SEH-only frame: no C++ object is in scope, so the __try is legal.
bool CallCtor(uintptr_t fn, void* out, const wchar_t* s, unsigned long* code) {
    __try {
        reinterpret_cast<Ctor>(fn)(out, s, 1);
        return true;
    } __except (*code = GetExceptionCode(), EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool Mint(uintptr_t fn, const wchar_t* s, R::FName& result, unsigned long* code) {
    alignas(16) std::uint8_t out[64];
    std::memset(out, 0xCD, sizeof(out));
    if (!CallCtor(fn, out, s, code)) return false;
    std::memcpy(&result, out, sizeof(result));
    return true;
}

bool Same(const R::FName& a, const R::FName& b) { return a.ComparisonIndex == b.ComparisonIndex && a.Number == b.Number; }

struct Cand {
    uintptr_t fn = 0;       // the function, past a leading jump stub
    uintptr_t raw = 0;      // the target as the call named it
    uintptr_t parent = 0;   // the function whose code holds the call
    uintptr_t at = 0;       // the call's address
    int depth = 0;
    int state = 0;          // 0 untried, 1 pass, 2 skipped, 3 mismatch, 4 fault
    char why[96] = {};
};

uintptr_t g_base = 0;
ull Rva(uintptr_t a) { return static_cast<ull>(a - g_base); }

bool Listed(const std::vector<Cand>& v, uintptr_t fn) {
    for (const Cand& c : v)
        if (c.fn == fn) return true;
    return false;
}

void Add(std::vector<Cand>& v, uintptr_t thunk, const CD::Site& s, uintptr_t parent, int depth) {
    if (v.size() >= kMaxCand) return;
    Cand c;
    c.raw = s.target;
    c.fn = CD::FollowStub(s.target);
    c.parent = parent;
    c.at = s.at;
    c.depth = depth;
    if (c.fn != thunk && !Listed(v, c.fn)) v.push_back(c);
}

// Depth 1: the thunk's targets. Depth 2: each depth-1 function's targets.
void Collect(uintptr_t thunk, std::vector<Cand>& v) {
    CD::Site sites[kMaxCand];
    const size_t n1 = CD::CallTargets(thunk, kBudget, sites, kMaxCand);
    for (size_t i = 0; i < n1; ++i) Add(v, thunk, sites[i], thunk, 1);
    const size_t depth1 = v.size();
    for (size_t k = 0; k < depth1; ++k) {
        const uintptr_t parent = v[k].fn;
        const size_t n2 = CD::CallTargets(parent, kBudget, sites, kMaxCand);
        for (size_t i = 0; i < n2; ++i) Add(v, thunk, sites[i], parent, 2);
    }
}

// A function entry the exception directory knows, with bytes that are code: never padding or zeros.
bool Plausible(uintptr_t fn, char (&why)[96]) {
    std::uint8_t head[16];
    if (!ue_wrap::SafeReadBytes(reinterpret_cast<const void*>(fn), head, sizeof(head))) {
        std::snprintf(why, sizeof(why), "unreadable");
        return false;
    }
    if (head[0] == 0xCC || head[0] == 0x00) {
        std::snprintf(why, sizeof(why), "first byte %02X is padding", head[0]);
        return false;
    }
    if (ue_wrap::FunctionStart(fn) != fn) {
        std::snprintf(why, sizeof(why), "not a function entry in the exception directory");
        return false;
    }
    return true;
}

void NewName(int k, wchar_t (&buf)[48]) { _snwprintf_s(buf, 48, _TRUNCATE, L"multivoid_probe_new_name_%d", k + 1); }

// All five strings equal to the ProcessEvent mint.
void Validate(Cand& c, int k) {
    wchar_t newName[48];
    NewName(k, newName);
    for (int s = 0; s < kStrings; ++s) {
        const wchar_t* str = s == kNewSlot ? newName : kFixed[s];
        R::FName got{};
        unsigned long code = 0;
        FLOG("fname_mint_probe: calling rva=0x%llX on string %d", Rva(c.fn), s);
        if (!Mint(c.fn, str, got, &code)) {
            c.state = 4;
            std::snprintf(c.why, sizeof(c.why), "fault 0x%08lX on string %d", code, s);
            return;
        }
        const R::FName ref = FU::StringToFName(str);
        if (!Same(got, ref)) {
            c.state = 3;
            std::snprintf(c.why, sizeof(c.why), "string %d gave {%d,%d}, the mint {%d,%d}", s, got.ComparisonIndex, got.Number,
                          ref.ComparisonIndex, ref.Number);
            return;
        }
    }
    c.state = 1;
}

void LogHead(const Cand& c, const char* label) {
    std::uint8_t b[32] = {};
    ue_wrap::SafeReadBytes(reinterpret_cast<const void*>(c.fn), b, sizeof(b));
    char hex[32 * 3 + 1] = {};
    for (int i = 0; i < 32; ++i) std::snprintf(hex + i * 3, 4, "%02X ", b[i]);
    FLOG("fname_mint_probe: %s rva=0x%llX first 32 bytes: %s", label, Rva(c.fn), hex);
}

double Ns(LONGLONG ticks, int count) {
    LARGE_INTEGER f;
    ::QueryPerformanceFrequency(&f);
    return static_cast<double>(ticks) * 1e9 / static_cast<double>(f.QuadPart) / count;
}

// The timing: distinct new strings, the candidate against the ProcessEvent mint.
void Time(uintptr_t fn) {
    std::vector<std::wstring> names;
    names.reserve(kTimedNew + kTimedPe);
    for (int i = 0; i < kTimedNew + kTimedPe; ++i) names.push_back(L"mv_probe_timed_" + std::to_wstring(i));
    LARGE_INTEGER a, b;
    unsigned long code = 0;
    R::FName r{};
    int bad = 0;
    ::QueryPerformanceCounter(&a);
    for (int i = 0; i < kTimedNew; ++i) bad += Mint(fn, names[static_cast<size_t>(i)].c_str(), r, &code) ? 0 : 1;
    ::QueryPerformanceCounter(&b);
    const double nativeNs = Ns(b.QuadPart - a.QuadPart, kTimedNew);
    ::QueryPerformanceCounter(&a);
    for (int i = 0; i < kTimedPe; ++i) FU::StringToFName(names[static_cast<size_t>(kTimedNew + i)]);
    ::QueryPerformanceCounter(&b);
    const double peNs = Ns(b.QuadPart - a.QuadPart, kTimedPe);
    FLOG("fname_mint_probe: timing: native %d new names mean %.0f ns (%d faults), ProcessEvent %d new names mean %.0f ns, ratio %.1f",
            kTimedNew, nativeNs, bad, kTimedPe, peNs, peNs / (nativeNs > 0 ? nativeNs : 1));
}

struct Race {
    uintptr_t fn = 0;
    std::wstring strs[kStrings];
    R::FName ref[kStrings] = {};
    std::atomic<int> ready{0}, go{0};
    std::atomic<int> otherMismatch{0}, otherFault{0};
    std::vector<R::FName> raceOther, raceGame;
};

void RaceName(int i, wchar_t (&buf)[40]) { _snwprintf_s(buf, 40, _TRUNCATE, L"mv_probe_race_%d", i); }

void OtherThread(Race* r) {
    r->ready.store(1);
    while (!r->go.load()) std::this_thread::yield();
    unsigned long code = 0;
    for (int i = 0; i < kRaceNames; ++i) {
        wchar_t name[40];
        RaceName(i, name);
        if (!Mint(r->fn, name, r->raceOther[static_cast<size_t>(i)], &code)) r->otherFault.fetch_add(1);
    }
    for (int it = 0; it < kRounds; ++it)
        for (int s = 0; s < kStrings; ++s) {
            R::FName got{};
            if (!Mint(r->fn, r->strs[s].c_str(), got, &code)) r->otherFault.fetch_add(1);
            else if (!Same(got, r->ref[s])) r->otherMismatch.fetch_add(1);
        }
}

// The game thread mints the same names while a second thread does: the race names are minted on both sides (the two must agree
// and the ProcessEvent mint must agree with both), then the five strings, the candidate on both threads and ProcessEvent on this.
void Threads(uintptr_t fn, const wchar_t* newName) {
    static Race race;
    race.fn = fn;
    for (int s = 0; s < kStrings; ++s) {
        race.strs[s] = s == kNewSlot ? newName : kFixed[s];
        race.ref[s] = FU::StringToFName(race.strs[s]);
    }
    race.raceOther.assign(kRaceNames, R::FName{});
    race.raceGame.assign(kRaceNames, R::FName{});
    std::thread other(OtherThread, &race);
    while (!race.ready.load()) std::this_thread::yield();
    race.go.store(1);
    unsigned long code = 0;
    int gameMismatch = 0, gameFault = 0, peMismatch = 0;
    for (int i = 0; i < kRaceNames; ++i) {
        wchar_t name[40];
        RaceName(i, name);
        if (!Mint(fn, name, race.raceGame[static_cast<size_t>(i)], &code)) ++gameFault;
    }
    for (int it = 0; it < kRounds; ++it)
        for (int s = 0; s < kStrings; ++s) {
            R::FName got{};
            if (!Mint(fn, race.strs[s].c_str(), got, &code)) ++gameFault;
            else if (!Same(got, race.ref[s])) ++gameMismatch;
            if (!Same(FU::StringToFName(race.strs[s]), race.ref[s])) ++peMismatch;
        }
    other.join();
    int agree = 0, peAgree = 0;
    for (int i = 0; i < kRaceNames; ++i) {
        const size_t k = static_cast<size_t>(i);
        wchar_t name[40];
        RaceName(i, name);
        if (Same(race.raceOther[k], race.raceGame[k])) ++agree;
        if (Same(FU::StringToFName(name), race.raceGame[k])) ++peAgree;
    }
    FLOG("fname_mint_probe: threads: second thread mismatch=%d fault=%d; game thread native mismatch=%d fault=%d, ProcessEvent "
            "mismatch=%d (%d x %d mints each); %d race names minted on both threads: both agree %d, ProcessEvent agrees %d",
            race.otherMismatch.load(), race.otherFault.load(), gameMismatch, gameFault, peMismatch, kRounds, kStrings, kRaceNames,
            agree, peAgree);
}

void Invalid(const char* why) {
    UE_LOGW("fname_mint_probe: %s", why);   // a warning reaches the disk at once
    coop::rig_verdict::Say(kTag, coop::rig_verdict::Outcome::Invalid, "%s", why);
}

// `n` (32 at most) bytes at `at` as hex, or "unreadable".
void HexAt(uintptr_t at, size_t n, char (&out)[32 * 3 + 1]) {
    std::uint8_t b[32] = {};
    if (n > sizeof(b) || !ue_wrap::SafeReadBytes(reinterpret_cast<const void*>(at), b, n)) {
        std::snprintf(out, sizeof(out), "unreadable");
        return;
    }
    for (size_t i = 0; i < n; ++i) std::snprintf(out + i * 3, 4, "%02X ", b[i]);
}

// ---- The known constructor patterns -----------------------------------------------------------------------------------------

struct Pattern {
    const char* name;
    const char* bytes;
    bool site;   // a call site that holds the constructor's call, not the constructor's own first bytes
};
constexpr Pattern kPatterns[] = {
    {"Ghost Wire Tokyo prologue", "48 89 5C 24 10 48 89 74 24 18 57 48 81 EC 40 04 00 00", false},
    // The configs' own pattern holds the call's rel32 as bytes; it is a wildcard here, since it differs per build.
    {"Kingdom Hearts 3 prologue",
     "40 53 48 83 EC 30 48 8B D9 48 85 D2 74 21 45 8B C8 C7 44 24 28 FF FF FF FF 45 33 C0 C6 44 24 20 01 E8 ?? ?? ?? ?? 48 8B C3", false},
    {"SCP 5K prologue", "48 89 5C 24 08 57 48 83 EC 30 48 8B D9 48 89 54 24 20 33 C9 41 8B F8 4C 8B DA 44 8B D1 4C 8B CA", false},
    {"Outer Worlds prologue", "48 89 5C 24 08 57 48 83 EC 30 45 33 DB 48", false},
    {"Walking Dead prologue", "48 89 5C 24 08 57 48 83 EC 30 48 8B D9 48 89 54 24 20 33 C9 41 8B F8 4C 8B DA 44", false},
    {"Final Fantasy 7 Rebirth call site", "41 B8 01 00 00 00 48 8D 4C 24 ?? E8 ?? ?? ?? ?? C6 44 24 48 00", true},
};
constexpr size_t kSiteCallAt = 11;   // the call's opcode within the Final Fantasy 7 Rebirth site

int Nibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

size_t Parse(const char* s, std::uint8_t* val, bool* wild, size_t cap) {
    size_t n = 0;
    while (*s && n < cap) {
        if (*s == ' ') {
            ++s;
            continue;
        }
        if (*s == '?') {
            while (*s == '?') ++s;
            val[n] = 0;
            wild[n++] = true;
            continue;
        }
        const int hi = Nibble(s[0]), lo = s[0] ? Nibble(s[1]) : -1;
        if (hi < 0 || lo < 0) break;
        val[n] = static_cast<std::uint8_t>(hi * 16 + lo);
        wild[n++] = false;
        s += 2;
    }
    return n;
}

bool MatchAt(const std::uint8_t* b, size_t avail, const Pattern& p) {
    std::uint8_t val[64];
    bool wild[64];
    const size_t n = Parse(p.bytes, val, wild, 64);
    if (n == 0 || n > avail) return false;
    for (size_t i = 0; i < n; ++i)
        if (!wild[i] && b[i] != val[i]) return false;
    return true;
}

void Append(char* out, size_t cap, const char* text) {
    const size_t len = std::strlen(out);
    if (len + 1 < cap) std::snprintf(out + len, cap - len, "%s%s", len ? "; " : "", text);
}

// The names of the patterns that match `c`: a prologue pattern at its first bytes, the call-site pattern in the code that holds
// the call to it. Empty when none.
void Matches(const Cand& c, char (&out)[240]) {
    out[0] = '\0';
    std::uint8_t head[64] = {};
    const bool haveHead = ue_wrap::SafeReadBytes(reinterpret_cast<const void*>(c.fn), head, sizeof(head));
    const uintptr_t parent = CD::FollowStub(c.parent);
    std::uint8_t win[kBudget];
    const bool haveWin = ue_wrap::SafeReadBytes(reinterpret_cast<const void*>(parent), win, sizeof(win));
    for (const Pattern& p : kPatterns) {
        if (!p.site) {
            if (haveHead && MatchAt(head, sizeof(head), p)) Append(out, sizeof(out), p.name);
            continue;
        }
        for (size_t i = 0; haveWin && i + kSiteCallAt + 5 <= sizeof(win); ++i) {
            if (!MatchAt(win + i, sizeof(win) - i, p)) continue;
            std::int32_t rel;
            std::memcpy(&rel, win + i + kSiteCallAt + 1, sizeof(rel));
            const uintptr_t target = parent + i + kSiteCallAt + 5 + static_cast<std::intptr_t>(rel);
            if (CD::FollowStub(target) == c.fn) Append(out, sizeof(out), p.name);
        }
    }
}

// ---- The two phases ---------------------------------------------------------------------------------------------------------

// LIST: nothing is called.
void RunList() {
    size_t baseSize = 0;
    ue_wrap::MainModuleRange(g_base, baseSize);
    uintptr_t text = 0;
    size_t textSize = 0;
    ue_wrap::MainTextRange(text, textSize);
    void* cdo = R::FindClassDefaultObject(P::name::KismetStringLibraryClass);
    void* cls = cdo ? R::ClassOf(cdo) : nullptr;
    void* ufn = cls ? R::FindFunction(cls, P::name::ConvStringToNameFn) : nullptr;
    uintptr_t thunk = 0;
    if (!ufn || !ue_wrap::SafeReadBytes(static_cast<std::uint8_t*>(ufn) + P::off::UFunction_Func, &thunk, sizeof(thunk)) || !thunk)
        return Invalid("the Func of Conv_StringToName cannot be read");
    if (thunk < text || thunk >= text + textSize) return Invalid("the Func of Conv_StringToName is not in the game's code (a hook?)");
    FLOG("fname_mint_probe: LIST thunk rva=0x%llX (image base %p, text rva=0x%llX size 0x%zX)", Rva(thunk), reinterpret_cast<void*>(g_base),
         Rva(text), textSize);
    char hex[32 * 3 + 1];
    for (size_t off = 0; off < 128; off += 32) {
        HexAt(thunk + off, 32, hex);
        FLOG("fname_mint_probe: thunk +0x%02zX: %s", off, hex);
    }
    for (const Pattern& p : kPatterns) {
        const uintptr_t hit = ue_wrap::FindPattern(p.bytes);
        if (hit) FLOG("fname_mint_probe: pattern '%s': first hit in the image at rva=0x%llX", p.name, Rva(hit));
        else FLOG("fname_mint_probe: pattern '%s': no hit in the image", p.name);
    }
    std::vector<Cand> cands;
    Collect(thunk, cands);
    int matched = 0;
    for (size_t i = 0; i < cands.size(); ++i) {
        Cand& c = cands[i];
        const bool plausible = Plausible(c.fn, c.why);
        char m[240];
        Matches(c, m);
        if (m[0]) ++matched;
        HexAt(c.fn, 32, hex);
        FLOG("fname_mint_probe: cand %zu depth %d rva=0x%llX (call at +0x%llX of rva=0x%llX%s) %s%s%s; matches: %s; first 32 bytes: %s", i,
             c.depth, Rva(c.fn), static_cast<ull>(c.at - CD::FollowStub(c.parent)), Rva(CD::FollowStub(c.parent)),
             c.raw != c.fn ? ", through a jump stub" : "", plausible ? "a function entry" : "not callable: ", plausible ? "" : c.why,
             m[0] ? m : "none", hex);
    }
    FLOG("rig: VERDICT %s DONE listed=%zu matched=%d", kTag, cands.size(), matched);
}

// CALL: the one function the row names.
void RunCall() {
    size_t baseSize = 0;
    ue_wrap::MainModuleRange(g_base, baseSize);
    uintptr_t text = 0;
    size_t textSize = 0;
    ue_wrap::MainTextRange(text, textSize);
    const std::string row = ::coop::config::ResolveString(::coop::config_registry::rows::fname_mint_probe_rva);
    char* end = nullptr;
    const ull rva = std::strtoull(row.c_str(), &end, 16);
    if (row.empty() || !end || *end) return Invalid("fname_mint_probe_rva is empty or not a hex number");
    Cand c;
    c.fn = g_base + static_cast<uintptr_t>(rva);
    if (c.fn < text || c.fn >= text + textSize) return Invalid("fname_mint_probe_rva is not in the game's code");
    if (!Plausible(c.fn, c.why)) {
        char why[160];
        std::snprintf(why, sizeof(why), "fname_mint_probe_rva is refused: %s", c.why);
        return Invalid(why);
    }
    // The reference mint must work: a name the game has is not None, and None is.
    if (FU::StringToFName(L"bCanBeDamaged").ComparisonIndex == 0 || FU::StringToFName(L"None").ComparisonIndex != 0)
        return Invalid("the ProcessEvent mint does not give the reference names");
    LogHead(c, "CALL the function");
    Validate(c, 0);
    FLOG("fname_mint_probe: rva=0x%llX %s%s%s", Rva(c.fn), c.state == 1 ? "PASS" : c.state == 3 ? "mismatch" : "fault",
         c.why[0] ? " -- " : "", c.why);
    if (c.state == 1) {
        wchar_t newName[48];
        NewName(0, newName);
        FLOG("fname_mint_probe: timing");
        Time(c.fn);
        FLOG("fname_mint_probe: threads");
        Threads(c.fn, newName);
    }
    FLOG("rig: VERDICT %s DONE candidates=1 pass=%d rva=%llX", kTag, c.state == 1 ? 1 : 0, rva);
}

int Mode() {
    static const int m = static_cast<int>(::coop::config::ResolveInt(::coop::config_registry::rows::fname_mint_probe));
    return m;
}

bool g_done = false;
uint64_t g_startAt = 0;

}  // namespace

void Tick(coop::net::Session* session) {
    const int mode = Mode();
    if (mode == 0 || g_done || !session || !session->running() || session->role() != coop::net::Role::Host) return;
    if (!g_startAt) g_startAt = ::GetTickCount64();
    if (!FU::Resolved()) {
        if (::GetTickCount64() - g_startAt > kBoundMs) {
            g_done = true;
            Invalid("the string library did not resolve within the bound");
        }
        return;
    }
    g_done = true;
    if (mode == 2) RunCall();
    else RunList();
}

}  // namespace coop::dev::fname_mint_probe

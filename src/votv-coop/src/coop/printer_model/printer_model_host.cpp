// coop/printer_model/printer_model_host.cpp -- the host's side of the kind (see coop/printer_model/printer_model.h): the
// files it has made of its models, the rows it tells its guests and the bytes it gives out. A conversion and a read of a
// made file run on the module's worker; everything else is the game thread's.

#include "printer_model_detail.h"

#include "coop/comms/chat_feed.h"
#include "coop/content_fetch/content_fetch.h"
#include "coop/content_policy/host_offer.h"
#include "coop/net/session.h"
#include "coop/printer_model/model_convert.h"
#include "coop/printer_model/model_rows.h"
#include "coop/printer_model/model_worker.h"
#include "coop/printer_model/printer_model.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ue_wrap/core/log.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <memory>
#include <unordered_set>
#include <utility>
#include <vector>

namespace coop::printer_model::detail::host {
namespace {

namespace CF = coop::content_fetch;
namespace N  = coop::net;
using Bytes = N::bulk::Bytes;
using BytesPtr = N::bulk::BytesPtr;

constexpr size_t   kHeldFiles = 2;       // read and not yet on their way
constexpr uint64_t kHeldStaleMs = 5000;  // a held file nobody has asked about for this long may make room

// A file read for a guest's ask, held until its stream takes it.
struct Held {
    Id id{};
    BytesPtr bytes;  // null while the read is out
    uint64_t asked = 0;
};

HostRows g_rows;
std::unordered_set<uint64_t> g_pending;  // hashes whose conversion is out
std::unordered_set<uint64_t> g_spent;    // hashes that failed or were put out: not converted again this session
std::unordered_set<std::wstring> g_told;  // the models the host's player was told cannot cross
std::vector<Held> g_held;
uint32_t g_generation = 1;               // a result of an ended session is dropped
std::atomic<uint32_t> g_round{1};        // a conversion queued before the last guest left is not started
std::atomic<coop::printer_model::dev::ForgeFn> g_forge{nullptr};  // [dev] the model drill's forge

uint64_t NowMs() {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                     std::chrono::steady_clock::now().time_since_epoch())
                                     .count());
}

bool IsHost() {
    N::Session* const s = Sess();
    return s && s->running() && s->role() == N::Role::Host;
}

bool ServedNow(const Id& id) { return CF::IsServing(kFileKind, id); }

std::filesystem::path FileRel(const Id& id) {
    return std::filesystem::path(L"out") / (HexName(id.data(), id.size()) + L".vpm");
}

Held* FindHeld(const Id& id) {
    for (Held& h : g_held)
        if (h.id == id) return &h;
    return nullptr;
}

void DropHeld(const Id& id) {
    g_held.erase(std::remove_if(g_held.begin(), g_held.end(), [&id](const Held& h) { return h.id == id; }), g_held.end());
}

// A row that left the table: its file goes unless another row names the same bytes.
void Retire(const HostRow& row) {
    g_spent.insert(row.hash);
    if (g_rows.ById(row.id)) return;
    DropHeld(row.id);
    worker::Post([rel = FileRel(row.id)] { WorkTree().Remove(rel); });
}

N::PrinterModelRowPayload Payload(const HostRow& row) {
    N::PrinterModelRowPayload p{};
    p.hash = row.hash;
    std::memcpy(p.id, row.id.data(), row.id.size());
    p.bytes = row.bytes;
    return p;
}

void SendUnsent() {
    N::Session* const s = Sess();
    if (!IsHost() || !s->connected()) return;
    for (HostRow& row : g_rows.All()) {
        if (row.sent) continue;
        const N::PrinterModelRowPayload p = Payload(row);
        row.sent = s->SendReliable(N::ReliableKind::PrinterModelRow, &p, sizeof(p));
    }
}

// Why a model cannot cross, in the player's words.
const char* ReasonText(Refusal why) {
    switch (why) {
    case Refusal::TooLarge:
    case Refusal::OutOfRange:
    case Refusal::ImageSize:
    case Refusal::TooManyPixels:
        return l10n::T("too large");
    case Refusal::TooManyTriangles:
        return l10n::T("too many triangles");
    case Refusal::TooManyCorners:
    case Refusal::TooManyVertices:
    case Refusal::TooManyGroupLines:
    case Refusal::TooManyParts:
    case Refusal::TooManyHulls:
    case Refusal::HullVertices:
    case Refusal::HullTriangles:
    case Refusal::TooManyMaterials:
    case Refusal::TooManyFilters:
    case Refusal::TooManyEntries:
        return l10n::T("too many parts");
    case Refusal::BadName:
        return l10n::T("a name that cannot cross");
    default:
        return l10n::T("a file that does not read");
    }
}

// Once a model, in the host's own chat: his guests see a box in its place.
void TellCannotCross(const std::wstring& name, Refusal why) {
    if (!g_told.insert(name).second) return;
    char line[512];
    l10n::Fmt(line, sizeof(line), l10n::T("Other players see a box instead of your model \"%1$s\": %2$s."),
              coop::text::ToUtf8(name).c_str(), ReasonText(why));
    coop::chat_feed::Push(line, coop::chat_feed::Keep::Transient);
}

void OnConverted(uint64_t hash, const std::wstring& name, const Converted& made) {
    g_pending.erase(hash);
    if (made.end != Converted::End::Ready) {
        g_spent.insert(hash);
        UE_LOGI("printer_model: '%ls' (hash %016llx) gives no file (%s)", name.c_str(),
                static_cast<unsigned long long>(hash),
                made.end == Converted::End::Changed      ? "its folder changed or could not be read"
                : made.end == Converted::End::NotWritten ? "the work area did not take it"
                                                         : RefusalName(made.why));
        if (made.end == Converted::End::Refused) TellCannotCross(name, made.why);
        return;
    }
    HostRow row;
    row.hash = hash;
    std::memcpy(row.id.data(), made.id, row.id.size());
    row.bytes = made.bytes;
    row.file = made.file;
    const bool first = g_rows.Empty();
    std::vector<HostRow> out;
    g_rows.Add(std::move(row), &ServedNow, out);
    for (const HostRow& gone : out) Retire(gone);
    if (first) coop::content_policy::host_offer::NotifyHostOfferChanged();
    UE_LOGI("printer_model: '%ls' (hash %016llx) is a file of %u bytes", name.c_str(),
            static_cast<unsigned long long>(hash), made.bytes);
    SendUnsent();
}

}  // namespace

void SetForge(coop::printer_model::dev::ForgeFn fn) { g_forge = fn; }

void Want(uint64_t hash, const std::wstring& name, const std::filesystem::path& dir) {
    if (!IsHost() || hash == 0 || dir.empty() || g_rows.ByHash(hash) || g_pending.count(hash) || g_spent.count(hash)) return;
    const std::filesystem::path root = WorkRoot();
    if (root.empty()) return;
    g_pending.insert(hash);
    worker::Post([order = ConvertOrder{dir, name, hash}, root, generation = g_generation, round = g_round.load()] {
        if (round != g_round.load()) return;
        Converted made;
        made.end = Converted::End::NotWritten;
        worker::Guarded([&] {
            if (!WorkTree().Open(root)) return;
            made = Convert(order, WorkTree());
            if (const auto forge = g_forge.load(); forge && made.end == Converted::End::Ready)
                forge(order.name, WorkTree(), made);
        });
        worker::PostDone([made, name = order.name, hash = order.hash, generation, round] {
            if (generation != g_generation) return;
            // One that was running as the last guest left: a file it made stays, a failure has nobody to be told.
            if (made.end != Converted::End::Ready && round != g_round.load()) return;
            OnConverted(hash, name, made);
        });
    });
}

void SendRows(int slot) {
    N::Session* const s = Sess();
    if (!IsHost() || !s->connected()) return;
    int sent = 0;
    for (HostRow& row : g_rows.All()) {
        const N::PrinterModelRowPayload p = Payload(row);
        if (s->SendReliableToSlot(slot, N::ReliableKind::PrinterModelRow, &p, sizeof(p))) ++sent;
        else row.sent = false;  // told to all again
    }
    if (sent) UE_LOGI("printer_model: %d row(s) sent to joiner slot %d", sent, slot);
}

void Tick() { SendUnsent(); }

void OnLastPeerLeft() {
    ++g_round;
    g_pending.clear();
    g_held.clear();
}

void Clear() {
    OnLastPeerLeft();
    ++g_generation;
    const bool had = !g_rows.Empty();
    g_rows.Clear();
    g_spent.clear();
    g_told.clear();
    if (had) coop::content_policy::host_offer::NotifyHostOfferChanged();
}

uint32_t SizeOf(const Id& id) {
    const HostRow* const row = g_rows.ById(id);
    return row ? row->bytes : 0;
}

CF::Ready ReadyOf(const Id& id) {
    const HostRow* const row = g_rows.ById(id);
    if (!row) return CF::Ready::Gone;
    const uint64_t now = NowMs();
    if (Held* const held = FindHeld(id)) {
        held->asked = now;
        return held->bytes ? CF::Ready::Yes : CF::Ready::Reading;
    }
    if (g_held.size() >= kHeldFiles) {
        const auto stale = std::find_if(g_held.begin(), g_held.end(), [now](const Held& h) {
            return h.bytes && now - h.asked > kHeldStaleMs;
        });
        if (stale == g_held.end()) return CF::Ready::Reading;
        g_held.erase(stale);
    }
    g_held.push_back(Held{id, nullptr, now});
    worker::Post([id, rel = FileRel(id), size = row->bytes, hash = row->hash, generation = g_generation] {
        BytesPtr got;
        worker::Guarded([&] {
            auto read = std::make_shared<Bytes>();
            if (WorkTree().Read(rel, size, *read)) got = std::move(read);
        });
        worker::PostDone([id, hash, generation, bytes = std::move(got)] {
            if (generation != g_generation) return;
            Held* const held = FindHeld(id);
            if (!held) return;
            if (bytes) {
                held->bytes = bytes;
                return;
            }
            UE_LOGW("printer_model: a made file (hash %016llx) could not be read back -- its row goes",
                    static_cast<unsigned long long>(hash));
            DropHeld(id);
            g_spent.insert(hash);
            g_rows.Erase(hash);
        });
    });
    return CF::Ready::Reading;
}

BytesPtr BytesOf(const Id& id) {
    Held* const held = FindHeld(id);
    if (!held || !held->bytes) return {};
    BytesPtr bytes = std::move(held->bytes);
    DropHeld(id);
    return bytes;
}

bool HasOffer() { return !g_rows.Empty(); }

bool AllAnnounced() {
    if (!IsHost()) return true;
    if (!g_pending.empty()) return false;
    for (const HostRow& row : g_rows.All())
        if (!row.sent) return false;
    return true;
}

}  // namespace coop::printer_model::detail::host

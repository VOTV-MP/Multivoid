// coop/items/money_counts.cpp -- see coop/items/money_counts.h. The table itself is money_counts_table.{h,cpp}; what comes in
// from the host's world is money_counts_seams.cpp.

#include "coop/items/money_counts.h"

#include "money_counts_detail.h"
#include "money_counts_table.h"

#include "coop/cheats/cheat_rights.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/items/inventory_wire.h"
#include "coop/items/player_profile.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/player_profile_store.h"
#include "coop/player/roster_ledger.h"
#include "coop/session/player_handshake.h"

#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"

#include <algorithm>
#include <string>
#include <vector>

namespace coop::money_counts {
namespace {

namespace N  = coop::net;
namespace PS = coop::player_profile_store;

N::Session* g_session = nullptr;
detail::Book g_book;
bool g_registered = false;
uint32_t g_refusals = 0;      // [dev] read by a drill
uint32_t g_takesBack = 0;  // [dev] read by a drill

bool IsHost() { return g_session && g_session->running() && g_session->role() == N::Role::Host; }

// The seat's purse, made when first asked; null off the host, for the host's own seat and for a seat with no GUID.
detail::Purse* PurseOf(uint8_t slot) {
    UE_ASSERT_GAME_THREAD("money_counts::PurseOf");
    if (!IsHost() || slot < 1 || slot >= N::kMaxPeers) return nullptr;
    PS::SeeWorld();  // a new world clears the book here, never inside a later Store while the purse is held
    const std::string& guid = coop::roster_ledger::Get(slot).guid;
    return guid.empty() ? nullptr : &g_book.Of(guid);
}

// Whether the host's rule lets this player make things itself, so a way that rule opens is not refused.
bool CheatsOpen(uint8_t slot) {
    return coop::cheats::rights::SenderMayUseMenu(*g_session, slot) || coop::cheats::rights::SenderMayCheat(*g_session, slot);
}

// The count goes beside the player's stored profile after each change of it.
void Store(const detail::Purse& purse, uint8_t slot, const std::string& guid) {
    PS::SetMoney(guid, purse.Text(), PS::NickForJson(coop::player_handshake::NicknameForSlot(slot)));
}

void NoteChange(detail::Purse& purse, uint8_t slot, char sign, const std::wstring& name, const char* way) {
    std::string line(1, sign);
    for (const wchar_t c : name) line += static_cast<char>(c);  // MoneyKey: ASCII
    purse.Note(line + " (" + way + ")");
    UE_LOGI("money_counts: slot %u %c'%ls' (%s), the host counts %u", static_cast<unsigned>(slot), sign, name.c_str(), way,
            static_cast<unsigned>(purse.Count(name)));
    Store(purse, slot, coop::roster_ledger::Get(slot).guid);
}

// The one line of a refusal by the count: what, how many, which way, and what came and went before it.
void SayRefusal(detail::Purse& purse, uint8_t slot, const std::wstring& name, const char* way) {
    ++g_refusals;
    UE_LOGW("money_counts: REFUSED slot %u '%ls' for %s: the host counts %u, %u of them reserved; last: %s",
            static_cast<unsigned>(slot), name.c_str(), way, static_cast<unsigned>(purse.Count(name)),
            static_cast<unsigned>(purse.Count(name) - purse.Free(name)), purse.Lines().c_str());
}

void AddName(detail::Purse& purse, uint8_t slot, const std::wstring& name, const char* way) {
    if (!purse.Add(name)) {
        UE_LOGW("money_counts: slot %u's '%ls' (%s) is not counted: its count holds %zu names already",
                static_cast<unsigned>(slot), name.c_str(), way, detail::kMaxNames);
        return;
    }
    NoteChange(purse, slot, '+', name, way);
}

void OnWorldChanged(uint32_t) {
    g_book.Clear();  // a reserved unit goes with its table: it is never given back into another world
}

}  // namespace

bool IsMoneyName(const std::wstring& name) { return !detail::MoneyKey(name).empty(); }

void Add(uint8_t slot, const std::wstring& name, const char* way) {
    const std::wstring key = detail::MoneyKey(name);
    if (key.empty()) return;
    if (detail::Purse* const purse = PurseOf(slot)) AddName(*purse, slot, key, way);
}

void AddRecord(uint8_t slot, const ue_wrap::save_record::SaveRecord& record, const char* way) {
    std::vector<std::wstring> names;
    // [dev] the flat red: what lies inside a taken record is not counted.
    detail::MoneyNamesOf(record, names, !dev::Red("flat"));
    if (names.empty()) return;
    detail::Purse* const purse = PurseOf(slot);
    if (!purse) return;
    for (const std::wstring& name : names) AddName(*purse, slot, name, way);
}

void SeedFromProfile(uint8_t slot, const std::string& guid, const std::optional<std::string>& stored,
                     const std::vector<uint8_t>* blob) {
    UE_ASSERT_GAME_THREAD("money_counts::SeedFromProfile");
    if (!IsHost() || slot < 1 || slot >= N::kMaxPeers || guid.empty()) return;
    detail::Purse& purse = g_book.Of(guid);
    if (purse.Seeded()) return;
    purse.MarkSeeded();
    const char* from = "no stored profile";
    // [dev] the nofield red: the stored count is not read, the profile's money records are counted instead.
    if (stored && !dev::Red("nofield")) {
        from = "the count stored beside the profile";
        if (!purse.SetText(*stored))
            UE_LOGW("money_counts: slot %u's stored count does not read -- it starts empty", static_cast<unsigned>(slot));
    } else if (blob) {
        from = "the money records of the stored profile";
        coop::player_profile::Profile profile;
        if (coop::inventory_wire::Deserialize(*blob, profile))
            coop::player_profile::ForEachRecord(profile, [&](const ue_wrap::save_record::SaveRecord& r) {
                const std::wstring name = detail::MoneyKeyOf(r);
                if (!name.empty()) purse.Add(name);
            });
    }
    UE_LOGI("money_counts: slot %u's count starts from %s: '%s'", static_cast<unsigned>(slot), from, purse.Text().c_str());
    Store(purse, slot, guid);
}

bool Refuses(uint8_t slot, const std::wstring& name, const char* way) {
    const std::wstring key = detail::MoneyKey(name);
    if (key.empty()) return false;
    detail::Purse* const purse = PurseOf(slot);
    if (!purse || purse->Free(key) || dev::Red("open") || CheatsOpen(slot)) return false;
    SayRefusal(*purse, slot, key, way);
    return true;
}

bool Holds(uint8_t slot, const std::wstring& name, const char* way) {
    const std::wstring key = detail::MoneyKey(name);
    if (key.empty()) return true;
    detail::Purse* const purse = PurseOf(slot);
    if (!purse || purse->Free(key) || dev::Red("open")) return true;
    SayRefusal(*purse, slot, key, way);
    return false;
}

void Spend(uint8_t slot, const std::wstring& name, const char* way) {
    const std::wstring key = detail::MoneyKey(name);
    if (key.empty()) return;
    detail::Purse* const purse = PurseOf(slot);
    if (purse && purse->Spend(key)) NoteChange(*purse, slot, '-', key, way);
}

bool TrySpend(uint8_t slot, const std::wstring& name, const char* way) {
    const std::wstring key = detail::MoneyKey(name);
    if (key.empty()) return true;
    detail::Purse* const purse = PurseOf(slot);
    if (!purse) return true;
    if (purse->Spend(key)) {
        NoteChange(*purse, slot, '-', key, way);
        return true;
    }
    if (dev::Red("open") || CheatsOpen(slot)) return true;
    SayRefusal(*purse, slot, key, way);
    return false;
}

size_t TakeOutUncounted(uint8_t slot, std::vector<ue_wrap::save_record::SaveRecord>& records, const char* way) {
    detail::Purse* const purse = PurseOf(slot);
    if (!purse || dev::Red("open") || CheatsOpen(slot)) return 0;
    std::vector<std::wstring> taken;
    detail::TakeOutPast(*purse, records, taken);
    const size_t n = taken.size();
    std::sort(taken.begin(), taken.end());
    taken.erase(std::unique(taken.begin(), taken.end()), taken.end());
    for (const std::wstring& name : taken) SayRefusal(*purse, slot, name, way);
    return n;
}

void SpendRecords(uint8_t slot, const std::vector<ue_wrap::save_record::SaveRecord>& records, size_t n, const char* way) {
    std::vector<std::wstring> names;
    for (size_t i = 0; i < n && i < records.size(); ++i) detail::MoneyNamesOf(records[i], names);
    for (const std::wstring& name : names) Spend(slot, name, way);
}

bool Reserve(uint8_t slot, const std::wstring& name, const char* way) {
    const std::wstring key = detail::MoneyKey(name);
    if (key.empty()) return true;
    detail::Purse* const purse = PurseOf(slot);
    if (!purse) return true;
    if (purse->Reserve(key, slot, dev::Red("open"))) {
        UE_LOGI("money_counts: slot %u's '%ls' is reserved (%s)", static_cast<unsigned>(slot), key.c_str(), way);
        return true;
    }
    SayRefusal(*purse, slot, key, way);
    return false;
}

void PayReserved(uint8_t slot, const char* why) {
    detail::Purse* const purse = PurseOf(slot);
    if (!purse) return;
    const std::wstring name = purse->Reserved();
    if (purse->PayReserved()) NoteChange(*purse, slot, '-', name, why);
}

void ReturnReserved(uint8_t slot, const char* why) {
    if (dev::Red("keep_reserved")) return;
    detail::Purse* const purse = PurseOf(slot);
    if (!purse) return;
    const std::wstring name = purse->Reserved();
    if (purse->ReturnReserved())
        UE_LOGI("money_counts: slot %u's reserved '%ls' is the player's again (%s)", static_cast<unsigned>(slot),
                name.c_str(), why);
}

namespace detail {

void Bind(N::Session* session) {
    g_session = session;
    if (g_registered) return;
    g_registered = true;
    PS::SubscribeWorldChanged(&OnWorldChanged);
}

coop::net::Session* Bound() { return g_session; }

}  // namespace detail

void OnPeerLeft(uint8_t slot) {
    if (dev::Red("keep_reserved")) return;
    if (const size_t n = g_book.ReturnSlot(slot))
        UE_LOGI("money_counts: slot %u left -- %zu reserved unit(s) given back", static_cast<unsigned>(slot), n);
}

void OnDisconnect() {
    // The counts stay: the stored profile outlives the session, and a rejoin finds them (they end with the world).
    if (!dev::Red("keep_reserved"))
        if (const size_t n = g_book.ReturnAll()) UE_LOGI("money_counts: the session ended -- %zu reserved unit(s) given back", n);
    g_session = nullptr;
}

namespace dev {

bool Red(const char* token) {
    static const std::string red = coop::config::ResolveEnum(::coop::config_registry::rows::money_counts_red);
    return red == token;
}

uint32_t Count(uint8_t slot, const std::wstring& name) {
    const std::wstring key = detail::MoneyKey(name);
    detail::Purse* const purse = key.empty() ? nullptr : PurseOf(slot);
    return purse ? purse->Count(key) : 0u;
}

uint32_t Refusals() { return g_refusals; }
uint32_t TakesBack() { return g_takesBack; }
void NoteTakeBack() { ++g_takesBack; }

}  // namespace dev

}  // namespace coop::money_counts

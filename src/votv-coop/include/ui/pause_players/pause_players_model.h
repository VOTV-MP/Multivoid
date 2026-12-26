// ui/pause_players/pause_players_model.h -- the rows of the pause menu's Players page: what each player shows, their ranking, the pick, and
// the volumes the player muted from. It holds no widget. The page seeds it once at each open from one roster snapshot and
// one voice read, and the observers (a row, a mic, a skin) keep it current while the page is shown; every change returns
// what the page must redraw. A row is located by its slot, but the pick and every action are the occupant's playerNo, which a
// slot's successor never shares.
//
// Real rows are at most 16; the dev harness adds synthetic rows (playerNo from 60000, slot from 1000, inert voice) through the
// same entry the row observer uses. Game thread only.

#pragma once

#include "coop/net/link_kind.h"
#include "coop/player/roster_ledger.h"  // BuildMark

#include <cstdint>
#include <string>

namespace ui::pause_players::model {

struct Entry {
    int            slot = -1;
    unsigned short playerNo = 0;
    std::string    nick;        // UTF-8
    std::string    worn;        // the skin their record says they wear; empty = nothing said
    std::string    wornTitle;   // the host's title of a server's skin, which may come after the record
    std::string    shown;       // the skin on their body and picture (one's own from local_body); "" = the native body
    bool           notHere = false;  // the pak they wear cannot be worn on this machine
    uint32_t       color = 0;   // nick_color's packed colour; 0 = the default
    int            ping = -1;
    coop::net::LinkKind link = coop::net::LinkKind::Unknown;
    bool isHost = false;
    bool isLocal = false;
    bool worldReady = false;    // host viewer only: false reads "joining..."
    bool synthetic = false;
    bool talking = false;
    bool whispering = false;
    bool micMuted = false;
    bool micMissing = false;    // the own row only: voice is on and no microphone opened
    bool voiceDisabled = false;
    bool muted = false;         // the host muted this player on this server (the roster row's flag)
    bool moderator = false;     // host viewer only: the player helps run the game (coop/permissions/moderators)
    coop::roster_ledger::BuildMark build = coop::roster_ledger::BuildMark::Unknown;  // the host's mark (the roster row's)
};

// What a change did. Row: one entry's fields moved, `rank` is its place. Rank: a row appeared, went or was replaced, so the
// ranking and the count moved. None: nothing the page shows differs.
enum class Kind : uint8_t { None, Row, Rank };
struct Change {
    Kind kind = Kind::None;
    int  rank = -1;
};

inline constexpr int kSyntheticSlotBase = 1000;
inline constexpr unsigned short kSyntheticPlayerNoBase = 60000;

// Registers the per-slot volume reset on an occupant's replacement. Once; idempotent.
void Install();

// Rebuilds the real rows from one roster snapshot and one voice read (synthetic rows stay). `viewerIsHost` reads from the
// snapshot: the host sees "joining..." and the host-only band buttons.
void Seed();
bool ViewerIsHost();

int          Count();
const Entry* At(int rank);              // null out of range
int          RankOfSlot(int slot);      // -1 when absent
const Entry* ByPlayerNo(unsigned short playerNo, int* rank = nullptr);

// The row observer's entry: re-reads `slot` from the roster snapshot. The mic and skin entries re-read their one fact.
Change ApplySlot(int slot);
Change ApplyMic(int slot);
Change ApplySkin(int slot);
// The permission answers moved: every row's moderator mark is read again. Rank when any changed.
Change ApplyModerators();

// The one entry a row of any origin goes through (the observer's rows and the dev harness's synthetic ones).
Change Apply(const Entry& entry);
Change Remove(int slot);

// The pick, by playerNo; 0 = none.
unsigned short PickedNo();
void           SetPick(unsigned short playerNo);
// Drops the pick when no row carries that playerNo any more; true when it dropped.
bool DropPickIfGone();
int  PickedRank();

// What a mute restores: the volume a slot had before "Mute for me" set it to 0 (1.0 until remembered), reset when the slot's
// occupant is replaced.
float RememberedVolume(int slot);
void  RememberVolume(int slot, float volume);

// [dev] Adds `count` synthetic rows (replacing earlier ones) or removes them all with 0. Returns the change.
Change SetSyntheticRows(int count);

// The close of a session: the real rows and the host flag clear; synthetic rows stay for the harness.
void Clear();

}  // namespace ui::pause_players::model

// coop/session/boot_selftests.cpp -- see coop/session/boot_selftests.h.

#include "coop/session/boot_selftests.h"

#include "coop/comms/novelty_ledger.h"
#include "coop/dev/building_nail_selftest.h"
#include "coop/dev/join_code_handoff.h"
#include "coop/interactables/atv_seat_table.h"
#include "coop/interactables/server_farm.h"
#include "coop/net/beat_gap.h"
#include "coop/net/join_wire.h"
#include "coop/player/nickname_arbiter.h"
#include "coop/player/skin_label.h"
#include "coop/player/skin_registry.h"
#include "coop/player/skin_shown.h"
#include "coop/props/active_drive.h"
#include "coop/props/prop_drive_rules.h"
#include "coop/props/prop_record_claims.h"
#include "coop/session/code_join_end.h"
#include "coop/session/host_code.h"
#include "coop/session/host_start.h"
#include "coop/session/host_state.h"
#include "coop/session/join_beacon.h"
#include "coop/session/player_handshake.h"
#include "coop/session/player_handshake_signature.h"
#include "coop/session/player_prefs_wire.h"

namespace coop::boot_selftests {

void RunOnce() {
    // The join beacon's Draining cases, the nickname arbiter's suffix and collision rows (a suffix
    // displacing stem characters at the cap, a variant colliding with a name another player holds:
    // several peers with chosen names to stage), the nickname's trims, and the novelty cap's
    // diverse-alphabet peer (its first draft passed by construction above a budget of 32), and the
    // drive's turn measure on a prop lying on its side, and the record lane's keep of a lane's own fields against a
    // forged, empty or longer record, and the slide's uneven arrivals and turn past pitch 90, which no drill stages
    // at will: none of them is staged by a LAN drill.
    static const bool kJoinDrainingOk = coop::join_beacon::RunDrainingSelftest();
    static const bool kNickArbiterOk = coop::nickname_arbiter::RunNicknameArbiterSelftest();
    static const bool kNickSanitizerOk = coop::player_handshake::RunNicknameSanitizerSelftest();
    static const bool kNoveltyOk = coop::novelty_ledger::RunNoveltyLedgerSelftest();
    static const bool kTurnOk = coop::prop_drive_rules::RunTurnSelftest();
    static const bool kKeepOk = coop::prop_record_claims::RunKeepSelftest();
    static const bool kSlideOk = coop::active_drive::RunSlideSelftest();
    // And a client's nail link: a copy waiting on its two ends links only when both have bound, which no live run can force
    // (a live run cannot make a nail arrive ahead of its ends). It drives game-thread state, so it is posted there.
    static const bool kNailLinkOk = coop::dev::building_nail_selftest::RunOnce();
    // And the player-choice packets' receive checks (a byte too many, a flag of 2, a slot past the last, a prefs bit no
    // build knows): no honest run sends any of them, so each refusal is asserted from a stated input.
    static const bool kPrefsWireOk = coop::player_prefs_wire::RunSelftest();
    // And the builders' own bytes against those checks: no check may refuse what its builder writes.
    static const bool kBuildersOk = coop::player_handshake::RunBuilderRoundTripSelftest();
    // And the rig hand-off of a game code: what the host writes (nothing with its rows off, its code, or under the red arm a code
    // that is not its own), checked from stated inputs because the live rows are the rig's to set.
    static const bool kJoinCodeHandoffOk = coop::dev::join_code_handoff::RunSelftest();
    // And how a join by code ends: the once-only gate (a second ending of the same join is dropped), the observer list and the
    // map from join_progress's endings. No honest run ends one join twice.
    static const bool kCodeJoinEndOk = coop::session_manager::RunCodeJoinEndSelftest();
    // And the host's join code state: every state's transition and the notices it asks for, from stated inputs, and that no state's
    // log line carries a piece of a code. The live master's answers are the rig's.
    static const bool kHostCodeOk = coop::host_code::RunSelftest();
    // And a client's check of the passenger rows a host block carries: a slot past the last, a slot twice, the driver, one bad
    // row beside a good one. No honest host sends any of them.
    static const bool kSeatRowsOk = coop::atv_seat_table::RunRowsSelftest();
    // And the bound on the lobby heartbeat's asked beats, from given times: a drill would need a clock to see it.
    static const bool kBeatGapOk = coop::net::RunBeatGapSelftest();
    // And the shipped skins' numbers, which peers of other versions read: each pinned to its name.
    static const bool kShippedSkinsOk = coop::skins::RunSelftest();
    // What is shown for each record and verdict, and the bound on the pak names asked for one player.
    static const bool kShownSkinOk = coop::skin_shown::RunSelftest();
    // And the names skins are shown by: each body of the game has one, and a pak keeps its own.
    static const bool kSkinLabelOk = coop::skin_label::RunSelftest();
    // And the name a hosted game is listed by when its host typed none, with Show my name in server lists on and off.
    static const bool kGameNameOk = coop::host_start::RunDerivedNameSelftest();
    (void)kGameNameOk;
    // And the words a server list's refusal is said in: each answer with a phrase of its own has it, any other none.
    static const bool kRefusalPhraseOk = coop::host_notice::RunRefusalPhraseSelftest();
    (void)kRefusalPhraseOk;
    (void)kSkinLabelOk;
    (void)kShippedSkinsOk;
    // And the signature ahead of a client's Join: it rides the Join's lane, and the hold the host keeps it in refuses a
    // second one and gives another connection nothing. No honest run sends two, or one for a connection that has gone.
    static const bool kJoinLaneOk = coop::net::RunJoinLaneSelftest();
    static const bool kSignatureHoldOk = coop::player_handshake::RunSignatureHoldSelftest();
    (void)kJoinLaneOk;
    (void)kSignatureHoldOk;
    (void)kBeatGapOk;
    // And the signal servers' names across peers: a box with no key, or two of one key, is named in no message.
    static const bool kServerFarmOk = coop::server_farm::RunSelftest();
    (void)kServerFarmOk;
    (void)kSeatRowsOk;
    (void)kJoinDrainingOk;
    (void)kNickArbiterOk;
    (void)kNickSanitizerOk;
    (void)kNoveltyOk;
    (void)kTurnOk;
    (void)kKeepOk;
    (void)kSlideOk;
    (void)kNailLinkOk;
    (void)kPrefsWireOk;
    (void)kBuildersOk;
    (void)kJoinCodeHandoffOk;
    (void)kCodeJoinEndOk;
    (void)kHostCodeOk;
}

}  // namespace coop::boot_selftests

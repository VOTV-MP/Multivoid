// coop/dev/world_cheats_drill.h -- drill: net.cheats, the one switch for every cheat (ini world_cheats_drill=
// none|off|on|own|join|sandbox|solo; every peer, one arm a run). The switch starts off (net.cheats=0) and the host's
// net.allow_player_cheats=yes. Sequenced on lobby-chat lines (coop/dev/drill_chat) but in the solo arm, which has no
// session. off (--clients 2): every cheat door by its own function, host and guest, refuses and nothing moves; F1 and an
// event key stay the game's; object labels saved as on do not draw; Unstuck works; /tp is refused; /tphere moves the
// guest and a third player reads of it. on: the host turns it on and the guest reads that it may use cheats; the menu key
// opens its Tools window; the host takes that right and the free camera, the window closes and the key is the game's; both
// come back, the right with a line each way; the guest's points, /tp and camera work; off again ends the camera, the spawn
// menu switch and the Tools window, the guest's grant bits fall, and no line on its right is said. own: a guest whose own
// ini says on is refused all the same. join (--clients 2): a guest who joins while on reads the join line once and no
// setting line; a second joins and it goes off while his world loads, and he reads neither. sandbox (--host-config
// new_game_mode=sandbox): the host's spawn menu has no strip with cheats off, one with them on, none again. solo: off,
// then on. Reds: cheats_gate_off must FAIL off, cheats_own_row (a client) must FAIL own. Lines tagged [WCHEATS-DRILL]; the
// verdict is 'rig: VERDICT world_cheats PASS|FAIL|INVALID', the host's (the solo peer's) alone for PASS; a FAIL is said
// by the peer that measured it, at once; a time bound only says INVALID.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::world_cheats_drill {

// Every game-thread tick in a gameplay world or a session, session null without one; a latched read when off.
void Tick(coop::net::Session* session);

// The session ended: the drill starts over, what it set is put back.
void OnDisconnect();

// The rig's milestone (coop/session/rig_ready): the solo arm starts at solo-world. Any thread.
void OnMilestone(const char* milestone);

}  // namespace coop::dev::world_cheats_drill

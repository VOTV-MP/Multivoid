// harness/session_selftests.cpp -- the un-gated selftests of the modules no LAN drill stages, run from StartCoopSession
// (see harness/session_selftests.h). Each is once-guarded in its own module, so a Stop/Start on one process runs them once.

#include "harness/session_selftests.h"

#include "harness/hint_feed_wiring.h"

#include "coop/atomic_file/atomic_file.h"
#include "coop/bug_report/report_core.h"
#include "coop/build_trust/build_trust.h"
#include "coop/cheats/cheat_run.h"
#include "coop/cheats/cheat_told.h"
#include "coop/commands/commands_selftest.h"
#include "coop/commands/config_scope_selftest.h"
#include "coop/comms/chat_channels.h"
#include "coop/comms/chat_channels_file.h"
#include "coop/comms/chat_circle.h"
#include "coop/comms/chat_feed.h"
#include "coop/comms/chat_rate.h"
#include "coop/comms/chat_resolve.h"
#include "coop/comms/chat_sync.h"
#include "coop/comms/chat_table.h"
#include "coop/comms/chat_tabs.h"
#include "coop/comms/chat_words.h"
#include "coop/comms/mute_notice.h"
#include "coop/creatures/creature_show_copy.h"
#include "coop/creatures/creature_show_wire.h"
#include "coop/creatures/kerfur_command_wire.h"
#include "coop/creatures/murderfur_target.h"
#include "coop/creatures/walker_target_rule.h"
#include "coop/element/intent_authority.h"
#include "coop/element/portable_identity.h"
#include "coop/element/quiescence_drain.h"
#include "coop/items/inventory_wire.h"
#include "coop/items/player_profile_stream.h"
#include "coop/moderation/ban_list.h"
#include "coop/moderation/mute_list.h"
#include "coop/net/apply_pause.h"
#include "coop/net/bulk/bulk_selftest.h"
#include "coop/net/connect_history.h"
#include "coop/net/end_reason.h"
#include "coop/net/intent_queue.h"
#include "coop/net/latest_wins.h"
#include "coop/net/lobby_access.h"
#include "coop/net/lobby_announcer.h"
#include "coop/net/lobby_code.h"
#include "coop/net/lobby_password.h"
#include "coop/net/lobby_proof.h"
#include "coop/net/peer_admission.h"
#include "coop/net/peer_identity.h"
#include "coop/net/radio_relay.h"
#include "coop/net/receive_budget.h"
#include "coop/net/stream_slot.h"
#include "coop/net/udp_port_holder.h"
#include "coop/notice/hint_queue.h"
#include "coop/custom_picture/custom_picture.h"
#include "coop/object_content/content.h"
#include "coop/permissions/permissions_selftest.h"
#include "coop/player/away_state.h"
#include "coop/player/hand_history.h"
#include "coop/player/plate_style.h"
#include "coop/player/stat_orders_wire.h"
#include "coop/printer_model/model_selftest.h"
#include "coop/props/container_act_host.h"
#include "coop/props/container_birth.h"
#include "coop/props/container_park.h"
#include "coop/props/prop_act_host.h"
#include "coop/save/save_guard.h"
#include "coop/server_profile/server_profile.h"
#include "coop/session/boot_selftests.h"
#include "coop/server_skins/server_skins.h"
#include "coop/skin_convert/skin_convert.h"
#include "coop/skin_file/skin_file.h"
#include "coop/skin_import/skin_import.h"
#include "coop/world/explosion_recipe.h"
#include "coop/player/far_double_watch.h"
#include "coop/voice/echo_store.h"
#include "coop/voice/haunt_sound.h"
#include "coop/voice/radio_signal.h"
#include "coop/world/rare_roll.h"
#include "ui/native_row_heights.h"
#include "ui/skins_screen/catalog_filter.h"
#include "ui/skins_screen/convert_list.h"
#include "ui/skins_screen/convert_words.h"
#include "ui/skins_screen/skins_view.h"

namespace harness::session_selftests {

void RunAll() {
    // The intent authorizer's un-gated arithmetic self-test (coop/element/intent_authority.h): pure
    // math, microseconds, impossible to switch off, because a wrong reach verdict does not crash,
    // it refuses a real player or authorises the map.
    coop::element::RunSelftest();
    // The portable-identity hash's un-gated self-test (coop/element/portable_identity.h), on pinned
    // vectors: the lane rests on two machines computing the same 19 characters from one string, and
    // a hash that depended on wchar_t's width would make every peer agree with itself and nobody
    // else.
    coop::element::RunSelfTest();
    // The durable identity's crypto self-test: SHA-256 and Ed25519 against published vectors, each
    // with a tamper arm, plus the decision this module exports (a signature verifies against its
    // own identity and no other). Un-gated: a verifier that accepts everything reads as working.
    coop::net::peer_identity::RunSelftest();
    // And the lobby announce proof built on its signatures: the blob and the signature against the vector the
    // master's tests share, a flipped bit and a proof for another master refused, then a round trip through
    // our own loaded key. Un-gated: a proof the master rejects does not crash, it unlists the host.
    coop::net::lobby_proof::RunSelftest();
    // And the admission decision built on it; its arms are the ones no LAN drill can stage: a proof
    // replayed in the wrong direction, aimed at a third party, or for a stale nonce.
    coop::net::peer_admission::RunSelftest();
    // And the end-reason table every close names a code from: ids unique and in their family,
    // and a code surviving the trip through the transport's end reason.
    coop::net::end_reason::RunSelftest();
    // And the game code a joiner types: the classifier's table, what each answer of the server list means, where a code may be
    // sent, and that driving them leaves no piece of a code in a log line. A wrong verdict sends a code nowhere or somewhere it
    // should not go, and reads as a typo.
    coop::net::lobby_code::RunSelftest();
    // And the per-source history behind the connection cap and the password-guess bound: a count
    // that refuses, a refusal that lifts, a window that slides, a full table that refuses nobody.
    coop::net::connect_history::RunSelftest();
    // And who holds a host's port: a rule that counts our own socket refuses every second host of a process, one that skips a
    // wildcard socket lets a deaf host start, and neither crashes.
    coop::net::udp_port_holder::RunSelftest();
    // And the receive edge's bound on what each client sends: a burst, its refill, the latch, a new connection's full
    // bucket, the streams apart, a rate of 0. Its numbers are rows, so the arithmetic is what a selftest can hold.
    coop::net::ReceiveBudget::RunSelftest();
    // And the host's pace on a client's display changes: a first change at once, a debt past the burst paid at a
    // refill and only when owed, a newer value while one is owed, a withdrawal.
    coop::net::LatestWins::RunSelftest();
    // And a client's queued intents: the cap's refusal, no token serving nothing, a Done leaving and a Wait keeping its
    // head with the token back, a value-initialised instance.
    coop::net::RunIntentQueueSelftest();
    // And a take or use of a shared prop: the host's judge and the order it reads in, the reply a verdict sends, the
    // commit's rows and the client's reply decision, each from a stated input.
    coop::prop_act_host::RunSelftest();
    // And a container act: the codec and its hostile blobs, one record's hash, the record lookup, the holds, the host's
    // judge and the order it reads in, the commit's rows and the client's reply decision, each from a stated input.
    coop::props::container_act_host::RunSelftest();
    // And a kerfur command's bytes: a forged blob reaches the host only from a hostile client, so each way a blob is
    // refused (a stray flag, a stray byte, a record on the wrong command, one past the cap, a lying chunk header) and the
    // disc record's bound are asserted here, line by line.
    coop::kerfur_command_wire::RunSelftest();
    // And a creature's show: one good message of every op is taken and one bad value of every field refused, since a
    // hostile host's bytes would otherwise reach a mirror's components.
    coop::creature_show_wire::RunSelftest();
    // And a held climb's age and what counts as news of a look: only a join that waits long shows either.
    coop::creature_show_copy::RunSelftest();
    // And the deferred-destroy table's retire rule: a destroy naming an element leaves with a spawn of
    // that element only, a key-only destroy with a spawn of its key, a None or empty key with nothing.
    coop::element::quiescence_drain::RunDestroyDeferSelftest();
    // And a client's chat rate, Source's two tiers: the interval, a burst's debt, the slowed refill, tier 2's long run
    // and both floors, each row from a stated state -- arithmetic no honest run reaches.
    coop::chat_rate::RunChatRateSelftest();
    // And the walker's target rule (keep, lose, acquire, fall back): no honest run reads the players with another one nearer.
    coop::walker_target::RunSelftest();
    // And the murder kerfur's (keep by its own count of unseen looks, acquire, nobody): a run gives it no chosen looks.
    coop::murderfur_target::RunSelftest();
    // And the commands' line splitter, target resolver, registry and dispatcher: a resolver that
    // picks the wrong player kicks the wrong player, and a wrong pick reads as working until then.
    coop::commands::RunSelftest();
    // And the bounds the config registry's rows name: a Key bound that names a row no host controls, or a Node bound
    // that names no node, reads as a bound until someone relies on it. It sits in coop/commands, not beside the config
    // selftest, because a Node bound reads the command registry and coop/config including coop/commands would be a cycle.
    coop::commands::RunConfigScopeSelftest();
    // And the bug report's redactor, form check and the printed forms it rests on: a redactor that
    // misses a shape leaves a stranger's address in a file a player sends, and nothing else notices.
    coop::bug_report::RunSelftest();
    // And the order / query wire an admin's commands will ride: a length or a float taken on trust
    // faults the host on a client's bytes, and a token table that answers the wrong slot answers an
    // order nobody sent.
    coop::stat_orders::RunSelftest();
    // And the build's own type: a parser that accepts a bent line, or a verifier that trusts an
    // unknown key, makes a fork read as a release.
    coop::build_trust::RunSelftest();
    // And the per-slot hand history: a ring that forgets a held class early, or keeps one forever,
    // answers "held it within N ms" wrongly in both directions, and no honest run notices.
    coop::hand_history::RunSelftest();
    // And the nameplate spec: a preset table, a fail-closed parse or a stick count that is off changes every plate drawn, and no
    // honest run notices which preset it was in.
    coop::plate_style::RunSelftest();
    // And the away clock: a time off by one, or a break that does not restart the run, marks a present player as gone.
    coop::away_state::RunSelftest();
    // And the explosion recipes: a source whose numbers are off, or a pill level left unclamped, blasts
    // with parameters its Blueprint never uses, and no honest run notices.
    coop::explosion_recipe::RunSelftest();
    // And the newest-wins latch every received stream keeps: no LAN run reorders a datagram, so the
    // batch that arrives behind one already taken is refused here, on pinned sequences.
    coop::net::stream_slot::RunSelftest();
    // And the set of lanes that pause the receive loop: no honest run raises a pause, so its raise and
    // lower counting once each, and its word edges, are proved here on pinned kinds.
    coop::net::apply_pause::RunSelftest();
    // And the bulk transfer: its record machine, the id and chunk rules, deflate and the worker, driven on pinned
    // streams with a sink that counts -- no honest run sends a stream an honest sender never would.
    coop::net::bulk::RunSelftest();
    // And the picture lane's pure parts: the PNG structure walk on pinned bytes, and the revision tables the host numbers.
    coop::object_content::RunSelftest();
    // And the custom picture kind's, its own for the same reason.
    coop::custom_picture::RunSelftest();
    // And the printer model's readers, writers and tables: the bytes of a stranger they refuse never come from an honest host.
    coop::printer_model::RunSelftest();
    // And the chat line's one shaping, which decides what the whole lobby records: a line of only
    // separators, a space between two of them, a cap landing mid-character -- none of which a typed
    // drill line reaches.
    coop::chat_sync::RunChatLineSelftest();
    // And the line numbers a client keeps to show no line twice: a hole, or a number past the ring's size, is met by
    // no drill of a few lines.
    coop::chat_sync::RunSeenLinesSelftest();
    // And the feed's answer on a line it still holds, which only a second seed long after the first asks.
    coop::chat_feed::RunSelftest();
    // And the table of the chat's channels, its file and its packing: a row the check lets through reaches every player,
    // a file a host wrote by hand must stay as it is when it is refused, and no honest host sends the bytes it refuses.
    coop::chat_channels::RunSelftest();
    coop::chat_channels_file::RunSelftest();
    coop::chat_table::RunSelftest();
    // And where a typed line goes: which sign picks a channel and which leaves the line plain.
    coop::chat_resolve::RunSelftest();
    // And the chat's tabs: the counts and what a changed table carries over, which a drill meets only in part.
    coop::chat_tabs::RunSelftest();
    // And the cut a long channel name takes in the bar's label.
    coop::chat_words::RunSelftest();
    // And who hears a line: the edge of the circle, a place that is no number and a hidden plate are met by no drill.
    coop::chat_circle::RunSelftest();
    // And the lobby password inside it: if the salt were ignored, every locked lobby would open to
    // one table, and the only visible difference is that joins keep succeeding. The negatives are
    // the test: one password under two host keys must not collide, an empty password must refuse to
    // derive, a tag must not verify against another nonce.
    coop::net::lobby_password::RunSelftest();
    // And the live password a running host asks: a change that does not move its generation would let the old one in
    // for a join under way, and no honest run changes it.
    coop::net::LobbyAccess::RunSelftest();
    // And what a beat says of that password: a beat that says "open" before it knows would unlock a locked row.
    coop::net::lobby::RunAnnounceBodySelftest();
    // And the permission model: a resolution that answers wrong reads as working until a player is
    // refused or let in.
    coop::permissions::RunSelftest();
    // And the readiness pen, whose cap has never fired in a run: every park a measured join
    // produced was host-authored, and those are deliberately not capped.
    coop::props::container_park::RunSelftest();
    // And the transfer of a thrown container, whose cap, departure and deadline no run reaches.
    coop::props::container_birth::RunSelftest();
    // And the server id rule: a nickname or a hand-typed name never names a folder outside
    // multivoid_servers, and a wrong rule writes somewhere else without crashing.
    coop::server_profile::RunSelftest();
    // And the ban file's codec, the address rule and the address index: a record read wrong is a
    // player let in or a file never rewritten, and neither shows until someone rejoins.
    coop::ban_list::RunSelftest();
    // And the mute store: an end read wrong leaves a player silenced for good or not at all, and a file it
    // cannot read must stay as it is.
    coop::mute_list::RunSelftest();
    // And the words a muted player is told: the message's bytes, and the edges where seconds become minutes,
    // hours and days.
    coop::mute_notice::RunSelftest();
    // And what the host does to a radio frame it relays: the server rule's cleared flag and the jam's drop, with their counts.
    coop::net::RunRadioRelaySelftest();
    // And what the way to the radio tower costs a walkie-talkie: silent at the fence, clear by the tower.
    coop::voice::RunRadioSignalSelftest();
    coop::voice::RunEchoStoreSelftest();
    coop::voice::RunHauntSoundSelftest();
    coop::rare_roll::RunRareRollSelftest();
    coop::far_double::RunFarDoubleSelftest();
    // And the one file writer: a write that is not whole is a lost ini, ban or key.
    coop::atomic_file::RunSelftest();
    // And the save backup: a wrong prune deletes the only good copy of a world, a wrong copy gives a player's key away.
    coop::save_guard::RunSelftest();
    // And the pacing of our rows in the game's hint feed: a burst is one row, a standing text is not repeated, three stand at once
    // and the rest wait. Pure arithmetic over a clock the test moves; a wrong rule floods the screen without crashing.
    coop::hint_feed::RunSelftest();
    // And the table of the rows that place each kind of line.
    harness::hint_feed_wiring::RunSelftest();
    // And a guest's cheats gathered into one line a run: its bounds are met only by a hitch or a hostile rate.
    coop::cheats::cheat_told::RunSelftest();
    // And what the host answers a guest's ask for spawns: the point's bound, the creature limit and the two maps, rows no
    // honest run reaches.
    coop::cheats::RunSpawnRulesSelftest();
    // And the player profile's codec: its depth and record bounds meet only a crafted blob, and its old versions only
    // a file an older build wrote.
    coop::inventory_wire::RunSelftest();
    coop::player_profile_stream::RunSelftest();
    // And the skin file: a rule of its check read wrong passes a stranger's bytes to the engine, and a writer one byte off
    // gives the engine a package it cannot load; no honest run sends either.
    coop::skin_file::RunSelftest();
    // And the host's skin row: no honest host sends one out of its bounds.
    coop::server_skins::RunSelftest();
    // And the model converter: a joint laid in the wrong place or a byte read past a stranger's file shows only on the
    // one model that meets it.
    coop::skin_convert::RunSelftest();
    // And skin import: a title that names a path or a device, or a title written over the wrong bytes, shows only on the
    // one file that meets it.
    coop::skin_import::RunSelftest();
    // And the places of a windowed list's rows: a row with a head is met only by the screen that has one.
    ui::native_row_heights::RunSelftest();
    // And what the skins screen lists: a sixth file, a refused one and a folder past its bound are states a player's folder
    // has and a rig's seldom does.
    ui::skins_view::RunSelftest();
    // And the list of models to convert and its words: a path on another computer, a hundred and first model and most
    // refusals are met by no rig's folder.
    ui::convert_list::RunSelftest();
    ui::convert_words::RunSelftest();
    // And the model catalog's search: an adult entry that slips through it shows on the screen of a player who never
    // asked for one, and only a list of sixteen thousand names says what a keystroke costs.
    ui::catalog_filter::RunSelftest();
    // And the module selftests no LAN drill stages (join beacon, nickname arbiter and trims, novelty cap, the prop turn).
    coop::boot_selftests::RunOnce();
}

}  // namespace harness::session_selftests

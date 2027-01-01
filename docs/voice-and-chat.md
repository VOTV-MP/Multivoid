# Voice and chat

## Purpose

Text chat, pings and proximity voice: who commits a chat line and why it is the host, what a
joiner gets of the conversation it missed, the bubbles and the feed, a player's ping of a spot,
and how voice rides the same connection as everything else.

## How it works

### Chat

T opens the bar; Enter sends; Escape closes without sending and falls through to the game. A
client's line reaches the host as an intent naming its channel, and the host decides who hears
it (`coop/comms/chat_sync`). A line for everyone is committed to the lobby's record with a
monotone sequence number and sent, a speaker line and then the text, to every ready client, the
origin included (`coop/comms/chat_log`). The host authors chat rather than relaying it because of
a threading fact: a relay fires on the net thread as the packet arrives, before the inbox drains
on the game thread, so there is no point on a relay path where an order exists; the commit and the
broadcast have to be one act, at one authority, on one thread.

Who hears a line is the host's rule: a table of one to six channels, from `chat.json` in the hosted
server's folder, which the host sends to every player; with no file there is one channel that
everyone hears (`coop/comms/chat_channels`, `coop/comms/chat_table`). A channel either reaches
everyone or has a distance in metres. A line of the second sort is nearby: it has no sequence
number, is recorded nowhere and is sent only to who hears it, the players within that distance of
the speaker (`coop/comms/chat_circle`). A player hidden from everyone (in another map, in a
nightmare, or the host while it dreams) or whose position has not arrived for two seconds neither
hears a nearby line nor is heard. The speaker is told on their own screen when nobody they could
see heard, and when the channel they wrote to is gone. A channel may also turn the bubble off.

The host arranges this in Settings > Multiplayer: Co-op rules > Chat: a preset or their own channels, written to
`chat.json` at the game's Apply (`coop/server_profile/chat_choice`). While hosting, the new table takes effect at once and is
sent to every player. The pause menu's World rules window shows what is in force. `[?]`
Their own channels are arranged in the window behind Chat channels > Set up... (`ui/chat/chat_editor`): a row per
channel, the table's sentences and a picture of the chat it gives. A `chat.json` the mod cannot read is copied to
`chat.json.refused` before the host's next choice replaces it. `[?]`
A plain line goes to the first channel. A channel may carry a sign, one of `! # $ % & * + = ~`: a line that starts with
it, after any spaces and with something said behind it, goes to that channel without the sign (`! hello` says `hello`),
while `!` or `!!!` alone stay plain (`coop/comms/chat_resolve`). Whenever the table is more than one channel that everyone
hears, the bar says left of the field who will hear the line as it stands, always by the hearers: `Everyone:`,
`Nearby, 15 m:`, or a host's own name with `everyone` or the metres (`ui/chat/chat_bar_label`, the words in
`coop/comms/chat_words`). A command shows no label. When the host changes the chat while a line is in the bar and it
would now go to another channel, the label shows the new one and blinks, and the first Enter sends nothing and says to
look; the second sends. Everyone who had a table is told when it changes. A line of a channel that is not the first
carries that channel's name in brackets before the nickname, in gray; the bubble over a head has none `[?]`.

A channel may ask for a tab of its own. With any such channel the chat has tabs: the first channel's, which also
holds every channel without one, and one for each that asks (`coop/comms/chat_tabs`). While the bar is open one of
the game's buttons per tab stands over the lines (`ui/chat/chat_tab_strip`); a click opens a tab, and so does Tab on an
empty line, while with text Tab completes. The open chat shows the open tab's lines, where its own channel's lines
have no name in brackets, and the lines meant for this player alone; a line typed in a channel's tab goes to that
channel, signs included. The closed chat shows every channel. A tab counts the lines said in it that were not seen
there, up to `99+`, and each keeps its own last hundred lines. The host's record keeps each channel's last hundred of
the lines for everyone, and a player who joins is given those of the channels the table still has; nearby lines are in no
record, so none of them reaches a joiner `[?]`. A table the host changes carries each tab's lines and
count to the tab that succeeds it; a tab with no successor leaves its lines in the first one, under the name they had
`[?]`.

The record is what everyone heard and is identical for everyone. The feed is each peer's own view
(`coop/comms/chat_feed`): chat lines beside that player's own notices (a skin change, a connect
in progress), in two tiers, live with a fade and then retained as the history the bar reveals, the last hundred of each
tab.
Which lines retire into history is a class the pusher names, because no rule over the text could
tell "connecting to a host" from a line about someone else. A nickname's colour is resolved once
when the line is composed and frozen into it, so a two-hour-old message never repaints when its
slot is recycled (`coop/comms/chat_nick_color`). The last line from each peer floats above its
nameplate as a bubble that rides the nameplate's own visibility
(`coop/comms/chat_bubbles`). Shared-world actions a peer performs (an email deleted) are
announced as feed lines rendered locally from the lane that already carries the event, with the
actor's own nickname as the subject for everyone including the actor
(`coop/comms/peer_action_feed`). Chat is UTF-8 end to end, drawn in the game's own fonts.

A line may carry the game's own emoji as `:name:` shortcodes (a `:spin`, `:shake` or `:pulse` suffix animates
one) and the `[shake]` and `[rainbow]` text effects. They are drawn by the receiver and never travel as anything
but text: the emoji are drawn from the running game's own sheet through its brushes (`ue_wrap/chat/emoji_brush`),
none are bundled, and a game without the sheet shows the shortcodes as typed. The text is a
peer's, so `coop/comms/chat_rich` reads tags and emotes only in the first 160 bytes of a line and makes at most 48
segments, and the chat animates at most 96 characters a step, thirty steps a second, across its lines. A failed load
of the emoji table is tried again after a second, and after three attempts emoji stay off for the run. The bar offers
the emoji as a list after `:` and as a picker button beside the field; the picker stays open after a pick. An emoji
stands 1.6 times the text size among words and 2.5 times in a line of emoji alone, in the chat and in the bubble.

### Pings

A ping marks a spot for every player for four seconds (`coop/comms/ping`). The key is B by default (`ping.key`, set in
the game's Binds screen; empty turns it off) and pings on its press, which also reaches the game (`ui/ping_key`). It
does not ping while a surface of the mod or a screen of the game holds input, with the chat bar open, under a dialog of
the mod or the pause menu, in a window in the background or with no session; the log names which, when the reason
changes. The ping gives way: a voice key on the same key stays the voice key, and an event bound to it keeps the press
where the player may fire that event `[?]`.

The pinging peer traces its view ray from the camera to its first hit on the world, a prop or another player, leaving its
own body, what it holds and what it sits on out of the way; a miss pings nothing, and the map's invisible bounds
(`borders_C`) count as a miss. A client sends the point to the host (`PingAsk`). The host takes it only from a player
whose world is up, only for a point inside the wire's coordinate bound, one per player per 4.5 s, and sends `Ping` to
every client, the asker included, which is when the asker sees its own mark. The host's own ping goes the same way
without the judging, and each peer waits five seconds between its own pings. A player has one live mark: a new one replaces it, and it ends when it expires, when its
player leaves, on a world change or with the session. A mark across the floor under which a visited map lies is not
shown to a viewer on the other side of it `[?]`.

A live mark is drawn in the game's own widgets (`ui/ping_marks`): three ripples spreading from the spot in the player's
nickname colour (white when he set none), a dot and the distance in metres, the ripples shrinking with distance to a
floor. A spot out of view or behind the camera is an arrow at the screen's edge. The marks are drawn on the screen, so no
wall hides them, and they go under the pause menu `[?]`.

### Voice

Voice multiplexes over the session, with no second port. The shape is Simple Voice Chat's,
ported: mono at 48 kilohertz in twenty-millisecond Opus frames with in-band correction for a
few percent of loss, captured on the audio device's own callback, gated by push-to-talk on G by
default or by a level threshold, with a gain and a rolling-peak limiter
(`coop/voice/voice_capture`). A player on speakers can turn on `voice.echo_cancellation`, off by default: ahead of everything
else a filter then takes the game's own sound out of the microphone (`coop/voice/echo_canceller`), so the others do not hear
themselves back. Its reference is what the game plays, copied from the engine's master mix (`ue_wrap/engine/game_mix_tap`), so
nothing outside the game is listened to. The other voices are in that mix only with `voice.through_game` on, and with it off the
setting is closed. The filter learns the way from the speakers to the microphone whether or not a talk key is held, and adds 30
milliseconds `[?]`. Before the gain the noise suppressor takes the room out of the microphone
(`coop/voice/noise_suppressor`: RNNoise, a small recurrent network, and a gate on its voice probability; its weights are embedded in
the DLL), by the setting `voice.noise_suppression`, on by default. It adds 20 milliseconds, and the level threshold opens only on a frame
the network takes for a voice, so a key press does not open the microphone: `[V]` for made-up
clicks over pink noise (`noise_drill`, red `noise_drill_red=suppress`), `[?]` for a real keyboard. The network is not believed for its first 120
milliseconds, in which it takes any room for a voice. A voice key (talk, whisper, radio or mute) is taken at its press, and only when that press
is not typed into a text field, the game's or ours: an open screen with no focused field leaves the key to the voice
(`coop/voice/voice_keys`) `[V]`. Frames stream unreliable through the host, sequence-stamped
(`coop/voice/voice_chat`). On receive, each voice's jitter buffer delivers in-order frames at once
and sorts the rest, a small gap is concealed by the decoder and a large one resets it, a channel
prebuffers about a hundred milliseconds after silence (`coop/voice/voice_playback`). The decoded
voice then goes one of two ways, by the setting `voice.through_game` (a checkbox in Settings > Multiplayer: Voice chat,
on by default). On, the game's own audio plays it (`coop/voice/voice_engine_play`): one streaming
sound wave and one audio component per talk spurt, attached to the speaker's head, panned by the
engine, with our distance gain as the component's volume. The game's video camera records the
master mix, so with this on it records other players' voices `[?]`. Off, a playback callback of
ours mixes the voices to the output device chosen in Settings > Multiplayer: Voice chat, with the same distance gain
and a stereo pan of its own; the camera does not hear that. Both ways use one gain function
(`coop/voice/voice_gain`): linear distance attenuation and a vertical fade; with the walls rule on the fade by height is left out.
Within 1.5 metres the side a voice comes from fades out, its loudness does not. Whispering halves the radius. The listener is the camera, where the engine
hears the game's sounds from, and the speaker is the puppet's head; both are read at every tick a voice is heard. The voice range is the host's
setting (`voice.distance_cm`, in centimetres: `/set` or Settings > Multiplayer: Voice chat,
or the host's multivoid.ini); 0 is unlimited,
and a whisper stays local `[?]`. A peer is drawn as talking when a
frame of theirs decoded within the last quarter second; mute, disabled and whisper are presence
states relayed on change. A developer flag replaces the microphone with a test tone.

The player's own voice shows as a line in the lower left corner, above the vitals (`ui/voice_lines`): `You`, `You
(whisper)`, `You (radio)`, `Radio interference` while the radio key is held and nobody hears it,
`Your microphone is muted`, `No microphone` while a talk key is held and no microphone
opened, or `You are muted: nobody hears you` while a player the host has muted talks. Nothing shows with nobody connected, under the pause menu or while nothing is said. In push-to-talk a machine
with no microphone has no capture thread to read the key, so the game thread reads it (`coop/voice/voice_chat`).

The repeater toy records and plays a player's voice for everyone (`coop/voice/toy_voice_table` holds the rules, the host
decides). Only the player who presses is recorded, and only what their voice chat sends: a whisper stays quiet, a radio
line is kept as a normal voice. Anyone at the toy can play the recording. It is kept in memory on that player's own
computer until it is cleared, is at most 60 seconds, and is gone when they leave. Each computer keeps eight at most, the
oldest going first. The stream button has the toy say the player's voice as they speak. A guest's toy never opens the
game's own microphone, and a host with no guests has the game's toy unchanged, except that a toy still holding a
recording made with guests keeps play and clear for it. The toy's label and a hint say what it is
doing and why a press was refused. A player the host has muted cannot be played `[V]`, and cannot
record or stream `[?]`.

A player whose microphone did not open, or whose sound output did not (only the own-device path, with
`voice.through_game` off, can fail so), is told in the feed, each once per run of the game `[?]`.

A talk spurt opens on a speaker's first frame that is not silence and ends on 300 milliseconds of
silent frames, 300 milliseconds without a frame, the speaker's stop frame, the end or birth of the
speaker's puppet, or 60 seconds of sound. The first five frames of a spurt are held and appended
together (the hundred-millisecond prime). The engine never plays a sound again once it has culled
it at exactly zero volume, so the volume is never below 0.001 `[?]`. A speaker with no puppet is
heard in 2D at full gain, as before. The Players page's details set each other player's volume for you alone (`ui/pause_players/pause_players_details`), through the same setting as the rest.

Walls, floors and closed doors muffle a voice (`coop/voice/voice_walls`), by the host's rule `voice.walls`, on by default. Up to ten
times a second for each speaker heard, and for one speaker a tick at most, the straight line between the two heads is traced from both
ends on the Visibility channel. A clear line is an open voice whichever way either player faces. A blocked one costs about 8 decibels and everything over some 900 Hz for one wall or floor,
up to 20 decibels and 350 Hz for several, and less when there is a way around: points up to 2.5 metres beside, above and below the
obstacle are tried, and the shorter the detour through an open one the less is lost, so a doorway or a stairwell lets a voice through and a
small thing on the line hardly matters (`coop/voice/wall_paths`). The two bodies, what either player holds and what they drive are
no wall. The answer is eased over some 120 milliseconds. `[V]` for one wall and for a door shut and open
(`voice_engine_drill=walls` and `walls_probe`, a red each); several walls and a way around are `[?]`. A radio voice, and every
voice at an unlimited range but a whisper, passes through walls untouched `[?]`.

### The radio

A third push-to-talk key, the radio (`voice.radio_ptt_key`, H by default; empty turns it off; set in the game's Binds screen,
where the voice keys have rows under Multiplayer: Keys and a key Multivoid already uses is refused), sends the voice
marked as radio while the server rule `voice.radio_reach_all` is on, as it is by default (Settings > Multiplayer: Voice chat,
or `/set voice.radio_reach_all 0`). Every other player hears it at any distance (but not to or from the backrooms) and from no side, at the volume of the master and
per-player settings, through a radio's sound made at the listener (`coop/voice/radio_fx`): a band-pass of 350 Hz to 3.2 kHz,
heavy compression (6:1 over -24 dB) and a light saturation, a slight pitch warble, pink noise and a rare crackle under
it (about -30 dB, some 11 dB under a voice) whose gate closes in a silence, a short burst of static as a transmission starts and, about once in
three seconds of voice, a signal drop of 40 to 120 ms under a louder burst. A speaker is heard either by radio or by
proximity, never both at once: the newest frame's flag decides. Each other player heard over the radio right now has
a line `name (radio)` in the lower left corner of the screen, above the vitals (`ui/voice_lines`), and the radio
speaker's own last line reads `You (radio)`. Push-to-talk and whisper are untouched by it. On the engine path (`voice.through_game` on) a radio voice is a talk spurt of its own mode, fixed by its first
frame's flag: a 2D component with no puppet to attach to, whose samples go through the radio's sound on the game
thread before they are appended, one filter state per speaker (`coop/voice/voice_engine_play`); a frame of the other
mode ends the spurt and opens a new one. On the mixer path the audio callback runs the same filter. The filter
costs about 40 to 80 microseconds a frame for each speaker on the radio `[?]`.

On that path every voice's wave, radio and proximity, is in the game's `cl_master` sound class. A wave with no class gets
the engine's default, which the game all but silences indoors: a radio voice beside the base's bed read 0.4% of its level at
the KPP gate, and reads all of it in this class. The game's Master volume turns voices down too: the game sets it on its own
sound categories, so our gain is multiplied by it, down to the -60 dB floor above. Its Interface volume does not, as it would under `cl_ui`
`[V]` (`voice_engine_drill=radio_indoor`, reds `voice_class_off`, `voice_class_ui`, `voice_engine_gain_off`).
A proximity voice is not fed to the place's reverb. Under the game's outdoor one 6.5% of a voice at your side was left 80 to
250 ms after it stopped, and 0.2% is without the feed `[V]` (`voice_engine_drill=echo`, red `voice_reverb_on`).

With the rule off the key still opens the voice, and what it sends is a normal voice: it carries as far as the voice range,
with no radio sound, and `You` stands for `You (radio)`. The speaker stops marking its frames, and the host clears the mark
of a frame that still carries it, one it relays or one of its own (`coop/net/radio_relay`), so the rule holds for every
player whatever a client sends `[?]`.

While the host's game runs an event (its `activeEvents` count above zero, which refuses sleep and blocks a save) the
radios are jammed: the host drops a radio frame it is sent before it stores or relays it, and sends none of its own,
so nobody hears a radio. Push-to-talk and whisper pass, and so does a burst's stop marker. With the reach rule off no frame
is on the radio, so a jam stops nobody `[?]`. The count is the game's
own, read on the game thread at each place it can change: after `setEvent` (`coop/world/event_active_sync`), after
the SAT console's `scrape`, which zeroes it without `setEvent` (`coop/interactables/sat_console_sync`), at a world
change and when hosting starts (`coop/voice/jam`); the net thread reads the session's copy, and the log has one line at each end
of a jam. A client's own event count is not the host's, so the host tells its clients, at each end of a jam and to a joiner
at its world-ready (`RadioJam`) `[V]` (`voice_engine_drill=jam_notice`, red `voice_jam_tell_off`).

The radio does not cross between levels either: a player in the backrooms, or in one of the other two maps a clip leads to,
hears no radio, and no one hears theirs: two players there are each on a trip of their own and never meet. Each listener drops it for itself, ahead of the
jitter buffer, from its own visit and the speaker's last pose (`coop/voice/voice_chat`, `coop/player/level_visit`); a
burst's stop marker passes. `[V]` for a player in another level (`voice_engine_drill=radio_away`, red `voice_radio_away_off`).

A player who holds the radio key while the radios are jammed, or while in another level, hears static on its own voice
channel, through the radio's sound, and its own line reads `Radio interference` instead of `You (radio)`. What it sends
is still sent, and is dropped where it arrives. `[V]` for a client, in a jam (`jam_notice`) and in
another level (`radio_away`); for the host `[?]`.

While the server rule `voice.radio_walkie` is on, as it is by default, the radio needs two things in the world
(`coop/voice/walkie`): a walkie-talkie switched on, in the hand or the inventory, with a charge in its battery, and a radio tower that is neither broken nor
stolen. With both the player is on the air: the microphone opens as `voice.mode` says, by any held talk key in push-to-talk and by its
level in activation, and all of it goes over the radio until the walkie-talkie is switched off or the microphone muted. Without either, the radio key carries as a
normal voice, and another's radio is heard only as the voice it also is, near by. A speaker within 10 m is heard as that voice even
with both, so two who stand together do not talk through static (`voice_playback`, `HeardFlags`); and a jam takes the radio mark off
a frame and drops none, so an event silences the air and not the people beside you. A press of the key says which is missing, and a tower that breaks or is repaired is told to whoever has a walkie-talkie on.
Each game judges its own player's walkie-talkie, so a changed client can talk without one `[RD]`; the tower is the host's, and its
relay clears the radio mark of every frame while it is down. `coop/dev/walkie_drill` (`walkie_drill=1`, a host alone) judges the item, the switch and the tower;
`coop/dev/walkie_pair_drill` how a client hears a host who speaks through one.

While that rule is on, the way to the tower costs signal (`coop/voice/radio_signal`): nothing at the tower, all of it at the map's
fence whichever way it is walked to, by the part of the way to the fence on that side a player has covered. A listener's game takes the
worse of its own player's loss and the speaker's, from the places it has for both, so no message carries it. With the loss the static
grows, the crackle and the signal drops come oftener, and from about a third of the way out the voice sinks and sways, level with the static past halfway; at the fence and past it
only the static is left, and so it is in the backrooms (`coop/voice/radio_fx`; the selftest reads a tone against the static at four places). Where nine tenths are
lost a speaker within 30 m, not 10, is heard by the ear. A player on the air is told once when they get past the reach. The tower and
the fence are read from the world (`ue_wrap/devices/radio_tower`, `ue_wrap/world/border_fence`); a world without either has only
the static of a player at the tower.

A signal module on one of the three coordinate towers is a second way for the radio (`coop/items/signal_module`). It is an item of
ours from the shop, written into the item tables as the walkie-talkie is (`coop/items/item_tables`), and one of the game's wall signs,
`prop_wallsign_C`: a player holds it against a surface of the tower's top platform until the game's component sticks it there, a grab
takes it off, and the save, a joiner's snapshot and the stick lane carry it as any sign, so it has no message of its own. Each peer
reads about once a second which towers have one hung and are not broken. Beside such a tower 15 hundredths of the signal are lost, and
all of it 750 m away, each step outside the fence counted four times; a player takes the cheaper of that way and the radio tower's. With all
three the loss stays under 0.7 over 84 hundredths of the map, against 49 with none (the selftest counts them). The module adds nothing
while the radio tower is down. Its lamp is green while it works, and whoever carries a walkie-talkie is told when one starts or stops. `[V]`
`coop/dev/signal_module_drill`: hung, the tower broken and mended, below the platform, taken off; `pair` and `join` for a client's
reading, with a red arm for each.

The walkie-talkie is an item of ours (`coop/items/walkie_item`): seven rows of the game's `list_props`, one for each state it can be
in (`coop/items/walkie_rows`): on, off or open with a battery, the same with an accumulator, and empty. The shop's row in `list_store`
sells the first. They are written into the live tables at boot on every peer (`ue_wrap/engine/data_table::AddRow`, which proves the
table's hash layout first and writes nothing when it does not hold). All are the game's `prop_scubaTank_C`, a plain item whose record
keeps one number, here the battery's charge in percent. So the state is the item's name and the charge its own field, and saves,
drops, containers and the hand carry both as they carry any item. One of a save from before the batteries, a plain `prop_C`, gets a
full battery when its player first carries it.

The right button in the hand switches it on and off. The left button takes the battery out into the inventory with the charge it has
left, or puts in the most charged one the player carries; an accumulator goes to the game's own charger. Both work in a session only.
While it is on it spends 20 percent of a battery in a day of the game, and 60 while its player is heard, on the player's own machine,
which writes the charge a percent at a time. The player is told at 20 percent, at 5 and when it is flat and switches itself off. The
display shows a gauge, and looking at it shows the number. The meshes are `assets/paks/walkie.pak`; a game without that pak shows a scuba tank.
`coop/dev/walkie_battery_drill` (a host alone) counts the batteries through a change, with room for them and without, and runs one flat.

A player who is not in the world has no radio. In a map visited from it ([players.md](players.md), Another map) both ways carry nothing
but static: such a map lies under `level_visit::kVisitFloorZ`, where all of the signal is lost, a tower or a module read or not. A
nightmare lies above that floor, so there the item itself is kept out (`coop/items/walkie_behind`): the game puts down what the hand
holds as a dream begins, and the walkie-talkies in the inventory are taken out for its length and put back in their places with the same
charge and switch. Nothing else a player carries is touched. No save is written in a dream, and the profile a client sends its host counts
them in, so whoever leaves in the middle has them the next time. `[V]` `coop/dev/walkie_away_drill`: `on` a nightmare on a host alone,
`pair` a trip to another map ended by a death and a nightmare on a client, judged at both ends, with a red arm for each.


### What the radio plays by itself

While the server rule `voice.radio_haunts` is on, as it is by default, a walkie-talkie now and then plays what nobody is saying
(`coop/voice/radio_haunt`): an old phrase of another player's, a crackle, an answer, or a minute without any static. The host chooses
when and for whom, each by a clock of its own in the game's day (`coop/world/rare_roll`), never two within four minutes for one player,
and never in a dream, a bed or a visited map. What is chosen goes to the players it is for as `RadioHaunt`, and each machine makes the sound
itself from a seed (`haunt_sound`), into one voice channel after the players' (`voice_playback`, `kGhostSlot`).

For the old phrase each peer keeps the radio frames it heard, whole phrases of 0.8 to 4.4 seconds, in memory and nowhere else
(`echo_store`), and lets go of them after eighty minutes, at the end of the session, with a player who leaves, and when the rule is
turned off. The message names the phrase by its speaker and its first frame, and no sound is sent. A player's own setting `voice.no_echo` is told in `RadioState`, and
nobody keeps the phrases of one who set it, or of one whose `RadioState` has not come; a changed client can keep them all the same. The
speaker never hears their own.

`RadioState` also says whose walkie-talkie is switched on. `radio_peers::Of(slot)` answers for any player on any peer: known, on, the
tower works, and the loss from 0 to 1 where they stand.
`coop/dev/radio_haunt_drill` (`radio_haunt_drill=pair`, red `pair_red`) sends each of the four between two peers.

### The double

While the server rule `world.doubles` is on, as it is by default, a player may see a friend far off who is somewhere else
(`coop/player/far_double`). The host rolls for it by day, from the second day on, on a clock of the shape the game's own rare happenings
have: a roll every 100 to 200 minutes of the game's day, which the selftest runs over 6000 days and counts once in about four
(`far_double_watch`, `coop/world/rare_roll`). It rolls only while there is someone to show: two players awake in the common world and at least 80 m apart.
It is no event of the game's, so it jams no radio, stops no sleep and no save, and takes no other happening's turn.

`FarDouble` goes to the one player who will see it, and their machine finds the place: 55 to 95 m off, on dry level ground, a clear
line to it, outside the picture, at least 45 degrees off the way to the real friend and 60 m from them. The body is a puppet of this
machine's alone in the friend's skin, with no collision, no name and no slot. It goes at once when it was seen and is then out of the
picture or behind something, and after five to eight seconds of a look held on it; never before that while it is in the picture.
`FarDoubleReport` tells the host whether it was seen; when no place was found the host may ask again for twenty minutes.
`coop/dev/far_double_drill` (`far_double_drill=pair`, red `pair_red`).

### The mute

A mute silences one player for everyone. From that moment their chat lines and their voice reach nobody, the host
included; voice already on its way, some tens of milliseconds, still plays. The muted player is told, in their own
language, for how long and why. A line they still type is answered that it was not sent, and when the time runs out
or the mute is lifted they are told at once. Everyone's roster says the player is muted on this server, and their card
on the Players page reads so.

A host, or a friend who holds `multivoid.mute`, can also mute from the Players page: the check **Mute for everyone** under
**Mute for me** opens a window for the reason and the length, and unticking it lifts the mute ([ui.md](ui.md)).

Two commands run it, for the host and for a friend who holds `multivoid.mute`.
`/mute <who> [duration] [reason...]` takes a name, a number or a player id; a full 32-character id reaches a player who
is away, which a friend may do only with `multivoid.mute.offline` and only for a player the host has seen. With no
duration, or `forever`, the mute holds until someone lifts it. `/unmute <who>` lifts one by name or part of it, number
or the first 8 characters of the id, whether the player is here or away; a name somebody here has now means that player
alone, so one who left with the same name is lifted by id. A word that names several muted players lifts
none, and `/unmute` alone lists who is muted. Nobody can mute or unmute themselves, the host cannot be muted, and
`multivoid.mute.exempt` protects a player from a friend. A friend cannot lift, replace or shorten a mute the host made,
and cannot mute a moderator ([moderation.md](moderation.md#roster-and-moderation)) (`coop/commands/mute_commands`).

The mute is the host's. It is kept in the hosted server's folder as `mutes.json`, by the player's proved id and with
its end, so leaving and joining again does not lift it and it survives a restart of the host
(`coop/moderation/mute_list`). If that file cannot be read, it mutes nobody and the host does not rewrite it. Then, and
when writing the file fails, `/mute` and `/unmute` say that what they did holds for this session only.

Both gates are on the host and ask the store each time (`coop/moderation/mute`). A muted client's chat line is
refused after the rate check and before the text is read, so it enters no record. The net thread drops a muted
speaker's voice frames before they are stored or relayed; a burst's stop marker, a frame with no audio, passes, so
that a receiver ends a burst it began.
With nobody muted the voice gate costs one atomic load a frame. While anybody is muted, a seat whose player id is
not proved is refused by both gates.

The roster flag and the notice follow the store at the events: a mute or a lift, the muted player's Join and their
world coming up, and the earliest end of a mute, which the host's tick compares with the clock.

A new name is text too. While a player is muted the host keeps the newest name they ask for and gives it out when the
mute ends; they are told so when the name begins to wait. A joiner meanwhile sees the name the others see, and a muted
player who leaves and joins again is named as their Join asks. `[V]` the late arm of `rename_drill`: a player who
joined during the mute read the old name, and the new one after it. A slot with no proved id is refused a new name while
anybody is muted. `[?]`

The mute covers chat, voice and a new name asked for during it, and nothing else. It does not stop commands, pings, a
prop's name tag, a painting's name, the name a player joins with, the reason typed into a moderation command, or text
the game itself keeps in the world (signal names, desk and database entries). It is by player id: a player who makes a
new identity is a new player, and the tool against that is a ban.

## Who owns what

| State | Owner | Shape |
|---|---|---|
| a chat line | the host | a client's line is an intent; the host decides who hears it, and records it when everyone does |
| the chat's channel table | the host | from `chat.json` in the server's folder; sent to all, applied by the host |
| a mute | the host | a record by player id with its end, in the server's folder; the roster row carries the flag |
| a ping | the host | a client's ping is an ask; the host judges it and sends it to all |
| the feed | each peer | its own view, two tiers |
| a voice frame | the speaker | an unreliable stream through the host |
| a frame's radio flag | the speaker | the radio key held, while the reach rule is on; the host clears it while the rule is off, and drops a frame that carries it while its game runs an event |
| the radio's reach | the host | a server rule, `voice.radio_reach_all`, sent to all |
| the radios' jam | the host | its game's own event count, read at each edge; the clients are told which side of zero it stands on |
| the radio between levels | each listener | dropped from its own visit and the speaker's pose; no message carries it |
| a radio voice's loss on its way | each listener | from the places it has for itself and the speaker, the tower and the fence; no message carries it |
| whose walkie-talkie is on, and who forbids their old phrases | each player | an edge, relayed and replayed to a joiner |
| what the radio plays by itself | the host | its choice, sent to the players it is for |
| voice presence | each peer | state edges, relayed and replayed to a joiner |
| a repeater toy's voice entry | the host | who holds the toy and how; sent to all on each change and to a joiner |
| a toy's recording | its speaker | in memory on their machine; never written or sent except while it plays |

## Wire messages

| Kind | Direction | Carries |
|---|---|---|
| `ChatMessage` | a client to the host | the typed line and its channel, as an intent |
| `ChatSpeaker`, `ChatLine` | the host to who hears it | who the following line is from; the line with its channel, and its sequence unless it is nearby |
| `ChatChannels` | the host to a client | the channel table whole |
| `ChatAnswer` | the host to one client | why a line was not taken, or that nobody near heard it, with the metres |
| `PingAsk` | a client to the host | the point its view ray hit |
| `Ping` | the host to all | the pinging player's slot and the point |
| `VoiceFrame` (stream) | the speaker, relayed by the host | one twenty-millisecond frame, sequenced; its flags are whisper, stop, radio and toy |
| `ToyVoiceAsk` | a client to the host | a press of a repeater toy's voice button, or the speaker's word about its recording |
| `ToyVoiceState` | the host to all, or to one | a toy's voice entry: its mode, speaker, streamer, length, and why a press was refused |
| `VoiceState` | each peer, relayed | muted, disabled, whispering |
| `RadioJam` | the host to its clients | whether the radios are jammed |
| `RadioState` | each peer, relayed | the walkie-talkie is on; the old phrases are allowed |
| `RadioHaunt` | the host to one client | which of the four, the seed of its sound, the phrase |
| `MuteNotice` | the host to one client | their own mute: muted, a line refused, lifted, or a new name held; the seconds left and the reason |

## Late join

The joiner receives the host's channel table and then the lobby's record one line per message at
its ready edge; nearby lines are in no record, so a joiner gets none of them. The history lands retained
rather than replayed across the screen: the feed is clear on arrival and the history is there
under T. Live chat toward a slot starts only after its seed has been sent, so the history arrives
before anything said after it. A client knows each line by its number and shows it once, so a seed
sent again adds nothing. Voice presence states are replayed, and so is every player's `RadioState`. What the radio plays by itself is a
moment and is not. The radios' jam is enforced on the host, whose count is the
game's own, so a joiner's radio is dropped like anyone's while an event runs, and a host that starts hosting during an
event reads its count at its first tick (`coop/voice/jam`). The joiner is told whether the radios are jammed as it reaches
its world, and hears no radio before that. Its level is known from its first pose.
The reach rule reaches a joiner in the settings snapshot, by key, and a host's saved value is applied when its session starts;
before a joiner's row has come the host still applies the rule to what it relays `[?]`.
A ping is transient: a joiner gets none of the live ones. A muted player who joins is refused from their first line and
frame and told when their world is up; everyone else who joins reads the mute in the first roster rows.
A joiner gets the repeater toys' entries as their world is ready: it can play a held recording, and hears the rest of a
stream `[V]` or of a play `[?]` that runs as they arrive.

## Known limits

| Limit | Evidence |
|---|---|
| What a wall is made of does not matter: glass and concrete muffle alike | `[V]` `coop/voice/wall_paths` |
| A trash clump another client carries may count as a small thing in the way: only the host knows whose hand it is in | `[?]` `coop/voice/voice_places` |
| A detour longer than one bend is not looked for: a voice two corners away is heard through the walls | `[V]` `coop/voice/wall_paths` |
| The voice goes to the game's output with the setting on: the output device picker applies only with it off | `[V]` `coop/voice/voice_playback` |
| No automatic gain: the manual gain is what ships | `[V]` `coop/voice/voice_capture` |
| Echo cancellation takes out only what the game plays: the sound of another program stays in the microphone | `[?]` `ue_wrap/engine/game_mix_tap` |
| Another person's voice in the room is a voice to the noise suppressor, and stays | `[?]` `coop/voice/noise_suppressor` |
| A peer's own notices in the feed are that peer's alone; only the chat subsequence is identical across peers | `[V]` `coop/comms/chat_feed` |
| A radio speaker is heard by radio or by proximity, never both at once; the newest frame's flag decides | `[V]` `coop/voice/voice_engine_play` |
| While `voice.radio_reach_all` is on, the radio ignores `voice.distance_cm` and plays at the master and per-player volumes; a muted player stays at the volume floor | `[?]` `coop/voice/voice_engine_play` |
| When every other player is in another level, the radio line still reads `You (radio)` | `[?]` `coop/voice/voice_chat` |
| The game's default input table binds no H | `[?]` the game's DefaultInput.ini |
| A mute is by player id: a player with a new identity is not muted; a ban is the tool against that | `[V]` `coop/moderation/mute_list` |
| A mute stops chat and voice only, not commands, pings, names or text the game keeps in the world | `[V]` `coop/moderation/mute` |

## Code map

| Concept | Files |
|---|---|
| chat | `coop/comms/chat_sync`, `coop/comms/chat_log`, `coop/comms/chat_channels`, `coop/comms/chat_channels_file`, `coop/server_profile/chat_choice`, `coop/comms/chat_table`, `coop/comms/chat_circle`, `coop/comms/chat_resolve`, `coop/comms/chat_words`, `coop/comms/chat_tabs`, `coop/comms/chat_feed`, `coop/comms/chat_bubbles`, `coop/comms/chat_nick_color`, `coop/comms/peer_action_feed`, `ui/mod_settings/mod_settings_chat`, `coop/comms/chat_rich`, `ui/chat/chat_lines`, `ui/chat/chat_bar`, `ui/chat/chat_bar_label`, `ui/chat/chat_tab_strip`, `ui/chat/chat_suggest`, `ui/chat/chat_emoji_grid`, `ui/chat/chat_editor`, `ui/chat_line`, `ue_wrap/chat/emoji_brush`, `ui/nameplate_bubble` |
| voice | `coop/voice/voice_chat`, `coop/voice/voice_capture`, `coop/voice/voice_keys`, `coop/voice/voice_playback`, `coop/voice/voice_places`, `coop/voice/voice_channel`, `coop/voice/voice_gain`, `coop/voice/noise_suppressor`, `coop/voice/echo_canceller`, `coop/voice/voice_walls`, `coop/voice/wall_paths`, `coop/voice/voice_engine_play`, `coop/voice/radio_fx`, `coop/voice/radio_signal`, `coop/voice/jam`, `coop/voice/toy_voice_table`, `coop/voice/toy_voice_host`, `coop/voice/toy_voice_client`, `coop/voice/toy_voice_words`, `coop/net/radio_relay`, `ue_wrap/engine/engine_audio_stream`, `ue_wrap/engine/game_mix_tap`, `ui/voice_lines`, `third_party/opus`, `third_party/miniaudio`, `third_party/rnnoise` |
| mute | `coop/moderation/mute`, `coop/moderation/mute_list`, `coop/comms/mute_notice`, `coop/commands/mute_commands` |
| pings | `coop/comms/ping`, `ui/ping_marks`, `ui/ping_key`, `coop/input/key_token` |
| text | `coop/text/utf8_codec`, `coop/text/repertoire`, `coop/text/drawn_set` |
| tests | the `chatdrill` scenario (arms `history`, `seed` and `i18n`, each with a must-fail injection, `circle`, with two `[?]`, `words`, with one `[?]`, and `tabs`, with one `[?]`); the voice lines drill (`coop/dev/voice_lines_drill`, two players, red included); the voice key drill (`coop/dev/voice_key_drill`, two players, a red `[?]`); the echo drill (`coop/dev/echo_drill`, two players, red included); the toy voice drill (`coop/dev/toy_voice_drill`, three players, red included); the ping drill (`coop/dev/ping_drill`, two players, a red per piece) and its frame measure (`coop/dev/ping_perf`) |

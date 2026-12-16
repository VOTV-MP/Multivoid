# Voice and chat

## Purpose

Text chat, pings and proximity voice: who commits a chat line and why it is the host, what a
joiner gets of the conversation it missed, the bubbles and the feed, a player's ping of a point,
and how voice rides the same connection as everything else.

## How it works

### Chat

T opens the bar; Enter sends; Escape closes without sending and falls through to the game. A
client's line reaches the host as an intent, the host commits it to the lobby's record with a
monotone sequence number and broadcasts a speaker line and the text to every ready client, the
origin included (`coop/comms/chat_sync`, `coop/comms/chat_log`). The host authors chat rather
than relaying it because of a threading fact: a relay fires on the net thread as the packet
arrives, before the inbox drains on the game thread, so there is no point on a relay path where
an order exists; the commit and the broadcast have to be one act, at one authority, on one
thread.

The record is the lobby's chat and is identical for everyone. The feed is each peer's own view
(`coop/comms/chat_feed`): chat lines beside that player's own notices (a skin change, a connect
in progress), in two tiers, live with a fade and then retained as the history the bar reveals.
Which lines retire into history is a class the pusher names, because no rule over the text could
tell "connecting to a host" from a line about someone else. A nickname's colour is resolved once
when the line is composed and frozen into it, so a two-hour-old message never repaints when its
slot is recycled (`coop/comms/chat_nick_color`). The last line from each peer floats above its
nameplate as a bubble that rides the nameplate's own visibility
(`coop/comms/chat_bubbles`). Shared-world actions a peer performs (an email deleted) are
announced as feed lines rendered locally from the lane that already carries the event, with the
actor's own nickname as the subject for everyone including the actor
(`coop/comms/peer_action_feed`). Chat is UTF-8 end to end, with the overlay's own fonts.

A line may carry the game's own emoji as `:name:` shortcodes (a `:spin`, `:shake` or `:pulse` suffix animates
one) and the `[shake]` and `[rainbow]` text effects. They are drawn by the receiver and never travel as anything
but text: the emoji are read out of the running game into one texture at run time (`ue_wrap/chat/emoji_sheet`,
`ui/chat_emotes`), none are bundled, and a game without the sheet shows the shortcodes as typed. The text is a
peer's, so `coop/comms/chat_rich` reads tags and emotes only in the first 160 bytes of a line and makes at most 24
segments, and the view animates at most 96 characters per frame across the feed. A failed atlas load is tried again
on a doubling wait and ends off after five attempts. The bar offers the emoji as a list after `:` and as a picker
button beside the field.

### Pings

A tap of Alt alone pings the point the player looks at: Alt down and up within a quarter second,
with no other key or click between, so the game's held-Alt actions never ping. The `ping.key`
row picks `alt`, `middle` (the middle mouse button), `off`, or any key or side mouse button
(a letter, a digit or a virtual-key number); on any key but Alt its press pings. F1 >
Interface > Ping binds it by pressing it (`ui/ping_key_pane`): a key the game binds or one of
Multivoid's own is refused, as an event bind is (`coop/input/game_key_use`,
`ui/overlay_hotkeys`), and the row takes the new key at once. The key is watched on the game
window's messages after the overlay has passed them on, never swallowed, and asks nothing while
the player types: in the chat or another of our text fields, or in a game screen that owns the
key (`coop/input/input_owner`). The ping traces the
view ray from the camera, with no range limit, to its first hit on the world, a prop or another
player; a miss pings nothing and spends no cooldown. The map's invisible bounds (`borders_C`, a
ceiling some 800 m up) count as a miss, so a tap at the sky pings nothing. `[V]` (the `ping_key`
drill)

A client asks the host (`PingAsk`); the host takes one per player per 4.5 s and sends `Ping` to
every client, and runs its own pings the same way. Every peer says "*name* has pinged a
location." in the feed (a peer action line, shown whatever the peer-actions toggle says) and
draws three ripples spreading from the point in the pinger's nickname colour, with a dot and the
distance, for four seconds. The ripples draw over the world, so no wall hides them, and shrink
with distance to a floor; a ping off screen or behind the camera shows as an arrow at the
screen's edge. The pinging peer waits five seconds before its next. `[V]` (the `ping` drill)

### Voice

Voice multiplexes over the session, with no second port. The shape is Simple Voice Chat's,
ported: mono at 48 kilohertz in twenty-millisecond Opus frames with in-band correction for a
few percent of loss, captured on the audio device's own callback, gated by push-to-talk on G by
default or by a level threshold, with a gain and a rolling-peak limiter
(`coop/voice/voice_capture`). Frames stream unreliable through the host, sequence-stamped
(`coop/voice/voice_chat`). On receive, a per-slot jitter buffer delivers in-order frames at once
and sorts the rest, a small gap is concealed by the decoder and a large one resets it, a channel
prebuffers about a hundred milliseconds after silence (`coop/voice/voice_playback`). The decoded
voice then goes one of two ways, by the setting `voice.through_game` (a checkbox in the voice panel,
on by default). On, the game's own audio plays it (`coop/voice/voice_engine_play`): one streaming
sound wave and one audio component per talk spurt, attached to the speaker's head, panned by the
engine, with our distance gain as the component's volume. The game's video camera records the
master mix, so with this on it records other players' voices `[?]`. Off, a playback callback of
ours mixes the slots to the output device chosen in the voice panel, with the same distance gain
and a stereo pan of its own; the camera does not hear that. Both ways use one gain function
(`coop/voice/voice_gain`): linear distance attenuation and a vertical fade. Whispering halves the radius. The voice range is the host's
setting (`voice.distance_cm`, in centimetres: `/set` or F1's Administration > Server settings,
or the host's multivoid.ini); 0 is unlimited,
and a whisper stays local `[?]`. A peer is drawn as talking when a
frame of theirs decoded within the last quarter second; mute, disabled and whisper are presence
states relayed on change. A developer flag replaces the microphone with a test tone.

A talk spurt opens on a speaker's first frame that is not silence and ends on 300 milliseconds of
silent frames, 300 milliseconds without a frame, the speaker's stop frame, the end or birth of the
speaker's puppet, or 60 seconds of sound. The first five frames of a spurt are held and appended
together (the hundred-millisecond prime). The engine never plays a sound again once it has culled
it at exactly zero volume, so the volume is never below 0.001 `[?]`. A speaker with no puppet is
heard in 2D at full gain, as before. The voice panel's Players pane sets each other player's volume
for you alone (`ui/voice_panel_players`), through the same setting the scoreboard's mic icon opens.

## Who owns what

| State | Owner | Shape |
|---|---|---|
| a chat line | the host's record | a client's line is an intent; the host commits and broadcasts |
| a ping | the host | a client's ping is an ask; the host takes it and sends it to all |
| the feed | each peer | its own view, two tiers |
| a voice frame | the speaker | an unreliable stream through the host |
| voice presence | each peer | state edges, relayed and replayed to a joiner |

## Wire messages

| Kind | Direction | Carries |
|---|---|---|
| `ChatMessage` | a client to the host | the typed line, as an intent |
| `ChatSpeaker`, `ChatLine` | the host to all | who the following line is from; the committed line with its sequence |
| `PingAsk` | a client to the host | the point its ping hit |
| `Ping` | the host to all | the pinging player's slot and the point |
| `VoiceFrame` (stream) | the speaker, relayed by the host | one twenty-millisecond frame, sequenced |
| `VoiceState` | each peer, relayed | muted, disabled, whispering |

## Late join

The joiner receives the lobby's record one line per message at its ready edge, landing retained
rather than replayed across the screen: the feed is clear on arrival and the history is there
under T. Live chat toward a slot starts only after its seed has been sent, and the applied range
is contiguous so a seed can never be discarded as old. Voice presence states are replayed. A
ping is transient: a joiner gets none.

## Known limits

| Limit | Evidence |
|---|---|
| Walls do not muffle voice; attenuation is distance and height only | `[V]` `coop/voice/voice_gain` |
| The voice goes to the game's output with the setting on: the output device picker applies only with it off | `[V]` `ui/voice_panel` |
| No noise suppression or automatic gain; the level threshold and the manual gain are what ships | `[V]` `coop/voice/voice_capture` |
| A peer's own notices in the feed are that peer's alone; only the chat subsequence is identical across peers | `[V]` `coop/comms/chat_feed` |

## Code map

| Concept | Files |
|---|---|
| chat | `coop/comms/chat_sync`, `coop/comms/chat_log`, `coop/comms/chat_feed`, `coop/comms/chat_bubbles`, `coop/comms/chat_nick_color`, `coop/comms/peer_action_feed`, `coop/comms/chat_rich`, `ui/chat_input`, `ui/chat_view`, `ui/chat_emotes`, `ui/chat_emoji_popup`, `ui/chat_emoji_picker`, `ue_wrap/chat/emoji_sheet`, `ui/hud` |
| voice | `coop/voice/voice_chat`, `coop/voice/voice_capture`, `coop/voice/voice_playback`, `coop/voice/voice_gain`, `coop/voice/voice_engine_play`, `ue_wrap/engine/engine_audio_stream`, `ui/voice_panel`, `ui/voice_panel_players`, `ui/voice_icons`, `third_party/opus`, `third_party/miniaudio` |
| pings | `coop/comms/ping`, `ui/ping_view`, `ui/ping_key_pane`, `ui/key_name`, `coop/comms/peer_action_feed` |
| text | `coop/text/utf8_codec`, `coop/text/repertoire` |
| tests | the `chathistory` and `chatseed` scenarios, each with a must-fail injection; the `ping` drill (`coop/dev/ping_drill`, red `ping_broadcast_off`); the `ping_key` drill (`coop/dev/ping_key_drill`: Alt and the middle button posted to the game window, the ray, the cooldown, the sky, the host's refusals, a key bound through the F1 page, no ask while the chat is open, screenshots; red `ping_key_drill_red`); `coop/dev/ping_perf` (load for the perf probe's `ping` and `pingDraw` buckets) |

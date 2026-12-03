# Voice and chat

## Purpose

Text chat and proximity voice: who commits a chat line and why it is the host, what a joiner
gets of the conversation it missed, the bubbles and the feed, and how voice rides the same
connection as everything else.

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

### Voice

Voice multiplexes over the session, with no second port. The shape is Simple Voice Chat's,
ported: mono at 48 kilohertz in twenty-millisecond Opus frames with in-band correction for a
few percent of loss, captured on the audio device's own callback, gated by push-to-talk on G by
default or by a level threshold, with a gain and a rolling-peak limiter
(`coop/voice/voice_capture`). Frames stream unreliable through the host, sequence-stamped
(`coop/voice/voice_chat`). On receive, a per-slot jitter buffer delivers in-order frames at once
and sorts the rest, a small gap is concealed by the decoder and a large one resets it, a channel
prebuffers about a hundred milliseconds after silence, and a playback callback mixes the slots
with linear distance attenuation, a vertical fade and a stereo pan
(`coop/voice/voice_playback`). Whispering halves the radius. The voice range is the host's
setting (`voice.distance_cm`, in centimetres: `/set` or F1's Administration > Server settings,
or the host's multivoid.ini); 0 is unlimited,
and a whisper stays local `[?]`. A peer is drawn as talking when a
frame of theirs decoded within the last quarter second; mute, disabled and whisper are presence
states relayed on change. A developer flag replaces the microphone with a test tone.

### The radio

A third push-to-talk key, the radio (`voice.radio_ptt_key`, H by default, which no game control uses; set in the V
panel, where the key's button takes the next key pressed, or Off), sends the voice marked as radio. Every other player
hears it at any distance and from no side, at 0.8 of a voice beside them, through a radio's sound made at the
listener (`coop/voice/radio_fx`): a band-pass of 350 Hz to 3.2 kHz, heavy compression (6:1 over -24 dB) and a light
saturation, a slight pitch warble, pink noise and a rare crackle under it (about -30 dB) whose gate closes in a
silence, a short burst of static as a transmission starts and, about once in six seconds of voice, a signal drop of
40 to 120 ms under a louder burst. The mixer runs it only for a channel whose frames come over the radio, so the
same player's proximity voice is never touched (`coop/voice/voice_playback`). Each other player heard over the radio right now is listed down the left edge of the screen, an amber sounding speaker beside the name (`ui/hud`). While the host's game runs an event (its
`activeEvents` count above zero, what refuses sleep and blocks a save) the radios are jammed: the host tells every
player (`RadioJam`, on change and to a joiner), a player's radio key sends nothing, plays it a louder static alone and shows it a red cross and "Radio Interference" at the head of the radio list,
and the host's session drops a radio frame it is sent before storing or relaying it (`coop/voice/voice_chat`,
`coop/net/session_voice`). Push-to-talk and whisper are untouched by either. `[V]` (three peers, a client's test tone
on the radio key: the host and the second client heard it as radio frames; with the host's jam forced, the client got
the jam, its key played the static and no radio frame reached anyone; by hand on the rig, the jam's static was heard
by the presser alone and push-to-talk had none.)

## The mic repeater

A mic repeater (`prop_micRepeater_C`) records the microphone into a capturable wave (action 5), plays it from the
repeater (action 8), clears it (action 11) and streams the microphone live through it (action 13), all as its user's own
audio. It is carried on the voice instead (`coop/voice/repeater_voice`): while a player records, its own outgoing voice
frames are the clip, sent as they go (`RepeaterFrame`, a client's through the host), and the record's start clears every
peer's clip (`RepeaterCue`). A play is a cue too: every peer without its own recording on that repeater plays the clip
from the repeater through one of four repeater channels of the mixer, at the voice's range and pan; the presser's own
recording plays natively. While a player streams, every other peer also hears that player's voice from the repeater.
Limits: a frame exists only while the voice transmits (the key held, or above the activation level), so a clip holds
what the voice sent, not every sound the microphone heard; a joiner has no clip recorded before it came. `[V]`
(on the fork's build, a fork-only probe, the test tone in activation mode): slot 1's six-second recording kept 300 frames
there and on the host; the host's play played all 300 on both; slot 1's stream played 297 frames from the repeater on
the host.

## Who owns what

| State | Owner | Shape |
|---|---|---|
| a chat line | the host's record | a client's line is an intent; the host commits and broadcasts |
| the feed | each peer | its own view, two tiers |
| a voice frame | the speaker | an unreliable stream through the host |
| voice presence | each peer | state edges, relayed and replayed to a joiner |

## Wire messages

| Kind | Direction | Carries |
|---|---|---|
| `ChatMessage` | a client to the host | the typed line, as an intent |
| `ChatSpeaker`, `ChatLine` | the host to all | who the following line is from; the committed line with its sequence |
| `VoiceFrame` (stream) | the speaker, relayed by the host | one twenty-millisecond frame, sequenced |
| `VoiceState` | each peer, relayed | muted, disabled, whispering |
| `RadioJam` | the host to all | the radios jammed (an event runs) or clear |
| `RepeaterCue` | a client to the host, the host to all | a mic repeater's recording start, play, clear, stream start or end |
| `RepeaterFrame` | a client to the host, the host to all | a frame of a mic repeater's recording |

## Late join

The joiner receives the lobby's record one line per message at its ready edge, landing retained
rather than replayed across the screen: the feed is clear on arrival and the history is there
under T. Live chat toward a slot starts only after its seed has been sent, and the applied range
is contiguous so a seed can never be discarded as old. Voice presence states are replayed.

## Known limits

| Limit | Evidence |
|---|---|
| Walls do not muffle voice; attenuation is distance and height only | `[V]` `coop/voice/voice_playback` |
| No noise suppression or automatic gain; the level threshold and the manual gain are what ships | `[V]` `coop/voice/voice_capture` |
| A peer's own notices in the feed are that peer's alone; only the chat subsequence is identical across peers | `[V]` `coop/comms/chat_feed` |

## Code map

| Concept | Files |
|---|---|
| chat | `coop/comms/chat_sync`, `coop/comms/chat_log`, `coop/comms/chat_feed`, `coop/comms/chat_bubbles`, `coop/comms/chat_nick_color`, `coop/comms/peer_action_feed`, `ui/chat_input`, `ui/chat_view`, `ui/hud` |
| voice | `coop/voice/voice_chat`, `coop/voice/voice_capture`, `coop/voice/voice_playback`, `ui/voice_panel`, `ui/voice_icons`, `third_party/opus`, `third_party/miniaudio` |
| text | `coop/text/utf8_codec`, `coop/text/repertoire` |
| tests | the `chathistory` and `chatseed` scenarios, each with a must-fail injection |

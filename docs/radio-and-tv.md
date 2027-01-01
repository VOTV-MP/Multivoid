# Radios and TVs

A placed radio or TV, and the ATV's radio, play the host's track on every peer. The identity, birth and drop of the props
themselves are on [props.md](props.md).

## How it works

A placed radio or TV (`coop/world/media_device_sync`) plays through each peer's own media player and picks its own
next track, so the host's state stands: a client's copy is moved to its track, time and play state, and a client with
the device's interface open sends what its player changed. A track crosses as a hash of its catalog link and opens only
from the peer's own catalog. A TV also carries its channel, volume, brightness and squeeze, and its track waits for its
cord. The ATV's radio is one of them, a child actor named by the ATV's key (`atv:<key>`). Run on two peers
(`harness/autotest/autotest_media.cpp`, the `media_device_drill` row: radio, tv, atv and join).

`[V]` Run on two peers (the same row's `missing` arm). An edit naming a track the host cannot open is answered to that
client alone with the host's own state, marked by the payload's `refused` field: the client's copy goes back, to the host's
track or to none, and its player reads "The host does not have that track." A copy closes what it plays when the host's
device has no track, or one this peer cannot open. A copy silent for the second reason says why to a player within 12 m
who lacks the track. On a silent copy a change of the mode names the host's track and play state, so the host's device
keeps playing what it played.

`[?]` Built, not yet run. A marked state that answers no edit of this client is taken as a state and says nothing. An edit
that does not stand (its track has not opened on the host within about six seconds, or another client's edit came after it)
is answered with the host's state unmarked, and no line. The silent copy's line is also said with the device's window open,
and its other reason is that Custom Content is off in this game; it is said once while the copy stays silent, and again
after the copy has played or when the reason changes. A silent TV's channel and picture are changed as its mode is.

`[?]` A TV set to a security camera shows it on every peer, and a player who joins is told it. The camera crosses as the
key the camera lane has for it ([laptop-cameras.md](laptop-cameras.md)), and each peer binds its own camera of that key
by the interface's own two calls, once: again only when the host's camera or this TV's own binding changes. A key that
names no camera here leaves the screen as it is, the rest of the TV's state is applied, and the camera is tried again at
the next poll. A player's change that is not of the screen carries the camera this player last asked for while the answer
is awaited, and the host's after that. A bound camera that has no key is sent as the camera last sent for that TV. The
host moves its screen for a player's change only when the camera in it is not the one it last sent, so a change of the
volume neither puts out a camera that has no key nor brings back an earlier one; a player whose pick the host cannot show
is sent the host's state. A camera picked while the TV is opening a track is asked of the host too.

## Wire messages

| Kind | Direction | Carries |
|---|---|---|
| `MediaDeviceState` | the host to all; a client to the host | a placed radio's or TV's track hash, time, play state and mode, a TV's channel, picture and the key of the camera on its screen (empty for none); what a client's interface changed; `refused`, set by the host alone on its answer to a refused edit |

## Known limits

| Limit | Evidence |
|---|---|
| A radio or TV plays only on a peer whose own catalog holds the track and whose Custom Content rule is on, and is silent elsewhere | `[V]` `coop/world/media_device_sync`: a track is a hash, so no peer can make another open an address |
| The game binds a TV to a camera by its name, so a peer with two cameras of one name may show the other one; the mod's log says it | `[?]` `coop/world/media_device_sync`, `MoveScreen` |
| A camera draws into one picture: a TV set to the camera the laptop shows takes the picture from the laptop until the next pick there, as in the game, now also when another player sets the TV | `[?]` the game's own `bindCamera` and `setCam` |
| A camera that never gets a key, picked on the host's TV, shows there alone: the other players' TV keeps the camera before it | `[?]` `coop/world/media_device_sync`, `PollHost` |
| A player who puts camera after camera on a TV, more than eight at once or four a second, comes back to the camera the host's TV shows | `[?]` `coop/world/media_device_sync`, `kCameraBudget` |
| A file track is matched by its file name under `radio/` or `tv/`, not by its content: two different files of one name count as one track | `[V]` `ue_wrap/world/media_device`, `TrackId` |

## Code map

| Concept | Files |
|---|---|
| a placed radio or TV | `coop/world/media_device_sync`, `ue_wrap/world/media_device` |

The red arm of the camera on a TV is the row `tv_camera_off`, the host's; the drill `laptop_camera_drill`
([laptop-cameras.md](laptop-cameras.md)) runs it `[?]`.

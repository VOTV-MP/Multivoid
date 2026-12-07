# Radios and TVs

A placed radio or TV, and the ATV's radio, play the host's track on every peer. The identity, birth and drop of the props
themselves are on [props.md](props.md).

## How it works

A placed radio or TV (`coop/world/media_device_sync`) plays through each peer's own media player and picks its own
next track, so the host's state stands: a client's copy is moved to its track, time and play state, and a client with
the device's interface open sends what its player changed. A track crosses as a hash of its catalog link and opens only
from the peer's own catalog. A TV also carries its channel, volume, brightness and squeeze, and its track waits for its
cord. The ATV's radio is one of them, a child actor named by the ATV's key (`atv:<key>`). `[?]` built to the design, not
yet run (`harness/autotest/autotest_media.cpp`, the `media_device_drill` row: radio, tv, atv and join, two reds).

## Wire messages

| Kind | Direction | Carries |
|---|---|---|
| `MediaDeviceState` | the host to all; a client to the host | a placed radio's or TV's track hash, time, play state and mode, a TV's channel and picture; what a client's interface changed |

## Known limits

| Limit | Evidence |
|---|---|
| A radio or TV plays only on a peer whose own catalog holds the track and whose Custom Content rule is on, and is silent elsewhere; a TV showing a security camera is not this lane's | `[V]` `coop/world/media_device_sync`: a track is a hash, so no peer can make another open an address |

## Code map

| Concept | Files |
|---|---|
| a placed radio or TV | `coop/world/media_device_sync`, `ue_wrap/world/media_device` |

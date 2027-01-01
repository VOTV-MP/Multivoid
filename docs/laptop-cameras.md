# The cameras of the base's laptop

## Purpose

The base's laptop and the portable PCs list the security cameras. The camera picked last there has a green light, and a
camera can be turned, zoomed and renamed from there. This page is about what the other players see of it. A camera's
use, its lamp and the PC itself are on [devices.md](devices.md) and [base-computer.md](base-computer.md).

## What a player gets

The camera picked last on the laptop is green for everybody, and stays so when a player joins or when a kerfur's camera
takes another id `[?]`. Closing the laptop leaves the light on, as in the game. A drone picked there is no camera, so the
camera lit before stays lit. The laptop's page and picture stay each player's own.

A camera that was just placed can be picked, turned and renamed at once: what was done is kept until the camera has its
key, and is told then `[?]`. A player who joins also sees a kerfur camera on or off as the host has it, and its lamp
`[?]`.

A camera turned or zoomed on the laptop, by its sliders or by the remote-control module's keys, turns for everybody
`[?]`. The host's save has where it looks, and a player who joins is told its zoom too, which no save keeps `[?]`.

A camera renamed on the laptop has that name for everybody, on its look-at text and in the laptop's list `[?]`. A
muted player's new name is refused with the chat's notice, and the old name comes back; that player's picks and turns
still pass `[?]`. A camera bought in the store, and the cursed camera after its night roll, carry the host's name `[?]`.

A TV set to one of these cameras shows it on everybody's TV `[?]` ([radio-and-tv.md](radio-and-tv.md)).

## Who decides

The host. The PC has one user at a time, and the host knows who it is (the "laptop" claim of the device occupancy). The
user's own game does the pick, the turn or the rename; the host takes it from that player alone, or from the player it
last saw holding the PC while nobody holds it, and answers with what it has then: every peer when it took something, the
sender alone when it did not `[?]`. A turn is taken with the game's own verb, which keeps the host's camera within its
limits, and the answer says where that camera looks, so all end on the host's `[?]`. An answer carries the number of the
report it answers, so that a player whose own newest change is still on its way keeps it until that one is answered
`[?]`.

A player's changes are sent at most ten times a second, the newest of each camera always, and the host judges each
player's reports at a bounded pace, so that a burst after a network stall is joined and answered `[?]`. A newer change of
a camera, by the host or by another player, is not undone by an older one still waiting `[?]`.

| State | Owner | Shape |
|---|---|---|
| which camera is lit | the host | one camera for the world, by its key on the wire, empty for none; every peer sets each camera's light to whether it is that one |
| where a camera looks | the host's camera | its two angles and its zoom; a peer turns its own copy to them |
| a camera's name | the host's camera | 16 characters on the wire, what the game keeps of a typed name; a peer writes it on its own copy and in the laptop's list |

## Wire messages

| Kind | Direction | Carries |
|---|---|---|
| `LaptopCameraReport` | a client to the host | what the PC's user did: the camera it picked, or what it changed on one (the aim, the name), and the report's number |
| `LaptopCameraState` | the host to clients | the lit camera's key, or one camera's aim and name; for its sender the number of the report answered; or the number alone, when there is no state to give |

## Late join

A joining player is sent every camera's aim and name and then which camera is lit, when its world is up; a camera that
appears later takes them from that `[?]`. The host sends a camera again when it takes another key or is born again under
its key, with its on or off and its lamp where those are new for that key, which is how a kerfur's camera reaches a
player whose first copy of it went out before the creature had its id `[?]`.

## A host with nobody else

A host with no guest plays the game as it is: its picks light and put out cameras as the game does, and nothing is sent.
The camera picked last is noted. When a guest arrives after such a time, that camera alone is lit, on the host too `[?]`.
The one change of the mod's own it cleans up: when a guest's pick lit a camera and every guest has left, the host's next
pick puts that camera out `[?]`. When the last guest leaves, nothing is undone.

## Limits

One camera is lit while anybody is connected. A camera that never gets a key is not told to the others: what a player
did to it stays that player's own, and the host's lit camera comes back to them, the picked one going out `[?]`. When
the host picks such a camera, no camera is lit for the others `[?]`. A name or a turn the host gives a camera in the
moment before it has its key can be undone by a guest's older one that was still waiting for that camera `[?]`. A cursed
camera's name can be longer than the wire carries; the others see its first 16 characters `[?]`. A new name with an emoji's joining character in
it is refused, and the old one comes back without a word `[?]`.

## How to check it

The drill `laptop_camera_drill` runs the host and two guests, one of which leaves and rejoins, and says one line,
`rig: VERDICT camera`. Its steps, each judged on every peer that the step speaks of, are all `[?]`: the host alone
picks two cameras; the guests join; a guest picks, aims and renames a camera; a muted guest renames and aims; a guest
picks a newly placed camera; the host picks and aims while a guest is still loading; the rejoin; a guest puts a camera
on a TV; the host switches a placed kerfur's camera lamp (not one a save holds); a guest picks once more, both guests
leave, and the host's next pick puts that guest's camera out. The drill switches the base's two cameras on first, by their use verb, since a fresh game has them off. A step
that cannot be measured is named at the end, which then reads INVALID.

Its red arms are the rows `camera_light_off`, `camera_join_off`, `camera_aim_off`, `camera_name_off` and
`tv_camera_off` (the host's) and `kerfur_camera_key_off` (every peer's), all `[?]`.

## Code map

| Concept | Files |
|---|---|
| the lane's watches and entries | `coop/interactables/laptop_camera` |
| the host's judging, telling and join seed | `coop/interactables/laptop_camera_host` |
| a client's reports and the host's words on it | `coop/interactables/laptop_camera_client` |
| the word queue, the lit camera, the writes onto a camera | `coop/interactables/laptop_camera_words` |
| the engine's side | `ue_wrap/devices/security_camera` |
| the drill | `coop/dev/laptop_camera_drill` |

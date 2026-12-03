# ElvardFIC and AquaFishhh

One contributor's code, from the [credit ledger](../credits.md#the-ledger).


From their own coop mod, Watchers of the Void: the shape of the food lane -- the host as a world food's one
author, a client's bite as an intent, and a held food's condition for the copy others show in that hand.
Ghezra's ([#76](https://github.com/VOTV-MP/Multivoid/pull/76)) rewrote it on this tree's lanes, and the food sync stands on it.

From the same project (MIT), the garden hose ([#91](https://github.com/VOTV-MP/Multivoid/pull/91), brought over by Ghezra): a hose a
player lays is carried as its own save record, so it is laid on every peer and on a joiner, tied to the faucet and
sprinkler of its keys, and a client's hose is laid by the host. Kept as written; the commit keeps its author. On top of it
the lane takes the game's own events in place of a poll (the hose's finish, its sprinkler's cut, a faucet's pickup and the
hose's end of play), the host judges a client's route and removal as it judges a prop's (the sender's reach, a free faucet
and key, a first point at the faucet, steps a walked hose makes, a cap per sender and in all), a refusal is counted by its
reason and answered with the host's hose of that key, a joiner is sent the host's hoses alone, and the drill waits on the
lane's own counts and has a red arm for each way the lane can fail (no state, no intent, no join, no judge).

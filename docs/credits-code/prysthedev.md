# prysthedev (Prys)

One contributor's code, from the [credit ledger](../credits.md#the-ledger).

- **Desk sounds heard across the base** ([#379](https://github.com/VOTV-MP/Multivoid/pull/379)): another player's key press or switch click was heard
  everywhere on the base; the desk's and the devices' sounds now fade out within 20 m. The same pull request found a
  component of the desk that was never resolved and would have crashed when its sound played.
- **The host's posters** ([#381](https://github.com/VOTV-MP/Multivoid/pull/381)): a poster the host placed reached nobody, because its class name was compared
  letter for letter with one the engine spells in another case.
- **A put that lost its place** ([#383](https://github.com/VOTV-MP/Multivoid/pull/383)): storing an item with a hotbar key failed when the list moved while the host
  answered; the item is now found again in the list.
- **The breaker page** ([#444](https://github.com/VOTV-MP/Multivoid/pull/444)): a guest who pressed a breaker on the PC and walked away had the press refused as out
  of reach; it now counts from where they stood when they pressed. Kept as the idea; on top, the click is read from the
  page's own code instead of looking at its widgets every tick.
- **World backups** ([#446](https://github.com/VOTV-MP/Multivoid/pull/446)): three starts in a row whose backup failed pushed out every good copy of a world; partial
  copies are now named so and counted apart.
- **A damaged profile** ([#447](https://github.com/VOTV-MP/Multivoid/pull/447)): a returning player whose stored profile could not be read had nothing saved for the
  rest of the game; the file is now set aside and a new one is kept.
- **Orders that vanished** ([#448](https://github.com/VOTV-MP/Multivoid/pull/448)): an order the host dropped took the money and emptied the cart; it is now refused, and
  both come back.
- **The garbage container after a rejoin** ([#449](https://github.com/VOTV-MP/Multivoid/pull/449)): after a second join a guest's containers ran on their own again.
- **Failures that ended the game or filled a disk** ([#450](https://github.com/VOTV-MP/Multivoid/pull/450), [#451](https://github.com/VOTV-MP/Multivoid/pull/451), [#452](https://github.com/VOTV-MP/Multivoid/pull/452), [#453](https://github.com/VOTV-MP/Multivoid/pull/453), [#454](https://github.com/VOTV-MP/Multivoid/pull/454)): an error on the
  threads of the lobby and the save scan, a folder that stops answering, a list server out of connections, a setting that
  is no number, and an action log that grew without an end.
- **Lookups by class** ([#456](https://github.com/VOTV-MP/Multivoid/pull/456)): twenty-one of them walked every object of the game; they read the mod's own
  index, and the finders built on that idea ended a stall of some 60 ms when a prop is let go.
- **Sounds and fonts held by a bare pointer** ([#455](https://github.com/VOTV-MP/Multivoid/pull/455)): a sound or font found once was kept for good, though the game may free it. They are
  held by their place in the game's object list now, and checked before use. Kept: that, and one table for the sounds. Left out: the
  five-second wait before a missing sound is looked for again, since that search is cheap by now.
- **A copy that must not act** ([#441](https://github.com/VOTV-MP/Multivoid/pull/441)): a guest holding its own copy of the waiting bed event would act on it a second time.
  Kept: the idea. Done otherwise: such a copy is never born in a guest's game, so there is nothing to hold back.
- **The Hole Repair's controller** ([#439](https://github.com/VOTV-MP/Multivoid/pull/439)): the host's controller, the grate and the fence were to be sent to the
  guests. Kept: the finding that a joiner brings a controller of their own; it opens no second room. Left out: the grate
  and the fence, which the game itself does not find, so that the host sees what the guests see.
- **The saucer that drops the Firetank** ([#437](https://github.com/VOTV-MP/Multivoid/pull/437)): only the host saw it. Kept: it is listed with the other drop saucers, so a guest sees it come down. Left out: the box and the Firetank, which came with #547.
  Added: a guest's copy breaks no generator, the boar's saucer is seen too, and a joiner sees a saucer that is already lowering.
- **The lantern prank's radar blips** ([#440](https://github.com/VOTV-MP/Multivoid/pull/440)): guests saw the crates but no blips. Kept: the blips on the
  world-actor lane. Added: a guest's copy runs no begin play, and the host's blip vanishes for whoever comes near.
- **The salt event's pile** ([#436](https://github.com/VOTV-MP/Multivoid/pull/436)): guests saw the heart and no pile. Kept: the pile sent from the host.
  Done otherwise: it rides the world-actor lane.
- **The jumping alien** ([#442](https://github.com/VOTV-MP/Multivoid/pull/442)): guests saw props fly from nowhere. Kept: the watch on its box and its
  throw and the throwing sound. Done otherwise: the cutout rides the world-actor lane.
- **Three notes on event lanes** ([#443](https://github.com/VOTV-MP/Multivoid/pull/443)): the rows of the boar war, the rock thrower and the trash
  throwers said they had no lane. Kept: the corrections, checked against what `main` carries.
- **The Ariral fighter's flyby** ([#434](https://github.com/VOTV-MP/Multivoid/pull/434)): guests saw no fighter pass. Kept: the flyby on the
  world-actor lane. Added: a guest's copy gets its tick back, so it plays itself.

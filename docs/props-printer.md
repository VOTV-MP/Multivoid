# The 3D printer and its printed objects

The printer (`3dPrinterAnim_C`) reads a model from the player's own disc, `<asset folder>\meshes\printer\<name>`, and at its
print's end spawns a `printedObject_C`, no `prop_C`, whose `load` reads that file again and destroys the object when it is
missing (VOTV-MP/Multivoid#49). The identity, birth and drop of the props themselves are on [props.md](props.md).

## What the lane does

The host prints what it wants: a client's `print` is cancelled on its copy and asked of the host (`PrintAsk`, 8 m).

The host gives a printed object a keyless prop element, so the held-prop stream carries it, and sends its key, model, hash,
light, bites and rest when they change (`PrintedState`). A client spawns it or adopts its save-loaded copy by key and builds
it from its own file when the hashes match (`coop/props/printer_models`), else leaves it unbuilt. A client's light is asked
of the host; its bite is told to it (`PrintedIntent`).

Not measured `[?]`: a held throw, a client's light and bite, a differing copy, a joiner mid-print.

## Who owns what

| State | Owner | Kinds |
|---|---|---|
| a print | the host | `PrintAsk` (a client to the host) |
| a printed object, its key, model, hash, light, bites and rest, or its end | the host | `PrintedState` (the host to all) |
| a client's light or bite on a printed object | the host judges | `PrintedIntent` (a client to the host) |

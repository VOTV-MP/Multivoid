// ue_wrap/engine/object_spawn.h -- NewObject by class: the one way this mod mints a bare UObject (a widget, a font, a
// sound attenuation), through the reflected UGameplayStatics::SpawnObject(objectClass, Outer). Engine-wrapper layer
// (principle 7): no gameplay, no coop state, and no widget knowledge, so a module that spawns a non-widget object does not
// depend on the widget pipeline.

#pragma once

namespace ue_wrap::object_spawn {

// A new `objectClass` instance with `outer`, or nullptr when either is null or the gameplay statics' SpawnObject does not
// resolve (retried at the next call) or the dispatch is refused. `outer` must keep the result reachable: a widget's Outer
// does not root it, a panel's `Slots` UPROPERTY does, so an unattached widget is collectable at the next GC. Game thread.
void* SpawnObject(void* objectClass, void* outer);

}  // namespace ue_wrap::object_spawn

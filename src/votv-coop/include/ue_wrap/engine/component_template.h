// ue_wrap/engine/component_template.h -- the component template a Blueprint's AddComponent node names, found by its name.
//
// A Blueprint class holds the templates its component nodes add (the "NODE_Add...-n" objects) in its generated class's
// ComponentTemplates (UBlueprintGeneratedClass, a TArray<UActorComponent*>). AActor::AddComponent takes a template name and a
// template context object, and finds the template in the context's Blueprint class, then in its parent Blueprint classes. This is
// that lookup, by reflection, so a caller can say what class an add would make before the add runs (a pre hook that refuses by what
// the call means) and can tell whether a class default object does as a template context as the engine's own lookup would.
// Engine-wrapper layer (principle 7): no gameplay or network logic.

#pragma once

#include "ue_wrap/core/reflection.h"

namespace ue_wrap::component_template {

// The template named `name` that `contextObject`'s Blueprint class holds, else the nearest parent Blueprint class that holds it;
// null for a null context, a name no class on the chain holds, or a build whose generated class does not reflect the array (said
// once). The object's class is read, so a class default object is a context like any instance. Game thread.
void* Find(void* contextObject, const reflection::FName& name);

}  // namespace ue_wrap::component_template

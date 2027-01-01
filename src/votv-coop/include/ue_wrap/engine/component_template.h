// ue_wrap/engine/component_template.h -- the component template a Blueprint's AddComponent node names, found by its name, and the
// call that adds it.
//
// A Blueprint class holds the templates its component nodes add (the "NODE_Add...-n" objects) in its generated class's
// ComponentTemplates (UBlueprintGeneratedClass, a TArray<UActorComponent*>). AActor::AddComponent takes a template name and a
// template context object, and finds the template in the context's Blueprint class, then in its parent Blueprint classes. Find is
// that lookup, by reflection, so a caller can say what class an add would make before the add runs (a pre hook that refuses by what
// the call means). Add is the call itself as the Blueprint node makes it, and Finish the node's deferred second half.
// Engine-wrapper layer (principle 7): no gameplay or network logic.

#pragma once

#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"

namespace ue_wrap::component_template {

// The template named `name` that `contextObject`'s Blueprint class holds, else the nearest parent Blueprint class that holds it;
// null for a null context, a name no class on the chain holds, or a build whose generated class does not reflect the array (said
// once). The object's class is read, so a class default object is a context like any instance. Game thread.
void* Find(void* contextObject, const reflection::FName& name);

// Actor.AddComponent on `actor` by reflection, as the Blueprint node calls it: the template `templateName` of `contextObject`'s
// Blueprint class (a gun's class default object stands for the gun), no manual attachment, an identity relative transform. `deferred`
// leaves the component unfinished until Finish. Returns the component the call returned, null when it made none; `ran` says whether
// the call went out at all (false for a dead actor, a context or a parameter that did not resolve). Game thread.
void* Add(void* actor, const wchar_t* templateName, void* contextObject, bool deferred, bool& ran);

// Actor.FinishAddComponent for a component a deferred Add returned, manual attachment off and an identity transform. False when the
// call did not run. Game thread.
bool Finish(void* actor, void* component);

// Whether `actor` holds a component of the class named `componentClass`, by the Actor's own GetComponentByClass: Unknown when the
// class is not loaded or the call did not run. The class is loaded outside a budget when the world has it listed. Game thread.
enum class Presence : uint8_t { Unknown, Absent, Present };
Presence Has(void* actor, const wchar_t* componentClass);

// The component Has finds; null when it is not Present.
void* Get(void* actor, const wchar_t* componentClass);

// KismetSystemLibrary::SetVectorPropertyByName on `object`: the vector property `propertyName` written through reflection, as a
// Blueprint node writes a field of an object it just made (the disintegrator sets its component's `force` between the add and the
// finish). False when the object is dead or the call did not run. Game thread.
bool SetVectorProperty(void* object, const wchar_t* propertyName, const FVector& value);

// The class named `className` loaded, then its class default object (null when the class is not found). The object stands as the
// template context of an add the class's own Blueprint makes. Game thread.
void* DefaultObjectOf(const wchar_t* className);

}  // namespace ue_wrap::component_template

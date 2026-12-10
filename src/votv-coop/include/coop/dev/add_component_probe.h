// coop/dev/add_component_probe.h -- [dev] does the native-function seam see a gun's AddComponent? (`[dev] probe_add_component=1|2|3`; the
// HOST). Two Blueprint guns add a component to what they hit from their own bytecode: the zero-g gun (prop_zerogun_C's ubergraph) and
// the disintegrator (prop_arirDisint_C's shoot). AActor::AddComponent is native, so a post hook on its Func should see the call on
// every route, from bytecode too, and name the calling frame.
//
// Mode 1: the host installs the post hook (and tries the pre hook once, to log its install verdict), then, once its world has
// settled, holds each gun in turn, aimed at a fresh physics box until its own look-at trace names the box, and presses the gun's
// own playerHandUse_LMB. The press is synchronous, so each gun is judged as it returns: PASS when the hook fired from a frame of the
// gun's own class for both guns, FAIL when the gun's component stands on the box and no hook line fired, INVALID on a bound or when
// the row is not a native function. `rig: VERDICT addcomp-probe PASS|FAIL|INVALID`.
//
// Lines: `add_component_probe: <caller class>.<caller function> added '<result name>' -> <result class> on <context class> (route
// ProcessEvent|bytecode, code offset <n>)`, one per distinct (caller function, result class), 64 at most. A post hook is handed no
// parameters, so the template name is not read: the result's own object name stands for it.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::add_component_probe {

// Mode 2 refuses the guns' own adds. The pre hook is armed only while a gun's own playerHandUse_LMB runs (a script-gate watch on its
// body opens and closes the window) and answers Cancel for an add made from a frame of a gun's class whose template class is that
// gun's component; the template is found through the call's template context's class, in
// UBlueprintGeneratedClass::ComponentTemplates, by the template name. Every other add runs, and the caller of a cancelled call sees
// null returned. `rig: VERDICT addcomp-refuse`: PASS when both guns were pressed, neither component stands on its box and the box's
// own add (prop_box_C's preGen) was still seen by the post hook as the box was made; FAIL when a component stands or the control add
// was not seen; INVALID on a bound. Red: `probe_add_component_refuse_off` lets the add run.

// Mode 3 (every peer, no hook) takes two measures. HOST: AddComponent called by reflection on two boxes with the gun class's default
// object as the template context (the zero-g gun's template, then the disintegrator's, deferred and finished) -- `rig: VERDICT
// addcomp-measure-host` PASS when both components are born. CLIENT: the mirror of a third box the host names in a drill word has its
// root's IsSimulatingPhysics, mobility and place logged at the bind and 2 s later, comp_zerog_C is added to it, and the same is
// logged 1 s after -- `rig: VERDICT addcomp-measure-client` PASS when measured, INVALID if the mirror never binds.

// Per frame. A latched flag read when off. Game thread.
void Tick(coop::net::Session* session);

}  // namespace coop::dev::add_component_probe

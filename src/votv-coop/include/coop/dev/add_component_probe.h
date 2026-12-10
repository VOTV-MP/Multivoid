// coop/dev/add_component_probe.h -- [dev] does the native-function seam see a gun's AddComponent? (`[dev] probe_add_component=1`; the
// HOST). Two Blueprint guns add a component to what they hit from their own bytecode: the zero-g gun (prop_zerogun_C's ubergraph) and
// the disintegrator (prop_arirDisint_C's shoot). AActor::AddComponent is native, so a post hook on its Func should see the call on
// every route, from bytecode too, and name the calling frame.
//
// The host installs the post hook (and tries the pre hook once, to log its install verdict), then, once its world has settled,
// holds each gun in turn, aimed at a fresh physics box until its own look-at trace names the box, and presses the gun's own
// playerHandUse_LMB. The press is synchronous, so each gun is judged as it returns: PASS when the hook fired from a frame of the
// gun's own class for both guns, FAIL when the gun's component stands on the box and no hook line fired, INVALID on a bound or when
// the row is not a native function. `rig: VERDICT addcomp-probe PASS|FAIL|INVALID`.
//
// Lines: `add_component_probe: <caller class>.<caller function> added '<result name>' -> <result class> on <context class> (route
// ProcessEvent|bytecode, code offset <n>)`, one per distinct (caller function, result class), 64 at most. A post hook is handed no
// parameters, so the template name is not read: the result's own object name stands for it.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::add_component_probe {

// Per frame. A latched flag read when off. Game thread.
void Tick(coop::net::Session* session);

}  // namespace coop::dev::add_component_probe

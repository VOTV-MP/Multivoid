// coop/dev/force_weather.h -- snow toggle, driven by the F1 menu (Host tools > World)
// and the Tools window's World tab.
//
// Snow is the unambiguous weather visual (intComs_triggerSnow fans out to 53 BP
// listeners: particles + ground accumulation + sky tint). It follows coop::dev_gate:
// a solo game and a session's host may set it, a client may not. The host
// broadcasts a WeatherState packet and the client mirrors via ApplyFromHost.

#pragma once

namespace coop::dev::force_weather {

// Set snow on/off; on a session's client this logs and does nothing. Dispatches
// DebugForceSnow on the game thread; in a session the host's POST observer
// broadcasts the WeatherState to clients. Safe off the game thread.
void SetSnow(bool on);

// Current snow toggle state (for the menu checkbox). Lock-free.
bool IsSnowOn();

}  // namespace coop::dev::force_weather

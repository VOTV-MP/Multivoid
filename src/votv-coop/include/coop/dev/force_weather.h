// coop/dev/force_weather.h -- the snow, read and turned: the Tools window's World tab.
//
// Snow is the unambiguous weather visual (intComs_triggerSnow fans out to 53 BP
// listeners: particles + ground accumulation + sky tint). It follows coop::dev_gate:
// a solo game and a session's host may set it, a client may not. The host's POST
// observer broadcasts a WeatherState and the client mirrors it via ApplyFromHost.
// Game thread only.

#pragma once

namespace coop::dev::force_weather {

// Set snow on/off; on a session's client this logs and does nothing.
void SetSnow(bool on);

// Whether it snows in the game now, whoever began it: the game starts its own
// snow too. False while no world's day cycle is up.
bool IsSnowOn();

}  // namespace coop::dev::force_weather

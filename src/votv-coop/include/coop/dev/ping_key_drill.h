// coop/dev/ping_key_drill.h -- the ping's key and view ray, pressed as the OS delivers a press (ping_key_drill=1).
// Dev layer: posts window messages to the game and aims the camera; it changes no shipped path.
//
// HOST: once slot 1's world is ready, orders it onto open ground and says so. CLIENT, from there, each arm a posted
// press read through coop::ping's counts: an Alt tap aimed 30 degrees down sends one ping, whose point (as the host
// echoes it) lies on the camera's ray; a second tap at once is dropped on the cooldown; Alt held past a tap, and Alt
// with another key, send none; a tap at the sky misses and spends no cooldown (a tap after it sends); with the key
// set to middle, an Alt tap sends none and a middle click sends one; two raw asks inside the host's cooldown (one of
// them not a world point) are refused. Then, with F1 open, the Ping page's capture refuses a key the game binds
// and takes a side mouse button and a free key, each saved on the ping.key row; a press of that key sends one
// ping; with the chat open, the side button and a letter ask for none, and once it closes the button pings; a
// reset of the row brings Alt back. Screenshots of a near ring, a far ring and the off-screen arrow, on
// both peers. The host says `rig: VERDICT ping_key`. Red: ping_key_drill_red=1 on the client (the key off: the
// first tap sends nothing). Lines tagged [PING-KEY]. Game thread.

#pragma once

namespace coop::net {
class Session;
}

namespace coop::dev::ping_key_drill {

void Tick(coop::net::Session* s);
void OnDisconnect();

}  // namespace coop::dev::ping_key_drill

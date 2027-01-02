// coop/dev/egg_pile_drill.h -- [dev] a guest feeds Wolfgang's egg pile (coop/props/prop_act_egg_pile).
// egg_pile_drill=run on every peer (three: a second guest must have the pile too). The host goes to the KPP gate, 700 m off,
// and stands a nest with almost no food left, its tick off so that it never opens, and a pile of that nest 2.5 m from guest 1,
// on the side toward the host. Guest 1 uses a piece of cheese on its own copy of the pile, and it is judged on events:
//   copies   the pile has an id, or FAIL, and each guest says it has its copy.
//   fed      once the guest's feed was answered, the host's nest has lost food, or FAIL; so has a feed that was not asked.
//   spent    the cheese the pile ate is out of the guest's hand, or FAIL.
//   thrown   the egg the pile bears a second later flies at the guest and not at the host, or FAIL.
// Every bound on a wait says INVALID. Reds (egg_pile_red): ask fails `fed`, keep `spent`, aim `thrown`.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::egg_pile_drill {

// Advances this peer's steps; a latched read when off. Game thread.
void Tick(coop::net::Session* s);

// The session ended: the drill starts over.
void OnDisconnect();

}  // namespace coop::dev::egg_pile_drill

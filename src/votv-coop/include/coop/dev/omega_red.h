// coop/dev/omega_red.h -- [dev] the red arms of a kerfur Omega's copy and of its box's colour, as the product code
// reads them (the omega_red row). The row is read once per process and honoured only in a process the test rig
// started, which carries the run's epoch, so a player's ini line alone breaks nothing. Game thread.

#pragma once

namespace coop::dev::omega_red {

bool RowOff();    // red row: a guest's copy of the Omega runs its graph as a plain copy did, its row not applied
bool LooksOff();  // red looks, and red row: the copy is written no look of the Omega's but the colour
bool AskOff();    // red ask: a guest's pick of a kerfur box's colour paints its own copy, unasked
bool HeldOff();   // red held: a guest's copy is not shown what its kerfur holds
bool BindHeldBack();  // red order: a held prop's bind reaches the copy after the look, so the wait runs
bool GiveOff();       // red give: a return drops the kerfur's item and gives it to nobody
bool ContentsWaitOff();  // red box: a guest may pocket a container before its contents have been sent to it

}  // namespace coop::dev::omega_red

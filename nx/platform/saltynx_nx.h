// The game's frame rate for Status Monitor, through SaltyNX's shared memory. Without SaltyNX all of this does nothing.
#pragma once

namespace nx::saltynx {

void Connect();        // first thing in userAppInit
void Frame();          // after every frame of the game
void Retry();          // now and then, from a thread that has time: looks whether SaltyNX turned up later
const char* Status();   // for the log

} // namespace nx::saltynx

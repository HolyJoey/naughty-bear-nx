// The loading screen, and the thread that writes how the game is doing to the log.
#pragma once

#include "platform/stats_nx.h"

namespace nx {

void StartLoadingScreen();
void GiveScreen();        // to the game; the log goes on
void StopLoadingScreen(); // gives the screen back
void LogSystem();         // version, console and memory, for the top of the log

} // namespace nx

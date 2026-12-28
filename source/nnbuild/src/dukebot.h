#ifndef DUKEBOT_H
#define DUKEBOT_H

#include "build.h"
#include "player.h"

void DukeBot_ResetAll();
void DukeBot_Profiles(uint32_t mask, int hostTeam, bool dedicated);
void DukeBot_GetInput(int slot, input_t *input);

#endif // DUKEBOT_H

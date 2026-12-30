// SPDX-License-Identifier: LGPL-3.0-only
// The TV's game mode, from the Pinedra SDK (tv.c)
#ifndef TV_H
#define TV_H
#include <stdbool.h>

bool tv_game_wanted(void);      // PND_TV_GAME, else Pinedra Collection's setting; on without either
bool tv_game(void);             // asks the TV for its game mode, if it has one that a source can ask for: true if asked. Takes about 50 ms
void tv_restore(void);          // takes that back; nothing without it
#endif

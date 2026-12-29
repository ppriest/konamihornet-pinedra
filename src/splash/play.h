// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <signal.h>

// The start animation, after link_open and before the game is loaded, on the thread that has the link. A key or a button ends it early.
// PND_SPLASH=0: never. 1: every time. Otherwise once after the core was loaded, and not with splash=0 in Pinedra Collection's settings.
// It leaves a new session. -1: go on. Else the program's status: 0 for Quit or *stop, 75 when the core is gone.
int splash_play(const volatile sig_atomic_t *stop);

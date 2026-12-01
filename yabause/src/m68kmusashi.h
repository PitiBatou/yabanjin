/* Changed for Yabanjin in 2026; the git history records each change and its date. */
/*  Copyright 2007 Guillaume Duhamel

This file is part of Yabause.

Yabause is free software; you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation; either version 2 of the License, or
(at your option) any later version.

Yabause is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with Yabause; if not, write to the Free Software
Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301  USA
*/

#ifndef M68KMUSASHI_H
#define M68KMUSASHI_H

#include "core.h"

/* The sound CPU, a 68000, on Musashi (musashi/). scsp.c runs it through these;
 Musashi reads and writes sound RAM through scsp.c's c68k_* functions. */
void M68KMusashiInit(void);
void M68KMusashiReset(void);
s32 FASTCALL M68KMusashiExec(s32 cycle);
u32 M68KMusashiGetDReg(u32 num);
u32 M68KMusashiGetAReg(u32 num);
u32 M68KMusashiGetPC(void);
u32 M68KMusashiGetSR(void);
void M68KMusashiSetDReg(u32 num, u32 val);
void M68KMusashiSetAReg(u32 num, u32 val);
void M68KMusashiSetPC(u32 val);
void M68KMusashiSetSR(u32 val);
void FASTCALL M68KMusashiSetIRQ(s32 level);
void FASTCALL M68KMusashiWriteNotify(u32 address, u32 size);
/* Save states: the user and interrupt stack pointers, the stopped state and
 the interrupt level, beside the registers above */
void M68KMusashiGetExtraState(u32 extra[4]);
void M68KMusashiSetExtraState(const u32 extra[4]);

/* sound CPU idle-loop skipping (m68kmusashi.c) */
extern int m68k_idle_skip;
void M68KMusashiIdleReset(void);
void M68KMusashiIdleSync(void);
void M68KMusashiIdleChain(int on);

#endif

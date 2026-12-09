/* Part of Yabanjin's checks. SPDX-License-Identifier: GPL-2.0-or-later */
/* The SH-2 check, Yabanjin's side for the backends without an entry of their own here (32-bit ARM):
   the linkage's DynarecRunSlice runs one slice. Host registers hold what the C caller left in
   them, not junk as yab_enter.s and yab_enter_x64.s put there. */
int DynarecRunSlice(int slave, unsigned cycles);
void sh2check_enter(int slave, int cycles) { DynarecRunSlice(slave, (unsigned)cycles); }
